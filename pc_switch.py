#!/usr/bin/env python3
"""Control the PC Switch Flipper Zero FAP through the stock USB CLI."""

from __future__ import annotations

import argparse
import math
import re
import sys
import time
from typing import Optional, Sequence

import serial
from serial.tools import list_ports

USB_VID = 0x0483
USB_PID = 0x5740
BAUD_RATE = 115200
APP_RUNNING_TEXT = 'Application "PC Switch" is running'
APP_PATH = "/ext/apps/GPIO/pc_switch.fap"

# CSI, OSC, and the remaining two-byte ESC sequences.  The C1 CSI form is
# included because some terminal libraries emit it instead of ESC [.
ANSI_RE = re.compile(
    r"(?:\x1b\[[0-?]*[ -/]*[@-~]"
    r"|\x9b[0-?]*[ -/]*[@-~]"
    r"|\x1b\][^\x07\x1b]*(?:\x07|\x1b\\)"
    r"|\x1b[@-_])"
)
PROMPT_RE = re.compile(r">:[ \t]*(?:\n)?$")


class PCSwitchError(Exception):
    """An error that can be reported without a traceback."""


class UsageError(PCSwitchError):
    """Invalid command-line arguments."""


class FlipperTimeout(PCSwitchError):
    """The Flipper did not return a CLI prompt before the deadline."""


def _without_ansi(value: str) -> str:
    return ANSI_RE.sub("", value)


def _normalise(value: str) -> str:
    value = _without_ansi(value).replace("\r\n", "\n").replace("\r", "\n")
    return value


def _is_error_line(line: str) -> bool:
    stripped = line.lstrip()
    return stripped == "ERR" or stripped.startswith(("ERR ", "ERR\t"))


def _has_error(response: str) -> bool:
    return any(_is_error_line(line) for line in response.splitlines())


def _excerpt(response: str) -> str:
    lines = [line.strip() for line in response.splitlines() if line.strip()]
    return " | ".join(lines) if lines else "empty response"


def _loader_is_locked(response: str) -> bool:
    lowered = response.lower()
    return any(
        marker in lowered
        for marker in (
            "loader is locked",
            "loader locked",
            "loader: locked",
            "another application is running",
            "another app is running",
        )
    )


def _loader_failed(response: str) -> bool:
    lowered = response.lower()
    return _has_error(response) or "failed to" in lowered or "error:" in lowered


def clean_command_response(response: str, command: str) -> str:
    """Remove the prompt, ANSI control sequences, and the stock CLI echo."""
    text = _normalise(response)
    text = re.sub(r">:[ \t]*(?:\n)?$", "", text)
    lines = text.split("\n")

    # The echo is normally the first nonempty line.  A prompt left over from
    # initial synchronisation can prefix it, so accept that form as well.
    for index, line in enumerate(lines):
        candidate = line.strip()
        if not candidate:
            continue
        if candidate.startswith(">:"):
            candidate = candidate[2:].strip()
        if candidate == command:
            del lines[index]
        break

    while lines and not lines[0].strip():
        lines.pop(0)
    while lines and not lines[-1].strip():
        lines.pop()
    return "\n".join(lines)


class FlipperCLI:
    """A small, buffered stock-CLI transport over a pyserial connection."""

    def __init__(self, connection, timeout: float = 5.0):
        self.connection = connection
        self.timeout = timeout
        self.port = getattr(connection, "port", "serial port")
        self._buffer = bytearray()

    def _write_line(self, line: str) -> None:
        self.connection.write(line.encode("ascii") + b"\r\n")
        flush = getattr(self.connection, "flush", None)
        if flush is not None:
            flush()

    def synchronise(self) -> None:
        """Discard stale input and elicit a fresh banner/prompt."""
        self._buffer.clear()
        reset = getattr(self.connection, "reset_input_buffer", None)
        if reset is not None:
            reset()
        self._write_line("")
        self.read_until_prompt()

    # US spelling is convenient for callers and tests.
    synchronize = synchronise

    def read_until_prompt(self) -> str:
        """Read through the next `>:` prompt, or raise a descriptive timeout."""
        deadline = time.monotonic() + self.timeout
        while True:
            if self._buffer:
                text = _normalise(self._buffer.decode("utf-8", errors="replace"))
                if PROMPT_RE.search(text):
                    self._buffer.clear()
                    return text

            remaining = deadline - time.monotonic()
            if remaining <= 0:
                partial = ""
                if self._buffer:
                    partial = _normalise(
                        self._buffer.decode("utf-8", errors="replace")
                    ).strip()
                self._buffer.clear()
                message = (
                    f"Timed out after {self.timeout:g}s waiting for the Flipper "
                    f"CLI prompt '>:' on {self.port}"
                )
                if partial:
                    message += f"; partial response: {partial}"
                raise FlipperTimeout(message)

            # pyserial's own read timeout prevents a blocking read from
            # exceeding our deadline.  Empty reads are briefly backed off so
            # simple fake serial implementations do not cause a busy loop.
            old_timeout = getattr(self.connection, "timeout", None)
            if old_timeout is None or old_timeout > remaining:
                self.connection.timeout = max(0.001, remaining)
            try:
                chunk = self.connection.read(256)
            finally:
                if old_timeout is not None:
                    self.connection.timeout = old_timeout
            if chunk:
                self._buffer.extend(chunk)
            else:
                time.sleep(min(0.01, max(0.0, deadline - time.monotonic())))

    def send_command(self, command: str) -> str:
        self._write_line(command)
        response = self.read_until_prompt()
        return clean_command_response(response, command)


