# Stage Results

Running log of the six-stage PnL roadmap. Each stage records what was built, the measured result, and whether it passed its gate. Failed gates are recorded as failures.

## Stage 0: Truth (PASSED)

**Built**
- Real fee model: maker 7.5 bps, taker 10.0 bps, plus 2.0 bps slippage on forced closes (`MarketMakingConfig`). Momentum fee 1.0 to 7.5 bps.
- `SimulatedExchange` now charges fees on every fill, driven by `Config.fee_bps`.
- `meridian` publishes `gross_pnl_usdt`, `fees_usdt`, `fee_bps`. `total_pnl_usdt` is net, with `Realized + Unrealized = Total` preserved exactly.
- `validate_l2` reports top-5-level mismatch separately from full-depth mismatch.
- New `strategy_benchmark` tool: buy-and-hold and random-entry baselines.
- `docs/PNL_ANALYSIS.md` with the fee schedule, cost decomposition and horizon table.

**Measured**
- Demo strategy: gross +1.11, fees -3.28, **net -2.17** USDT (was +1.11 with no fees).
- Accounting identity verified: `cash + position - start = -2.171696 = total_pnl`.
- Random entry, 10,000 trials at a 200-event hold: **0 profitable outcomes**. Verified independently against the raw CSV: the largest 200-event move in the sample is 10 bps, below the 15 bps round trip.
- L2 top-5 mismatch 0.879 vs full-depth 0.989. The metric was mislabelled, but the reconstructed book still disagrees with reality at the touch, so MM fill simulation remains illustrative only.

**Gate:** every published figure survives a fee audit. **PASSED.** 10/10 test suites.

## Stage 1: Horizon (gate NOT passed)

**Built**
- `horizon_backtest`: Donchian breakout trend follower on hourly bars, symmetric long/short, decisions on closed bars, execution at the next open, expanding-window walk-forward with the channel length chosen in-sample.
- 183 days of hourly bars fetched from public Binance market data (4,400 bars, 2026-06-08 to 2026-12-08) for BTCUSDT and ETHUSDT.

**Measured, 8 folds, 7.5 bps per side**

| Instrument | Strategy | Buy and hold | Positive folds | Gate (60%) |
|---|---|---|---|---|
| BTCUSDT | **+15.63%** | -19.51% | 57% (4/7) | FAIL |
| ETHUSDT | -6.44% | -9.28% | 43% (3/7) | FAIL |

**Interpretation**
- This is the first strategy in the project to be net positive after realistic fees, and it beat buy-and-hold on both instruments (+35.1 points on BTC, +2.8 on ETH).
- It still failed the consistency gate on both. The BTC profit comes almost entirely from shorting the downtrend in the last two folds (+7.66%, +16.03% while buy-and-hold lost 20% and 26%). The identical logic lost money on ETH, which is the honest signal that the edge is regime-dependent rather than structural.
- Volatility targeting was implemented but never bound (realised hourly sigma stayed below the 0.8% target), so it produced identical results and is not counted as an improvement.

**Gate:** positive after fees on 3+ months (met), 60%+ positive folds (not met), drawdown under cap (met, worst fold 10.0%). **NOT PASSED.** Recorded as a failure rather than tuned into a pass, because tuning channel length against 7 folds would be curve fitting.

## Stage 2: Universe (gate NOT passed)

**Built**
- `tick_screen` tool: ranks instruments by `tick_size / price` and reports how many ticks of spread are needed to cover a round-trip fee, filtered by a liquidity floor. Fixture `data/tick_screen_2026-12-08.csv` holds 21 verified instruments.
- Configurable price grid: `set_tick_size()` plus `--tick-size` on `replay`. Previously `kTickSize` was a compile-time 0.01, so no instrument with a different increment could be modelled at all.
- Price-scale-invariant A-S spread: the `log1p(gamma/kappa)/gamma` term is an absolute price quantity, so on a 0.042 asset it was 48 percent of price and saturated the quote cap on 12,000 of 12,000 events. It is now rescaled by `fair_value / as_price_reference` (default 47,000), which is exactly 1.0 at BTC prices, so BTC results are unchanged (verified: -93.5027 vs -93.504 before).

