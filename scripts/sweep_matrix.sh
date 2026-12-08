#!/usr/bin/env bash
# Fee profile against strategy sweep.
#
# Usage: scripts/sweep_matrix.sh [path/to/dataset.csv] [path/to/output.json]
#
# Runs every named fee profile against every placement strategy on the dataset
# named by config/meridian.json, then writes results/pnl_matrix.json sorted by
# net PnL and prints the same matrix as a table. An optional dataset argument
# overrides data_path, and an optional output argument overrides the result
# file, so the same harness can sweep several full days independently.
#
# Each run gets its own config under config/ (the project root is inferred from
# the config location, so it has to live there) and its own database, audit log
# and dashboard directory under /tmp, so runs cannot contaminate each other.
# The generated configs are removed on exit.
#
# The cost-floor gate is left at the config default (disabled) so the matrix
# isolates the effect of the fee profile and the order shape. Run the daemon
# directly with bps_gate_enabled set to measure the gate.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

DATASET="${1:-}"
OUT="${2:-$ROOT/results/pnl_matrix.json}"

PROFILES=(spot_vip0 spot_vip0_bnb futures_vip0 hl_base hl_staked hl_rebate)
STRATEGIES=(scalp ladder)

if [[ ! -x build/meridian ]]; then
  echo "Build first: cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build" >&2
  exit 2
fi

WORK="$(mktemp -d "${TMPDIR:-/tmp}/meridian-sweep.XXXXXX")"
CONFIGS=()
cleanup() {
  if [[ ${#CONFIGS[@]} -gt 0 ]]; then
    rm -f "${CONFIGS[@]}"
  fi
  rm -rf "$WORK"
}
trap cleanup EXIT

COLLECTED="$WORK/rows.jsonl"
: > "$COLLECTED"
mkdir -p results

for profile in "${PROFILES[@]}"; do
  for strategy in "${STRATEGIES[@]}"; do
    slug="${profile}__${strategy}"
    run_dir="$WORK/$slug"
    mkdir -p "$run_dir/dash"
    cfg="config/sweep_${slug}.json"
    CONFIGS+=("$cfg")

    python3 - "$cfg" "$profile" "$strategy" "$run_dir" "$DATASET" <<'PY'
import json
import sys

cfg_path, profile, strategy, run_dir, dataset = sys.argv[1:6]
cfg = json.load(open("config/meridian.json"))
cfg["fee_profile"] = profile
cfg["strategy"] = strategy
if dataset:
    cfg["data_path"] = dataset
cfg["db_path"] = f"{run_dir}/meridian.db"
cfg["audit_path"] = f"{run_dir}/audit.jsonl"
cfg["dashboard_dir"] = f"{run_dir}/dash"
cfg["kill_switch_path"] = f"{run_dir}/KILL_SWITCH"
json.dump(cfg, open(cfg_path, "w"), indent=2)
PY

    echo "run: ${profile} / ${strategy}"
    if ! ./build/meridian --config "$cfg" > "$run_dir/stdout.txt" 2> "$run_dir/stderr.txt"; then
      echo "run failed: ${profile} / ${strategy}" >&2
      cat "$run_dir/stderr.txt" >&2
      exit 1
    fi

    python3 - "$run_dir/dash/metrics.json" "$strategy" "$profile" >> "$COLLECTED" <<'PY'
import json
import sys

metrics_path, strategy, profile = sys.argv[1:4]
metrics = json.load(open(metrics_path))
row = {
    "strategy": strategy,
    "fee_profile": profile,
    "fee_bps": metrics["fee_bps"],
    "orders": metrics["orders_submitted"],
    "fills": metrics["fills_this_run"],
    "gross_pnl_usdt": metrics["gross_pnl_usdt"],
    "fees_usdt": metrics["fees_usdt"],
    "total_pnl_usdt": metrics["total_pnl_usdt"],
    "bps_gate_blocked": metrics["bps_gate_blocked"],
    "audit_valid": metrics["audit_valid"],
}
print(json.dumps(row))
PY
  done
done

python3 - "$COLLECTED" "$OUT" <<'PY'
import json
import sys

collected_path, out_path = sys.argv[1:3]
rows = [json.loads(line) for line in open(collected_path) if line.strip()]
rows.sort(key=lambda r: r["total_pnl_usdt"], reverse=True)

with open(out_path, "w") as fh:
    json.dump(rows, fh, indent=2)
    fh.write("\n")

header = (f"{'strategy':8s} {'fee_profile':15s} {'fee_bps':>8s} {'orders':>7s} "
          f"{'fills':>6s} {'gross':>10s} {'fees':>9s} {'net':>10s} "
          f"{'blocked':>8s} {'audit':>5s}")
print()
print(header)
print("-" * len(header))
for r in rows:
    print(f"{r['strategy']:8s} {r['fee_profile']:15s} {r['fee_bps']:8.2f} "
          f"{r['orders']:7d} {r['fills']:6d} {r['gross_pnl_usdt']:10.4f} "
          f"{r['fees_usdt']:9.4f} {r['total_pnl_usdt']:10.4f} "
          f"{r['bps_gate_blocked']:8d} {str(r['audit_valid']):>5s}")
print()
print(f"wrote {out_path}")

profitable = [r for r in rows if r["total_pnl_usdt"] > 0.0]
if profitable:
    best = min(profitable, key=lambda r: (r["fee_bps"], -r["total_pnl_usdt"]))
    print(f"lowest-BPS profitable: {best['fee_profile']} / {best['strategy']} "
          f"at {best['fee_bps']:.2f} bps, net {best['total_pnl_usdt']:.4f} USDT")
else:
    print("lowest-BPS profitable: none, every combination has non-positive net PnL")
PY
