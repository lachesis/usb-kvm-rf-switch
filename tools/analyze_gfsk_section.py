#!/usr/bin/env python3
"""Analyze a short GFSK section from inspect_iq_burst.py NPZ output."""

import argparse
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np
from scipy.cluster.vq import kmeans2
from scipy.signal import medfilt


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("npz", type=Path)
    parser.add_argument("--start", type=float, required=True, help="Relative seconds")
    parser.add_argument("--end", type=float, required=True, help="Relative seconds")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--amplitude", type=float, default=1.0)
    args = parser.parse_args()

    z = np.load(args.npz)
    times = z["times"]
    baseband = z["baseband"]
    amplitude = z["amplitude"]
    rate = float(z["rate"])
    instantaneous = np.angle(baseband[1:] * np.conj(baseband[:-1])) * rate / (2 * np.pi)
    select = (
        (times[1:] >= args.start)
        & (times[1:] <= args.end)
        & (amplitude[1:] > args.amplitude)
        & (np.abs(instantaneous) < 600_000)
    )
    selected_times = times[1:][select]
    frequency = instantaneous[select]
    selected_amplitude = amplitude[1:][select]
    if len(frequency) < 4:
        raise SystemExit("Not enough samples in selected section")

    centers, labels = kmeans2(frequency.reshape(-1, 1), 2, minit="points", seed=4)
    order = np.argsort(centers[:, 0])
    remap = np.empty(2, dtype=int)
    remap[order] = [0, 1]
    labels = remap[labels]
    centers = centers[order, 0]
    labels = medfilt(labels.astype(np.float32), kernel_size=3).astype(int)

    print(f"Samples: {len(frequency)}; rate: {rate} Hz")
    print(f"Cluster centers: low={centers[0]/1000:.2f} kHz high={centers[1]/1000:.2f} kHz")
    changes = np.r_[0, np.where(np.diff(labels) != 0)[0] + 1, len(labels)]
    print("Runs (start_us, end_us, duration_us, level):")
    for start, end in zip(changes[:-1], changes[1:]):
        start_time = selected_times[start] * 1e6
        end_time = selected_times[min(end, len(selected_times) - 1)] * 1e6
        print(f"  {start_time:9.2f} {end_time:9.2f} {end_time-start_time:8.2f} {labels[start]}")

    figure, axes = plt.subplots(2, 1, figsize=(16, 8), sharex=True)
    axes[0].plot(selected_times * 1e6, selected_amplitude, ".-", markersize=2, linewidth=0.6)
    axes[0].set_ylabel("Amplitude")
    axes[1].plot(selected_times * 1e6, frequency / 1000, ".-", markersize=2, linewidth=0.6)
    for level, center in enumerate(centers):
        axes[1].axhline(center / 1000, color="red" if level else "green", alpha=0.4)
    axes[1].set_ylabel("Instantaneous frequency (kHz)")
    axes[1].set_xlabel("Time relative to burst (µs)")
    axes[1].set_ylim(-600, 600)
    figure.tight_layout()
    args.output.parent.mkdir(parents=True, exist_ok=True)
    figure.savefig(args.output, dpi=160)
    plt.close(figure)
    print(f"Wrote {args.output}")


if __name__ == "__main__":
    main()
