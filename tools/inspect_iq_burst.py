#!/usr/bin/env python3
"""Mix one IQ burst to baseband and plot amplitude/instantaneous frequency."""

import argparse
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np
from scipy.signal import fftconvolve, firwin, medfilt


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("iq", type=Path)
    parser.add_argument("--center", type=float, required=True)
    parser.add_argument("--frequency", type=float, required=True)
    parser.add_argument("--time", type=float, required=True)
    parser.add_argument("--rate", type=float, default=20_000_000)
    parser.add_argument("--half-window", type=float, default=0.002)
    parser.add_argument("--filter-hz", type=float, default=4_000_000)
    parser.add_argument("--decimation", type=int, default=2)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()

    raw = np.memmap(args.iq, dtype=np.int8, mode="r").reshape(-1, 2)
    middle = int(args.time * args.rate)
    radius = int(args.half_window * args.rate)
    start = max(0, middle - radius)
    end = min(raw.shape[0], middle + radius)
    i = raw[start:end, 0].astype(np.float32)
    q = raw[start:end, 1].astype(np.float32)
    i -= np.mean(i)
    q -= np.mean(q)
    samples = i + 1j * q
    time = (np.arange(start, end) - middle) / args.rate

    offset = args.frequency - args.center
    baseband = samples * np.exp(-2j * np.pi * offset * time)
    taps = firwin(257, args.filter_hz, fs=args.rate)
    filtered = fftconvolve(baseband, taps, mode="same")
    decimation = args.decimation
    baseband = filtered[::decimation]
    rate = args.rate / decimation
    times = time[::decimation]

    instantaneous = np.angle(baseband[1:] * np.conj(baseband[:-1])) * rate / (2 * np.pi)
    instantaneous = medfilt(instantaneous, kernel_size=5)
    amplitude = np.abs(baseband)

    threshold = max(1.0, float(np.max(amplitude)) * 0.25)
    active = amplitude > threshold
    center_index = int(np.argmin(np.abs(times)))
    first = center_index
    last = center_index
    while first > 0 and active[first - 1]:
        first -= 1
    while last + 1 < len(active) and active[last + 1]:
        last += 1
    first = max(0, first - int(0.0001 * rate))
    last = min(len(times) - 1, last + int(0.0001 * rate))
    gate = np.zeros(len(instantaneous), dtype=bool)
    gate[first:last] = True
    gated_frequency = instantaneous[gate]
    np.savez(
        args.output.with_suffix(".npz"),
        times=times,
        baseband=baseband,
        amplitude=amplitude,
        instantaneous=instantaneous,
        rate=rate,
        frequency=args.frequency,
        center=args.center,
        first=first,
        last=last,
    )

    args.output.parent.mkdir(parents=True, exist_ok=True)
    figure, axes = plt.subplots(3, 1, figsize=(14, 10))
    axes[0].plot(times * 1000, amplitude, linewidth=0.8)
    axes[0].set_ylabel("Amplitude")
    axes[0].set_title(f"Burst near {args.frequency/1e6:.6f} MHz at {args.time:.4f} s")
    axes[0].set_xlim(times[first] * 1000, times[last] * 1000)
    axes[1].plot(times[1:] * 1000, instantaneous / 1000, linewidth=0.8)
    axes[1].set_ylabel("Instantaneous frequency (kHz)")
    axes[1].set_ylim(-1000, 1000)
    axes[1].set_xlim(times[first] * 1000, times[last] * 1000)
    axes[1].set_xlabel("Time relative to burst (ms)")
    axes[2].plot(baseband.real, baseband.imag, ".", markersize=1, alpha=0.2)
    axes[2].set_xlabel("Constellation I")
    axes[2].set_ylabel("Constellation Q")
    axes[2].set_aspect("equal", adjustable="box")
    figure.tight_layout()
    figure.savefig(args.output, dpi=150)
    plt.close(figure)

    print(f"Samples {start}..{end}; wrote {args.output} and {args.output.with_suffix('.npz')}")
    print(f"Amplitude median/max: {np.median(amplitude):.3f}/{np.max(amplitude):.3f}; gate threshold {threshold:.3f}")
    print(f"Active window: {times[first]:.6f}..{times[last]:.6f} s ({(times[last]-times[first])*1000:.3f} ms)")
    for percentile in (1, 5, 25, 50, 75, 95, 99):
        print(f"Gated instantaneous frequency p{percentile}: {np.percentile(gated_frequency, percentile)/1000:.2f} kHz")


if __name__ == "__main__":
    main()
