# Strategy Spec: Cost-Floor (BPS Minimum) Gate

**Status:** design, ready for implementation
**Scope:** execution gate that permits trading only when all-in cost in basis points is at or near its observed minimum
**Author:** research programme, Stage 6 design
**Depends on:** `docs/PNL_ANALYSIS.md` (cost decomposition), `docs/STAGE_RESULTS.md` (measured edge)

---

## 1. Objective

Every measurement in this project points at one fact: the strategy's gross edge is about **3.0 bps per fill**, and its fate is decided entirely by whether the all-in cost is below that. At 7.5 bps it loses; at 2.0 bps it gains; at 1.5 bps it gains more.

This strategy formalises that into a rule. It does not create a new signal. It is a **gate** that decides, moment by moment, whether the prevailing cost is low enough that the existing signal's edge can survive.

**Objective:** maximise net PnL per unit of cost by admitting trades only when `cost_bps` sits in the lowest observed part of its recent distribution, and by sizing down as cost rises.

**Non-goal:** predicting direction. The underlying entry signal is unchanged. This layer only decides *whether the cost environment justifies acting*.

**Success criterion:** over a walk-forward window, the gated variant must have (a) higher net PnL per fill than ungated, and (b) a median entry cost at or below the measured break-even of 3.0 bps. If it cannot beat ungated on net-per-fill, the gate is rejected.

---

## 2. Definitions

### 2.1 BPS (the quantity being tracked)

`BPS` means **all-in round-trip execution cost, in basis points of notional**:

```
cost_bps(t) = fee_bps + spread_bps(t) + impact_bps(t)
```

| Term | Source | Behaviour |
|---|---|---|
| `fee_bps` | venue config (7.5 spot, 2.0 USD-M futures, 1.5 Hyperliquid) | constant within a run |
| `spread_bps(t)` | `(ask - bid) / mid * 10000` from the live or reconstructed book | varies every event |
| `impact_bps(t)` | `slippage_bps` config as a floor, scaled by participation when size is known | near-constant for fixed size |

Two operating modes, because "cost" means different things to a maker and a taker:

- **Maker mode (default, matches current build).** The strategy is post-only, so it does not cross the spread. `spread_bps` is *capture*, not cost. The gate therefore tracks `cost_bps = fee_bps + impact_bps`, and the ratio that matters is `capture_bps / cost_bps` where `capture_bps = half_spread_bps`.
- **Taker mode.** The strategy crosses. `spread_bps` is genuinely paid, and `cost_bps` includes it in full.

Both modes use the same detector. Only the cost formula changes. This spec states the maker formula explicitly and notes the taker delta.

### 2.2 Minimum observed

`min_observed` is the smallest `cost_bps` seen in the current rolling window, not the all-time minimum. An all-time minimum never updates and would lock the gate shut after one outlier.

### 2.3 Regime

Three states. As of revision 2, `LOW` is an **absolute band**, not a percentile rank:

| Regime | Condition | Meaning |
|---|---|---|
| `LOW` | `1.0 <= cost_bps <= 3.0` | cost sits in the viable band |
| `MID` | `cost_bps > 3.0` | above the band, below break-even is impossible |
| `HIGH` | `cost_bps > p50` | worse than typical for this venue |

The band is the only change in revision 2. It replaces the percentile definition of `LOW` (`cost <= p10`) with a fixed range. Consequences, including three that break prior assumptions, are recorded in section 13.

`MID` is retained as a label for reporting, but it can never be entered: the hard floor in section 5.1 blocks any cost above `edge_bps = 3.0`, and the band's upper bound is also 3.0, so the two conditions coincide and no trade occurs above the band.

---

## 3. Inputs

