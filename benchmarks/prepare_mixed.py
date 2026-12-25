#!/usr/bin/env python3
"""Calibrate a repeatable synthetic workload from the official LOBSTER sample.

The deliberately simple Python book is only used to choose live cancellation
targets and current quotes during generation. C++ independently validates the
finished operation file against ReferenceBook before measuring anything.
"""
from collections import Counter
import csv
import hashlib
import io
import json
from pathlib import Path
import random
import statistics
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parents[1]
DATA = ROOT / "build/lobster"
URL = "https://php.lobsterdata.com/info/sample/LOBSTER_SampleFile_AMZN_2012-06-21_10.zip"
ARCHIVE_SHA256 = "5cff62a609b27aef82285382ad646c4c2facc0a692a60bedda633de64c4aa54f"
SEED = 20261224
INITIAL = 2000
WARMUP = 20000
MEASURED = 200000


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    DATA.mkdir(parents=True, exist_ok=True)
    operations_path = DATA / "mixed-operations.csv"
    manifest_path = DATA / "mixed-manifest.json"
    if operations_path.exists() and manifest_path.exists():
        manifest = json.loads(manifest_path.read_text())
        if digest(operations_path) != manifest["operations_sha256"]:
            raise RuntimeError("Saved workload checksum mismatch; refusing to benchmark changed input")
        print(f"Reusing fixed workload: {operations_path}")
        return

    archive = DATA / "AMZN-2012-06-21-10.zip"
    if not archive.exists():
        print("Downloading the official public LOBSTER sample...")
        with urllib.request.urlopen(URL, timeout=60) as response:
            archive.write_bytes(response.read())
    if digest(archive) != ARCHIVE_SHA256:
        raise RuntimeError("LOBSTER archive differs from the calibrated sample")

    templates = []
    source_counts = Counter()
    excluded = Counter()
    spreads = []
    with zipfile.ZipFile(archive) as sample:
        message_name = next(n for n in sample.namelist() if "_message_" in n)
        book_name = next(n for n in sample.namelist() if "_orderbook_" in n)
        messages = csv.reader(io.TextIOWrapper(sample.open(message_name)))
        snapshots = csv.reader(io.TextIOWrapper(sample.open(book_name)))
        previous = None
        for message, snapshot in zip(messages, snapshots, strict=True):
            snapshot = list(map(int, snapshot))
            event = int(message[1])
            side = int(message[5])
            quantity = int(message[3])
            price = int(message[4])
            source_counts[event] += 1
            spreads.append(snapshot[0] - snapshot[2])
            if event not in (1, 2, 3, 4):
                excluded[str(event)] += 1
            elif side not in (-1, 1) or quantity <= 0:
                excluded["invalid_fields"] += 1
            elif event == 1:
                if previous is None:
                    excluded["no_previous_quote"] += 1
                else:
                    quote = previous[2] if side == 1 else previous[0]
                    if quote <= 0 or quote >= 9999999999:
                        excluded["dummy_quote"] += 1
                    else:
                        # Positive distance is away from the same-side best quote.
                        distance = side * (quote - price)
                        templates.append((event, side, quantity, distance))
            else:
                templates.append((event, side, quantity, 0))
            previous = snapshot

    rng = random.Random(SEED)
    limits = [row for row in templates if row[0] == 1]
    half_spread = int(statistics.median(spreads)) // 2
    anchor = 2240000  # Arbitrary synthetic price anchor; prices retain LOBSTER units.
    next_id = 1
    # ID -> [side, price, remaining quantity]. Insertion order represents FIFO.
    live = {}
    counters = Counter()
    sizes = []

    def add(order_id, side, price, quantity, market):
        filled = 0
        trade_count = 0
        while quantity > 0:
            eligible = [key for key, order in live.items()
                        if order[0] != side and
                        (market or (side == 1 and order[1] <= price) or
                         (side == -1 and order[1] >= price))]
            if not eligible:
                break
            best = min(eligible, key=lambda key: (side * live[key][1], key))
            amount = min(quantity, live[best][2])
            quantity -= amount
            live[best][2] -= amount
            filled += amount
            trade_count += 1
            if live[best][2] == 0:
                del live[best]
        if quantity > 0 and not market:
            live[order_id] = [side, price, quantity]
        return filled, trade_count, quantity if market else 0

    with operations_path.open("w", newline="") as output:
        writer = csv.writer(output, lineterminator="\n")
        writer.writerow(["phase", "kind", "id", "side", "price", "quantity", "source_type"])
        for i in range(INITIAL):
            side = 1 if i % 2 == 0 else -1
            _, _, quantity, distance = rng.choice(limits)
            price = anchor - side * (half_spread + max(0, distance))
            live[next_id] = [side, price, quantity]
            writer.writerow(["S", "L", next_id, side, price, quantity, 1])
            next_id += 1

        for i in range(WARMUP + MEASURED):
            event, side, quantity, distance = rng.choice(templates)
            phase = "W" if i < WARMUP else "M"
            hit = False
            filled = trades = discarded = 0
            if event in (2, 3):
                kind = "C"
                candidates = [key for key, order in live.items() if order[0] == side]
                order_id = rng.choice(candidates) if candidates else (1 << 63) + i
                hit = order_id in live
                live.pop(order_id, None)
                price = quantity = 0
            else:
                kind = "M" if event == 4 else "L"
                if kind == "M":
                    side = -side  # Execution direction describes the resting order.
                    price = 0
                else:
                    same_prices = [order[1] for order in live.values() if order[0] == side]
                    opposite_prices = [order[1] for order in live.values() if order[0] != side]
                    if same_prices:
                        quote = max(same_prices) if side == 1 else min(same_prices)
                    elif opposite_prices:
                        opposite_best = min(opposite_prices) if side == 1 else max(opposite_prices)
                        quote = opposite_best - side * 2 * half_spread
                    else:
                        quote = anchor - side * half_spread
                    price = quote - side * distance
                    if price <= 0:
                        raise RuntimeError("Synthetic price drifted outside the positive range")
                order_id = next_id
                next_id += 1
                filled, trades, discarded = add(order_id, side, price, quantity, kind == "M")
            writer.writerow([phase, kind, order_id, side, price, quantity, event])
            if phase == "M":
                counters[kind] += 1
                counters[f"source_{event}"] += 1
                counters["buy" if side == 1 else "sell"] += 1
                counters["cancel_hits"] += hit
                counters["trades"] += trades
                counters["filled_quantity"] += filled
                counters["discarded_market_quantity"] += discarded
                counters["limits_that_traded"] += kind == "L" and trades > 0
                sizes.append(len(live))

    manifest = {
        "workload_version": 1, "source_url": URL, "archive_sha256": ARCHIVE_SHA256,
        "message_file": message_name, "book_file": book_name,
        "source_event_counts": dict(source_counts), "excluded_source_rows": dict(excluded),
        "eligible_template_count": len(templates), "seed": SEED,
        "initial_orders": INITIAL, "warmup_operations": WARMUP,
        "measured_operations": MEASURED, "median_historical_spread": half_spread * 2,
        "synthetic_anchor": anchor, "measured_counts": dict(counters),
        "active_orders_after_measured_operations": {
            "min": min(sizes), "median": statistics.median(sizes),
            "max": max(sizes), "final": sizes[-1]},
        "operations_sha256": digest(operations_path),
        "generator_sha256": digest(Path(__file__)),
        "rules": [
            "Independent sampling with replacement of eligible event tuples; chronology and arrival gaps not retained.",
            "Types 2 and 3 become full cancellations of uniformly selected live synthetic IDs on the sampled side; no-side orders yields a miss.",
            "Type 4 becomes one market submission per sampled execution; original aggressor orders cannot be recovered.",
            "Type 1 retains joint side, size, and signed distance from previous same-side best quote; distance applied to evolving synthetic quotes.",
            "Initial book has 1000 orders per side; samples size/distance from limits pooled across sides; negative distances clamped only for initial seeding.",
            "Missing synthetic quote uses opposite quote plus historical median spread, or the fixed anchor if both sides empty.",
            "No historical IDs, partial reductions, hidden orders, auctions, halts, or historical book reconstruction.",
        ],
    }
    manifest_path.write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"Saved fixed workload and manifest in {DATA}")
    print(json.dumps({"mix": dict(counters), "book_sizes": manifest["active_orders_after_measured_operations"]}, indent=2))


if __name__ == "__main__":
    main()
