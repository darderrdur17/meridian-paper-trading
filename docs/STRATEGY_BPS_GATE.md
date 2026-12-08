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

Three states, defined by percentile rank within the rolling window:

| Regime | Condition | Meaning |
|---|---|---|
| `LOW` | `cost_bps <= p10` | cost is in the cheapest decile observed |
| `MID` | `p10 < cost_bps <= p50` | cost is typical or better |
| `HIGH` | `cost_bps > p50` | cost is worse than typical |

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

Using the measured numbers, with `edge_bps = 3.0`:

| `cost_bps` | Regime | Entry | Size | Rationale |
|---|---|---|---|---|
| ≤ 1.0 | LOW | yes | 1.00 | cost is a third of edge; best case |
| 1.0 to 1.5 | LOW | yes | 1.00 | still leaves at least half the edge |
| 1.5 to 3.0 | LOW or MID | only if in cheapest decile | 1.00 / 0.50 | thin but viable |
| 3.0 to 5.0 | MID | no (`BLOCK_NO_EDGE`) | 0 | cost exceeds edge |
| 5.0 to 7.5 | HIGH | no | 0 | current spot situation; loses by construction |
| > 7.5 | HIGH | no | 0 | worse than spot VIP0 |

At the measured spot fee of 7.5 bps the gate would block **every** trade, which is the correct outcome and matches the empirical result. On a 2.0 bps venue it admits trades in `LOW` and `MID`. At 1.5 bps it admits most of the time.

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
