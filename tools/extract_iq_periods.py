#!/usr/bin/env python3
"""Extract an int8 IQ burst and place it in repeated timed periods."""

import argparse
import json
from pathlib import Path

import numpy as np


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--start", type=float, required=True, help="Burst start in seconds")
    parser.add_argument("--duration", type=float, required=True, help="Burst duration in seconds")
    parser.add_argument("--period", type=float, required=True, help="Period in seconds")
    parser.add_argument("--periods", type=int, default=1)
    parser.add_argument("--scale", type=float, default=1.0)
    parser.add_argument("--center", type=float, required=True)
    parser.add_argument("--rate", type=float, default=20_000_000)
    args = parser.parse_args()

    raw = np.memmap(args.input, dtype=np.int8, mode="r").reshape(-1, 2)
    start = int(round(args.start * args.rate))
    count = int(round(args.duration * args.rate))
    period_samples = int(round(args.period * args.rate))
    if start < 0 or start + count > raw.shape[0]:
        raise SystemExit("Requested burst is outside the capture")
    if count > period_samples:
        raise SystemExit("Burst is longer than one period")
    if args.periods < 1:
        raise SystemExit("periods must be positive")

    burst = raw[start:start + count].astype(np.float32) * args.scale
    burst = np.clip(np.rint(burst), -127, 127).astype(np.int8)
    frame = np.zeros((period_samples, 2), dtype=np.int8)
    frame[:count] = burst
    output = np.tile(frame, (args.periods, 1))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    output.tofile(args.output)

    metadata = {
        "source": str(args.input),
        "source_start_seconds": args.start,
        "source_duration_seconds": args.duration,
        "center_hz": args.center,
        "sample_rate_hz": args.rate,
        "period_seconds": args.period,
        "periods": args.periods,
        "total_seconds": args.period * args.periods,
        "scale": args.scale,
        "samples_per_period": period_samples,
        "burst_samples": count,
        "output_samples": int(output.shape[0]),
    }
    args.output.with_suffix(".json").write_text(json.dumps(metadata, indent=2) + "\n")
    print(json.dumps(metadata, indent=2))
    print(f"Wrote {args.output} ({args.output.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
