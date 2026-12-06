# QA report

Verification date: 6 December 2026. All results below were produced after the pre-release audit fixes.

## Build and tests

- CMake configure with Ninja in Release mode succeeded.
- `cmake --build build` produced `meridian`, `meridianctl`, `replay_bench`, `trading_bench` and all test binaries.
- `ctest --test-dir build --output-on-failure`: 6/6 suites pass. `test_trading` contains 8 cases: simulated market fills, limit fill crossing, risk rejection and halt, exact price-collar boundary rejection, audit tamper detection, order idempotency with position tracking, compliance ledger records, and health monitor state.
- `BM_RiskCheck` measured 16.1 ns per risk check.

## Clean paper run

Command:

```bash
bash scripts/run_paper.sh
```

Result:

- events_processed: 50,747
- malformed_rows: 0
- signals_generated: 111
- orders_submitted: 111 accepted orders
- risk_rejected: 0
- fills: 97
- latency_median_ns: 166
- latency_p99_ns: 1,167
- position_btc: 0.001
- realized_pnl_usdt: 1.13
- unrealized_pnl_usdt: -0.02
- total_pnl_usdt: 1.11
- trading_halted: false
- audit_valid: true

The input was `data/btcusdt_2026-12-05_30m.csv`, a real public Binance BTCUSDT trade capture. The exchange was the in-process simulated adapter. No API keys were used and no real orders were placed. The latency figures measure the replay loop, not network or exchange latency.

`run_paper.sh` clears the database, audit log, audit head manifest, kill switch and dashboard JSON before each run. The dashboard files are schema version 2 and include `generated_ms` and explicit submitted/rejected/fill counters.

## Live readiness verification

- `cmake -S . -B build-live -G Ninja -DCMAKE_BUILD_TYPE=Release -DENABLE_LIVE_GATEWAY=ON` succeeded with OpenSSL 3.6.0.
- `cmake --build build-live` produced `meridian_live_app` and `test_binance_exchange`.
- `ctest --test-dir build-live --output-on-failure`: 7/7 suites pass. The live suite covers HMAC signing, host allowlisting, signed order submission, duplicate client order recovery, user stream execution reports, feed staleness, compliance records and health state.
- The default `meridian` binary still refuses live mode with exit code 2.
- `meridian_live_app` refuses to start without `state/live_gate.json`, with exit code 2 and a clear gate error.
- No real API keys, live orders or real capital were used.

## Artifacts

The daemon wrote:

- `web/public/metrics.json`
- `web/public/orders.json` (111 rows)
- `web/public/fills.json` (97 rows)
- `web/public/audit.json` (476 events)
- `web/public/latency.json` (503 samples)
- `results/meridian_summary.json`
- `results/meridian.db`
- `results/audit.jsonl` and `results/audit.jsonl.head`

## Browser verification

`npm run build` passed with TypeScript type checking and Vite. A production `web/dist` build was served locally and checked in a real browser:

- Normal load renders all metric tiles, the latency chart, orders, fills and audit trail with no console errors or page errors.
- No horizontal overflow at 1280 px or at a 375 px viewport.
- Refresh button updates the last-updated timestamp; the 2-second polling timer also updates it without interaction.
- Audit filter reduces the table to matching events; the row-limit selector shows 12, 50 or all 476 rows.
- Missing `metrics.json` produces a "Partial data" banner and degraded status instead of a blank page.
- Corrupt JSON and schema-incomplete metrics also produce the partial-data banner.
- The dashboard loads from a `/meridian/` subpath with working assets, relative data URLs and favicon.

## Safety and edge-case checks

A temporary project was used for regression checks so the main results were untouched. All 9 checks passed:

- Kill switch armed and cleared by `meridianctl` from a foreign working directory, with the path resolved from config. An armed switch at startup halted trading with 0 orders.
- Wrong config value types are rejected with exit code 2 and a field-specific message.
- `signal_every_events: 0` is rejected with exit code 2.
- Negative risk limits are rejected with exit code 2.
- Missing input CSV is rejected with exit code 2 before the daemon starts.
- An unwritable audit path sets `audit_valid: false` and exits with code 3.
- Removing trailing audit lines while leaving the head manifest causes startup to fail with code 3 and the truncation message.
- Restarting with the same SQLite database does not duplicate persisted orders; the second run records 0 new fills.

Additional checks:

- The default paper binary still refuses live mode even with `--live` and the exact confirmation phrase. The gated live app also refuses until the live gate file is complete.
- `meridianctl status`, `kill` and `resume` work with `MERIDIAN_CONFIG` and with config discovery.
- Reconciliation runs every 1000 events and at the end of the run. No drift was observed.
- Order timestamps use the replay event time, not wall clock time, so the replay is deterministic.

## Styling

First-party source and documentation were checked for em dashes. No em dashes are present in Meridian first-party files. Dependencies and generated build artifacts were excluded from that check.
