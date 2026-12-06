# Runbook

## Start a paper run

```bash
cd /path/to/Meridian
./build/meridian --config config/meridian.json
```

Expected stdout includes `events_processed`, `malformed_rows`, `orders_submitted`, `fills`, `latency_median_ns`, `latency_p99_ns`, `position_btc`, `total_pnl_usdt`, `trading_halted` and `audit_valid`. Exit code 0 means the audit chain verified.

## Inspect status

```bash
./build/meridianctl status
```

This prints `results/meridian_summary.json`.

## Stop normally

The daemon exits when the input CSV is exhausted. There is no background service in the paper build. If running under a shell, `Ctrl+C` stops it and no exchange connection remains open in paper mode.

## Emergency stop

```bash
./build/meridianctl kill
```

The daemon halts new orders at the next 100-event check. The path is absolute and derived from the config, so the command works from any directory. To clear:

```bash
./build/meridianctl resume
```

Restart the daemon before submitting new orders.

## Reconciliation drift

If `reconcile_drift`, `audit failure`, `storage failure` or `run_failed` appears in the audit log, the daemon automatically halts and returns exit code 3. Inspect `results/audit.jsonl` and the orders table in `results/meridian.db`. Do not clear the halt until the cause is understood. In paper mode the most likely cause is a stale database from a previous run; remove `results/meridian.db` and rerun.

## Audit failure

If `audit_valid` is false or the process exits with code 3, the hash chain is broken. Treat the run as untrustworthy. Preserve `results/audit.jsonl`, then start a fresh run with a new audit path in the config.

## Dashboard

```bash
cd web
npm ci
npm run dev
```

The control panel reads `metrics.json`, `orders.json`, `fills.json`, `audit.json` and `latency.json` from `web/public/`. Copy those files from another results directory only after confirming the audit chain.

## Database maintenance

SQLite file: `results/meridian.db`. Tables: `orders`, `fills`, `events`, `meta` and `compliance_records`. To inspect:

```bash
sqlite3 results/meridian.db "SELECT client_id, status, filled_qty FROM orders;"
sqlite3 results/meridian.db "SELECT COUNT(*) FROM fills;"
```

## Live trading

Live trading is not enabled in the default build. The gated `meridian_live_app` target is built only with `ENABLE_LIVE_GATEWAY=ON` and requires a fully true `state/live_gate.json` plus the exact confirmation phrase. See `docs/LIVE_GATE.md` and `docs/PAPER_TO_LIVE.md`.

If the live app exits 2, the gate or confirmation is incomplete. If it exits 3, check `results/meridian_live.log`, the audit chain and the heartbeat file before restarting.