def is_flipper_port(port) -> bool:
    """Return whether a ListPortInfo looks like a Flipper Zero."""
    vid_pid = getattr(port, "vid", None) == USB_VID and getattr(port, "pid", None) == USB_PID
    manufacturer = (getattr(port, "manufacturer", None) or "").lower()
    product = (getattr(port, "product", None) or "").lower()
    serial_number = getattr(port, "serial_number", None) or ""
    return (
        vid_pid
        or "flipper" in manufacturer
        or "flipper" in product
        or serial_number.lower().startswith("flip_")
    )


def discover_ports():
    return sorted(
        (port for port in list_ports.comports() if is_flipper_port(port)),
        key=lambda port: port.device,
    )


def format_port(port) -> str:
    details = ["status=detected"]
    description = getattr(port, "product", None) or getattr(port, "description", None)
    if description:
        details.append(str(description))
    if getattr(port, "serial_number", None):
        details.append(f"serial={port.serial_number}")
    if getattr(port, "vid", None) is not None and getattr(port, "pid", None) is not None:
        details.append(f"vid:pid={port.vid:04x}:{port.pid:04x}")
    return f"{port.device}: " + "; ".join(details)


def select_port(requested: Optional[str]) -> str:
    if requested:
        return requested
    ports = discover_ports()
    if not ports:
        raise PCSwitchError(
            "No Flipper Zero devices found. Connect one or use --port to specify "
            "a serial port."
        )
    if len(ports) > 1:
        names = ", ".join(port.device for port in ports)
        raise PCSwitchError(
            f"Multiple Flipper Zero devices found ({names}). Use --port to select one."
        )
    return ports[0].device


def ensure_app(cli: FlipperCLI, force: bool = False) -> None:
    """Start PC Switch if needed, without displacing another app by default."""
    info = cli.send_command("loader info")
    if APP_RUNNING_TEXT in info:
        return
    if _loader_is_locked(info):
        raise PCSwitchError(f"The Flipper loader is locked: {_excerpt(info)}")
    if _loader_failed(info):
        raise PCSwitchError(f"'loader info' failed: {_excerpt(info)}")

    if force:
        close_response = cli.send_command("loader close")
        if _loader_is_locked(close_response):
            raise PCSwitchError(
                f"Could not close the running application; loader is locked: "
                f"{_excerpt(close_response)}"
            )
        no_app = "not running" in close_response.lower() or "no application" in close_response.lower()
        if _loader_failed(close_response) and not no_app:
            raise PCSwitchError(f"'loader close' failed: {_excerpt(close_response)}")

    open_response = cli.send_command(f'loader open "{APP_PATH}"')
    if _loader_is_locked(open_response):
        hint = ""
        if not force:
            hint = " Close the other application or rerun with --force."
        raise PCSwitchError(
            f"The Flipper loader is locked by another application.{hint} "
            f"Response: {_excerpt(open_response)}"
        )
    if _loader_failed(open_response):
        raise PCSwitchError(f"Could not open {APP_PATH}: {_excerpt(open_response)}")