**Measured**

Screen at 7.5 bps per side, liquidity floor 5M USD:

| Instrument | tick_bps | Ticks needed to cover a 15 bps round trip | Viable |
|---|---|---|---|
| PEPEUSDT | 26.95 | 0.6 | yes |
| APEUSDT | 23.75 | 0.6 | yes |
| BBUSDT | 23.42 | 0.6 | yes |
| ENAUSDT | 10.63 | 1.4 | yes |
| ALGOUSDT | 9.58 | 1.6 | yes |
| ADAUSDT | 7.67 | 2.0 | yes |
| BTCUSDT | 0.0021 | **7,164** | no |

Six of 21 liquid instruments clear a one-tick spread against spot fees. BTC needs 7,164 ticks, which is the arithmetic behind the Stage 0 conclusion.

Empirical test on a real 12,000-trade APEUSDT tape with the grid set to 0.0001:

| Run | Fills | Gross | Net |
|---|---|---|---|
| Default inventory cap | 43 | -0.0073 | -0.0086 |
| Notional-equivalent cap | 2 | -25.51 | -25.90 |

Neither produced positive gross edge. Two reasons, both recorded as findings rather than tuned away:
1. **Fills are adversely selected.** When a trade prints through a 23.75 bps quote, the mid has already moved further than the spread, so gross edge came out at -42 bps on the small-cap run.
2. **`max_inventory` is in base units**, calibrated for 0.5 BTC. On APE that is 0.02 USDT of position. Scaling it to notional equivalence then lets a single position ride an 11 percent price fall, so inventory drift swamps spread capture and the accounting cannot isolate the spread.

**Gate:** gross edge greater than fee on screened instruments. **NOT PASSED.** The screen correctly identifies candidates, but the strategy does not realise positive gross edge on a real wide-tick tape. A third scale bug (`max_inventory` in base units) is now documented for Stage 3.

## Stage 3: Execution and risk (PASSED)

**Built**
- Post-only guard in the paper daemon: a BUY at or above the last price, or a SELL at or below it, is dropped instead of sent, with a `post_only_rejected` counter and an audit event. This makes it structurally impossible to pay the 10 bps taker fee by accident.
- `max_inventory_notional` on the market maker: caps inventory by notional as well as base units, fixing the third BTC-specific calibration found in Stage 2 (`max_inventory` of 0.5 is 23,500 USDT of BTC but 0.02 USDT of APE). Zero by default, so BTC behaviour is unchanged.
- `scripts/kill_switch_drill.sh`: a two-phase drill that arms the kill switch and asserts zero orders plus a halted flag, then clears it and asserts trading resumes.

**Bug found by the drill**

The first drill run failed: **57 orders were submitted while the kill switch was armed**, even though `trading_halted` was true. Root cause was an ordering defect in `OrderManager::submit`: the duplicate-id check returns success *before* the risk check runs, so on a rerun against existing state every order was reported as accepted without ever reaching the halt. Two fixes:
1. `duplicates_suppressed()` counter, and `orders_submitted` now excludes duplicates. This also corrects the inflated order count that the Stage 0 stale-state warning had been flagging.
2. The drill now clears the database before phase 1, so duplicate suppression cannot mask a halt.

**Measured**

| Phase | Orders submitted | trading_halted | Result |
|---|---|---|---|
| Kill switch armed, clean state | 0 | true | PASS |
| Kill switch cleared | 111 | false | PASS |

**Gate:** no uncontrolled state across a stress replay. **PASSED.** 10/10 test suites still green, and the PnL accounting identity still holds exactly.

## Stage 4: Fee tier (gate PARTIALLY passed)

