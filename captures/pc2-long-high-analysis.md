# PC 2 long high-band capture

Sources: `pc2-long-high-2463.iq` and `pc2-long-high-2463.log` (30 seconds, 20 MS/s, center 2463 MHz).

## Validation

- Decoded enhanced XN297 packets with address `55 55 55 55` and the PC 2 command bytes `00 77 C2 80 7F 08 F7` after the variable first byte.
- Demodulator phases were deduplicated by capture chunk, burst, payload, and PID; repeated transmissions remain separate events.
- 34 distinct raw packets were checked again with the independent Python CRC/parser in `tools/verify_enhanced_packet.py`; all 34 passed with the expected payload.

## Counter observations

Exactly 25 press-like groups were recovered (groups separated by more than 200 ms). Their first payload bytes were:

```text
A3 B3 C3 D3 E3 F3 03 13 23 33 43 53 63 73 83 93 A3 B3 C3 D3 E3 F3 03 13 23
```

- All 24 transitions between groups are exactly `+0x10 modulo 256`.
- All 221 distinct decoded packet events have low nibble `3`.
- All 16 high-nibble values were observed with low nibble `3`, on both high-band packet types.
- Repeated packets within a press group retain the same first byte. The byte changes between press groups, not between repeated packets.

This is strong evidence for a per-press high-nibble counter on PC 2. It does not establish that other PCs use the same rule, that the low nibble can never change, or that all 256 first-byte values occur.

## High-band hopping and repetition

- Channel 69, approximately 2468.91 MHz: PID 2.
- Channel 54, approximately 2453.92 MHz: PID 0.
- 97 same-payload channel 69 -> channel 54 pairs had delay median 4.031 ms, minimum 4.014 ms, maximum 4.051 ms.
- Within-press channel 69 repeat intervals: 97 intervals, median 46.446 ms, range 46.218–46.685 ms.
- Within-press channel 54 repeat intervals: 64 intervals, median 46.422 ms, range 46.225–46.607 ms.
- Five repeats per channel were typical; some press groups contained six. Other groups have fewer decoded packets because reception/decoding was incomplete.

## Relative amplitude

For the decoded bursts, median relative magnitude was 99.06 for channel 69/PID 2 and 80.57 for channel 54/PID 0 in arbitrary int8 receiver units. Channel 69 was more variable. These are not calibrated power measurements and do not establish that 2468 MHz is always stronger or weaker.

## Remaining limitation

This capture covers only channels 54 and 69. It cannot establish the relative timing between those channels and the low-band pair (channels 4 and 19); that requires simultaneous low/high reception or another common timing reference.
