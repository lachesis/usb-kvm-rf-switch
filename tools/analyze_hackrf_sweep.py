#!/usr/bin/env python3
"""Compare baseline and active hackrf_sweep CSV captures per FFT bin."""

import argparse
import collections
import csv
from pathlib import Path

import numpy as np


def load_capture(path):
    samples = collections.defaultdict(list)
    with path.open(newline="") as handle:
        for row in csv.reader(handle, skipinitialspace=True):
            if len(row) < 7:
                continue
            timestamp = row[0].strip() + " " + row[1].strip()
            low = int(row[2])
            high = int(row[3])
            width = float(row[4])
            values = [float(value) for value in row[6:] if value.strip()]
            for index, value in enumerate(values):
                frequency = int(low + (index + 0.5) * width)
                samples[frequency].append((timestamp, value))
    return samples


def stats(values):
    return {
        "mean": float(np.mean(values)),
        "median": float(np.median(values)),
        "p95": float(np.percentile(values, 95)),
        "max": float(np.max(values)),
    }


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("baseline", type=Path)
    parser.add_argument("active", type=Path)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--top", type=int, default=15)
    args = parser.parse_args()

    baseline = load_capture(args.baseline)
    active = load_capture(args.active)
    common = sorted(set(baseline) & set(active))
    rows = []
    for frequency in common:
        base_values = np.array([value for _, value in baseline[frequency]])
        active_values = np.array([value for _, value in active[frequency]])
        base = stats(base_values)
        active_stats = stats(active_values)
        rows.append({
            "frequency": frequency,
            "count": len(active_values),
            "base": base,
            "active": active_stats,
            "delta_mean": active_stats["mean"] - base["mean"],
            "delta_median": active_stats["median"] - base["median"],
            "delta_p95": active_stats["p95"] - base["p95"],
            "delta_max": active_stats["max"] - base["max"],
        })

    print(f"Compared {len(rows)} FFT bins")
    for metric in ("delta_p95", "delta_max", "delta_mean"):
        print(f"\nTop bins by {metric} (positive = stronger during PC 2):")
        for row in sorted(rows, key=lambda item: item[metric], reverse=True)[: args.top]:
            base = row["base"]
            active = row["active"]
            print(
                f"  {row['frequency']/1e6:9.3f} MHz  delta={row[metric]:7.2f} dB  "
                f"base mean/p95/max={base['mean']:7.2f}/{base['p95']:7.2f}/{base['max']:7.2f}  "
                f"pc2={active['mean']:7.2f}/{active['p95']:7.2f}/{active['max']:7.2f}"
            )

    if args.output:
        with args.output.open("w", newline="") as handle:
            writer = csv.writer(handle)
            writer.writerow([
                "frequency_hz", "count",
                "baseline_mean", "baseline_median", "baseline_p95", "baseline_max",
                "pc2_mean", "pc2_median", "pc2_p95", "pc2_max",
                "delta_mean", "delta_median", "delta_p95", "delta_max",
            ])
            for row in rows:
                writer.writerow([
                    row["frequency"], row["count"],
                    row["base"]["mean"], row["base"]["median"],
                    row["base"]["p95"], row["base"]["max"],
                    row["active"]["mean"], row["active"]["median"],
                    row["active"]["p95"], row["active"]["max"],
                    row["delta_mean"], row["delta_median"],
                    row["delta_p95"], row["delta_max"],
                ])
        print(f"\nWrote {args.output}")


if __name__ == "__main__":
    main()