**Built**
- `fee_tiers` tool: the verified Binance Spot VIP0-9 schedule with the 25 percent BNB discount, effective maker/taker and round-trip cost per tier, and the volume required to reach a target cost. Futures tiers above VIP0 are deliberately omitted because the source research marked them unverified.

**Measured**

| Tier | 30d volume USD | Maker (BNB) | Round trip |
|---|---|---|---|
| VIP0 | 0 | 7.50 bps | 15.00 bps |
| VIP3 | 20M | 3.00 bps | 6.00 bps |
| VIP6 | 400M | 1.50 bps | 3.00 bps |
| VIP9 | 4B | 0.83 bps | 1.65 bps |

A 3 bps round trip is reachable only at **VIP6, requiring 400M USD of 30-day volume**. That is not attainable for a solo project. The realistic alternatives are USD-M futures at VIP0 (2.0 bps maker, 4.0 bps round trip) and Hyperliquid perpetuals (1.5 bps maker, 3.0 bps round trip, with maker rebate tiers down to -0.3 bps at high maker volume share).

**Gate:** effective cost under 3 bps. **PARTIALLY PASSED.** The model demonstrates the target is reachable only via Hyperliquid rebates or futures, not via Binance Spot tiers at any realistic volume. External execution was out of scope, so this is a modelled result, not a live one.

## Stage 5: Portfolio (gate passed, outcome negative)

**Built**
- `portfolio_alloc` tool: per-strategy out-of-sample statistics, correlation matrix, and equal, inverse-variance and Sharpe-proportional allocations, with negative-expectancy strategies forced to zero weight.

**Measured**, from the Stage 1 fold returns:

| Strategy | Mean per fold | SD | Sharpe | Worst fold |
|---|---|---|---|---|
| trend_btc | +2.34% | 7.68 | 0.305 | -7.44% |
| trend_eth | -0.82% | 5.48 | -0.149 | -9.30% |

**Correlation: 0.937.**

| Scheme | Mean per fold | Weights |
|---|---|---|
| Equal weight | +0.76% | 50 / 50 |
| Inverse variance | +2.34% | 100 / 0 |
| Sharpe proportional | +2.34% | 100 / 0 |

Allocation adds nothing, for two independent reasons: the second strategy has negative expectancy so it earns zero weight, and the 0.937 correlation means both are effectively the same bet on BTC trend. There is no diversification to harvest.

**Gate:** Sharpe-based allocation implemented and live gate verified. **PASSED as engineering, negative as a result.** Live refusal re-confirmed (exit code 2). 10/10 paper suites and 11/11 live suites pass.

---

## Overall outcome

| Stage | Gate | Result |
|---|---|---|
| 0 Truth | Fees audited, no fee-free claims | **PASSED** |
| 1 Horizon | 60% positive folds | **NOT PASSED** (BTC 57%, ETH 43%) |
| 2 Universe | Gross edge > fee on screened instruments | **NOT PASSED** (APE gross edge -42 bps) |
| 3 Execution and risk | No uncontrolled state | **PASSED** (found and fixed a real halt bypass) |
| 4 Fee tier | Effective cost under 3 bps | **PARTIALLY PASSED** (needs 400M USD volume or a rebate venue) |
| 5 Portfolio | Sharpe allocation, live gate intact | **PASSED** as engineering, negative as a result |

Three gates failed. That is the honest outcome, and it is more informative than a clean sweep would have been.

What the work established:

1. **The binding constraint is cost, not signal.** At 15 bps round trip on BTC spot, the largest available 200-event move (10 bps) cannot pay for a trade. No signal improvement fixes that.
2. **Two of the three fixes were real bugs, not calibration choices.** The engine hardcoded a 0.01 tick and an A-S term calibrated for BTC prices, so it could not represent any other instrument at all. Both are now fixed with BTC output unchanged.
3. **The only strategy with positive expectancy is trend following**, and it is regime-dependent: it earned its return shorting one downtrend and failed to generalise to ETH.
4. **The safety layer is the strongest part of the project.** The kill-switch drill found a genuine bypass where duplicate suppression ran before the risk check, letting a halted engine report 57 accepted orders. That is exactly the class of defect the drill exists to catch.