| Input | Type | Source | Notes |
|---|---|---|---|
| `fee_bps` | double | `Config.fee_bps` | must be > 0; 0 only for labelled frictionless runs |
| `impact_bps` | double | `Config.slippage_bps` | floor for impact |
| `bid`, `ask` | double | order book | must satisfy `0 < bid <= ask` |
| `event_index` | uint64 | replay loop | used as the clock, not wall time |
| `window` | size_t | config, default 5000 | observations in the rolling window |
| `warmup` | size_t | config, default 500 | minimum observations before any trade is allowed |
| `low_tolerance_bps` | double | config, default 0.25 | slack above `min_observed` still counted as LOW |
| `max_hold_events` | uint64 | config, default 2000 | time stop |
| `max_entries_per_hour` | int | config, default 60 | anti-chase cap |
| `stability_samples` | size_t | config, default 20 | consecutive LOW observations required before entry |
| `staleness_events` | uint64 | config, default 500 | no trades if the book has not updated |

---

## 4. State detection

Maintained in a fixed-size ring buffer of the last `window` values. No allocation after construction, so behaviour is identical on every replay.

```
observe(cost_bps):
    push(cost_bps)                       # evicts oldest when full
    n = count()
    if n == 0: return
    min_observed = min(buffer)
    p10 = percentile(buffer, 0.10)        # nearest-rank, deterministic
    p50 = percentile(buffer, 0.50)
    regime = HIGH
    if cost_bps <= p10 or cost_bps <= min_observed + low_tolerance_bps:
        regime = LOW
    elif cost_bps <= p50:
        regime = MID
```

`percentile` uses nearest-rank on a copy sorted by `(value, insertion_index)`. Ties resolve to the earlier sample, so the result never depends on sort stability. When every value is identical, `p10 = p50 = min_observed` and the regime is `LOW` by the tolerance rule, which is the correct reading: a perfectly flat cost is a minimum.

---

## 5. Decision criteria

### 5.1 Gate (before any entry)

```
allow_entry(event_index, book_age):
    if book_age > staleness_events:        return BLOCK_STALE
    if count() < warmup:                   return BLOCK_WARMUP
    if regime != LOW:                      return BLOCK_REGIME
    if consecutive_low < stability_samples: return BLOCK_UNSTABLE
    if entries_this_hour >= max_entries_per_hour: return BLOCK_RATE
    if cost_bps > edge_bps:                return BLOCK_NO_EDGE
    return ALLOW
```

`edge_bps` is the measured gross edge of the underlying signal, default **3.0**. The `BLOCK_NO_EDGE` test is the hard floor: if cost already exceeds the edge, no cost regime can rescue the trade.

### 5.2 Sizing

Deterministic, three steps, no continuous curve:

```
size_multiplier =
    LOW  -> 1.00
    MID  -> 0.50
    HIGH -> 0.00
```

Entry is only permitted in `LOW` (section 5.1), so `size_multiplier` at entry is 1.00. The other values exist so an already-open position can be scaled on regime change without a special case.

### 5.3 Exit

Exit takes precedence over entry, evaluated every event:

```
should_exit():
    if position == 0:                      return false
    if cost_bps > p50:                     return true   # cost normalised, edge gone
    if held_events >= max_hold_events:     return true
    if kill_switch:                        return true
    return false
```

---

## 6. Behaviour across BPS ranges

Using the measured numbers, with `edge_bps = 3.0` and the revision 2 band of `[1.0, 3.0]`:

| `cost_bps` | Regime | Entry | Size | Rationale |
|---|---|---|---|---|
| < 1.0 | outside band | **no** | 0 | cheaper than the band, yet blocked. See 13.1 |
| 1.0 | LOW | yes | 1.00 | cost is a third of edge |
| 1.0 to 2.0 | LOW | yes | 1.00 | leaves at least a third of the edge |
| 2.0 to 3.0 | LOW | yes | 1.00 | marginal; net margin shrinks to zero at 3.0 |
| exactly 3.0 | LOW | yes, zero margin | 1.00 | break-even. See 13.2 |
| 3.0 to 7.5 | MID | no | 0 | cost exceeds edge |
| > 7.5 | MID | no | 0 | worse than spot VIP0 |

Venue mapping against the band:

