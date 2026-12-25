#!/usr/bin/env python3
"""Save five validated mixed-stream trials, provenance, and a readable summary."""
import csv
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import platform
import statistics
import subprocess

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build/benchmark"
DATA = ROOT / "build/lobster"


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def command(*args):
    result = subprocess.run(args, cwd=ROOT, capture_output=True, text=True)
    return result.stdout.strip() if result.returncode == 0 else "unavailable"


def main():
    manifest = json.loads((DATA / "mixed-manifest.json").read_text())
    operations = DATA / "mixed-operations.csv"
    if digest(operations) != manifest["operations_sha256"]:
        raise RuntimeError("Workload checksum mismatch")
    entries = json.loads((BUILD / "compile_commands.json").read_text())
    compile_commands = [entry["command"] for entry in entries if "order_book_mixed.dir" in entry["command"]]
    if len(compile_commands) != 2 or any(
        "-O3" not in line or "-DNDEBUG" not in line or "-fsanitize" in line
        for line in compile_commands
    ):
        raise RuntimeError("Expected -O3 -DNDEBUG with no sanitizer flags on both benchmark sources")

    base = ROOT / "benchmark-results/mixed"
    base.mkdir(parents=True, exist_ok=True)
    timestamp = datetime.now(timezone.utc).strftime("%Y-%m-%d_%H-%M-%S_UTC")
    runs = [int(p.name.rsplit("_run-", 1)[1]) for p in base.glob("*_run-*")
            if p.name.rsplit("_run-", 1)[1].isdigit()]
    run = max(runs, default=0) + 1
    while True:
        folder = base / f"{timestamp}_run-{run:03d}"
        try:
            folder.mkdir()
            break
        except FileExistsError:
            run += 1

    cpu = next(line.split(":", 1)[1].strip()
               for line in Path("/proc/cpuinfo").read_text().splitlines()
               if line.startswith("model name"))
    source_paths = [Path("CMakeLists.txt"), Path("Makefile")]
    for directory in ("include", "src", "tests", "benchmarks"):
        source_paths += sorted(p.relative_to(ROOT) for p in (ROOT / directory).rglob("*")
                               if p.suffix in (".cpp", ".hpp", ".py"))
    metadata = {
        "timestamp_utc": timestamp, "status": "running", "cpu": cpu,
        "logical_cpus": os.cpu_count(), "os": platform.platform(),
        "cpu_affinity": sorted(os.sched_getaffinity(0)) if hasattr(os, "sched_getaffinity") else None,
        "compiler": command("c++", "--version"), "python": platform.python_version(),
        "compile_commands": compile_commands,
        "binary_sha256": digest(BUILD / "order_book_mixed"),
        "git_head": command("git", "rev-parse", "HEAD"),
        "git_status": command("git", "status", "--short"),
        "source_sha256": {str(p): digest(ROOT / p) for p in source_paths},
        "workload": manifest,
        "measurement": {
            "trials": 5, "separate_latency_and_throughput_replays": True,
            "latency_excludes_result_destruction_and_checksum": True,
            "throughput_includes_result_destruction_and_checksum": True,
            "warmup_repeated_for_every_replay": True, "timestamp_gaps_replayed": False,
            "reference_validation_timed": False, "clock_overhead_subtracted": False,
            "cpu_pinned_by_runner": False,
        },
    }
    metadata_path = folder / "metadata.json"
    metadata_path.write_text(json.dumps(metadata, indent=2) + "\n")
    with (folder / "trials.csv").open("w") as output, (folder / "validation.log").open("w") as log:
        result = subprocess.run([str(BUILD / "order_book_mixed"), str(operations)],
                                cwd=ROOT, stdout=output, stderr=log, check=False)
    if result.returncode:
        metadata["status"] = "failed"
        metadata_path.write_text(json.dumps(metadata, indent=2) + "\n")
        raise RuntimeError(f"Benchmark failed; inspect {folder / 'validation.log'}")

    with (folder / "trials.csv").open() as handle:
        rows = list(csv.DictReader(handle))
    all_rows = [row for row in rows if row["kind"] == "all"]
    expected = manifest["measured_counts"]
    if len(rows) != 20 or len(all_rows) != 5:
        raise RuntimeError("Incomplete trial output")
    for row in all_rows:
        if (int(row["count"]) != manifest["measured_operations"] or
                int(row["trades"]) != expected["trades"] or
                int(row["filled_quantity"]) != expected["filled_quantity"] or
                int(row["cancel_hits"]) != expected["cancel_hits"]):
            raise RuntimeError("C++ replay disagrees with Python generation totals")
    if len({row["checksum"] for row in all_rows}) != 1:
        raise RuntimeError("Trial checksums differ")
    metadata["status"] = "passed"
    metadata_path.write_text(json.dumps(metadata, indent=2) + "\n")

    counts = manifest["measured_counts"]
    sizes = manifest["active_orders_after_measured_operations"]
    text = f"""# LOBSTER-informed synthetic mixed baseline

Run: `{folder.name}`. All operations validated against ReferenceBook; five trials passed.

## Machine and build

- CPU: {cpu}; {os.cpu_count()} logical CPUs visible.
- OS: {platform.platform()}.
- Compiler: {metadata['compiler'].splitlines()[0]}.
- C++20 Release (`-O3 -DNDEBUG`); sanitizers off; one thread, no CPU pinning.
- Host load, power management, and WSL scheduling are uncontrolled.
- Source fingerprints, dirty Git status, binary hash, and flags are in `metadata.json`.

## Fixed workload

- Source: [official AMZN 2012-06-21, 10-level sample]({URL_PLACEHOLDER}).
- Synthetic stream SHA-256: `{manifest['operations_sha256']}`.
- Seed {manifest['seed']}; {manifest['initial_orders']:,} initial orders; {manifest['warmup_operations']:,} untimed warmup operations.
- {manifest['measured_operations']:,} measured operations per replay: {counts['L']:,} limit adds ({counts['L']/2000:.2f}%),
  {counts['M']:,} market adds ({counts['M']/2000:.2f}%), {counts['C']:,} cancellations ({counts['C']/2000:.2f}%).
- {counts['cancel_hits']:,} cancellation hits; {counts['trades']:,} trades; {counts['filled_quantity']:,} units filled;
  {counts['limits_that_traded']:,} limit submissions traded; {counts['discarded_market_quantity']:,} unfilled market units discarded.
- Resting-order count after measured operations: min {sizes['min']}, median {sizes['median']}, max {sizes['max']}, final {sizes['final']}.

This is a **small-book synthetic baseline**, not a historical replay or a full-depth
exchange benchmark. Partial cancels become full cancels; sampled execution rows
become separate market orders. Chronology is not preserved. The exact rules and
excluded source events are recorded in the metadata and `benchmarks/MIXED.md`.

## Results

Values below are medians of five per-trial metrics, not percentiles pooled across trials.

| Operation | Count/trial | Median p50 (ns) | Median p99 (ns) |
|---|---:|---:|---:|
""".replace(URL_PLACEHOLDER, manifest["source_url"])
    for kind in ("limit", "market", "cancel", "all"):
        group = [row for row in rows if row["kind"] == kind]
        p50 = statistics.median(int(row["p50_ns"]) for row in group)
        p99 = statistics.median(int(row["p99_ns"]) for row in group)
        text += f"| {kind} | {int(group[0]['count']):,} | {p50:,.0f} | {p99:,.0f} |\n"
    ops = statistics.median(float(row["operations_per_second"]) for row in all_rows)
    orders = statistics.median(float(row["orders_per_second"]) for row in all_rows)
    text += f"\nMedian throughput: **{ops:,.0f} operations/s**, **{orders:,.0f} submitted orders/s**.\n\n"
    text += "| Trial | p50 (ns) | p99 (ns) | Operations/s | Submitted orders/s |\n|---|---:|---:|---:|---:|\n"
    for row in all_rows:
        text += (f"| {row['trial']} | {row['p50_ns']} | {row['p99_ns']} | "
                 f"{float(row['operations_per_second']):,.0f} | {float(row['orders_per_second']):,.0f} |\n")
    text += """
Latency times one API dispatch/call, including its clock overhead but excluding
returned-trade destruction and checksum work. Throughput uses a separate replay
with only a whole-loop timer and includes result destruction/checksum bookkeeping.
Parsing, setup, warmup, reference validation, final draining, sorting and file I/O
are outside timing. No historical timestamp sleeps occur. Orders/s counts adds
only, divided by elapsed time for the entire mixed stream, including cancellations.
Per-category throughput columns in the raw CSV are zero because throughput is
measured only for the full stream. Each trial reconstructs the same initial state.

## Comparing an optimization

Run `make run` and then `make bench-mixed`. Keep the workload hash, machine,
compiler/flags and benchmark source unchanged. Compare repeated trials, not a
single best result. Improvement in operations/s = `(new / baseline - 1) * 100`;
latency reduction = `(1 - new / baseline) * 100`. Check p99 as well as p50.
"""
    (folder / "summary.md").write_text(text)
    print(f"Saved validated mixed-stream trials: {folder}")


URL_PLACEHOLDER = "SOURCE_URL"

if __name__ == "__main__":
    main()
