#!/usr/bin/env python3
"""Independently parse and CRC-check a full enhanced XN297 packet."""

import argparse

SCRAMBLE = [
    0xE3, 0xB1, 0x4B, 0xEA, 0x85, 0xBC, 0xE5, 0x66,
    0x0D, 0xAE, 0x8C, 0x88, 0x12, 0x69, 0xEE, 0x1F,
    0xC7, 0x62, 0x97, 0xD5, 0x0B, 0x79, 0xCA, 0xCC,
    0x1B, 0x5D, 0x19, 0x10, 0x24, 0xD3, 0xDC, 0x3F,
    0x8E, 0xC5, 0x2F, 0xAA, 0x16, 0xF3, 0x95,
]
XOROUT = [
    0x0000, 0x7EBF, 0x3ECE, 0x07A4, 0xCA52, 0x343B, 0x53F8, 0x8CD0,
    0x9EAC, 0xD0C0, 0x150D, 0x5186, 0xD251, 0xA46F, 0x8435, 0xFA2E,
    0x7EBD, 0x3C7D, 0x94E0, 0x3D5F, 0xA685, 0x4E47, 0xF045, 0xB483,
    0x7A1F, 0xDEA2, 0x9642, 0xBF4B, 0x032F, 0x01D2, 0xDC86, 0x92A5,
    0x183A, 0xB760, 0xA953,
]


def bit_reverse(value):
    return int(f"{value & 0xFF:08b}"[::-1], 2)


def crc_update(crc, value, bits):
    crc ^= (value & 0xFF) << 8
    for _ in range(bits):
        crc = ((crc << 1) ^ 0x1021) if crc & 0x8000 else crc << 1
        crc &= 0xFFFF
    return crc


def decode(raw, address_length=4):
    crc = 0xB5D2
    address = [0] * address_length
    payload = []
    crc_rx = []
    tmp_payload = 0
    pcf_len = pcf_id = pcf_noack = 0
    payload_index = 0

    for byte_count, original in enumerate(raw):
        byte = original
        if byte_count < address_length:
            crc = crc_update(crc, byte, 8)
            address[address_length - 1 - byte_count] = byte ^ SCRAMBLE[byte_count]
        elif byte_count == address_length:
            crc = crc_update(crc, byte, 8)
            byte ^= SCRAMBLE[byte_count]
            pcf_len = byte >> 1
            pcf_id = (byte & 1) << 1
        elif byte_count == address_length + 1:
            tmp_payload = (byte << 2) & 0xFF
            crc = crc_update(crc, byte, 8)
            byte ^= SCRAMBLE[byte_count]
            pcf_id |= byte >> 7
            pcf_noack = (byte & 0x7F) >> 6
        elif payload_index < pcf_len:
            tmp_payload = (tmp_payload | (byte >> 6)) & 0xFF
            tt = byte
            if payload_index == pcf_len - 1:
                tt &= 0xC0
            crc = crc_update(crc, tt, 2 if payload_index == pcf_len - 1 else 8)
            xor = ((SCRAMBLE[byte_count - 1] << 2) | (SCRAMBLE[byte_count] >> 6)) & 0xFF
            payload.append(bit_reverse(tmp_payload ^ xor))
            tmp_payload = (byte << 2) & 0xFF
            payload_index += 1
        else:
            tmp_payload = (tmp_payload | (byte >> 6)) & 0xFF
            crc_rx.append(tmp_payload)
            tmp_payload = (byte << 2) & 0xFF

        if byte_count == address_length + 2 + pcf_len + 1:
            break

    expected = crc ^ XOROUT[address_length + pcf_len - 3]
    received = (crc_rx[0] << 8) | crc_rx[1]
    return address, pcf_len, pcf_id, pcf_noack, payload, expected, received


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("hex", help="Full packet bytes, including the four-byte address")
    parser.add_argument("--address-length", type=int, default=4)
    args = parser.parse_args()
    raw = bytes.fromhex(args.hex)
    address, pcf_len, pid, noack, payload, expected, received = decode(raw, args.address_length)
    print("Address:", " ".join(f"{value:02X}" for value in address))
    print(f"Payload length: {pcf_len}; PID: {pid}; NO_ACK: {noack}")
    print("Payload:", " ".join(f"{value:02X}" for value in payload))
    print(f"CRC expected: {expected:04X}; received: {received:04X}; match: {expected == received}")
    if expected != received:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
