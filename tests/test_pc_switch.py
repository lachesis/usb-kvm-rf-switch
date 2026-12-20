#!/usr/bin/env python3
"""Hardware-free tests for pc_switch.py."""

import contextlib
import io
from pathlib import Path
import sys
from types import SimpleNamespace
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import pc_switch


class FakeSerial:
    """Script the stock CLI's echo, response, and prompt for each write."""

    def __init__(self, responses=None, port="/dev/fake", max_read=256):
        self.port = port
        self.responses = responses or {}
        self.max_read = max_read
        self.timeout = 0.2
        self.write_timeout = 5.0
        self.baudrate = None
        self.incoming = bytearray()
        self.writes = []
        self.closed = False

    def reset_input_buffer(self):
        self.incoming.clear()

    def flush(self):
        pass

    def write(self, data):
        self.writes.append(data)
        if data == b"\r\n":
            self.incoming.extend(b"\x1b[2KFlipper Zero CLI\r\n>: ")
            return len(data)
        command = data.decode("ascii").strip()
        self.incoming.extend(command.encode("ascii") + b"\r\n")
        response = self.responses.get(command, "")
        if response:
            self.incoming.extend(response.encode("utf-8") + b"\r\n")
        self.incoming.extend(b"\x1b[0m>: ")
        return len(data)

    def read(self, size):
        if not self.incoming:
            return b""
        count = min(size, self.max_read, len(self.incoming))
        result = bytes(self.incoming[:count])
        del self.incoming[:count]
        return result

    def close(self):
        self.closed = True


def port(device, **changes):
    values = {
        "device": device,
        "vid": None,
        "pid": None,
        "manufacturer": None,
        "product": None,
        "serial_number": None,
        "description": "serial port",
    }
    values.update(changes)
    return SimpleNamespace(**values)


class DiscoveryTests(unittest.TestCase):
    def test_all_detection_rules_and_non_match(self):
        ports = [
            port("vid-pid", vid=0x0483, pid=0x5740),
            port("maker", manufacturer="Flipper Devices"),
            port("product", product="flipper zero"),
            port("serial", serial_number="flip_abc123"),
            port("other", vid=0x1234, pid=0x5678, product="other"),
        ]
        with mock.patch.object(pc_switch.list_ports, "comports", return_value=ports):
            found = pc_switch.discover_ports()
        self.assertEqual([item.device for item in found], ["maker", "product", "serial", "vid-pid"])

    def test_auto_selection_rejects_none_and_multiple(self):
        with mock.patch.object(pc_switch.list_ports, "comports", return_value=[]):
            with self.assertRaisesRegex(pc_switch.PCSwitchError, "No Flipper Zero"):
                pc_switch.select_port(None)
        with mock.patch.object(
            pc_switch.list_ports,
            "comports",
            return_value=[port("one", product="Flipper"), port("two", product="Flipper")],
        ):
            with self.assertRaisesRegex(pc_switch.PCSwitchError, "Multiple Flipper Zero"):
                pc_switch.select_port(None)

    def test_list_can_show_multiple_ports(self):
        ports = [port("one", product="Flipper"), port("two", product="Flipper")]
        stdout = io.StringIO()
        with mock.patch.object(pc_switch.list_ports, "comports", return_value=ports):
            with contextlib.redirect_stdout(stdout):
                result = pc_switch.main(["--list"])
        self.assertEqual(result, 0)
        self.assertIn("one: status=detected", stdout.getvalue())
        self.assertIn("two: status=detected", stdout.getvalue())


