#!/usr/bin/env python3
"""Build/sideload a FAP and save its Flipper firmware log."""

import argparse
import datetime as dt
import re
import subprocess
import time
from pathlib import Path

import serial

ROOT = Path(__file__).resolve().parents[1]
ANSI_RE = re.compile(r"\x1b\[[0-9;?]*[ -/]*[@-~]")


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("app_dir", type=Path)
    parser.add_argument("appid")
    parser.add_argument("--port", default="/dev/ttyACM0")
    parser.add_argument("--duration", type=float, default=15.0)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--log-only", action="store_true", help="Do not build or launch the app")
    args = parser.parse_args()

    app_dir = args.app_dir.resolve()
    if not args.log_only:
        subprocess.run([str(ROOT / ".venv/bin/ufbt"), "launch"], cwd=app_dir, check=True)

    output = args.output
    if output is None:
        stamp = dt.datetime.now().strftime("%Y%m%d-%H%M%S")
        output = ROOT / "captures" / f"{args.appid}-{stamp}.log"
    output.parent.mkdir(parents=True, exist_ok=True)

    chunks = []
    with serial.Serial(args.port, 115200, timeout=0.1) as port:
        port.reset_input_buffer()
        port.write(b"log debug\r\n")
        port.flush()
        deadline = time.monotonic() + args.duration
        while time.monotonic() < deadline:
            chunk = port.read(4096)
            if chunk:
                chunks.append(chunk)
        port.write(b"\x03")
        port.flush()

    text = ANSI_RE.sub("", b"".join(chunks).decode("utf-8", "replace"))
    output.write_text(text)
    print(text)
    print(f"Saved log to {output}")


if __name__ == "__main__":
    main()
