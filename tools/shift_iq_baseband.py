#!/usr/bin/env python3
"""Frequency-shift, filter, decimate, and periodize an int8 IQ burst."""

import argparse
import json
from pathlib import Path

import numpy as np
from scipy.signal import fftconvolve, firwin


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--start", type=float, required=True)
    parser.add_argument("--duration", type=float, required=True)
    parser.add_argument("--shift-hz", type=float, required=True)
    parser.add_argument("--input-rate", type=float, default=20_000_000)
    parser.add_argument("--output-rate", type=float, default=4_000_000)
    parser.add_argument("--filter-hz", type=float, default=1_500_000)
    parser.add_argument("--period", type=float, default=0.0464)
    parser.add_argument("--periods", type=int, default=10)
    parser.add_argument("--scale", type=float, default=1.0)
    parser.add_argument("--center", type=float, required=True)
    args = parser.parse_args()

    decimation = int(round(args.input_rate / args.output_rate))
    if decimation < 1 or abs(args.input_rate / decimation - args.output_rate) > 1:
        raise SystemExit("output-rate must be an integer decimator of input-rate")

    raw = np.memmap(args.input, dtype=np.int8, mode="r").reshape(-1, 2)
    start = int(round(args.start * args.input_rate))
    count = int(round(args.duration * args.input_rate))
    if start < 0 or start + count > raw.shape[0]:
        raise SystemExit("Requested burst is outside the capture")
    i = raw[start:start + count, 0].astype(np.float32)
    q = raw[start:start + count, 1].astype(np.float32)
    i -= np.mean(i)
    q -= np.mean(q)
    samples = i + 1j * q
    time = np.arange(count) / args.input_rate
    samples *= np.exp(2j * np.pi * args.shift_hz * time)

    taps = firwin(257, args.filter_hz, fs=args.input_rate)
    samples = fftconvolve(samples, taps, mode="same")[::decimation]
    samples = np.clip(np.rint(samples.real * args.scale), -127, 127).astype(np.int8) + 1j * np.clip(
        np.rint(samples.imag * args.scale), -127, 127
    ).astype(np.int8)

    output_rate = args.input_rate / decimation
    period_samples = int(round(args.period * output_rate))
    if len(samples) > period_samples:
        raise SystemExit("Filtered burst is longer than one period")
    frame = np.zeros((period_samples, 2), dtype=np.int8)
    frame[: len(samples), 0] = samples.real
    frame[: len(samples), 1] = samples.imag
    output = np.tile(frame, (args.periods, 1))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    output.tofile(args.output)

    metadata = {
        "source": str(args.input),
        "source_start_seconds": args.start,
        "source_duration_seconds": args.duration,
        "shift_hz": args.shift_hz,
        "center_hz": args.center,
        "input_rate_hz": args.input_rate,
        "output_rate_hz": output_rate,
        "filter_hz": args.filter_hz,
        "decimation": decimation,
        "period_seconds": args.period,
        "periods": args.periods,
        "total_seconds": args.period * args.periods,
        "scale": args.scale,
        "output_samples": int(output.shape[0]),
    }
    args.output.with_suffix(".json").write_text(json.dumps(metadata, indent=2) + "\n")
    print(json.dumps(metadata, indent=2))
    print(f"Wrote {args.output} ({args.output.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