| Venue | `fee_bps` | In band? |
|---|---|---|
| Binance Spot VIP0 | 7.5 | no, blocked (correct) |
| Binance USD-M futures VIP0 | 2.0 | **yes** |
| Hyperliquid base | 1.5 | **yes** |
| Hyperliquid with HYPE staking | 0.9 | **no, blocked (wrong)**. See 13.1 |
| Hyperliquid maker rebate | -0.3 | **no, blocked (wrong)**. See 13.1 |

---

## 7. Edge cases

| Case | Handling |
|---|---|
| **Sustained low** | If `regime == LOW` persists beyond `4 * window` events, decay `size_multiplier` by 0.75 per additional window, floored at 0.25. A permanently compressed spread means the opportunity is crowded, not free. |
| **Further declines** | Never chase. A new `min_observed` does not trigger an entry by itself. Entry still requires `stability_samples` consecutive LOW observations, so a single transient print cannot open a position. |
| **Warmup** | Below `warmup` observations the gate returns `BLOCK_WARMUP` and no trade occurs. Deterministic: the first trade can only happen at `event_index >= warmup`. |
| **Zero or crossed book** | `bid <= 0` or `ask < bid` is discarded, counted as `invalid_book_events`, and does not enter the buffer. |
| **Zero spread** | Legitimate (locked market). `spread_bps = 0` is recorded; in maker mode this means no capture, so the entry is additionally blocked by `capture_bps < min_capture_bps` (default 0.5). |
| **Fee change mid-run** | `fee_bps` is read once at construction. A change requires a new run; the gate refuses to run if the config fee differs from the constructed value. |
| **Stale feed** | No book update for `staleness_events` blocks entries but never blocks exits. |
| **All values identical** | `p10 = p50 = min`, regime `LOW`, gate admits. Prevents division-by-zero in percentile ranking. |
| **Position open at end of data** | Flattened at the last price, as the existing strategies do, so PnL is realised rather than marked. |
| **Kill switch** | Evaluated first, overrides everything, and forces exit. |

---

## 8. Determinism

The spec is deterministic by construction:

1. **Clock is `event_index`, never wall time.** Two replays of the same tape produce identical decisions.
2. **Fixed-size ring buffer**, no growth, no allocation after construction.
3. **Integer tick arithmetic** for spread (`to_ticks`) so floating-point drift cannot flip a threshold.
4. **Nearest-rank percentile** with insertion-order tie-breaking, so no sort-stability dependence.
5. **No randomness.** No RNG, no sampling, no time-of-day logic.
6. **Strict inequalities** stated explicitly at every threshold; no `>=` versus `>` ambiguity.
7. **Explicit precedence:** kill switch, then exit, then entry.

---

## 9. Interface sketch

```cpp
struct BpsGateConfig {
    double fee_bps = 7.5;
    double impact_bps = 2.0;
    double edge_bps = 3.0;
    double low_tolerance_bps = 0.25;
    double min_capture_bps = 0.5;
    std::size_t window = 5000;
    std::size_t warmup = 500;
    std::size_t stability_samples = 20;
    std::uint64_t max_hold_events = 2000;
    std::uint64_t staleness_events = 500;
    int max_entries_per_hour = 60;
};

enum class GateDecision { Allow, BlockStale, BlockWarmup, BlockRegime,
                          BlockUnstable, BlockRate, BlockNoEdge };

class BpsGate {
public:
    explicit BpsGate(BpsGateConfig cfg) noexcept;
    void observe(double cost_bps) noexcept;          // per event
    GateDecision decide(std::uint64_t event_index,
                        std::uint64_t last_book_update) const noexcept;
    double size_multiplier() const noexcept;
    double current_cost_bps() const noexcept;
    double min_observed_bps() const noexcept;
    double p10_bps() const noexcept;
    double p50_bps() const noexcept;
};
```

The gate owns no I/O, no clock, and no allocation, so it is unit-testable in isolation and reusable by any strategy in `core/`.

---

## 10. Expected outputs

New fields in `metrics.json` and the summary line:

