#!/usr/bin/env python3
"""Walk-forward validation for the Meridian replay strategy flags."""

import argparse
import json
import shlex
import statistics
import subprocess
import tempfile
from pathlib import Path


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dataset", required=True, help="CSV trade tape")
    parser.add_argument("--binary", default="build/replay", help="replay executable")
    parser.add_argument("--folds", type=int, default=5, help="number of contiguous folds")
    parser.add_argument("--strategy", default="market-maker")
    parser.add_argument("--strategy-args", default="", help="extra replay flags, quoted")
    parser.add_argument("--output", required=True, help="summary JSON path")
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    dataset = Path(args.dataset).resolve()
    if not dataset.is_file():
        raise SystemExit(f"dataset not found: {dataset}")
    if args.folds < 2:
        raise SystemExit("folds must be at least 2")

    lines = [line for line in dataset.read_text().splitlines() if line]
    if len(lines) < args.folds:
        raise SystemExit("dataset has fewer rows than folds")
    fold_size = len(lines) // args.folds
    extra = shlex.split(args.strategy_args)
    binary = str(Path(args.binary).resolve())

    results = []
    with tempfile.TemporaryDirectory(prefix="meridian_wf_") as tmp:
        tmp_path = Path(tmp)
        for index in range(args.folds):
            start = index * fold_size
            end = len(lines) if index == args.folds - 1 else (index + 1) * fold_size
            fold_path = tmp_path / f"fold_{index + 1}.csv"
            metrics_path = tmp_path / f"fold_{index + 1}.json"
            fold_path.write_text("\n".join(lines[start:end]) + "\n")
            command = [
                binary,
                "--input", str(fold_path),
                "--events", "0",
                "--strategy", args.strategy,
                "--output", str(metrics_path),
            ] + extra
            completed = subprocess.run(command, capture_output=True, text=True)
            if completed.returncode not in (0, 2):
                raise SystemExit(f"fold {index + 1} failed: {completed.stderr.strip()}")
            payload = json.loads(metrics_path.read_text())
            strategy = payload.get("strategy", {})
            results.append({
                "fold": index + 1,
                "events": payload.get("events_processed", 0),
                "fills": strategy.get("fills", 0),
                "net_pnl": strategy.get("net_pnl", 0.0),
                "sharpe_event_scaled": strategy.get("sharpe_event_scaled", 0.0),
                "max_drawdown": strategy.get("max_drawdown", 0.0),
                "halted": strategy.get("halted", False),
            })

    pnls = [item["net_pnl"] for item in results]
    summary = {
        "schema_version": 1,
        "dataset": str(dataset),
        "strategy": args.strategy,
        "folds": results,
        "mean_net_pnl": statistics.fmean(pnls),
        "median_net_pnl": statistics.median(pnls),
        "positive_fold_fraction": sum(1 for value in pnls if value > 0) / len(pnls),
        "total_net_pnl": sum(pnls),
    }
    output = Path(args.output)
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(json.dumps(summary, indent=2) + "\n")
    print(json.dumps(summary, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
