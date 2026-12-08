#!/usr/bin/env bash
# Clean paper run. Usage: scripts/run_paper.sh [path/to/dataset.csv]
# Without an argument the default config dataset is used.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

CONFIG_PATH="config/meridian.json"
if [[ $# -gt 0 ]]; then
  if [[ ! -f "$1" ]]; then
    echo "dataset not found: $1" >&2
    exit 2
  fi
  mkdir -p results
  # Generated config must live in config/ because the project root is inferred
  # from the config location.
  CONFIG_PATH="config/run_config.json"
  python3 - "$CONFIG_PATH" "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")" <<'PY'
import json, sys
cfg = json.load(open("config/meridian.json"))
cfg["data_path"] = sys.argv[2]
json.dump(cfg, open(sys.argv[1], "w"), indent=2)
open(sys.argv[1], "a").write("\n")
PY
fi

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
      results/dashboard/metrics.json \
      results/dashboard/orders.json \
      results/dashboard/fills.json \
      results/dashboard/audit.json \
      results/dashboard/latency.json
mkdir -p results/dashboard

./build/meridian --config "$CONFIG_PATH"

# Local runs write to results/dashboard on purpose. Only publish_dashboard.sh
# writes web/public, so a test run can never overwrite what the live site
# serves.
echo "Dashboard JSON written to results/dashboard/ (not published)"
echo "To publish, run: bash scripts/publish_dashboard.sh [dataset.csv]"
