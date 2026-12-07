#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

if [[ ! -x build/meridian ]]; then
  echo "Build first: cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build" >&2
  exit 2
fi

rm -f results/meridian.db \
      results/meridian.db-wal \
      results/meridian.db-shm \
      results/audit.jsonl \
      results/audit.jsonl.head \
      results/KILL_SWITCH \
      results/meridian_summary.json \
      web/public/metrics.json \
      web/public/orders.json \
      web/public/fills.json \
      web/public/audit.json \
      web/public/latency.json

./build/meridian --config config/meridian.json

echo "Dashboard JSON written to web/public/"