def build_pc_command(words: Sequence[str]) -> Optional[str]:
    """Validate command words and return a pc command; None means port listing."""
    if not words:
        raise UsageError("A command is required (or use --list).")
    command = words[0]
    arguments = words[1:]

    if command == "list":
        if arguments:
            raise UsageError("list does not take arguments")
        return None
    if command == "status":
        if arguments:
            raise UsageError("status does not take arguments")
        return "pc status"
    if command == "exit":
        if arguments:
            raise UsageError("exit does not take arguments")
        return "pc exit"
    if command == "hops":
        if arguments:
            raise UsageError("hops does not take arguments")
        return "pc hops"
    if command in {"1", "2", "3", "4"}:
        if arguments:
            raise UsageError(f"shortcut '{command}' does not take arguments")
        return f"pc {command}"
    if command == "select":
        if len(arguments) != 1 or arguments[0] not in {"1", "2", "3", "4"}:
            raise UsageError("select requires one channel number from 1 to 4")
        return f"pc {arguments[0]}"
    if command == "payload":
        if len(arguments) != 1 or not re.fullmatch(r"[0-9a-fA-F]{16}", arguments[0]):
            raise UsageError("payload requires exactly 16 hexadecimal characters")
        return f"pc payload {arguments[0]}"
    if command == "channel":
        if len(arguments) != 1:
            raise UsageError("channel requires one integer from 0 to 125")
        try:
            channel = int(arguments[0], 10)
        except ValueError:
            raise UsageError("channel requires one integer from 0 to 125") from None
        if not 0 <= channel <= 125:
            raise UsageError("channel must be in the range 0 to 125")
        return f"pc channel {channel}"
    raise UsageError(
        f"Unknown command '{command}'. Expected list, status, select N, 1..4, "
        "payload HEX, channel N, hops, or exit."
    )


def _positive_timeout(value: str) -> float:
    try:
        timeout = float(value)
    except ValueError:
        raise argparse.ArgumentTypeError("timeout must be a number of seconds") from None
    if not math.isfinite(timeout) or timeout <= 0:
        raise argparse.ArgumentTypeError("timeout must be a finite number greater than zero")
    return timeout


def make_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="Control the PC Switch Flipper Zero FAP over its stock USB CLI."
    )
    parser.add_argument("--port", help="serial port override (for example /dev/ttyACM0)")
    parser.add_argument("--force", action="store_true", help="close another running app before opening PC Switch")
    parser.add_argument("--timeout", type=_positive_timeout, default=5.0, metavar="SECONDS", help="CLI response timeout (default: 5)")
    parser.add_argument("--list", action="store_true", dest="list_only", help="list detected Flipper ports and exit")
    parser.add_argument("words", nargs="*", metavar="COMMAND", help="list, status, select N, 1..4, payload HEX, channel N, hops, or exit")
    return parser


def _print_port_list(requested: Optional[str]) -> None:
    if requested:
        ports = [port for port in list_ports.comports() if port.device == requested]
        if ports:
            print(format_port(ports[0]))
        else:
            print(f"{requested}: status=override (not probed)")
        return
    ports = discover_ports()
    if not ports:
        raise PCSwitchError(
            "No Flipper Zero devices found. Connect one or use --port to specify "
            "a serial port."
        )
    for port in ports:
        print(format_port(port))


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = make_parser()
    args = parser.parse_args(argv)
    connection = None
    try:
        if args.list_only:
            if args.words:
                raise UsageError("--list cannot be combined with a command")
            _print_port_list(args.port)
            return 0

        pc_command = build_pc_command(args.words)
        if pc_command is None:
            _print_port_list(args.port)
            return 0

        port = select_port(args.port)
        try:
            connection = serial.Serial(
                port=port,
                baudrate=BAUD_RATE,
                timeout=min(0.2, args.timeout),
                write_timeout=args.timeout,
            )
        except (serial.SerialException, OSError) as exc:
            raise PCSwitchError(f"Could not open serial port {port}: {exc}") from exc

        cli = FlipperCLI(connection, timeout=args.timeout)
        cli.synchronise()
        ensure_app(cli, force=args.force)
        response = cli.send_command(pc_command)

        failed = False
        for line in response.splitlines():
            is_error = _is_error_line(line)
            print(line, file=sys.stderr if is_error else sys.stdout)
            failed = failed or is_error
        return 1 if failed else 0
    except UsageError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2
    except (PCSwitchError, serial.SerialException, OSError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        print("error: interrupted", file=sys.stderr)
        return 130
    finally:
        if connection is not None:
            connection.close()


if __name__ == "__main__":
    sys.exit(main())
