# CableMatters 202060-E over-air protocol

## Modulation and addressing

- 2.4 GHz GFSK at **1 Mbps**.
- Enhanced **XN297** framing with whitening and CRC-16.
- Logical address: **4 bytes**, `55 55 55 55`.
- Over-air scrambled address: `B6 E4 1E BF`.
- Enhanced `NO_ACK` field: `0`.

Each transmission starts with the radio-generated XN297 preamble/sync, followed by a **16-byte raw enhanced packet**: four address bytes plus 12 bytes of control, packed payload, and CRC.

## Payload

Every command has an **8-byte logical payload**:

| Byte | Value | Meaning |
|---:|---|---|
| 0 | `ss` | Shared sequence counter |
| 1 | `00` | Fixed |
| 2 | `77` | Fixed |
| 3 | `C2` | Fixed |
| 4 | `80` | Fixed |
| 5 | `7F` | Fixed |
| 6 | `cc` | PC command |
| 7 | `cc XOR FF` | Inverse command |

| Selection | Command `cc` | Inverse | Payload pattern |
|---|---:|---:|---|
| PC1 | `05` | `FA` | `ss0077C2807F05FA` |
| PC2 | `08` | `F7` | `ss0077C2807F08F7` |
| PC3 | `04` | `FB` | `ss0077C2807F04FB` |
| PC4 | `07` | `F8` | `ss0077C2807F07F8` |

## Counter

One counter is shared by all four selections. It starts at `C3` and supplies payload byte 0.

- The counter remains unchanged for every packet in a selection.
- After the selection window, it advances once: `counter = (counter + 0x10) & 0xFF`.
- The sequence is `C3, D3, E3, ..., F3, 03, 13, ...`; the low nibble remains `3`.
- Exact debug payloads are sent verbatim and do not advance the counter.

## Enhanced framing

The encoder in `apps/pc_switch/xn297_known_codec.c` is authoritative for bit packing. Payload bytes are bit-reversed and packed across byte boundaries. The XN297 whitening LFSR uses seed `E3B14BE0`; CRC-16 uses polynomial `0x1021` and the XN297 final transformation. PID occupies two bits in the enhanced control field.

Example raw packet, including its four over-air address bytes:

```text
B6E41EBF958C255D9D6EF32005BA0354
```

It decodes as:

```text
Address: 55 55 55 55
PID: 0
Payload: C3 00 77 C2 80 7F 05 FA
CRC: E80D
```

## Channels and transmit schedule

Nominal channel frequency is `2400 + channel` MHz. Observed carrier frequencies are about 82 kHz lower.

| Hop | Channel | PID | Observed frequency | Offset in repeat |
|---:|---:|---:|---:|---:|
| 1 | 4 | 1 | 2403.918 MHz | 0 ms |
| 2 | 19 | 3 | 2418.918 MHz | 4 ms |
| 3 | 69 | 2 | 2468.918 MHz | 8 ms |
| 4 | 54 | 0 | 2453.918 MHz | 12 ms |

Each selection uses **six repeats**:

- Repeat starts: **0, 46, 92, 138, 184, and 230 ms**.
- Four hops per repeat, **4 ms** apart.
- **24 packets total**; the last starts at **242 ms**.
- The selection window ends at **276 ms**, then the counter advances once.
- The logical payload is identical for all 24 packets. Raw packets differ because each hop uses its listed PID.

## Flipper display and power

Version 0.3.0 draws a circular D-pad with **Up=1, Right=2, Down=3, Left=4**. The selected button is filled and its number is inverted; the center shows the selected PC and the bottom line shows the next counter and latest TX count. This follows the hover-pattern used by Momentum's `subghz_remote` D-pad and the circle/disc primitives used by `xremote`.

Smooth animation is intentionally not drawn during transmission: the current input callback blocks for the full burst and holds the radio mutex. A future animation requires a separate radio worker thread and command queue so GUI drawing cannot delay packet scheduling.

Transmit power remains **-12 dBm** (`RF_SETUP=0x00`) for relative remote-versus-Flipper measurements. The Si24R1 has no -9 dBm setting, so exact +3 dB is unavailable; -6 dBm would be +6 dB / 4x power. Absolute remote dBm cannot be determined from the Flipper or uncalibrated HackRF captures.
