import contextlib
import io
from pathlib import Path
import sys
from types import SimpleNamespace
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import flipper_pc


class FakeSerial:
    def __init__(self, responses):
        self.responses = responses
        self.incoming = bytearray()
        self.writes = []
        self.closed = False
        self.timeout = 0.2

    def reset_input_buffer(self):
        self.incoming.clear()

    def flush(self):
        pass

    def write(self, data):
        command = data.decode("ascii").strip()
        self.writes.append(command)
        self.incoming.extend(command.encode() + b"\r\n")
        response = self.responses.get(command, "OK")
        if isinstance(response, list):
            response = response.pop(0) if len(response) > 1 else response[0]
        self.incoming.extend(response.encode() + b"\r\n\x1b[0m>: ")
        return len(data)

    def read(self, size):
        if not self.incoming:
            return b""
        count = min(2, size, len(self.incoming))
        result = bytes(self.incoming[:count])
        del self.incoming[:count]
        return result

    def close(self):
        self.closed = True


def run_main(fake, argv):
    stdout = io.StringIO()
    stderr = io.StringIO()
    with mock.patch.object(flipper_pc.serial, "Serial", return_value=fake):
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            result = flipper_pc.main(argv)
    return result, stdout.getvalue(), stderr.getvalue(), fake.writes


class FlipperPCTests(unittest.TestCase):
    def test_opens_selects_and_closes(self):
        fake = FakeSerial({
            "loader info": "No application is running",
            'loader open "/ext/apps/GPIO/pc_switch.fap"': "OK opened",
            "pc 2": "OK VER=0.3.0 PC=2 SEQ=D3 SENT=24/24",
            "loader close": "OK closed",
        })
        result, stdout, stderr, writes = run_main(fake, ["--port", "/dev/fake", "2"])
        self.assertEqual(result, 0, stderr)
        self.assertIn("OK VER=0.3.0 PC=2", stdout)
        self.assertEqual(writes, [
            "", "loader info", 'loader open "/ext/apps/GPIO/pc_switch.fap"',
            "pc 2", "pc exit", "loader info",
        ])
        self.assertTrue(fake.closed)

    def test_already_running_is_not_reopened_but_is_closed(self):
        fake = FakeSerial({
            "loader info": ['Application "PC Switch" is running', "No application is running"],
            "pc 1": "OK PC=1",
            "pc exit": "OK exiting",
        })
        result, _, stderr, writes = run_main(fake, ["--port", "/dev/fake", "1"])
        self.assertEqual(result, 0, stderr)
        self.assertNotIn('loader open "/ext/apps/GPIO/pc_switch.fap"', writes)
        self.assertEqual(writes[-2:], ["pc exit", "loader info"])

    def test_other_app_requires_force_and_is_not_closed(self):
        fake = FakeSerial({"loader info": 'Application "Other App" is running'})
        result, _, stderr, writes = run_main(fake, ["--port", "/dev/fake", "1"])
        self.assertEqual(result, 1)
        self.assertIn("--force", stderr)
        self.assertNotIn("loader close", writes)

    def test_force_closes_other_app_before_opening(self):
        fake = FakeSerial({
            "loader info": ['Application "Other App" is running', "No application is running"],
            "loader close": "OK closed",
            'loader open "/ext/apps/GPIO/pc_switch.fap"': "OK opened",
            "pc 3": "OK PC=3",
            "pc exit": "OK exiting",
        })
        result, _, stderr, writes = run_main(fake, ["--port", "/dev/fake", "--force", "3"])
        self.assertEqual(result, 0, stderr)
        self.assertEqual(writes.count("loader close"), 1)
        self.assertLess(writes.index("loader close"), writes.index('loader open "/ext/apps/GPIO/pc_switch.fap"'))
        self.assertEqual(writes[-2:], ["pc exit", "loader info"])

    def test_command_error_still_closes_app(self):
        fake = FakeSerial({
            "loader info": ['Application "PC Switch" is running', "No application is running"],
            "pc 4": "ERR invalid command",
            "pc exit": "OK exiting",
        })
        result, stdout, _, writes = run_main(fake, ["--port", "/dev/fake", "4"])
        self.assertEqual(result, 1)
        self.assertIn("ERR invalid command", stdout)
        self.assertEqual(writes[-2:], ["pc exit", "loader info"])

    def test_discovery_by_vid_pid_and_serial_number(self):
        ports = [
            SimpleNamespace(device="/dev/one", vid=0x0483, pid=0x5740, manufacturer="", product="", serial_number=""),
            SimpleNamespace(device="/dev/two", vid=1, pid=2, manufacturer="", product="", serial_number="flip_abc"),
            SimpleNamespace(device="/dev/other", vid=1, pid=2, manufacturer="Other", product="Other", serial_number="x"),
        ]
        with mock.patch.object(flipper_pc.list_ports, "comports", return_value=[ports[0], ports[2]]):
            self.assertEqual(flipper_pc.find_port(None), "/dev/one")
        with mock.patch.object(flipper_pc.list_ports, "comports", return_value=[ports[1], ports[2]]):
            self.assertEqual(flipper_pc.find_port(None), "/dev/two")
        with mock.patch.object(flipper_pc.list_ports, "comports", return_value=ports):
            with self.assertRaises(flipper_pc.FlipperError):
                flipper_pc.find_port(None)


if __name__ == "__main__":
    unittest.main()
