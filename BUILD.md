# Flipper Zero / Si24R1 build

## Hardware

Use the PINGEQUA nRF24 board's **Si24R1** on Momentum's **Default SPI** route.

| Signal | Flipper pin |
|---|---|
| CSN | PA4 |
| CE | PB2 |
| MOSI | PA7 |
| MISO | PA6 |
| SCK | PB3 |

PC3/Extra 7 is unused.

## Radio configuration

| Setting | Value |
|---|---|
| Data rate | 1 Mbps |
| Output power | Minimum, -12 dBm |
| `RF_SETUP` | `0x00` |
| Framing | Enhanced, scrambled XN297 with CRC |
| Logical address | 4 bytes, `55 55 55 55` |
| `EN_AA` / `SETUP_RETR` | `0x00` / `0x00` |
| `EN_RXADDR` | `0x01` |
| `DYNPD` / `FEATURE` | `0x00` / `0x01` |
| `TX_ADDR` register image | `55 0F 71 0C 00` |

`TX_ADDR` contains the radio preamble/register image; it is not the four-byte logical address used by the codec.

The radio powers up once at startup, waits 5 ms, and remains powered with CE low while idle. Each packet uses a 130 µs FIFO-to-CE delay and a 2 ms `TX_DS` timeout. The Cortex DWT timer schedules hops and repeats; the radio is not power-cycled between packets.

## Source files

| File | Purpose |
|---|---|
| `apps/pc_switch/pc_switch.c` | Buttons, USB command handler, counter, and transmit schedule |
| `apps/pc_switch/nrf24_radio.c` | Si24R1 SPI and GPIO driver |
| `apps/pc_switch/xn297_known_codec.c` | Enhanced framing, scrambling, and CRC |
| `pc_switch.py` | Full Flipper discovery and debugging CLI |
| `flipper_pc.py` | Standalone `uv` one-shot select-and-close script |
| `run.sh` | Build, test, launch, CLI, and HackRF commands |
| `tools/verify_enhanced_packet.py` | Independent raw-packet decoder and CRC check |

## Build and run

```bash
./run.sh test-pc-switch
./run.sh launch-pc-switch
./run.sh pc-switch status
./run.sh pc-switch 1
uv run flipper_pc.py 2       # select PC2, then close the app
```

Buttons: **Up=PC1**, **Right=PC2**, **Down=PC3**, **Left=PC4**, **OK=resend**, **Back=exit**.

USB commands:

```text
pc 1..4                 Select a PC
pc status               Show mode, counter, and TX counts
pc payload <16hex>      Send an exact 8-byte debug payload
pc channel <0..125>     Single-channel mode, six repeats
pc hops                 Restore four-channel mode
pc exit                 Exit the app
```

Normal hopping mode sends 24 packets per selection over 276 ms. Single-channel mode sends six and cycles PID. Debug payloads do not advance the shared counter.

## HackRF capture

```bash
./run.sh validate-pc-switch-high   # Channels 69 and 54
./run.sh validate-pc-switch-low    # Channels 4 and 19
```

Each command launches the app, sends PC1, and records the corresponding IQ and log files.
