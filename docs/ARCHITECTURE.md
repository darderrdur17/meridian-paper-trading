# Architecture

## Purpose

Meridian separates a deterministic replay core from safety-critical order handling. The core supplies market events and latency measurement. The trading layers turn signals into orders, check risk, maintain state, reconcile with the exchange and write an audit trail.

## Data flow

1. `CsvTradeSource` reads a Binance trade CSV and emits `TradeEvent` values into an SPSC ring buffer.
2. The daemon consumes each event, updates `SimulatedExchange` with the latest price and polls order updates.
3. `OrderManager` applies updates to local order state, computes position and PnL, and writes changes to SQLite and the audit log.
4. Every `signal_every_events` events, a rolling-mean signal may submit a new limit order.
5. `RiskEngine` checks notional, position, daily loss, order rate, price collar and halt state before the exchange sees the order.
6. `Reconciler` runs every 1000 events and compares local open orders and BTC position against the exchange.
7. At the end of the run, dashboard JSON files are written to `web/public/`.

## Components

| Directory | Role |
|---|---|
| `core/` | Extracted replay, signal and latency library from the Low Latency project |
| `exchange/` | `IExchange` interface, simulated adapter, gated Binance Spot adapter and market data feed |
| `execution/` | Order state machine, idempotency, position and PnL tracking |
| `risk/` | Pre-trade checks, limits and halt state |
| `reconcile/` | Local versus exchange state comparison |
| `audit/` | Append-only hash-chained event log |
| `storage/` | SQLite schema, persistence helpers and compliance records |
| `config/` | Runtime config, limit, testnet and compliance examples |
| `apps/` | `meridian` daemon, `meridianctl` control tool and gated `meridian_live_app` |
| `ops/` | Structured logging, heartbeat and health state |
| `compliance/` | Tax lot, fee and order-check records |
| `web/` | React control panel |

## Order state machine

`NEW` is the initial in-memory state. `ACCEPTED` means the exchange acknowledged the order. `PARTIALLY_FILLED` is reserved for future partial fills. `FILLED`, `CANCELLED` and `REJECTED` are terminal states.

Transitions are driven by `OrderUpdate` objects from `IExchange::poll_updates()`. Every transition writes an `order_update` audit event and upserts the row in SQLite. The order manager loads existing client ids from SQLite on startup, so a restart cannot silently resubmit an order. Process clock time is set from the replay event timestamp, so order times, audit times and the order rate limiter all use the same time base.

## Idempotency

Every order carries a stable `client_order_id`. If `OrderManager::submit()` sees an id it has already recorded, it writes a `duplicate_suppressed` audit event and returns success without sending a second order. Network retries therefore cannot create duplicate orders.

## Audit chain

Each audit entry contains `seq`, `ts_ms`, `event`, `payload`, `prev_hash` and `hash`. The hash is an FNV-1a 64-bit value over the previous hash and the canonical JSON body without the hash field. This is an integrity check, not a cryptographic signature. A head manifest written atomically after every append records the final sequence and hash, so trailing truncation is detected at startup. `AuditLog::verify()` recomputes the chain and reports sequence, hash, write or truncation errors.

## Kill switch

`meridianctl kill` creates the absolute kill switch path defined in the config. The daemon checks for that file every 100 events. If present, `RiskEngine::set_halted(true)` rejects all new orders. `meridianctl resume` removes the file, but a restart is required before trading resumes.

## Live mode boundary

The default `meridian` binary still refuses live mode even with `--live` and the exact confirmation phrase. Real-money capability lives in a separate target, `meridian_live_app`, built only with `ENABLE_LIVE_GATEWAY=ON`.

That target adds:

- `BinanceSpotExchange` over verified TLS with HMAC-SHA256 signing, an allowlisted host set, adapter-level request spacing and client order id idempotency.
- `BinanceMarketData` over a WebSocket `aggTrade` stream with feed-staleness detection.
- `ops::Logger` and `ops::HealthMonitor` for structured logs, heartbeat and healthy/degraded/halted state.
- `ComplianceLedger` records for tax lots, fees and order checks.

It refuses to start unless `state/live_gate.json` marks every readiness item complete, including `live_authorized`. The gate and the exact confirmation phrase are separate deliberate steps, so no single accidental flag can place a real order. See `docs/LIVE_GATE.md`.
