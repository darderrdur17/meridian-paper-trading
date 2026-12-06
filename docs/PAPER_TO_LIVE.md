# Paper to live

The current Meridian build cannot place real orders. This document defines what must exist before a live build is even considered. It is a checklist, not a guarantee of safety or profitability.

## Current state

- Paper mode is implemented and uses a simulated Binance Spot adapter.
- Live mode is rejected by the daemon at startup.
- `--live` and `--confirm-live-trading` are parsed but still lead to a refusal because the live gateway is not enabled.
- No API keys are read or used in the default build.

## Implemented scaffolding

The repository now contains a gated live layer, compiled only with `ENABLE_LIVE_GATEWAY=ON`:

- `exchange/BinanceSpotExchange` implements `IExchange` with signed REST order and cancel calls, a WebSocket user-data stream, balances, open orders and a price query.
- `exchange/MarketDataFeed` consumes the Binance `aggTrade` stream and exposes feed-staleness detection.
- `common/TlsClient` uses verified TLS with an allowlisted host set and socket timeouts.
- `exchange/SecretsLoader` reads keys only from the environment and never writes them to config, SQLite or audit.
- `ops/Logger` and `ops/HealthMonitor` add structured logs, heartbeat, reconnect and stale-feed state.
- `compliance/ComplianceLedger` records tax lots, fees and order checks in SQLite.
- `apps/meridian_live.cpp` refuses to start unless `state/live_gate.json` marks every readiness item complete.

The default `meridian` binary still refuses live mode. The live app is a separate target and is not built by default.

## Required before a live adapter is enabled

1. **Authenticated exchange client.** Implemented as gated scaffolding. Complete a dedicated testnet phase before setting `live_authorized`.
2. **Secret handling.** Implemented with environment-only loading. Never write keys to config, SQLite or the audit log.
3. **Key permissions.** Create a key with trading enabled, withdrawals disabled and an IP allowlist.
4. **Rate limits.** Enforce exchange order and request limits in the adapter, independently of the risk engine.
5. **Reconciliation hardening.** Startup and periodic reconciliation are implemented. Add reconnect-triggered reconciliation before live use.
6. **Kill switch test.** Prove that a live kill cancels open orders and stops new submissions within a known time bound.
7. **Audit verification.** `audit_valid` must be true after a full paper rehearsal.
8. **Incident runbook.** Document how to stop, inspect and recover from a bad run.
9. **Deployment hardening.** Run on a dedicated VPS, restricted outbound network, no shared accounts, encrypted backups.
10. **Capital limit.** Start with an amount you can afford to lose entirely. Use the risk limits as hard caps, not suggestions. `max_daily_loss_usdt` resets at each UTC day boundary during replay.

## Deliberate live start sequence

1. Run the full paper suite and inspect the dashboard.
2. Run the authenticated adapter against Binance Spot testnet with zero real capital.
3. Compare testnet fills, balances and audit events against expectations.
4. Enable a live key with the smallest practical notional limits.
5. Run one session with manual supervision.
6. Widen limits only after repeated clean sessions.

## Non-negotiables

- No return claims.
- No leverage, margin or derivatives in the first live version.
- No silent disabling of risk limits.
- No dashboard order submission.
- No unattended live runs until the incident process is proven.
