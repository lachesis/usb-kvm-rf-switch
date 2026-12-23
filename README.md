# USB radio / CableMatters XN297 KVM

Tools for decoding and replaying the CableMatters 202060-E four-way USB KVM
remote. The remote uses a Panchip XN297L 2.4 GHz link. The current Flipper app
can select PC1–PC4 with buttons or USB serial commands.

## AI Disclosure

All of the code and the vast majority of the documentation was written entirely
by Mistral 5 Flash, using Opencode as a harness, running inside `wrr/drop`
sandbox. I passed the Flipper Zero's /dev/ttyACM0 through to let the AI talk to
it, and ran commands for it outside the sandbox to capture RF traffic using the
HackRF.

The total AI spend on this project was just under $5 on OpenRouter, which
directed my traffic to the first-party Mistral API.

The process took about 3 hours of wall-clock time in one sitting.

All user messages passed to OpenCode, including my answers to its questions, can
be found in `user-messages.txt`. Assistant messages are not included.

## Status

- Enhanced XN297 framing, scrambling, and CRC are implemented and tested.
- PC1 was validated over the air with an earlier single-channel transmitter.
- **PC Switch v0.3.0** is installed and launches on the Flipper. It uses six
  repeats and four channels, but reliability testing is still ongoing.
- The complete gap between the low and high channel pairs remains an
  assumption; only the within-pair ordering was measured directly.
- **RF-Nano PC Switch v0.2.0** is validated on the Rev V3.0 board with
  serial-only control. All four selections switched the KVM in the final
  PC2 → PC3 → PC4 → PC1 regression. It boots at RF_PWR level 1 (-12 dBm on
  nRF24L01+); the original minimum-power setting was unreliable for PC2–PC4.
- An ESP32-S3 board has been ordered for another dedicated-controller port.

## Confirmed Flipper hardware

- Flipper Zero `Alic3`, Momentum `mntm-dev` commit `430a3d50`, API **87.1**.
- PINGEQUA nRF24 board with a **Si24R1** radio.
- Momentum **Default SPI** route:
  - CSN: **PA4**
  - CE: **PB2**
  - MOSI: **PA7**
  - MISO: **PA6**
  - SCK: **PB3**
- PC3 / Extra 7 is unused.
- The Flipper's CC1101 is sub-GHz and cannot be used for this 2.4 GHz link.
- HackRF was used for RF validation and decoding

## Current transmit configuration

| Setting | Value |
|---|---|
| Air data rate | 1 Mbps, enhanced scrambled XN297 with CRC |
| Logical address | `55 55 55 55` |
| Payload | 8 bytes; 16-byte full raw enhanced packet |
| Counter | One shared counter, starting at `C3`, then `+0x10` per selection |
| Repeats | 6 |
| Hop order | `4/PID1 → 19/PID3 → 69/PID2 → 54/PID0` |
| Hop spacing | 4 ms |
| Repeat period | 46 ms |
| Selection window | 276 ms; last packet starts at 242 ms |
| Packets per selection | 24 in hopping mode, 6 in single-channel mode |
| Power | `RF_SETUP=0x00`, −12 dBm on the Si24R1 |
| Timing | Cortex DWT microsecond timer |
| Idle radio state | Powered in standby with CE low; powered down on app exit |

Payload byte 0 is the counter, followed by `00 77 C2 80 7F`, a command byte,
and its inverse:

| Selection | Command | Inverse |
|---|---:|---:|
| PC1 | `05` | `FA` |
| PC2 | `08` | `F7` |
| PC3 | `04` | `FB` |
| PC4 | `07` | `F8` |

The counter stays unchanged during all packets in a selection. Exact debug
payloads are sent verbatim and do not advance it.

## Build and test

```bash
python3 -m venv .venv
.venv/bin/pip install ufbt pyserial
.venv/bin/ufbt update \
  --index-url=https://up.momentum-fw.dev/firmware/directory.json \
  --channel=release

./run.sh test-pc-switch
```

The test target builds the FAP and runs the codec tests and 21 unified-command
tests.

Install and launch the app:

```bash
./run.sh launch-pc-switch
```

