# Improved Engine Specification

## 1. Scope

This improvement targets the existing C++20 low-latency market replay engine in this repository. It keeps the public trade tape, deterministic seeded L2 reconstruction, `std::chrono` latency contract, CLI, GoogleTest suite, benchmark, flamegraph and React dashboard. It adds a financially meaningful backtest layer and fixes correctness gaps found in the MVP.

In scope:

- Honour the configured SPSC ring capacity instead of ignoring it.
- Replace `const_cast` book mutation with an explicit book consumption API.
- Add trade-sequence validation counters for duplicate IDs, out-of-order IDs and out-of-order timestamps.
- Add a market-making strategy with fair-value EWMA, inventory skew, maker fills, fees, mark-to-market PnL, drawdown, inventory limits and an event-scaled Sharpe.
- Make the strategy selectable from the CLI and emit its metrics and snapshots in JSON.
- Add a log2 latency histogram and strategy on-trade timing to the output.
- Reset strategy state between profiling repeats.
- Add tests for the new strategy and validation behaviour.

Out of scope:

- Real historical L2 depth feed. The book remains a disclosed reconstruction.
- Network or exchange connectivity.
- Optimising absolute latency below the current measured range.
- Changing the existing top-level CLI keys required by the original PRD.

## 2. Constraints

1. C++20, CMake, GoogleTest, google/benchmark, spdlog, optional pybind11, unchanged toolchain pins.
2. Deterministic replay: same input, seed, config and strategy produce identical `events_processed`, `book_state_hash` and all non-timing strategy metrics. Timing fields are reported but not gated.
3. The original latency definition stays: `t0` after successful `try_pop`, `t1` after `MatchingEngine::apply`; recording is excluded.
4. Existing CLI flags and stdout key order stay intact; new flags are additive.
5. Metrics JSON keeps all v1 keys; additive fields are introduced under a v2 schema. The dashboard continues to read v1 fields without change.
6. No em dash character in source, docs, tests or UI copy.
7. Build, all tests, determinism check and dashboard build must pass.
8. All finance outputs are simulated on a reconstructed book and carry the disclosure.

## 3. Expected Output Format

CLI stdout keeps the existing ordered key/value lines and appends:

```
strategy: market-maker
duplicate_trade_ids: 0
out_of_order_ids: 0
out_of_order_timestamps: 0
ring_capacity: 65536
strategy_net_pnl: 0.0000
strategy_fills: 0
```

`results/metrics.json` keeps v1 keys and adds:

```
"schema_version": 2,
"input_validation": { "duplicate_trade_ids": 0, "out_of_order_ids": 0, "out_of_order_timestamps": 0 },
"ring_capacity": 65536,
"strategy": {
  "name": "market-maker",
  "fills": 12, "buy_fills": 6, "sell_fills": 6,
  "gross_pnl": 0.0, "fees": 0.0, "net_pnl": 0.0,
  "final_inventory": 0.0, "max_abs_inventory": 0.0,
  "max_drawdown": 0.0, "sharpe_event_scaled": 0.0,
  "adverse_selection_cost": 0.0,
  "on_trade_total_ns": 0.0, "on_trade_calls": 0
},
"latency_histogram": { "bucket_width_power": 2, "buckets": [[0, 0], ...] }
```

`results/book_snapshots.json` keeps v1 keys and adds a parallel `strategy_snapshots` array with fair value, quotes, inventory and equity at the same event indices as `snapshots`.

## 4. Key Limitations and Fixes

| Limitation | Fix |
|---|---|
| `ring_capacity` configured but hardcoded to 65536 | Runtime dispatch over supported power-of-two capacities; actual capacity reported |
| `LiquidityModel` uses `const_cast` on book vectors | New `OrderBook::consume_bid` / `consume_ask` API |
| No fills, PnL, inventory or risk in strategy layer | `MarketMakingStrategy` with maker fill simulation and full accounting |
| Strategy unreachable from CLI | `--strategy none|momentum|market-maker` plus market-making parameters |
| No input sequence checks | Three validation counters computed during replay |
| No latency histogram or strategy timing | Log2 bucket histogram and strategy `on_trade` timing |
| Profiling repeats reuse strategy state | Strategies gain `reset()` and runner calls it before each repeat |
| Replenishment ignores trade flow | Flow-imbalance EWMA skews replenishment between sides |

## 5. Trade-offs Made

- **Supported ring capacities are a fixed set** (4096 to 131072) because the ring is a compile-time template for zero heap cost. Arbitrary capacities are rounded up to the nearest supported value and reported. This preserves the lock-free design at the cost of granularity.
- **Fills are simulated at our quote, not at the trade print.** This is the conservative maker assumption. It avoids overstating execution quality but ignores queue position, which a real L2 feed would be needed to model.
- **Sharpe is event-scaled**, not calendar-annualised. The tape has irregular gaps and no trading calendar, so a per-event scaling is reproducible and honest. It is not comparable to a daily Sharpe ratio.
- **Adverse selection is marked immediately after the model applies the trade.** A multi-event markout would be more realistic but would require future data and break the streaming replay contract.
- **The liquidity model change affects `book_state_hash` after trades.** Published baseline hashes from the MVP are intentionally not preserved. The zero-event initial hash is unchanged.
- **No external data source or dependency is added.** The book remains a disclosed reconstruction, not a real L2 feed.

## 6. Verification Gate

## Strategy research implementation (added after v2)

All six strategy recommendations and the research-tooling recommendations were implemented:

1. `MarketMakingStrategy` now uses Avellaneda-Stoikov reservation price and spread, with `kappa`, `time_horizon`, EWMA volatility and queue-ahead estimates. Queue position widens quotes when our order is deep in the queue and delays fills until traded volume clears the queue ahead.
2. Order-flow imbalance is an EWMA of signed volume and tilts fair value before quoting.
3. Volatility adaptation scales the half spread through EWMA log-return variance.
4. Markout filtering buffers fills for `markout_events`, evaluates mid after the buffer and triggers a cooldown when average markout is worse than the configured tick threshold.
5. Inventory budget scales `max_inventory` by remaining drawdown and halts the strategy at `drawdown_limit`.
6. `PairsStrategy` and `multi_replay` implement two-symbol log-ratio z-score entries and exits.

Research tooling: `L2DepthSource`, `validate_l2`, matched-time Binance trades and depth fixtures, and `scripts/walk_forward.py` for out-of-sample fold testing.

A version is accepted only if:

1. `cmake --build build` succeeds with no warnings treated as errors.
2. `ctest --test-dir build --output-on-failure` passes all tests.
3. Two identical CLI runs produce identical `events_processed`, `book_state_hash`, `strategy_net_pnl` and `strategy_fills`; timing counters may differ.
4. A replay over the committed 100,000-row sample writes v2 JSON with a populated strategy block when `--strategy market-maker` is used.
5. Repository-wide search finds no em dash.

## 7. Corrected fill model and PnL honesty note

A tape-based review found that the two maker fill comparisons were reversed. A resting bid was filled when an aggressive sell printed **above** it, and a resting ask when an aggressive buy printed **below** it. On real Binance row 0 this granted 0.97 USDT of impossible edge per BTC. All PnL and parameter rankings produced before this fix must be discarded.

Changes made:

- `MarketMakingStrategy` fills a bid only when `trade_ticks <= bid_quote_ticks_` and an ask only when `trade_ticks >= ask_quote_ticks_`. Four regression tests use real tape prices.
- A-S calibration changed from `kappa = 1` (which produced a 0.95 USD half-spread and saturated the 100-tick clamp) to `kappa = 50` (about 2 ticks). `max_half_spread_ticks` is configurable and `quote_saturation_events` counts clamp events.
- `fair_value_source` selects L2 microprice (default), L2 mid or trade EWMA. Microprice uses top-of-book sizes to weight the two prices.
- `queue_ahead_at` sums every book level with priority over the quote rather than requiring an exact price match, and queue widening uses BTC units instead of raw scaled integers.
- `fee_bps` is documented as the maker rate; `taker_fee_bps` is exposed and reported separately in JSON.
- `ReplayConfig::l2_depth_path` and `--l2-depth` feed a real depth CSV into the replay, disabling seeded liquidity updates for that run.

Honest result: on the committed 10,000-event sample, the corrected default strategy produces about -53.22 USDT net on 26 fills after end-of-run flattening, with gross PnL negative and total fees of 3.55 USDT (1.69 maker, 1.86 closing taker). Disabling the drawdown halt gives about -62 USDT on 45 fills, so the loss is adverse selection rather than fee drag or the kill switch. No parameter set tested here is profitable out of sample. This is the baseline to improve from, not a claim of edge.

## 8. Remaining strategy and validation fixes

- `MomentumStrategy` is no longer a position stub. It crosses at the printed price, charges `taker_fee_bps`, tracks cash, inventory, fees, drawdown and event-scaled Sharpe, and exposes a snapshot. CLI flags: `--momentum-window`, `--momentum-qty`, `--momentum-fee-bps`.
- `PairsConfig::qty` was replaced by `notional`, the dollar exposure on each leg. Pair PnL is now `position * (qty_a * (pa - entry_pa) - qty_b * (pb - entry_pb))` with `qty_a = notional / pa` and `qty_b = notional / pb`, plus fees on entry and exit. Open positions are marked to market in the equity curve.
- A real ETHUSDT tape from the same 2024-01-01 window is committed under `data/`, replacing the synthetic shifted tape used in the earlier pairs demo.
- `ReplayRunner` calls `on_end` for every strategy. Market making, momentum and pairs close residual inventory at the final price and pay the taker fee, so reported net PnL is realized.
- `L2DepthSource` now exposes timestamped snapshots and `apply_snapshot`. `validate_l2` replays trades only up to each snapshot timestamp and compares that reconstructed book with the real snapshot. The fixture is a real 36-snapshot Binance depth capture with a matched 1,056-trade stream.
- The paper engine records per-stage latency for market updates, risk checks and the signal path, plus the top eight spikes with their stage breakdown. The dashboard renders these under the latency chart.

Measured outcomes on real data:

- Pairs on 120,000 BTCUSDT and ETHUSDT events: -59.95 USDT net after 47.20 USDT fees, inventory flat at the end.
- Momentum on 10,000 BTCUSDT events: -77.74 USDT net on 968 fills, 80.56 USDT taker fees.
- Time-aligned L2 validation over 12 snapshots: mean absolute mid error 2.54 USDT, mean absolute spread error 0.008 USDT, 98.9 percent top-price mismatch. The seeded reconstruction still does not match the real book, so `--l2-depth` is the correct path when real depth is available.
- Stage attribution on a 1,000-event paper run: risk checks dominate latency spikes (816,708 ns maximum at event 0, mostly filesystem and health checks), while market updates and the signal path stay near 40 ns mean. This explains why chart percentiles from sampled events exceed the metrics tiles.