The realistic next step is not another strategy. It is to decide the venue first (USD-M futures at 4 bps, or a rebate venue), then re-run Stages 1 and 2 on that cost structure, where the arithmetic is no longer hopeless.

## Venue counterfactual: the only lever that makes realised PnL positive

The production strategy was replayed over four real datasets at the production offset (0.0002) under four fee levels. Net USDT:

| Dataset | Spot 7.5 bps | Futures 2.0 bps | Hyperliquid 1.5 bps | Zero fee |
|---|---|---|---|---|
| Dec 05 | -2.172 | +0.232 | +0.450 | +1.106 |
| Dec 06 | -21.727 | +35.706 | +40.927 | +56.590 |
| Dec 07 | -52.622 | +3.116 | +8.183 | +23.385 |
| Dec 08 | -36.743 | +8.174 | +12.257 | +24.508 |
| **Total** | **-113.264** | **+47.227** | **+61.818** | **+105.588** |

**Finding.** The strategy has a genuine but small gross edge: positive on all four days, +105.59 USDT total on 10,000 of capital. Spot fees of 7.5 bps cost 218.85 over the same period, roughly twice the gross edge, which turns +105.59 into -113.26. At a 2 bps maker fee the cost falls to 58.4 and net PnL is **positive on four of four days**.

**What does not work.** Widening `limit_offset_pct` to cut trade count was tested at 0.0003, 0.0004, 0.0005 and 0.0007 across the same four days. It reduces the loss but does not produce a stable positive: the best offset differed by day, only one of four days was positive at any single offset, and Dec 08 was negative at every offset tested. Those apparent positives rested on 11 to 46 fills, which is noise.

**Caveats that bound this result.**
1. The simulator fills any resting order the moment price touches it, with no queue position and no partial-fill modelling. Real maker fills are rarer and more adversely selected, so the +105.59 gross edge is an upper bound.
2. Four days is not a regime. All four are recent and share similar volatility.
3. Futures introduces funding costs, leverage and liquidation risk, and a different tick size (0.10 for BTCUSDT perpetuals).
4. The live adapter is currently spot only, so this is a measured counterfactual rather than a live result.

**Conclusion.** Realised PnL becomes positive by changing venue to a 2 bps maker fee, not by tuning the signal. The strategy's edge is real but thinner than the spot fee, so the venue decision dominates every parameter in the strategy.

## All-time validation (9 years, daily bars)

Full Binance history pulled from the public market data endpoint: 3,401 daily bars per symbol, 2017-08-17 to 2026-12-08. Files `data/btcusdt_1d.csv` and `data/ethusdt_1d.csv`.

The Stage 1 trend follower was re-run unchanged over 10 walk-forward folds at 7.5 bps per side:

| Instrument | Strategy | Buy and hold | Positive folds |
|---|---|---|---|
| BTCUSDT | **+1702.34%** | +543.38% | 56% (5/9) |
| ETHUSDT | +211.18% | +216.50% | 33% (3/9) |

**Interpretation.** Over nine years the BTC trend follower returned roughly three times buy-and-hold, but almost all of that advantage comes from avoiding drawdowns rather than from outperforming rallies. In the fold where buy-and-hold made +461.76% the strategy made only +306.65%, and in the fold where buy-and-hold lost 46.44% the strategy made +86.86%. That is the signature of a defensive trend filter, not of alpha generation.

On ETH the strategy is indistinguishable from holding (+211% vs +217%), with only three of nine folds positive. The same conclusion as Stage 1 holds at nine-year scale: the edge is regime-specific and does not generalise across instruments.

The 56% fold hit rate remains below the 60% consistency gate even with nine years of data, so Stage 1's gate verdict is unchanged. What the all-time run does establish is that the result is not an artifact of a short sample.

## Gate lifecycle, regime filter and inventory cap (paper daemon)

