# PC 2 long-capture findings

Sources:

- `pc2-long-high-2463.iq`: 30 seconds, 20 MS/s, center 2463 MHz; covers channels 54 and 69.
- `pc2-long-low-2413.iq`: 30 seconds, 20 MS/s, center 2413 MHz; covers channels 4 and 19.
- The intended input was 25 short PC 2 presses in each run, slightly faster than one per second.

## Counter

The high-band recording produced exactly 25 press-like groups. Their first payload bytes were:

```text
A3 B3 C3 D3 E3 F3 03 13 23 33 43 53 63 73 83 93 A3 B3 C3 D3 E3 F3 03 13 23
```

All 24 transitions are exactly `+0x10 modulo 256`. Every decoded high-band event has low nibble `3`. All 16 high-nibble values occurred with low nibble `3`, on both high-band packet types.

The high run ended at `23`; the low run's first decoded group was `33`, the next expected value. The low run's decoded groups are an ordered subsequence of the expected next 25 values:

```text
Expected: 33 43 53 63 73 83 93 A3 B3 C3 D3 E3 F3 03 13 23 33 43 53 63 73 83 93 A3 B3
Decoded:  33 -- -- -- 73 -- -- -- -- -- D3 E3 -- 03 -- 23 33 43 53 63 -- 83 93 -- B3
```

Thus the runs are consistent with 50 consecutive press cycles, although the low-band decoder did not recover every group.

Conclusions and limits:

- Strong evidence for PC 2: the high nibble advances once per press cycle modulo 16; the low nibble remained `3`.
- Repeated packets within a press retain the same first byte; it does not advance per packet.
- The RF capture does not establish whether the counter changes on press or release.
- No other low nibble was observed. This is not evidence for all 256 byte values or for identical behavior on PC 1, PC 3, and PC 4.

## Verified hopping pairs

High band, from 97 same-payload pairs:

- Channel 69 / PID 2, approximately 2468.91 MHz, followed by channel 54 / PID 0, approximately 2453.92 MHz.
- Delay: median 4.031 ms, range 4.014–4.051 ms.
- Repeat intervals within a press: channel 69 median 46.446 ms; channel 54 median 46.422 ms.
- Five repeats per channel were typical; some groups contained six. Decode losses account for some smaller counts.

Low band, targeted clean bursts from the new recording:

| Payload first byte | Channel 4 / PID 1 timestamp | Channel 19 / PID 3 timestamp | Delay |
| --- | ---: | ---: | ---: |
| `23` | 12.104112750 s | 12.108277000 s | 4.164 ms |
| `53` | 14.104908150 s | 14.109061000 s | 4.153 ms |
| `83` | 16.085564450 s | 16.089714000 s | 4.150 ms |

All three channel-4 packets passed the independent Python CRC/parser. Earlier clean captures also showed channel 4/PID 1 followed by channel 19/PID 3 at about 4.16 ms.

## What remains unproven

The two HackRF recordings were sequential, not simultaneous. They establish the ordering within each pair, but not the relative timing or ordering of the low pair versus the high pair. A complete four-channel hop order needs synchronized low/high reception or another common timing reference.

## Validation and relative amplitude

- 34 distinct high-band raw packets and 12 distinct raw low-band packets passed the independent Python CRC/parser with the expected PC 2 payload.
- In the high capture, median relative burst magnitude was 99.06 for channel 69/PID 2 and 80.57 for channel 54/PID 0 in arbitrary int8 units. Channel 69 was more variable. These are not calibrated power measurements and do not show that 2468 MHz is inherently weaker.