| Field | Meaning |
|---|---|
| `bps_gate_enabled` | bool |
| `bps_current` | last observed cost |
| `bps_min_observed` | rolling minimum |
| `bps_p10`, `bps_p50` | distribution quantiles |
| `bps_median_entry` | median cost at the moment of entry |
| `bps_gate_allowed` | entries permitted |
| `bps_gate_blocked_by_reason` | map of decision to count |
| `bps_regime_at_entry` | histogram of LOW/MID/HIGH at entry |
| `invalid_book_events` | discarded observations |

The headline metric is **`bps_median_entry` versus `edge_bps`**. If median entry cost exceeds the measured edge, the gate is misconfigured regardless of PnL.

---

## 11. Validation plan

1. **Unit tests** (`core/tests/test_bps_gate.cpp`): warmup blocks; a flat distribution reads LOW; a single transient dip does not pass `stability_samples`; ties resolve deterministically; crossed book is discarded; kill switch overrides.
2. **Replay at three fee levels** on the same tape. Expect: 7.5 bps blocks nearly all entries; 2.0 bps admits a subset; 1.5 bps admits more. If 7.5 bps still trades, the gate is broken.
3. **A/B against ungated** on the four captured days, comparing net PnL per fill. Gate passes only if net-per-fill improves and median entry cost ≤ 3.0 bps.
4. **Determinism check:** run the same tape twice, assert identical `metrics.json` apart from timings.

---

## 12. Limitation, stated plainly

This strategy cannot make a losing signal profitable. It can only stop a signal from trading when the cost environment guarantees a loss. The measured gross edge of 3.0 bps is the ceiling on what any gate can preserve.

If the fill model overstates that edge, which it likely does because it ignores queue position, then the true break-even cost is below 3.0 bps and the gate must be tightened accordingly. Validating the fill model remains the prerequisite for trusting any threshold in this document.

---

## 13. Revision 2: LOW becomes the absolute band [1.0, 3.0]

This is the **only** change. `LOW` was `cost <= p10` (adaptive, venue-agnostic). It is now `1.0 <= cost_bps <= 3.0` (fixed, venue-specific).

### 13.1 The lower bound blocks the cheapest venues (breaks the objective)

An absolute band with a floor of 1.0 refuses any cost **below** 1.0, which is strictly better than the band. Two concrete cases fail:

| Venue | `fee_bps` | Band verdict | Correct verdict |
|---|---|---|---|
| Hyperliquid with HYPE staking | 0.9 | blocked | should trade |
| Hyperliquid maker rebate tier | -0.3 | blocked | should trade, and be paid to trade |

So the band admits 1.5 and 2.0 bps but excludes 0.9 and -0.3 bps. That is backwards: the strategy was built to find the cheapest cost, and the floor now refuses the two cheapest configurations available.

This is not a theoretical edge case. Those two rows are exactly the venues section 3 of the PnL analysis identified as the only realistic path to a viable cost.

**Minimal fix:** treat the band as an upper bound only, `cost_bps <= 3.0`. The floor then survives as a reporting label rather than a gate. If the floor must stay for some reason, add an explicit carve-out that `cost_bps < 1.0` is also `LOW`.

**Why the floor is currently harmless in one narrow sense:** a venue fee alone is at least 1.5 bps on the venues this project can reach, so cost cannot fall below 1.0 unless the fee itself does. The floor only bites once you reach a rebate venue, which is precisely the target state. It is a rail that fails at the destination.

### 13.2 The upper bound collides with `edge_bps` (breaks the margin assumption)

The band's top is 3.0 and `edge_bps` is 3.0, so a trade at exactly 3.0 is admitted by the band and admitted by the hard floor, while having **zero expected margin**. Trading at zero expectation while carrying real risk is worse than not trading.

**Minimal fix:** make the hard floor a strict inequality, `cost_bps >= edge_bps` blocks, or lower the band's top to 2.5. Either restores a margin without changing the band's character.

### 13.3 Percentiles become vestigial, and the cost-based exit goes inert (breaks the exit rule)

