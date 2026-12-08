#!/usr/bin/env bash
# Multi-day strategy and fee sweep with a consistency requirement.
#
# Runs the full fee-profile by strategy matrix over every captured UTC day and
# reports which combinations are positive on at least three of four days. A
# single-day winner is not evidence, so nothing is declared a winner until the
# consistency gate passes.
#
# Usage: scripts/sweep_multiday.sh
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

CAPTURE_DIR="${CAPTURE_DIR:-/Users/derr/Documents/Random/Low Latency/data}"
OUT="$ROOT/results/pnl_multiday.json"
DAYS=(2026-12-05 2026-12-06 2026-12-07 2026-12-08)

mkdir -p results

for day in "${DAYS[@]}"; do
  dataset="$CAPTURE_DIR/btcusdt_${day}_full.csv"
  if [[ ! -f "$dataset" ]]; then
    echo "dataset not found: $dataset" >&2
    exit 2
  fi
  echo "=== sweep ${day} ==="
  ./scripts/sweep_matrix.sh "$dataset" "$ROOT/results/pnl_matrix_${day}.json"
done

python3 - "$ROOT/results" "$OUT" "${#DAYS[@]}" <<'PY'
import glob
import json
import os
import sys
from collections import defaultdict

result_dir, out_path, required = sys.argv[1], sys.argv[2], int(sys.argv[3])
rows = []
for path in sorted(glob.glob(os.path.join(result_dir, "pnl_matrix_2026-12-*.json"))):
    day = os.path.basename(path)[len("pnl_matrix_"):-len(".json")]
    for row in json.load(open(path)):
        entry = dict(row)
        entry["day"] = day
        rows.append(entry)

with open(out_path, "w") as fh:
    json.dump(rows, fh, indent=2)
    fh.write("\n")

groups = defaultdict(list)
for row in rows:
    groups[(row["strategy"], row["fee_profile"])].append(row)

header = (f"{'strategy':8s} {'fee_profile':15s} {'fee_bps':>8s} "
          f"{'positive':>9s} {'worst':>10s} {'best':>10s} {'mean':>10s} {'verdict':>8s}")
print()
print(header)
print("-" * len(header))
passing = []
for (strategy, profile), group in sorted(groups.items()):
    group.sort(key=lambda r: r["day"])
    nets = [r["total_pnl_usdt"] for r in group]
    wins = sum(1 for net in nets if net > 0.0)
    verdict = "PASS" if wins >= required else "FAIL"
    row = {
        "strategy": strategy,
        "fee_profile": profile,
        "fee_bps": group[0]["fee_bps"],
        "days_positive": wins,
        "days_total": len(group),
        "worst_net_usdt": min(nets),
        "best_net_usdt": max(nets),
        "mean_net_usdt": sum(nets) / len(nets),
        "verdict": verdict,
    }
    passing.append(row)
    print(f"{strategy:8s} {profile:15s} {row['fee_bps']:8.2f} "
          f"{wins:4d}/{len(group):4d} {row['worst_net_usdt']:10.4f} "
          f"{row['best_net_usdt']:10.4f} {row['mean_net_usdt']:10.4f} "
          f"{verdict:>8s}")

qualified = [r for r in passing if r["verdict"] == "PASS"]
if qualified:
    best = min(qualified, key=lambda r: (r["fee_bps"], -r["mean_net_usdt"]))
    print()
    print(f"consistent winner: {best['fee_profile']} / {best['strategy']} "
          f"at {best['fee_bps']:.2f} bps, mean {best['mean_net_usdt']:.4f} USDT, "
          f"{best['days_positive']}/{best['days_total']} days positive")
else:
    print()
    print("consistent winner: none, no combination is positive on all required days")
print(f"wrote {out_path}")
PY
