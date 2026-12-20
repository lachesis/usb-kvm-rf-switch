#!/usr/bin/env python3
"""Decode bytes following the 71 0F 55 preamble in demodulated GFSK bits."""

import argparse
import ctypes
from pathlib import Path

import numpy as np


class Packet(ctypes.Structure):
    _fields_ = [
        ("raw", ctypes.c_uint8 * 32),
        ("address_length", ctypes.c_uint8),
        ("decoded", ctypes.c_uint8 * 32),
        ("packet_length", ctypes.c_uint8),
        ("scrambled", ctypes.c_bool),
        ("enhanced", ctypes.c_bool),
        ("no_ack", ctypes.c_bool),
        ("pid", ctypes.c_uint8),
    ]


def byte_bits(value):
    return [(value >> index) & 1 for index in range(7, -1, -1)]


def find_pattern(bits, pattern):
    for index in range(len(bits) - len(pattern) + 1):
        if np.array_equal(bits[index:index + len(pattern)], pattern):
            return index
    return -1


def pack_bytes(bits, lsb):
    output = []
    for start in range(0, len(bits), 8):
        chunk = bits[start:start + 8]
        value = 0
        for index, bit in enumerate(chunk):
            if lsb:
                value |= int(bit) << index
            else:
                value |= int(bit) << (7 - index)
        output.append(value)
    return bytes(output)


def bit_reverse(value):
    return int(f"{value:08b}"[::-1], 2)


def transform(raw, base):
    if base == "identity":
        return raw
    if base == "bitrev":
        return bytes(bit_reverse(value) for value in raw)
    if base == "reverse":
        return raw[::-1]
    return bytes(bit_reverse(value) for value in raw[::-1])


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("npz", type=Path)
    parser.add_argument("--library", type=Path, default=Path("/tmp/opencode/libxn297.so"))
    args = parser.parse_args()

    codec = ctypes.CDLL(str(args.library))
    codec.xn297_process_packet.argtypes = [ctypes.POINTER(Packet)]
    codec.xn297_process_packet.restype = ctypes.c_bool
    z = np.load(args.npz, allow_pickle=True)
    preamble = sum((byte_bits(value) for value in (0x71, 0x0F, 0x55)), [])
    found = 0

    for phase, bits, times in zip(z["phases"], z["bits"], z["bit_times"]):
        position = find_pattern(bits, preamble)
        if position < 0:
            continue
        print(f"phase={phase*1e6:.2f} us preamble bit={position} time={times[position]*1e6:.2f} us")
        for delta in range(-32, 33):
            start = position + len(preamble) + delta
            if start < 0 or start >= len(bits):
                continue
            chunk = bits[start:start + 256]
            if np.any(chunk < 0):
                continue
            if len(chunk) < 256:
                chunk = np.pad(chunk, (0, 256 - len(chunk)), constant_values=0)
            for lsb in (False, True):
                packed = pack_bytes(chunk, lsb)
                for base in ("identity", "bitrev", "reverse", "reverse-bitrev"):
                    raw = transform(packed, base)
                    for address_length in (3, 4, 5):
                        packet = Packet()
                        packet.address_length = address_length
                        ctypes.memmove(packet.raw, raw, 32)
                        if codec.xn297_process_packet(ctypes.byref(packet)):
                            found += 1
                            decoded = bytes(packet.decoded[:packet.packet_length]).hex().upper()
                            print(
                                f"VALID phase={phase*1e6:.2f} delta={delta} start={start} "
                                f"time={times[start]*1e6:.2f}us lsb={lsb} base={base} "
                                f"AL={packet.address_length} len={packet.packet_length} "
                                f"scr={int(packet.scrambled)} enh={int(packet.enhanced)} "
                                f"pid={packet.pid} noack={int(packet.no_ack)}"
                            )
                            print(f"  RAW {raw.hex().upper()}")
                            print(f"  DEC {decoded}")
    print(f"Total valid candidates: {found}")


if __name__ == "__main__":
    main()