`LOW` no longer needs `p10` or `min_observed`. The ring buffer survives only for `p50`, which the exit rule uses (`cost_bps > p50`). But in maker mode the per-fill cost is the venue fee, which is **constant**, so the distribution has zero variance, `p50 == cost_bps` for every observation, and the exit condition `cost_bps > p50` can never fire.

The exit therefore degenerates to the time stop and the kill switch. That was already latent in revision 1 and the absolute band makes it unavoidable.

**Minimal fix:** move the cost-based exit onto the varying quantity, `capture_bps` (half spread). Exit when `capture_bps < min_capture_bps`, which is already in the config. Keep `cost_bps` as the entry gate only.

### 13.4 Warmup loses its justification for entry (behaviour change)

`warmup` existed because percentile classification needs history. An absolute band needs none, so entry could be permitted from `event_index == 0`. Keeping warmup is still correct, but now only to populate the exit distribution. State it that way, or the parameter looks arbitrary.

### 13.5 Impact accounting would exclude every venue (breaks the cost formula)

If `impact_bps = 2.0` is charged per fill, Hyperliquid's 1.5 bps fee becomes 3.5 bps of cost and falls **outside** the band. Every venue would then be blocked and the strategy would never trade.

Maker mode must charge **fee only** per fill, with slippage applied to the exit leg where it actually occurs. This is not a change to the band; it is a correction the band exposes.

### 13.6 The strategy changes character (adheres, but differently)

It still adheres to the existing ideas in the ways that matter:

| Existing idea | Status |
|---|---|
| Gate on cost versus edge | **unchanged** |
| Hard floor at `edge_bps` | **unchanged** |
| Size by regime | **unchanged** |
| Post-only, no crossing | **unchanged** |
| Exit precedence: kill switch, exit, entry | **unchanged** |
| Determinism guarantees | **unchanged, slightly stronger** (no percentile tie-breaking on the entry path) |
| Stability requirement before entry | **unchanged** |
| Rate cap and sustained-low decay | **unchanged** |
| Rolling window and distribution | **retained, but now only for exit and reporting** |

What changes is the question it answers. Revision 1 asked *"is cost unusually low for this venue right now"*, which is a timing question. Revision 2 asks *"is this venue's cost inside a viable range"*, which is an eligibility question. Both are coherent, but only revision 1 adapts to a new venue automatically. Revision 2 must be re-tuned whenever the venue changes, because the band is hard-coded to today's economics.

### 13.7 `BLOCK_REGIME` now means something different

In revision 1 it meant "not in the cheapest decile". In revision 2 it means "outside the absolute band". The metric name should be `BLOCK_OUT_OF_BAND` to avoid misreading old logs.

### 13.8 Summary of what must be adjusted

| # | Adjustment | Required? |
|---|---|---|
| 1 | Band becomes upper-bound only, or carve out `cost < 1.0` | **Yes**, otherwise the cheapest venues are refused |
| 2 | Strict inequality at `edge_bps`, or band top at 2.5 | **Yes**, otherwise zero-margin trades |
| 3 | Cost-based exit moves to `capture_bps` | **Yes**, otherwise the exit never fires in maker mode |
| 4 | Maker-mode cost is fee-only, slippage on the exit leg | **Yes**, otherwise no venue passes |
| 5 | Restate the `warmup` rationale | Recommended |
| 6 | Rename `BLOCK_REGIME` to `BLOCK_OUT_OF_BAND` | Recommended |

Applied together, these keep the change you asked for (a 1 to 3 bps operating range) while removing the three places where the literal band contradicts the strategy's purpose.

---

## 14. Revision 3: stacking is permitted

### 14.1 Decision

**Stacking of fee-reduction layers is permitted**, per venue, explicit, clamped and auditable. It is on by default and can be switched off with `allow_stacking = false`.

### 14.2 Rationale

The measured gross edge is 3.0 bps. The cheapest single-rate venues this project can reach are 2.0 bps (USD-M futures) and 1.5 bps (Hyperliquid base). Neither leaves a safe margin. The configurations that do leave a margin are reached only by composing layers:

