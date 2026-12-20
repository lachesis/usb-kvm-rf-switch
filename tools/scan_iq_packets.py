#!/usr/bin/env python3
"""Scan an int8 IQ file for complete enhanced XN297 packets."""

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


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("iq", type=Path)
    parser.add_argument("--rate", type=float, default=4_000_000)
    parser.add_argument("--bitrate", type=float, default=1_000_000)
    parser.add_argument("--library", type=Path, default=Path("/tmp/opencode/libxn297.so"))
    parser.add_argument("--chunk-seconds", type=float, default=1.0)
    args = parser.parse_args()

    codec = ctypes.CDLL(str(args.library))
    codec.xn297_process_packet.argtypes = [ctypes.POINTER(helper.Packet)]
    codec.xn297_process_packet.restype = ctypes.c_bool
    raw = np.memmap(args.iq, dtype=np.int8, mode="r").reshape(-1, 2)
    chunk_samples = int(args.rate * args.chunk_seconds)
    sps = int(round(args.rate / args.bitrate))
    records = {}

    for chunk_start in range(0, raw.shape[0], chunk_samples):
        chunk_end = min(chunk_start + chunk_samples, raw.shape[0])
        i = raw[chunk_start:chunk_end, 0].astype(np.float32)
        q = raw[chunk_start:chunk_end, 1].astype(np.float32)
        i -= np.mean(i)
        q -= np.mean(q)
        iq = i + 1j * q
        messages, burst_count = xn.raw_to_messages(iq, sps)
        print(f"chunk={chunk_start / args.rate:.1f}s bursts={burst_count} streams={len(messages)}")

        for message_index, bits in enumerate(messages):
            for invert in (False, True):
                candidate = 1 - bits if invert else bits
                position = helper.find_pattern(candidate, PREAMBLE)
                if position < 0:
                    continue
                start = position + len(PREAMBLE)
                available = (len(candidate) - start) // 8
                if available < 16:
                    continue
                chunk = candidate[start:start + 256]
                if len(chunk) < 256:
                    chunk = np.pad(chunk, (0, 256 - len(chunk)), constant_values=0)
                packed = helper.pack_bytes(chunk, False)
                packet = helper.Packet()
                packet.address_length = 4
                ctypes.memmove(packet.raw, packed, 32)
                if not codec.xn297_process_packet(ctypes.byref(packet)):
                    continue
                if packet.packet_length != 12:
                    continue
                raw_bytes = packed[:16]
                decoded = bytes(packet.decoded[:packet.packet_length])
                key = (raw_bytes, decoded)
                if key not in records:
                    records[key] = (chunk_start, message_index, position, available, invert)
                    print(
                        f"VALID chunk={chunk_start / args.rate:.1f}s msg={message_index} "
                        f"preamble={position} available={available} invert={invert} "
                        f"pid={packet.pid} noack={int(packet.no_ack)}"
                    )
                    print(f"  RAW {raw_bytes.hex().upper()}")
                    print(f"  DEC {decoded.hex().upper()}")

    print(f"Unique complete packets: {len(records)}")


if __name__ == "__main__":
    main()