class CLITests(unittest.TestCase):
    def test_fragmented_ansi_echo_and_prompt_are_cleaned(self):
        connection = FakeSerial({"pc status": "\x1b[32mOK ready\x1b[0m"}, max_read=2)
        cli = pc_switch.FlipperCLI(connection, timeout=0.2)
        cli.synchronise()
        self.assertEqual(cli.send_command("pc status"), "OK ready")

    def test_timeout_reports_port_and_partial_response(self):
        connection = FakeSerial()
        connection.incoming.extend(b"partial output")
        cli = pc_switch.FlipperCLI(connection, timeout=0.02)
        with self.assertRaisesRegex(pc_switch.FlipperTimeout, "partial output"):
            cli.read_until_prompt()

    def test_running_app_is_not_reopened(self):
        connection = FakeSerial({"loader info": pc_switch.APP_RUNNING_TEXT})
        cli = pc_switch.FlipperCLI(connection, timeout=0.2)
        cli.synchronise()
        pc_switch.ensure_app(cli)
        self.assertEqual(connection.writes, [b"\r\n", b"loader info\r\n"])

    def test_force_closes_before_opening(self):
        connection = FakeSerial(
            {
                "loader info": 'Application "Other App" is running',
                "loader close": "OK closed",
                f'loader open "{pc_switch.APP_PATH}"': "OK opened",
            }
        )
        cli = pc_switch.FlipperCLI(connection, timeout=0.2)
        cli.synchronise()
        pc_switch.ensure_app(cli, force=True)
        self.assertEqual(
            connection.writes,
            [
                b"\r\n",
                b"loader info\r\n",
                b"loader close\r\n",
                f'loader open "{pc_switch.APP_PATH}"\r\n'.encode(),
            ],
        )

    def test_locked_loader_error_mentions_force(self):
        connection = FakeSerial(
            {
                "loader info": 'Application "Other App" is running',
                f'loader open "{pc_switch.APP_PATH}"': "ERR loader is locked",
            }
        )
        cli = pc_switch.FlipperCLI(connection, timeout=0.2)
        cli.synchronise()
        with self.assertRaisesRegex(pc_switch.PCSwitchError, "--force"):
            pc_switch.ensure_app(cli)


class CommandTests(unittest.TestCase):
    def test_command_mapping(self):
        cases = {
            ("status",): "pc status",
            ("select", "4"): "pc 4",
            ("2",): "pc 2",
            ("payload", "0123456789ABCDEF"): "pc payload 0123456789ABCDEF",
            ("channel", "125"): "pc channel 125",
            ("hops",): "pc hops",
            ("exit",): "pc exit",
        }
        for words, expected in cases.items():
            with self.subTest(words=words):
                self.assertEqual(pc_switch.build_pc_command(words), expected)
        self.assertIsNone(pc_switch.build_pc_command(("list",)))

    def test_invalid_commands_are_rejected(self):
        cases = [
            ("select", "0"),
            ("select", "5"),
            ("payload", "1234"),
            ("payload", "GGGGGGGGGGGGGGGG"),
            ("channel", "-1"),
            ("channel", "126"),
            ("channel", "not-a-number"),
            ("hops", "1"),
            ("unknown",),
        ]
        for words in cases:
            with self.subTest(words=words):
                with self.assertRaises(pc_switch.UsageError):
                    pc_switch.build_pc_command(words)

    def test_main_status_and_err_exit_behaviour(self):
        for response, expected_code in [("OK ready", 0), ("ERR bad state", 1)]:
            with self.subTest(response=response):
                connection = FakeSerial(
                    {"loader info": pc_switch.APP_RUNNING_TEXT, "pc status": response}
                )
                stdout = io.StringIO()
                stderr = io.StringIO()
                with mock.patch.object(pc_switch.serial, "Serial", return_value=connection) as opening:
                    with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
                        result = pc_switch.main(["--port", "/dev/fake", "status"])
                self.assertEqual(result, expected_code)
                self.assertEqual(opening.call_args.kwargs["baudrate"], 115200)
                self.assertTrue(connection.closed)
                if expected_code == 0:
                    self.assertEqual(stdout.getvalue(), "OK ready\n")
                    self.assertEqual(stderr.getvalue(), "")
                else:
                    self.assertEqual(stdout.getvalue(), "")
                    self.assertEqual(stderr.getvalue(), "ERR bad state\n")


if __name__ == "__main__":
    unittest.main()
