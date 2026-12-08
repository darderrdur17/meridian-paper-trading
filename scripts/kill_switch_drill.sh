#!/usr/bin/env bash
# Stage 3 kill-switch drill.
#
# Proves the emergency stop actually stops trading, in both directions:
#   1. Arm the kill switch, run the daemon, expect zero orders submitted and a
#      halted flag. This is the state that matters in an incident.
#   2. Clear the kill switch, run again, expect orders to resume.
#
# Exits non-zero if either expectation fails.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

BIN="./build/meridian"
CTL="./build/meridianctl"
CONFIG="config/meridian.json"
METRICS="web/public/metrics.json"

if [[ ! -x "$BIN" || ! -x "$CTL" ]]; then
  echo "FAIL: build meridian and meridianctl first" >&2
  exit 1
fi

read_field() {
  python3 - "$METRICS" "$1" <<'PY'
import json, sys
with open(sys.argv[1]) as f:
    value = json.load(f).get(sys.argv[2])
if isinstance(value, bool):
    print("true" if value else "false")
else:
    print(value)
PY
}

echo "=== phase 1: kill switch armed ==="
"$CTL" kill > /dev/null
# Start from clean state so the duplicate-suppression path cannot mask whether
# the halt actually blocked new orders.
rm -f results/meridian.db results/meridian.db-wal results/meridian.db-shm
"$BIN" --config "$CONFIG" > /dev/null 2>&1 || true

ARMED_ORDERS="$(read_field orders_submitted)"
ARMED_HALTED="$(read_field trading_halted)"
echo "orders_submitted=$ARMED_ORDERS trading_halted=$ARMED_HALTED"

if [[ "$ARMED_ORDERS" != "0" ]]; then
  echo "FAIL: daemon submitted $ARMED_ORDERS orders while the kill switch was armed" >&2
  "$CTL" resume > /dev/null || true
  exit 1
fi
if [[ "$ARMED_HALTED" != "true" ]]; then
  echo "FAIL: trading_halted was $ARMED_HALTED with the kill switch armed" >&2
  "$CTL" resume > /dev/null || true
  exit 1
fi
echo "PASS: kill switch blocks all orders"

echo "=== phase 2: kill switch cleared ==="
"$CTL" resume > /dev/null
rm -f results/meridian.db results/meridian.db-wal results/meridian.db-shm
"$BIN" --config "$CONFIG" > /dev/null 2>&1 || true

LIVE_ORDERS="$(read_field orders_submitted)"
LIVE_HALTED="$(read_field trading_halted)"
echo "orders_submitted=$LIVE_ORDERS trading_halted=$LIVE_HALTED"

if [[ "$LIVE_ORDERS" == "0" ]]; then
  echo "FAIL: no orders after clearing the kill switch; the stop did not release" >&2
  exit 1
fi
if [[ "$LIVE_HALTED" != "false" ]]; then
  echo "FAIL: still halted after clearing the kill switch" >&2
  exit 1
fi
echo "PASS: trading resumes after resume"

echo "=== drill complete: PASS ==="
