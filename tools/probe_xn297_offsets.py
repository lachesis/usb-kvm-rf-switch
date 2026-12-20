#!/usr/bin/env python3
"""Try bit/byte alignments for BAD frames using the compiled XN297 codec."""

import argparse
import ctypes
import re
from pathlib import Path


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


def bit_reverse(value):
    return int(f"{value:08b}"[::-1], 2)


def transform(raw, base, direction, offset):
    if base == "identity":
        data = raw
    elif base == "bitrev":
        data = bytes(bit_reverse(value) for value in raw)
    elif base == "reverse":
        data = raw[::-1]
    elif base == "reverse-bitrev":
        data = bytes(bit_reverse(value) for value in raw[::-1])
    else:
        raise ValueError(base)

    if offset == 0:
        return data
    output = []
    for index, value in enumerate(data):
        following = data[index + 1] if index + 1 < len(data) else 0
        if direction == "left":
            shifted = ((value << offset) & 0xFF) | (following >> (8 - offset))
        else:
            shifted = (value >> offset) | ((following << (8 - offset)) & 0xFF)
        output.append(shifted)
    return bytes(output)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("log", type=Path)
    parser.add_argument("--library", type=Path, default=Path("/tmp/opencode/libxn297.so"))
    args = parser.parse_args()

    codec = ctypes.CDLL(str(args.library))
    codec.xn297_process_packet.argtypes = [ctypes.POINTER(Packet)]
    codec.xn297_process_packet.restype = ctypes.c_bool

    frames = re.findall(
        r"((?:BAD|PRAW) [^\n]*?RAW ([0-9A-Fa-f]{64}))", args.log.read_text()
    )
    print(f"Bad/raw frames: {len(frames)}")
    for frame_index, (metadata, hex_frame) in enumerate(frames, 1):
        print(f"\nframe={frame_index}: {metadata}")
        raw = bytes.fromhex(hex_frame)
        found = 0
        for base in ("identity", "bitrev", "reverse", "reverse-bitrev"):
            for direction in ("left", "right"):
                for offset in range(8):
                    candidate = transform(raw, base, direction, offset)
                    for address_length in (3, 4, 5):
                        packet = Packet()
                        packet.address_length = address_length
                        ctypes.memmove(packet.raw, candidate, 32)
                        if codec.xn297_process_packet(ctypes.byref(packet)):
                            found += 1
                            decoded = bytes(packet.decoded[: packet.packet_length]).hex().upper()
                            print(
                                f"frame={frame_index} base={base} dir={direction} "
                                f"offset={offset} AL={packet.address_length} "
                                f"len={packet.packet_length} scr={int(packet.scrambled)} "
                                f"enh={int(packet.enhanced)} pid={packet.pid} "
                                f"noack={int(packet.no_ack)} DEC={decoded}"
                            )
        print(f"frame={frame_index}: {found} alignment candidates")


if __name__ == "__main__":
    main()
