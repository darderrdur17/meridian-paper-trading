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
