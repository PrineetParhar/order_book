#!/usr/bin/env python3
"""Run the prebuilt baseline and save raw trials, median/min/max, and provenance."""
import csv
from datetime import datetime, timezone
import hashlib
import io
import json
import os
from pathlib import Path
import platform
import shlex
import statistics
import subprocess

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build/baseline"
BINARY = BUILD / "order_book_baseline"


def main():
    if not BINARY.exists():
        raise SystemExit("Build first with: make build-baseline")
    entries = json.loads((BUILD / "compile_commands.json").read_text())
    entries = [e for e in entries if "order_book_baseline.dir" in e["command"]]
    if len(entries) != 2:
        raise RuntimeError("Expected two baseline compilation units")
    for entry in entries:
        flags = shlex.split(entry["command"])
        optimizations = [f for f in flags if f.startswith("-O")]
        if (not optimizations or optimizations[-1] not in ("-O2", "-O3")
                or "-DNDEBUG" not in flags or "-UNDEBUG" in flags
                or any("sanitize" in f for f in flags)):
            raise RuntimeError("Baseline requires -O2/-O3, -DNDEBUG, and sanitizers off")
    # Refuse stale builds: compile here only when the user explicitly asks to build.
    check = subprocess.run(["ninja", "-C", str(BUILD), "-n", "order_book_baseline"],
                           check=True, capture_output=True, text=True)
    if "no work to do" not in check.stdout:
        raise SystemExit("Build is stale. Run make build-baseline, then let the machine settle.")

    compiler = shlex.split(entries[0]["command"])[0]
    cpu = next((line.split(":", 1)[1].strip()
                for line in Path("/proc/cpuinfo").read_text().splitlines()
                if line.startswith("model name")), platform.processor())
    base = ROOT / "benchmark-results/baseline"
    base.mkdir(parents=True, exist_ok=True)
    timestamp = datetime.now(timezone.utc).strftime("%Y-%m-%d_%H-%M-%S_UTC")
    run = 1
    while True:
        folder = base / f"{timestamp}_run-{run:03d}"
        try:
            folder.mkdir()
            break
        except FileExistsError:
            run += 1
    metadata = {
        "timestamp_utc": timestamp,
        "cpu": cpu,
        "compiler": subprocess.check_output([compiler, "--version"], text=True).splitlines()[0],
        "compile_commands": [e["command"] for e in entries],
        "os": platform.platform(),
        "cpu_affinity": sorted(os.sched_getaffinity(0)),
        "binary_sha256": hashlib.sha256(BINARY.read_bytes()).hexdigest(),
        "git_head": subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip(),
        "git_status": subprocess.check_output(["git", "status", "--short"], cwd=ROOT, text=True),
        "workload_version": 3,
        "seed": 20261226,
        "mix": "60% GTC; 4% fill-and-kill; 3% fill-or-kill; 3% market; 25% cancel; 5% modify",
        "selection": "90% live targets when available; 10% unknown IDs; equal buy/sell probability",
        "prices": "passive GTC: mid +/- (1 + U(0,249) + U(0,249)), clamped noncrossing; aggressive GTC: best opposite price, quantity capped by available level; FAK/FOK: opposite best +/- 10 ticks; modifies: triangular mid +/- 500; new quantities 1..20",
        "size_controller": "target 75000; GTC passive at/below target, otherwise fully aggressive; generation only, fixed operation mix; refuse outside 74000..76000 during measurement",
        "depth_guards": "at least 20000 orders and 100 occupied price levels on each side throughout measurement",
        "modify": "equal probability: same-price reduction, same-price increase, random clustered price",
        "latency": "clock pair around dispatch and call; excludes result destruction and checksum",
        "throughput": "separate replay; includes dispatch, result destruction and checksum",
        "timer": "empty clock-pair latency; reported separately, never subtracted",
        "result_handling": "separate replay; checksum and destruction timed separately in batches of 4096 results; cache/allocator conditions differ; estimates are not subtracted",
        "cancel_headline": "cancel_valid; cancel_unknown and cancel_all reported separately",
        "book_checkpoints": "total/bid/ask order counts and occupied bid/ask price levels every 100000 measured operations; tracked during untimed generation; final drain verifies live IDs/prices/sides/quantities",
        "summary": "median, minimum and maximum of five per-trial metrics, not pooled percentiles",
        "status": "running",
    }
    provenance = folder / "metadata.json"
    provenance.write_text(json.dumps(metadata, indent=2) + "\n")
    print(f"Running five trials. Results: {folder}", flush=True)
    with (folder / "trials.csv").open("w") as out, (folder / "run.log").open("w") as log:
        result = subprocess.run([str(BINARY)], cwd=ROOT, stdout=out, stderr=log)
    if result.returncode:
        metadata["status"] = "failed"
        provenance.write_text(json.dumps(metadata, indent=2) + "\n")
        raise SystemExit(f"Benchmark failed; see {folder / 'run.log'}")
    rows = list(csv.DictReader(io.StringIO((folder / "trials.csv").read_text())))
    metadata["workload_validation"] = {
        row["kind"] + "." + row["metric"]: int(row["value"])
        for row in rows if row["trial"] == "0"
    }
    groups = {}
    for row in rows:
        if int(row["trial"]) > 0:
            groups.setdefault((row["kind"], row["metric"]), []).append(float(row["value"]))
    categories = ("gtc", "fill_and_kill", "fill_or_kill", "market", "cancel_all",
                  "modify", "all", "timer", "cancel_valid", "cancel_unknown")
    expected = {(kind, metric) for kind in categories
                for metric in ("count", "p50_ns", "p99_ns", "p99_9_ns")}
    expected |= {("all", "operations_per_second"), ("all", "throughput_seconds"),
                 ("result_handling", "checksum_ns_per_operation"),
                 ("result_handling", "destruction_ns_per_operation")}
    if set(groups) != expected or any(len(values) != 5 for values in groups.values()):
        raise RuntimeError("Incomplete benchmark output")
    # Include machine/build/workload metadata in the CSV itself, too.
    with (folder / "results.csv").open("w", newline="") as output:
        writer = csv.writer(output)
        writer.writerow(["record", "trial", "kind", "metric", "value", "cpu", "compiler", "compile_commands", "mix"])
        common = [cpu, metadata["compiler"], json.dumps(metadata["compile_commands"]), metadata["mix"]]
        for row in rows:
            writer.writerow(["metadata" if row["trial"] == "0" else "trial",
                             row["trial"], row["kind"], row["metric"], row["value"], *common])
        for (kind, metric), values in groups.items():
            for label, value in (("median", statistics.median(values)), ("min", min(values)), ("max", max(values))):
                writer.writerow([label, "", kind, metric, value, *common])
    metadata["status"] = "complete"
    provenance.write_text(json.dumps(metadata, indent=2) + "\n")
    print(f"Saved trials and median/min/max: {folder / 'results.csv'}")


if __name__ == "__main__":
    main()
