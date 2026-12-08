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