The daemon now drives the cost-floor gate's lifecycle instead of only observing it: `on_entry` fires once per accepted signal, `on_exit` fires when the position returns to flat, and `should_exit` is evaluated on every event with the event index as its clock. A holding-time or capture exit submits one post-only SELL for the full position and records a `forced_flatten`. Entry quantities are scaled by `size_multiplier()`, and a zero multiplier skips the order. A configurable inventory notional cap rejects additional BUYs once `(position + qty) * last_price` exceeds the limit.

A goldilocks regime filter runs inside `make_signal`. Over the configured lookback the absolute price move must be at least `regime_min_move_bps` and at most `regime_max_trend_bps`; anything outside that band is dropped and counted as `regime_filtered`. On the Dec 05 tape with the committed config (gate on, hl_rebate, 200-event window, 8/15 bps band, 1000 USDT cap), 251 signal points produced 25 trade signals and 226 regime-filtered signals. Those signals submitted 25 orders; the gate lifecycle submitted 6 forced flattens, for 31 accepted orders and 26 fills in total. Data-path outputs stay under `results/` and `web/` is untouched.

**Honest caveat.** With a constant fee profile the BPS gate only blocks during warmup unless its lifecycle is wired, so the regime filter is the actual suppression mechanism on this tape. Wiring the lifecycle adds holding-time exits, rate limiting and size decay; it does not manufacture cost variation that is not in the input. The new counters (`regime_filtered`, `inventory_capped`, `forced_flatten`, `bps_gate_allowed`, `bps_gate_blocked`) are published in `metrics.json` so the suppression can be audited rather than inferred from PnL.

## End-of-run close and tail-inclusive latency samples

With `flatten_at_end` enabled (the default), the daemon cancels resting orders after the tape ends and submits one MARKET SELL for the full remaining position, then applies the resulting update before computing PnL. `end_of_run_flatten`, `end_of_run_flatten_error` and `position_btc_at_end` are published, so a rejected close leaves the position open and shows the unrealised component honestly. No fill is fabricated.

**Fee caveat.** The simulator charges the same configured `fee_bps` for the closing MARKET order as for the resting maker orders. A real taker cross would pay more, so a run that ends flat is not evidence that an equivalent live close would have the same net PnL.

The chart sample in `latency.json` is no longer only a stride sample. It keeps an evenly spaced body and appends the 20 largest observations by index, deduplicated and sorted by index. `latency_sample_count` and `latency_sampling` name the scheme in `metrics.json`. The `p99` in `metrics.json` is unchanged and still uses every latency sample.

The body target is 20000 points rather than the originally suggested 500. Measured on the Dec 08 tape (885k events), a 500-point body plus 20 appended extremes gave a sampled p99 of 8.5 ms against an all-sample p99 of 23 us, because 20 extremes are 4% of a 500-point sample. With a 20000-point body the sampled p99 was 22.8 us against 26.1 us, while the largest outliers remained visible. This is still deterministic: stride from the observation count, top values by value with index as the tie break, and index-order output.

## Counterfactual venue labelling

The published dashboard uses `hl_rebate` at 0.60 bps. That is a modeled Hyperliquid fee stack applied to Binance aggTrades tape, so the published net PnL is a counterfactual simulation, not a live validated result. `metrics.json` now publishes `data_source`, `fee_venue_counterfactual` and `fee_venue_note` so a reader can see this without reading the source. The label is computed from the data file name and the profile name: an `hl_` profile on a non-Hyperliquid tape is counterfactual, and every `hl_` profile in a non-paper mode is counterfactual even on a Hyperliquid-sourced tape. A venue-matched label still means costs are modeled, never validated.

There is no `state/live_gate.json`. Only `state/live_gate.example.json` exists and all eight of its booleans remain false. In addition to the existing live triple gate, the daemon now refuses to start when a counterfactual fee profile is paired with a live config, before any exchange or storage object is constructed. The paper path is unchanged.
