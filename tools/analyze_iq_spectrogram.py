#!/usr/bin/env python3
"""Create a bounded-memory spectrogram and burst summary for HackRF int8 IQ."""

import argparse
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("iq", type=Path)
    parser.add_argument("--center", type=float, required=True, help="Center frequency in Hz")
    parser.add_argument("--rate", type=float, default=20_000_000)
    parser.add_argument("--output", type=Path, required=True, help="Output prefix")
    parser.add_argument("--chunk-seconds", type=float, default=1.0)
    parser.add_argument("--nperseg", type=int, default=2048)
    parser.add_argument("--mark", type=str, default="", help="Comma-separated MHz markers")
    args = parser.parse_args()

    raw = np.memmap(args.iq, dtype=np.int8, mode="r").reshape(-1, 2)
    sample_count = raw.shape[0]
    chunk_samples = int(args.rate * args.chunk_seconds)
    nperseg = args.nperseg
    pool = 4
    window = np.hanning(nperseg).astype(np.float32)
    normalization = nperseg * np.sum(window ** 2)
    frequencies = args.center + np.fft.fftshift(np.fft.fftfreq(nperseg, d=1 / args.rate))

    db_chunks = []
    time_chunks = []
    for start in range(0, sample_count, chunk_samples):
        end = min(start + chunk_samples, sample_count)
        if end - start < nperseg:
            continue
        i = raw[start:end, 0].astype(np.float32)
        q = raw[start:end, 1].astype(np.float32)
        samples = i + 1j * q
        del i, q

        frames = np.lib.stride_tricks.sliding_window_view(samples, nperseg)[::nperseg]
        del samples
        spectrum = np.fft.fft(frames * window, axis=1)
        del frames
        power = (spectrum.real ** 2 + spectrum.imag ** 2) / normalization
        del spectrum
        power = np.fft.fftshift(power, axes=1)

        usable = (power.shape[0] // pool) * pool
        power = power[:usable].reshape(-1, pool, nperseg).max(axis=1)
        db = (10 * np.log10(power + 1e-20)).astype(np.float32).T
        del power
        db_chunks.append(db)

        columns = db.shape[1]
        times = start / args.rate + (
            np.arange(columns) * pool + (pool - 1) / 2
        ) * nperseg / args.rate
        time_chunks.append(times)
        print(f"Processed samples {start}..{end} ({db.shape[1]} time columns)")

    db = np.concatenate(db_chunks, axis=1)
    times = np.concatenate(time_chunks)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    np.savez(
        args.output.with_suffix(".npz"),
        db=db,
        frequencies=frequencies,
        times=times,
        center=args.center,
        rate=args.rate,
    )

    median = np.median(db, axis=1)
    mean = np.mean(db, axis=1)
    maximum = np.max(db, axis=1)
    score = maximum - median
    print("\nTop frequency bins by peak minus median:")
    for index in np.argsort(score)[-25:][::-1]:
        print(
            f"  {frequencies[index]/1e6:10.4f} MHz "
            f"median={median[index]:7.2f} mean={mean[index]:7.2f} "
            f"max={maximum[index]:7.2f} score={score[index]:6.2f} dB"
        )

    column_max = np.max(db, axis=0)
    print("\nStrongest time columns:")
    for column in np.argsort(column_max)[-20:][::-1]:
        top_freqs = np.argsort(db[:, column])[-5:][::-1]
        description = ", ".join(
            f"{frequencies[index]/1e6:.3f} MHz/{db[index, column]:.1f} dB"
            for index in top_freqs
        )
        print(f"  t={times[column]:8.4f}s max={column_max[column]:7.2f} dB  {description}")

    figure, axis = plt.subplots(figsize=(16, 8))
    image = axis.imshow(
        db[::2, ::4],
        origin="lower",
        aspect="auto",
        extent=[times[0], times[-1], frequencies[0] / 1e6, frequencies[-1] / 1e6],
        vmin=-110,
        vmax=-30,
        cmap="magma",
        interpolation="nearest",
    )
    axis.set_xlabel("Time (seconds)")
    axis.set_ylabel("Frequency (MHz)")
    axis.set_title(f"HackRF IQ around {args.center/1e6:.3f} MHz")
    for marker in filter(None, args.mark.split(",")):
        axis.axhline(float(marker), color="cyan", linewidth=0.8, alpha=0.8)
    figure.colorbar(image, ax=axis, label="Power (dB, relative)")
    figure.tight_layout()
    figure.savefig(args.output.with_suffix(".png"), dpi=150)
    plt.close(figure)
    print(f"\nWrote {args.output.with_suffix('.npz')} and {args.output.with_suffix('.png')}")


if __name__ == "__main__":
    main()
