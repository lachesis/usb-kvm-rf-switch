# RF-Nano serial PC Switch

Dedicated serial-only firmware for the RF-Nano Rev V3.0. It uses the same XN297
encoder, payload counter, channel/PID order, and six-repeat schedule as the
Flipper PC Switch app. There is no UI or button input.

## Hardware

The attached board enumerated as a QinHeng CH340 (`1a86:7523`) and its
bootloader reported an ATmega328P signature (`1E 95 0F`) at 115200 baud. The
Rev V3.0 schematic supplied with the board gives this radio wiring:

| Radio signal | RF-Nano pin |
|---|---|
| CE | D7 |
| CSN | D8 |
| SCK | D13 |
| MOSI | D11 |
| MISO | D12 |

Do not substitute the D9/D10 CE/CSN mapping used by some other Nano radio
boards. The schematic supports either an nRF24L01+ or Si24R1. The firmware
boots at RF_PWR level 1 (`RF_SETUP=0x02`), which is -12 dBm on an nRF24L01+.
Level 0 (-18 dBm on nRF24L01+) was unreliable on the attached board. Si24R1
power mappings differ; use `power <0..3>` to select a level until the next reset.

## Build and flash

From the repository root:

```bash
./run.sh build-rfnano
./run.sh flash-rfnano /dev/ttyUSB0
```

The equivalent direct PlatformIO commands are:

```bash
pio run -d apps/rfnano
pio run -d apps/rfnano -t upload --upload-port /dev/ttyUSB0
```

The `nanoatmega328new` target matches the detected 115200-baud bootloader.
Close any serial monitor before flashing. Opening the serial port may reset the
ATmega328P; wait for the boot message before sending a command.

## Serial protocol

Connect at **115200 baud, 8N1**, with newline-terminated ASCII commands. Both
`1` and `pc 1` forms are accepted so existing command sequences can be reused
without the Flipper CLI transport.

| Command | Function |
|---|---|
| `1`, `2`, `3`, `4` | Select a PC and transmit one 24-packet hopping burst |
| `status` | Show selection, mode, next counter, TX counts, and radio state |
| `payload <16hex>` | Send an exact 8-byte debug payload without advancing the counter |
| `channel <0..125>` | Select single-channel debug mode, six repeats |
| `hops` | Restore `4/PID1 → 19/PID3 → 69/PID2 → 54/PID0` hopping mode |
| `power <0..3>` | Override RF_PWR until reset; the boot default is level 1 |
| `encode <1-4>` | Print all four PID encodings for a selection without transmitting |
| `radio` | Read back radio registers, TX address, status, and FIFOs |
| `help` | Show command summary |

For example:

```text
status
pc 1
radio
```

A successful selection responds like:

```text
OK VER=0.2.0 PC=1 SEQ=C3 SENT=24/24 TOTAL=24 LAST=OK
```

`SENT` counts packets for which the radio set `TX_DS`; it is not independent
confirmation that the KVM received or acted on them. Each selection occupies
276 ms. The shared counter starts at `C3` after reset and advances by `0x10`
after selections, but not after exact debug payloads.

Monitor with PlatformIO:

```bash
pio device monitor --port /dev/ttyUSB0 --baud 115200
```

## Validation

On the attached Rev V3.0 board on 2026-12-23:

- Flash upload and avrdude verification passed.
- Boot and serial commands passed at 115200 baud.
- Radio register readback passed, including `TX_ADDR=550F710C00` and empty FIFOs.
- A PC1 selection reported `SENT=24/24 LAST=OK` in 0.286 seconds and advanced
  the counter from `C3` to `D3`.
- The AVR encoder matched the host encoder for all 16 PC/PID combinations, and
  its significant bytes matched the captured remote packets.
- At power level 0, PC1 switched the KVM but PC2–PC4 did not, despite `TX_DS`.
  Controlled tests at level 1 fixed PC2, PC3, and PC4.
- The final level-1 default passed a complete KVM regression:
  **PC2 → PC3 → PC4 → PC1**.

`./run.sh test-rfnano` rebuilds the firmware, checks that the codec source is
identical to the tested Flipper copy, and runs the exact-packet codec tests.
