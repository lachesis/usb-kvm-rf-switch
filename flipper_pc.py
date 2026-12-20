#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.11"
# dependencies = [
#   "pyserial>=3.5",
# ]
# ///
"""Send one PC-selection command to the PC Switch Flipper app, then close it."""

import argparse
import re
import sys
import time

import serial
from serial.tools import list_ports

APP_NAME = "PC Switch"
APP_PATH = "/ext/apps/GPIO/pc_switch.fap"
ANSI_RE = re.compile(
    r"(?:\x1b\[[0-?]*[ -/]*[@-~]|\x9b[0-?]*[ -/]*[@-~]|\x1b\][^\x07\x1b]*(?:\x07|\x1b\\)|\x1b[@-_])"
)
PROMPT_RE = re.compile(r">:[ \t]*(?:\n)?$")


class FlipperError(Exception):
    pass


def clean(data):
    if isinstance(data, (bytes, bytearray)):
        data = bytes(data).decode("utf-8", errors="replace")
    return ANSI_RE.sub("", data).replace("\r\n", "\n").replace("\r", "\n")


def is_error(response):
    lowered = response.lower()
    return any(line.strip().startswith("ERR") for line in response.splitlines()) or (
        "error:" in lowered
        or "failed to" in lowered
        or "loader is locked" in lowered
        or "has to be closed manually" in lowered
    )


def excerpt(response):
    return " | ".join(line.strip() for line in response.splitlines() if line.strip()) or "empty response"


def find_port(requested):
    if requested:
        return requested
    ports = []
    for port in list_ports.comports():
        identity = " ".join(
            str(value or "")
            for value in (port.manufacturer, port.product, port.serial_number)
        ).lower()
        serial_number = (port.serial_number or "").lower()
        if (port.vid == 0x0483 and port.pid == 0x5740) or "flipper" in identity or serial_number.startswith("flip_"):
            ports.append(port.device)
    if not ports:
        raise FlipperError("No Flipper Zero found; use --port /dev/ttyACM0")
    if len(ports) > 1:
        raise FlipperError(f"Multiple Flippers found ({', '.join(ports)}); use --port")
    return ports[0]


class Flipper:
    def __init__(self, port, timeout):
        self.timeout = timeout
        self.buffer = bytearray()
        self.serial = serial.Serial(port, 115200, timeout=0.2, write_timeout=timeout)

    def close(self):
        self.serial.close()

    def read_prompt(self):
        deadline = time.monotonic() + self.timeout
        while True:
            text = clean(self.buffer)
            if PROMPT_RE.search(text):
                self.buffer.clear()
                return text
            if time.monotonic() >= deadline:
                raise FlipperError(f"Timed out waiting for Flipper prompt; partial: {excerpt(text)}")
            chunk = self.serial.read(256)
            if chunk:
                self.buffer.extend(chunk)
            else:
                time.sleep(0.01)

    def command(self, command):
        self.serial.write(command.encode("ascii") + b"\r\n")
        self.serial.flush()
        text = clean(self.read_prompt())
        text = PROMPT_RE.sub("", text)
        lines = text.split("\n")
        for index, line in enumerate(lines):
            if line.strip() == command:
                del lines[index]
                break
        return "\n".join(line for line in lines if line.strip()).strip()

    def synchronize(self):
        self.serial.reset_input_buffer()
        self.buffer.clear()
        self.command("")


def running_app(info):
    match = re.search(r'Application "([^"]+)" is running', info)
    return match.group(1) if match else None


def ensure_pc_switch(flipper, force):
    info = flipper.command("loader info")
    app = running_app(info)
    if app == APP_NAME:
        return
    if app and not force:
        raise FlipperError(f"{app} is running; close it or use --force")
    if app:
        response = flipper.command("loader close")
        if is_error(response):
            raise FlipperError(f"Could not close {app}: {excerpt(response)}")
    response = flipper.command(f'loader open "{APP_PATH}"')
    if is_error(response):
        raise FlipperError(f"Could not open {APP_NAME}: {excerpt(response)}")


def close_pc_switch(flipper):
    response = flipper.command("pc exit")
    if is_error(response):
        raise FlipperError(f"Could not exit {APP_NAME}: {excerpt(response)}")
    deadline = time.monotonic() + flipper.timeout
    while True:
        info = flipper.command("loader info")
        if running_app(info) != APP_NAME:
            return
        if time.monotonic() >= deadline:
            raise FlipperError(f"{APP_NAME} is still running: {excerpt(info)}")
        time.sleep(0.05)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pc", type=int, choices=(1, 2, 3, 4), help="PC input to select")
    parser.add_argument("--port", help="serial port (default: auto-detect one Flipper)")
    parser.add_argument("--force", action="store_true", help="close another running app first")
    parser.add_argument("--timeout", type=float, default=8.0, help="seconds to wait for each CLI response")
    args = parser.parse_args(argv)

    flipper = None
    try:
        flipper = Flipper(find_port(args.port), args.timeout)
        flipper.synchronize()
        ensure_pc_switch(flipper, args.force)
        response = None
        failure = None
        try:
            response = flipper.command(f"pc {args.pc}")
        except Exception as error:
            failure = error
        try:
            close_pc_switch(flipper)
        except Exception as error:
            if failure is None:
                failure = error
        if failure:
            raise failure
        if response:
            print(response)
        return 1 if is_error(response or "") else 0
    except (FlipperError, serial.SerialException, OSError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        return 130
    finally:
        if flipper:
            flipper.close()


if __name__ == "__main__":
    sys.exit(main())