The FAP is installed as `/ext/apps/GPIO/pc_switch.fap` and can also be opened
from the Flipper's **GPIO → PC Switch** menu.

### RF-Nano serial firmware

```bash
./run.sh test-rfnano
./run.sh flash-rfnano /dev/ttyUSB0
pio device monitor --port /dev/ttyUSB0 --baud 115200
```

Type `1` through `4` to select a PC, or `status` for state. The optional `pc `
prefix is accepted. See `apps/rfnano/README.md` for the Rev V3.0 pin mapping,
all serial commands, and validation limits.

## PC selection with `kvm-sw`

`kvm-sw` is an executable Python script with inline `uv` metadata. Run it as
`./kvm-sw` from the repository root, or deploy that file on your PATH as
`kvm-sw`. It auto-detects exactly one Flipper Zero or RF-Nano. If both are
connected, select one with `--device` and optionally `--port`.

```bash
./kvm-sw 2                              # auto-detect one device
./kvm-sw --device rfnano --port /dev/ttyUSB0 2
./kvm-sw --device flipper --port /dev/ttyACM0 --force 3
./kvm-sw --timeout 10 4
./kvm-sw --list
```

On a Flipper, a selection opens PC Switch if necessary, transmits, exits through
`pc exit`, and verifies closure. Add `--keep-open` to leave the app running.
Another application is never closed unless `--force` is supplied. On an RF-Nano,
the script first verifies `BOARD=RFNANO` with a status request, then sends the
selection; this prevents a generic CH340 serial adapter from being used by mistake.
Explicit `--device` and `--port` are available when USB metadata is unavailable.

## Debugging commands

The same script accepts `status`, `payload`, `channel`, and `hops` on either
device. `exit` applies only to the Flipper app. Debugging commands leave the
Flipper app running.

```bash
./kvm-sw --device flipper status
./kvm-sw --device flipper --keep-open 1
./kvm-sw --device flipper payload C30077C2807F05FA
./kvm-sw --device flipper channel 54     # six packets on one channel
./kvm-sw --device flipper hops           # restore 24-packet hopping mode
./kvm-sw --device flipper exit
./kvm-sw --device rfnano status
```

On the Flipper, **Up=PC1**, **Right=PC2**, **Down=PC3**, **Left=PC4**,
**OK=another selection**, and **Back=exit**. The circular display highlights
the selected button and shows the selected PC, next counter, and latest TX count.

## HackRF validation

```bash
./run.sh validate-pc-switch-high   # channels 69 and 54
./run.sh validate-pc-switch-low    # channels 4 and 19
./run.sh capture-pc-switch-loop-high
./run.sh capture-remote-manual-high
```

Recording and log files are organized under `captures/`. Raw IQ recordings and
logs are excluded from Git; selected analysis reports are included when useful.
Relative received-power comparisons use fixed-size burst windows and are not
absolute dBm measurements.

## Repository layout

- `apps/pc_switch`: current Flipper button/serial KVM selector.
- `apps/rfnano`: dedicated RF-Nano Rev V3.0 serial-only KVM selector.
- `kvm-sw`: unified Flipper/RF-Nano selection and debugging command.
- `apps/xn297_tx`, `apps/xn297_pair_tx`, `apps/carrier_test`: transmit tests.
- `apps/xn297_capture`, `apps/xn297_known`, `apps/xn297_promisc`: receivers.
- `apps/nrf24_probe`, `apps/nrf24_rfcheck`: SPI and passive-RF checks.
- `tools`: IQ demodulation, packet scanning, and independent CRC verification.
- `tests`: codec and Python CLI tests.
- `PROTOCOL.md`: protocol and current transmit schedule.
- `BUILD.md`: build and hardware notes.

Bulk captures, `reference/`, and nested repositories under `inspiration/` are
excluded by `.gitignore`.

## Privacy and secret review

See `PRIVACY_REVIEW.md` for the privacy review.

## License

See `LICENSE` (GPL-3.0). The XN297 codec is derived from the GPL-3.0-or-later
DIY Multiprotocol code. Third-party material retains its original licenses.
