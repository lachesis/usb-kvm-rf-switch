#!/usr/bin/env python3
"""Demodulate an IQ burst with the XN297 project's method and decode generic frames."""

import argparse
import ctypes
import importlib.util
from pathlib import Path

import numpy as np


def load_module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


xn = load_module("xn297_raw_decode", "reference/xn297-sdr-decoder/xn297_raw_decode.py")
helper = load_module("decode_demod_bits", "tools/decode_demod_bits.py")
PREAMBLE = sum((helper.byte_bits(value) for value in (0x71, 0x0F, 0x55)), [])


def try_stream(bits, times, codec):
    found = 0
    for invert in (False, True):
        candidate = 1 - bits if invert else bits
        position = helper.find_pattern(candidate, PREAMBLE)
        if position < 0:
            continue
        print(f"  preamble invert={invert} bit={position} time={times[position]*1e6:.2f}us")
        for delta in range(-32, 33):
            start = position + len(PREAMBLE) + delta
            if start < 0 or start >= len(candidate):
                continue
            chunk = candidate[start:start + 256]
            if len(chunk) < 256:
                chunk = np.pad(chunk, (0, 256 - len(chunk)), constant_values=0)
            for lsb in (False, True):
                packed = helper.pack_bytes(chunk, lsb)
                for base in ("identity", "bitrev", "reverse", "reverse-bitrev"):
                    raw = helper.transform(packed, base)
                    for address_length in (3, 4, 5):
                        packet = helper.Packet()
                        packet.address_length = address_length
                        ctypes.memmove(packet.raw, raw, 32)
                        if codec.xn297_process_packet(ctypes.byref(packet)):
                            found += 1
                            decoded = bytes(packet.decoded[:packet.packet_length]).hex().upper()
                            print(
                                f"VALID invert={invert} delta={delta} lsb={lsb} base={base} "
                                f"AL={packet.address_length} len={packet.packet_length} "
                                f"scr={int(packet.scrambled)} enh={int(packet.enhanced)} "
                                f"pid={packet.pid} noack={int(packet.no_ack)}"
                            )
                            print(f"  RAW {raw.hex().upper()}")
                            print(f"  DEC {decoded}")
    return found


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("npz", type=Path)
    parser.add_argument("--bitrate", type=float, default=1_000_000)
    parser.add_argument("--library", type=Path, default=Path("/tmp/opencode/libxn297.so"))
    args = parser.parse_args()

    codec = ctypes.CDLL(str(args.library))
    codec.xn297_process_packet.argtypes = [ctypes.POINTER(helper.Packet)]
    codec.xn297_process_packet.restype = ctypes.c_bool
    z = np.load(args.npz)
    baseband = z["baseband"]
    sample_rate = float(z["rate"])
    sps = int(round(sample_rate / args.bitrate))
    if sps < 2:
        raise SystemExit("Sample rate is too low for requested bitrate")
    print(f"Demodulating at {args.bitrate} bps, {sps} samples/bit")
    messages, burst_count = xn.raw_to_messages(baseband, sps)
    print(f"Bursts: {burst_count}; candidate streams: {len(messages)}")

    found = 0
    for index, message in enumerate(messages):
        times = np.arange(len(message)) / args.bitrate
        found += try_stream(message, times, codec)
    print(f"Total valid candidates: {found}")


if __name__ == "__main__":
    main()
