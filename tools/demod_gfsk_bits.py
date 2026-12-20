#!/usr/bin/env python3
"""Demodulate 1 Mbps GFSK states and search for the XN297 preamble."""

import argparse
from pathlib import Path

import numpy as np
from scipy.cluster.vq import kmeans2
from scipy.signal import medfilt


def integer_bits(value, length, lsb=False, invert=False):
    bits = [(value >> index) & 1 for index in range(length)]
    if not lsb:
        bits = bits[::-1]
    if invert:
        bits = [1 - bit for bit in bits]
    return bits


def find_pattern(bits, pattern):
    length = len(pattern)
    for index in range(len(bits) - length + 1):
        if np.array_equal(bits[index:index + length], pattern):
            return index
    return -1


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("npz", type=Path)
    parser.add_argument("--rate", type=float, default=1_000_000)
    parser.add_argument("--data-start", type=float)
    parser.add_argument("--data-end", type=float)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()

    z = np.load(args.npz)
    times = z["times"]
    baseband = z["baseband"]
    amplitude = z["amplitude"]
    sample_rate = float(z["rate"])
    first = int(z["first"])
    last = int(z["last"])
    instantaneous = np.angle(baseband[1:] * np.conj(baseband[:-1])) * sample_rate / (2 * np.pi)
    instantaneous = medfilt(instantaneous, kernel_size=3)
    sample_times = times[1:]
    sample_amplitude = amplitude[1:]

    threshold = max(1.0, float(np.max(amplitude)) * 0.25)
    selected = (
        (sample_times >= times[first])
        & (sample_times <= times[last])
        & (sample_amplitude > threshold)
        & (np.abs(instantaneous) < 600_000)
    )
    cluster_selected = selected
    if args.data_start is not None:
        cluster_selected &= sample_times >= args.data_start
    if args.data_end is not None:
        cluster_selected &= sample_times <= args.data_end
    centers, _ = kmeans2(instantaneous[cluster_selected].reshape(-1, 1), 2, minit="points", seed=4)
    centers = np.sort(centers[:, 0])
    midpoint = float(np.mean(centers))
    print(f"Cluster centers: {centers/1000} kHz; decision boundary {midpoint/1000:.2f} kHz")

    start = float(times[first])
    end = float(times[last])
    bit_period = 1 / args.rate
    phases = np.arange(0, bit_period, bit_period / 10)
    all_bits = []
    all_bit_times = []
    patterns = []
    for lsb in (False, True):
        for invert in (False, True):
            patterns.append((f"preamble lsb={lsb} invert={invert}", integer_bits(0xC710F55, 28, lsb, invert)))
    for values in ((0x55, 0x0F, 0x71, 0x0C), (0x0C, 0x71, 0x0F, 0x55)):
        for lsb in (False, True):
            bits = []
            for value in values:
                bits.extend(integer_bits(value, 8, lsb))
            patterns.append((f"bytes {values} lsb={lsb}", bits))

    for phase in phases:
        bit_times = np.arange(start + phase, end, bit_period)
        bits = []
        for bit_time in bit_times:
            neighborhood = (
                (sample_times >= bit_time - bit_period * 0.25)
                & (sample_times <= bit_time + bit_period * 0.25)
                & (sample_amplitude > threshold)
                & (np.abs(instantaneous) < 600_000)
            )
            if not np.any(neighborhood):
                bits.append(-1)
            else:
                bits.append(int(np.mean(instantaneous[neighborhood] > midpoint) >= 0.5))
        bits = np.array(bits, dtype=np.int8)
        all_bits.append(bits)
        all_bit_times.append(bit_times)

        matches = []
        for name, pattern in patterns:
            position = find_pattern(bits, pattern)
            if position >= 0:
                matches.append((name, position))
        if matches:
            print(f"phase={phase*1e6:.2f} us matches={matches}")

    args.output.parent.mkdir(parents=True, exist_ok=True)
    np.savez(
        args.output,
        phases=phases,
        bits=np.array(all_bits, dtype=object),
        bit_times=np.array(all_bit_times, dtype=object),
        centers=centers,
        midpoint=midpoint,
        start=start,
        end=end,
        rate=args.rate,
    )
    print(f"Wrote {args.output}")
    for index in range(min(3, len(all_bits))):
        bits = all_bits[index]
        printable = "".join("?" if bit < 0 else str(bit) for bit in bits[:256])
        print(f"phase={phases[index]*1e6:.2f} us first bits: {printable}")


if __name__ == "__main__":
    main()
