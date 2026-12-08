# Meridian

Meridian is a self-hosted, single-venue crypto trading system that turns signals into orders safely. The current build is **paper only**: it replays a real Binance BTCUSDT tape through an extracted C++20 replay core, applies a simple mean-reversion signal, checks every order against hard risk limits, sends orders to a simulated exchange and writes a full audit trail.

![Meridian dashboard](docs/assets/dashboard.png)

> **Safety warning:** this project does not place real orders in the default build. Live mode is guarded and refuses to start. Live trading risks real capital, and you are responsible for all tax and regulatory obligations.

## Results at a glance

- 50,747 real Binance BTCUSDT events replayed
- 111 accepted orders, 97 fills, 0 risk rejections
- **Gross +1.11 USDT, fees -3.28 USDT, net -2.17 USDT** at a 7.5 bps per-fill fee
- 333 ns median / 2,083 ns p99 per-event replay latency
- Hash-chained audit log valid after the full run
- 10/10 test suites pass
- MIT licensed

> **Honest result.** The signal captures about 2.6 bps of notional per round trip. Binance Spot VIP0 charges 7.5 bps per side with the BNB discount, so a 15 bps round trip costs roughly six times what the signal earns. The strategy is net negative and the fee line is published on the dashboard rather than hidden. See `docs/PNL_ANALYSIS.md` for the full cost decomposition and the horizon analysis that explains why.

## Strategy research outcomes

A six-stage programme tested whether the strategy could be made profitable. Three of its six gates failed, and the failures are documented rather than tuned away. Summary in `docs/STAGE_RESULTS.md`:

| Stage | Question | Outcome |
|---|---|---|
| 0 Truth | Are the published numbers fee-honest? | Passed. Net -2.17, not +1.11 |
| 1 Horizon | Does a longer holding period clear the fee? | Failed. BTC 57% positive folds, ETH 43% |
| 2 Universe | Do wide-tick instruments fix the spread? | Failed. APE gross edge -42 bps |
| 3 Risk | Can any state escape the kill switch? | Passed. Found and fixed a real bypass |
| 4 Fee tier | Is a sub-3 bps cost reachable? | Partial. Needs 400M USD monthly volume or a rebate venue |
| 5 Portfolio | Does diversification help? | Passed as engineering. Correlation 0.937, no benefit |

The one durable conclusion: on BTCUSDT spot at retail fees, the fee floor is larger than any edge available at short horizons, so the venue and the holding period must be decided before the signal is optimised.

## What is included

- C++20 daemon with a deterministic replay core, signal loop and per-event latency measurement
- Exchange interface plus a simulated Binance Spot adapter with market and limit fill logic
- Order state machine with idempotency by client order id
- Pre-trade risk limits, order rate limit, price collar and kill switch
- Reconciliation of local orders and position against exchange state
- Hash-chained, append-only JSON audit log
- SQLite persistence for orders, fills, events and compliance records
- React control panel showing orders, fills, PnL, latency and audit trail
- GoogleTest suite and google/benchmark benchmarks
- Gated live layer behind `ENABLE_LIVE_GATEWAY=ON`: Binance Spot REST and WebSocket adapter, real market data feed, structured logging, health monitoring and compliance records

## Build

Default paper-only build:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Dependencies are pinned with FetchContent: googletest v1.18.0, google/benchmark v1.10.0 and spdlog v1.17.0. SQLite3 is required from the system SDK. The live build also requires OpenSSL.

Gated live build:

```bash
cmake -S . -B build-live -G Ninja -DCMAKE_BUILD_TYPE=Release -DENABLE_LIVE_GATEWAY=ON
cmake --build build-live
ctest --test-dir build-live --output-on-failure
```

The live app still refuses to start until `state/live_gate.json` is complete and the exact confirmation phrase is supplied. See `docs/LIVE_GATE.md`.

## Run the paper daemon

From the project root, use the clean-run script:

```bash
bash scripts/run_paper.sh
```

For a raw run without cleaning previous state:

```bash
./build/meridian --config config/meridian.json
```

A raw run reuses existing state in `results/meridian.db`. If a previous run left orders behind, duplicate client order ids are suppressed (as `duplicate_suppressed` audit events) and the run can finish with few or 0 fills while still reporting `audit_valid`. The daemon prints a warning at startup when it detects existing orders; use `scripts/run_paper.sh` for clean runs.

The daemon reads `config/meridian.json`, replays `data/btcusdt_2026-12-05_30m.csv`, and writes dashboard JSON into `web/public/`. A run summary is written to `results/meridian_summary.json`.

Control commands:

```bash
./build/meridianctl status
./build/meridianctl kill
./build/meridianctl resume
```

`meridianctl` finds `config/meridian.json` by walking up from the current directory (so it works from any directory inside the project), or accepts `--config path`; from outside the project tree, pass the path explicitly. Once the config is found, the kill switch path is resolved to an absolute path from the config, so an emergency stop works from any working directory. The daemon checks it every 100 events. `resume` clears it; restart the daemon to trade again.

## Dashboard

```bash
cd web
npm ci
npm run dev
```

Open the Vite URL shown in the terminal. The panel refreshes every 2 seconds, shows a last-updated time, and has a manual Refresh button, audit filter and row-limit selector. For a static build, run `npm run build` and serve `web/dist`; relative asset paths allow subpath hosting.

The repository also includes a sanitised demo dataset under `web/public` and screenshots under `docs/assets`.

### Automated data refresh

