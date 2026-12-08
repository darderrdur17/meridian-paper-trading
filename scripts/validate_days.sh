#!/usr/bin/env bash
# Replay the published paper configuration over each captured UTC day.
#
# This is a validation harness, not a strategy sweep: it runs the exact
# configuration from config/meridian.json on every captured dataset and reports
# one row per day. Each run gets its own temp config under config/ (the project
# root is inferred from that location) and its own database, audit log and
# dashboard directory, so runs cannot contaminate each other or web/public.
#
# Usage: scripts/validate_days.sh [output.json]
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

CAPTURE_DIR="${CAPTURE_DIR:-/Users/derr/Documents/Random/Low Latency/data}"
OUT="${1:-$ROOT/results/day_validation.json}"
DAYS=(2026-12-05 2026-12-06 2026-12-07 2026-12-08)

if [[ ! -x build/meridian ]]; then
  echo "Build first: cmake -S . -B build && cmake --build build -j8" >&2
  exit 2
fi

WORK="$(mktemp -d "${TMPDIR:-/tmp}/meridian-days.XXXXXX")"
CONFIGS=()
cleanup() {
  if [[ ${#CONFIGS[@]} -gt 0 ]]; then rm -f "${CONFIGS[@]}"; fi
  rm -rf "$WORK"
}
trap cleanup EXIT

COLLECTED="$WORK/rows.jsonl"
: > "$COLLECTED"
mkdir -p results

for day in "${DAYS[@]}"; do
  dataset="$CAPTURE_DIR/btcusdt_${day}_full.csv"
  if [[ ! -f "$dataset" ]]; then
    echo "dataset not found: $dataset" >&2
    exit 2
  fi
  run_dir="$WORK/$day"
  mkdir -p "$run_dir/dash"
  cfg="config/validate_${day}.json"
  CONFIGS+=("$cfg")

  python3 - "$cfg" "$dataset" "$run_dir" <<'PY'
import json, sys
cfg_path, dataset, run_dir = sys.argv[1:4]
cfg = json.load(open("config/meridian.json"))
cfg["data_path"] = dataset
cfg["db_path"] = f"{run_dir}/meridian.db"
cfg["audit_path"] = f"{run_dir}/audit.jsonl"
cfg["dashboard_dir"] = f"{run_dir}/dash"
cfg["kill_switch_path"] = f"{run_dir}/KILL_SWITCH"
json.dump(cfg, open(cfg_path, "w"), indent=2)
PY

  echo "=== validate ${day} ==="
  if ! ./build/meridian --config "$cfg" > "$run_dir/stdout.txt" 2> "$run_dir/stderr.txt"; then
    echo "run failed for ${day}" >&2
    cat "$run_dir/stderr.txt" >&2
    exit 1
  fi

  python3 - "$run_dir/dash/metrics.json" "$day" "$dataset" >> "$COLLECTED" <<'PY'
import json, sys
metrics_path, day, dataset = sys.argv[1:4]
m = json.load(open(metrics_path))
row = {
    "day": day,
    "dataset": dataset,
    "events": m.get("events_processed", 0),
    "signals_generated": m.get("signals_generated", 0),
    "regime_filtered": m.get("regime_filtered", 0),
    "orders_submitted": m.get("orders_submitted", 0),
    "fills": m.get("fills_this_run", 0),
    "forced_flatten": m.get("forced_flatten", 0),
    "end_of_run_flatten": m.get("end_of_run_flatten", "<missing>"),
    "position_btc": m.get("position_btc", 0.0),
    "gross_pnl_usdt": m.get("gross_pnl_usdt", 0.0),
    "fees_usdt": m.get("fees_usdt", 0.0),
    "fee_bps": m.get("fee_bps", 0.0),
    "total_pnl_usdt": m.get("total_pnl_usdt", 0.0),
    "latency_median_ns": m.get("latency_ns", {}).get("median", 0),
    "latency_p99_ns": m.get("latency_ns", {}).get("p99", 0),
    "latency_sampling": m.get("latency_sampling", "<missing>"),
    "latency_sample_count": m.get("latency_sample_count", "<missing>"),
    "audit_valid": m.get("audit_valid", False),
    "audit_error": m.get("audit_error", ""),
    "trading_halted": m.get("trading_halted", False),
    "runtime_error": m.get("runtime_error", ""),
}
print(json.dumps(row))
PY
done

python3 - "$COLLECTED" "$OUT" <<'PY'
import json, sys
rows = [json.loads(line) for line in open(sys.argv[1]) if line.strip()]
with open(sys.argv[2], "w") as fh:
    json.dump(rows, fh, indent=2)
    fh.write("\n")
header = (f"{'day':12s} {'events':>10s} {'orders':>7s} {'fills':>7s} "
          f"{'filtered':>9s} {'flatten':>8s} {'eod_flat':>9s} {'pos':>9s} "
          f"{'gross':>10s} {'fees':>9s} {'net':>10s} {'audit':>6s}")
print()
print(header)
print("-" * len(header))
for r in rows:
    eod = r["end_of_run_flatten"]
    eod_text = str(eod) if isinstance(eod, int) else str(eod)
    print(f"{r['day']:12s} {r['events']:10,d} {r['orders_submitted']:7d} "
          f"{r['fills']:7d} {r['regime_filtered']:9d} {r['forced_flatten']:8d} "
          f"{eod_text:>9s} {r['position_btc']:9.6f} {r['gross_pnl_usdt']:10.4f} "
          f"{r['fees_usdt']:9.4f} {r['total_pnl_usdt']:10.4f} "
          f"{str(r['audit_valid']):>6s}")
positive = sum(1 for r in rows if r["total_pnl_usdt"] > 0.0)
print()
print(f"positive days: {positive}/{len(rows)}")
print(f"wrote {sys.argv[2]}")
PY