| Configuration | Composition | Result |
|---|---|---|
| Hyperliquid + HYPE staking | 1.5 x 0.60 | 0.90 bps |
| Hyperliquid + staking + maker rebate | 1.5 x 0.60 - 0.30 | 0.60 bps |

Forbidding stacking would forbid both, so the strategy would be permanently confined to the marginal 1.5 to 2.0 bps band. Permitting it is therefore not a convenience, it is required for the strategy to have a viable operating point.

### 14.3 Conditions

1. **Per venue.** Layers compose only within one venue. Binance token discounts do not combine with Hyperliquid staking, and the implementation has no cross-venue composition path.
2. **Fixed composition rule.** `effective = clamp(base * product(multipliers) + sum(addends), floor)`. Multipliers commute and addends sum, so the result is independent of layer order. Verified by test `FeeStack.LayerOrderDoesNotChangeResult`.
3. **Provenance per layer.** Every layer carries a name, a source string and a `verified` flag. `has_unverified_layer()` surfaces assumptions, and the daemon publishes `fee_unverified_layer` in `metrics.json` so an assumption can never masquerade as a measured cost.
4. **Clamped.** The composed cost is clamped to `floor_bps`, default -5.0. Negative fees are legitimate (rebates) so the floor sits below zero, but a modelling error cannot produce an absurd result.
5. **Opt-out.** `allow_stacking = false` applies only the first layer, for users who want a single published rate.
6. **Reported.** `metrics.json` carries `fee_profile`, `fee_stack` (the full breakdown string) and `fee_stacked`.

### 14.4 Implications of allowing it in user strategies

**Positive**
- A user can model their actual economics instead of a published headline rate, which is what makes the gate correct at rebate venues.
- The gate stops being venue-specific: any composed cost flows through the same band test.
- Because the cost is published in the breakdown, a reviewer can audit exactly which discounts produced a given result.

**Risks, and how they are contained**

| Risk | Containment |
|---|---|
| A user stacks discounts they do not actually qualify for, inflating results | `verified` flag plus `fee_unverified_layer` in metrics; unverified layers are visible, not hidden |
| Negative fees create an incentive to churn for the rebate rather than for edge | The gate still requires `cost < edge_bps` and a real capture; `max_entries_per_hour` caps churn independently of cost |
| Cross-venue stacking is not real but might be assumed | Composition is scoped to one venue by construction; there is no API to merge venues |
| A typo produces an absurd negative cost | Clamped at `floor_bps` |
| Stacking silently changes published numbers | Stacking is explicit in config and reported in metrics; the default profile is spot with BNB, unchanged from before |

### 14.5 Consistency change this forces

Permitting stacking means a user can legitimately reach 0.9 bps or 0.6 bps, both below the band's nominal 1.0 floor. A floor that gates would therefore refuse the best available economics, which is the defect recorded in 13.1.

**Resolution, implemented:** the band gates on its ceiling only. `band_floor_bps` is retained as a reporting threshold (`bps_below_floor_observations`) and does not block. `admit_below_floor` remains available for users who explicitly want a hard floor.

### 14.6 Verified behaviour

Four configurations replayed on the same dataset:

| Case | Gate | Profile | Fee | Orders | Net |
|---|---|---|---|---|---|
| A | off | spot + BNB | 7.5 | 111 | -2.172 |
| B | on | spot + BNB | 7.5 | **0** (57 blocked) | 0.000 |
| C | on | futures VIP0 | 2.0 | 111 | +0.232 |
| D | on | staking + rebate | 0.6 | 111 | **+0.843** |

Case B is the tripwire from section 11: at 7.5 bps the gate blocks every signal, which is the correct outcome. Case D confirms the below-floor carve-out works, since 0.6 bps is below the 1.0 floor and is still admitted. Case A reproduces the pre-change result exactly, so the default path is unchanged.

29 unit tests cover the gate, the fee stack and their integration.