`scripts/publish_dashboard.sh [dataset.csv]` replays a capture dataset, rewrites the dashboard JSON in `web/public`, sanitises private paths, and commits and pushes the result so GitHub Pages redeploys. Without an argument it uses the prior UTC day's verified full capture and refuses to publish unless the capture manifest is clean (`0` malformed rows, duplicate ids and missing ids) and the replay's audit chain verifies. `scripts/run_paper.sh [dataset.csv]` accepts the same optional dataset argument for clean local runs.

![Orders and fills](docs/assets/orders-fills.png)

## Configuration

`config/meridian.json` is the runtime config. Every relative path is resolved against the project root inferred from the config location. Config values are type-checked and validated before the daemon starts. `config/limits.example.json` is a loadable subset config, and `config/limits.example.yaml` is illustrative only. `config/live.example.json` shows the shape of a live config, but live mode is intentionally not enabled in the default build.

Secrets are not used in paper mode. `.env.example` shows placeholder names only. Never commit real API keys.

## Replay engine v2

The extracted C++20 replay core under `core/` now includes the v2 improvements: configurable SPSC ring capacity, explicit order book consumption, trade sequence validation, flow-aware liquidity replenishment and a simulated market-making strategy with inventory risk, fees, PnL and risk metrics. See `docs/ENGINE_V2_IMPROVEMENTS.md` for scope, constraints, output format and trade-offs.

## Strategy research toolkit

The replay core now includes the full research roadmap:

- Avellaneda-Stoikov reservation price and optimal spread, with volatility and queue-position adjustments.
- Order-flow imbalance and volatility EWMA signals, exposed in strategy snapshots.
- Markout-based adverse-selection cooldown and dynamic inventory budget with a drawdown kill switch.
- A two-symbol pairs strategy with z-score entries and exits.
- A real L2 depth adapter and validation tool, with matched-time Binance fixtures under `data/`.
- Walk-forward validation across contiguous folds.

Build and run examples:

```bash
./build/replay --input data/btcusdt_2024-01-01_sample.csv \
  --seed 42 --events 10000 --strategy market-maker \
  --mm-gamma 0.08 --mm-ofi-weight 0.25 --mm-vol-weight 0.6 \
  --mm-markout-events 5 --mm-drawdown-limit 100 \
  --output results/metrics.json

./build/validate_l2 --trades data/btcusdt_live_trades_sample.csv \
  --l2 data/btcusdt_depth_sample.csv --events 500 --output results/l2_validation.json

./build/multi_replay --a /tmp/a.csv --b /tmp/b.csv \
  --symbol-a A --symbol-b B --output results/pairs.json

python3 scripts/walk_forward.py --dataset data/btcusdt_2024-01-01_sample.csv \
  --binary build/replay --folds 5 --strategy market-maker \
  --strategy-args "--mm-gamma 0.08" --output results/walk_forward.json
```

### Corrected fill model

The fill comparisons were corrected: a resting bid fills only on an aggressive sell at or below the bid, and a resting ask fills only on an aggressive buy at or above the ask. Earlier strategy PnL from reversed comparisons was invalid. The A-S spread is now calibrated in ticks (`kappa` defaults to 50), the half-spread cap is configurable, and `quote_saturation_events` reports how often the cap binds. Fair value can anchor to L2 microprice, L2 mid or the older trade EWMA. Queue ahead now sums all book levels with priority over the quote, and `--l2-depth` routes a real depth CSV into the replay instead of the seeded liquidity model.

```bash
./build/replay --input data/btcusdt_live_trades_sample.csv \
  --l2-depth data/btcusdt_depth_sample.csv --events 500 \
  --strategy market-maker --output results/l2_replay.json
```

### Strategy and validation fixes

- `MomentumStrategy` now executes at the trade print, pays taker fees and reports fills, inventory, PnL and drawdown. Use `--momentum-window`, `--momentum-qty` and `--momentum-fee-bps`.
- `PairsStrategy` uses dollar-neutral leg quantities (`notional / price`) and real log-return PnL with fees. `multi_replay` accepts `--notional` and runs `build/multi_replay --a data/btcusdt_2024-01-01_sample.csv --b data/ethusdt_2024-01-01_sample.csv`.
- All strategies flatten inventory at the end of the run, so final PnL is realized rather than mark-to-market on a residual position.
- `validate_l2` now compares like-for-like books at each timestamp in a real, continuously captured Binance depth stream (`data/btcusdt_live_depth_stream.csv` with `data/btcusdt_live_trades_stream.csv`).
- The paper engine reports per-stage latency totals, maxima and top spike attribution in `metrics.json`; the dashboard shows a stage breakdown under the latency chart.

```bash
./build/validate_l2 --trades data/btcusdt_live_trades_stream.csv \
  --l2 data/btcusdt_live_depth_stream.csv --levels 100 \
  --max-snapshots 12 --output results/l2_validation.json
```

The time-aligned check still reports a mean absolute mid error around 2.54 USDT and a 99 percent top-price mismatch rate. That is the measured gap of the seeded reconstruction, not a data-alignment artifact. Use `--l2-depth` to replay against the real book instead. Passive fills use `fee_bps` (maker); `taker_fee_bps` applies to momentum, closing fills and other aggressive executions.

## Documentation

- `docs/ARCHITECTURE.md`: data flow, components and order state machine
- `docs/RUNBOOK.md`: start, stop, kill switch and incident response
- `docs/THREAT_MODEL.md`: secrets, attack surface and mitigations
- `docs/PAPER_TO_LIVE.md`: what must exist before live trading is enabled
- `docs/LIVE_GATE.md`: live gate checklist and commands
- `docs/QA_REPORT.md`: verification results

## License

MIT. See `LICENSE`.
