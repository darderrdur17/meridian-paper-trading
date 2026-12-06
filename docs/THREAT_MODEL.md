# Threat model

## Assets

- API keys and secrets, if a live gateway is added later
- Real funds and positions in a live deployment
- Order and fill history in SQLite
- Audit log integrity
- The host running the daemon

## Trust boundaries

- The daemon is trusted code running on a machine you control.
- Market data from the CSV is trusted for paper mode, but it is still validated for positive prices.
- The exchange adapter is a boundary. In paper mode it is in-process and simulated. In a future live build it becomes a network boundary.
- The dashboard is read-only. It must never gain order submission capability.

## Threats and mitigations

| Threat | Mitigation |
|---|---|
| Committing API keys | `.env.example` contains placeholders only. The gated live layer loads keys only from the environment through `SecretsLoader` and never writes them to config, SQLite, logs or audit. |
| Withdrawal abuse with a leaked key | Live keys must be withdrawal-disabled and IP-allowlisted. The gate file records that this review happened. Rotate any key that may have leaked. |
| Duplicate orders from retries | Stable `client_order_id` plus idempotency check in `OrderManager`. |
| Runaway order flow | `max_orders_per_minute`, `max_order_notional_usdt`, `max_position_btc` and price collar. |
| Bad signal or bug moving funds | Paper-first default, hard halt state and file-based kill switch. |
| Local and exchange state divergence | `Reconciler` compares open orders and BTC position every 1000 events and halts on drift. The live app also reconciles at startup. |
| Audit tampering | Hash-chained JSON log with sequence and hash verification. This detects accidental or casual tampering, not a motivated attacker with host access. |
| Host compromise | Run on a dedicated machine or VPS, minimal packages, no browser sessions, restricted outbound network. |
| SQL injection | All SQLite writes use prepared statements. |
| TLS interception or wrong host | `common/TlsClient` verifies certificates, requires TLS 1.2 or later and rejects hosts outside an explicit allowlist. |
| Stale market data | `BinanceMarketData` tracks the last event time and the live app halts when the feed exceeds `feed_staleness_ms`. |
| Silent live activation | Live code is compiled only with `ENABLE_LIVE_GATEWAY=ON`, and the app requires both the exact confirmation phrase and a fully true `state/live_gate.json`. |

## Out of scope

- Custody of third-party funds
- Multi-user access control
- Legal or tax advice
- Protection against a compromised operating system or hardware
- Manipulation-resistant market data

## Live gateway gate

The gated adapter and compliance records are implemented. Before `live_authorized` is set, a review must confirm secret storage, withdrawal-disabled keys, IP allowlisting, rate limiting, reconciliation, kill switch timing, audit verification and a tested incident runbook. See `docs/LIVE_GATE.md`.
