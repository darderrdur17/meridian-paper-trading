#!/usr/bin/env bash
# Replay a capture dataset through Meridian and publish the dashboard JSON to GitHub.
# Usage: scripts/publish_dashboard.sh [path/to/dataset.csv]
# Without an argument the prior UTC day's verified full capture is used.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

CAPTURE_DIR="${CAPTURE_DIR:-/Users/derr/Documents/Random/Low Latency/data}"

DATASET="${1:-}"
if [[ -z "$DATASET" ]]; then
  PRIOR_DAY="$(python3 -c 'import datetime; print((datetime.datetime.now(datetime.timezone.utc).date() - datetime.timedelta(days=1)).isoformat())')"
  DATASET="$CAPTURE_DIR/btcusdt_${PRIOR_DAY}_full.csv"
fi

if [[ ! -f "$DATASET" ]]; then
  echo "dataset not found: $DATASET" >&2
  exit 2
fi

# Quality gate: only publish datasets whose manifest shows a clean capture.
MANIFEST="${DATASET%.csv}.manifest.json"
if [[ -f "$MANIFEST" ]]; then
  if ! python3 - "$MANIFEST" <<'PY'
import json, sys
m = json.load(open(sys.argv[1]))
clean = (
    m.get("rows", 0) > 0
    and m.get("malformed_rows", 1) == 0
    and m.get("duplicate_ids", 1) == 0
    and m.get("missing_ids_in_span", 1) == 0
)
sys.exit(0 if clean else 1)
PY
  then
    echo "dataset manifest is not clean; refusing to publish: $MANIFEST" >&2
    exit 3
  fi
else
  echo "warning: no manifest next to dataset, publishing without capture quality gate" >&2
fi

if [[ ! -x build/meridian ]]; then
  echo "Build first: cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build" >&2
  exit 2
fi

# Generate a run config pointing at the dataset. It must live in config/ because
# the project root is inferred from the config location.
RUN_CONFIG="config/run_config.json"
python3 - "$RUN_CONFIG" "$DATASET" <<'PY'
import json, sys
cfg = json.load(open("config/meridian.json"))
cfg["data_path"] = sys.argv[2]
# Only this script writes the published dashboard. Local runs point at
# results/dashboard so they cannot overwrite what the live site serves.
cfg["dashboard_dir"] = "web/public"
json.dump(cfg, open(sys.argv[1], "w"), indent=2)
open(sys.argv[1], "a").write("\n")
PY

# Clean state exactly like run_paper.sh, including SQLite WAL sidecars.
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

./build/meridian --config "$RUN_CONFIG" > /tmp/meridian_publish_run.log 2>&1 || {
  cat /tmp/meridian_publish_run.log >&2
  exit 3
}

# Publishing gate: audit chain must verify and the run must be non-empty.
if ! python3 - <<'PY'
import json, sys
m = json.load(open("web/public/metrics.json"))
ok = bool(m.get("audit_valid")) and m.get("events_processed", 0) > 0
sys.exit(0 if ok else 1)
PY
then
  echo "run not publishable: audit invalid or empty" >&2
  exit 4
fi

# Sanitise private absolute paths out of the published JSON.
python3 - "$ROOT" "$CAPTURE_DIR" <<'PY'
import pathlib, sys
root, capture_dir = sys.argv[1], sys.argv[2]
for p in pathlib.Path("web/public").glob("*.json"):
    text = p.read_text()
    for private in (root, capture_dir):
        if private in text:
            text = text.replace(private, ".")
    p.write_text(text)
PY

# Bound the published payload. The dashboard tables only need a recent window,
# and metrics.json still carries full-run totals, so capping the arrays keeps
# frequent refreshes from bloating the repository. A full day of trades is
# roughly 130k JSON lines; the caps below hold each refresh to a few hundred.
# Latency is exempt: the daemon already publishes a deterministic ~20k-point
# stride-plus-tail sample, and cutting it to 2k points makes the chart p99
# disagree with metrics.json by an order of magnitude.
python3 - <<'PY'
import json, pathlib
caps = {"orders.json": 400, "fills.json": 400, "audit.json": 600}
for name, cap in caps.items():
    p = pathlib.Path("web/public") / name
    if not p.exists():
        continue
    try:
        data = json.loads(p.read_text())
    except json.JSONDecodeError:
        continue
    if isinstance(data, list) and len(data) > cap:
        p.write_text(json.dumps(data[-cap:], indent=2) + "\n")
PY

git add web/public/metrics.json web/public/orders.json web/public/fills.json \
        web/public/audit.json web/public/latency.json
if git diff --cached --quiet; then
  echo "no dashboard changes to publish"
else
  git commit -m "Refresh dashboard data from $(basename "$DATASET")"
  git push origin main
  echo "published; GitHub Pages will redeploy automatically"
fi
