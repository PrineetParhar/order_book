#!/usr/bin/env python3
"""Save each benchmark invocation in its own timestamped CSV file."""
from datetime import datetime, timezone
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
results = root / "benchmark-results"
results.mkdir(exist_ok=True)
timestamp = datetime.now(timezone.utc).strftime("%Y-%m-%d_%H-%M-%S_UTC")

# Exclusive creation prevents existing results from ever being overwritten.
previous_runs = [
    int(path.stem.rsplit("_run-", 1)[1])
    for path in results.glob("*_run-*.csv")
    if path.stem.rsplit("_run-", 1)[1].isdigit()
]
run = max(previous_runs, default=0) + 1
while True:
    path = results / f"{timestamp}_run-{run:03d}.csv"
    try:
        output = path.open("x")
        break
    except FileExistsError:
        run += 1

with output:
    output.write(f"# Timestamp: {timestamp}; run: {run}\n")
    output.flush()
    completed = subprocess.run(
        [str(root / "build/benchmark/order_book_behaviors")],
        cwd=root,
        stdout=output,
        stderr=output,
        check=False,
    )
    if completed.returncode:
        output.write(f"\n# FAILED: benchmark exited with code {completed.returncode}\n")

if completed.returncode:
    print(f"Benchmark failed; see {path}", file=sys.stderr)
    sys.exit(1)
print(f"Saved benchmark results: {path}")
