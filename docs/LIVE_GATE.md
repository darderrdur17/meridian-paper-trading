# Live gate

Meridian now includes a gated Binance Spot adapter and market data feed. The default build is still paper-only. The live app is compiled only with `ENABLE_LIVE_GATEWAY=ON`, and it refuses to start until a gate file records that every readiness item is complete.

This is a control mechanism, not legal, tax or investment advice.

## Gate file

The live app reads `state/live_gate.json` under the project root. Every key below must be `true`:

```json
{
  "testnet_passed": true,
  "keys_restricted": true,
  "kill_switch_tested": true,
  "audit_valid": true,
  "deployment_hardened": true,
  "capital_cap_set": true,
  "legal_reviewed": true,
  "live_authorized": true,
  "jurisdiction": "SG"
}
```

`config/live.example.json` uses the production Binance host. Set `testnet` to `true` and use the testnet host while rehearsing. `live_authorized` must remain false until you have personally completed the review and accept the risk.

## Required before setting live_authorized

1. Run the paper suite and confirm `audit_valid` is true.
2. Run the authenticated adapter against Binance Spot testnet with zero real capital.
3. Use a key with trading enabled, withdrawals disabled and an IP allowlist.
4. Prove the kill switch cancels open orders and stops new submissions within a measured bound.
5. Confirm startup and reconnect reconciliation against exchange balances and open orders.
6. Run on a dedicated host with restricted outbound access, encrypted backups and no shared accounts.
7. Set a capital cap you can afford to lose entirely.
8. Have the jurisdiction, record retention and tax treatment reviewed by a qualified adviser.

## Commands

```bash
cmake -S . -B build-live -G Ninja -DCMAKE_BUILD_TYPE=Release -DENABLE_LIVE_GATEWAY=ON
cmake --build build-live
ctest --test-dir build-live --output-on-failure
```

```bash
BINANCE_API_KEY=... BINANCE_API_SECRET=... \
  ./build-live/meridian_live_app --config config/live.example.json --live \
  --confirm-live-trading "I UNDERSTAND LIVE TRADING RISKS REAL CAPITAL" --max-events 100
```

The app loads credentials only from the environment, refuses a missing or incomplete gate, reconciles before trading, checks feed staleness, and stops on kill switch or audit failure.

## Non-negotiables

- No leverage, margin or derivatives in the first live version.
- No silent disabling of risk limits.
- No dashboard order submission.
- No unattended live runs until the incident process is proven.
- No credentials in config, SQLite, audit logs or source control.
