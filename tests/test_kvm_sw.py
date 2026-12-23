import contextlib
import importlib.machinery
import importlib.util
import io
from pathlib import Path
import sys
from types import SimpleNamespace
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
LOADER = importlib.machinery.SourceFileLoader("kvm_sw", str(ROOT / "kvm-sw"))
SPEC = importlib.util.spec_from_loader(LOADER.name, LOADER)
kvm_sw = importlib.util.module_from_spec(SPEC)
LOADER.exec_module(kvm_sw)


class FakeFlipperSerial:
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


class FakeRFNanoSerial:
    def __init__(self, responses, boot=True):
        self.responses = responses
        self.incoming = bytearray()
        if boot:
            self.incoming.extend(b"OK RFNANO VER=0.2.0 SERIAL=115200 RADIO=OK PWR=1 CE=D7 CSN=D8\r\n")
        self.writes = []
        self.closed = False
        self.timeout = 0.2

    def flush(self):
        pass

    def write(self, data):
        command = data.decode("ascii").strip()
        self.writes.append(command)
        response = self.responses.get(command, "OK")
        if isinstance(response, list):
            response = response.pop(0) if len(response) > 1 else response[0]
        self.incoming.extend(response.encode() + b"\r\n")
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
    with mock.patch.object(kvm_sw.serial, "Serial", return_value=fake) as opening:
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            result = kvm_sw.main(argv)
    return result, stdout.getvalue(), stderr.getvalue(), fake.writes, opening


def port(device, device_type=None, **changes):
    values = {
        "device": device,
        "vid": None,
        "pid": None,
        "manufacturer": None,
        "product": None,
        "serial_number": None,
        "description": "serial port",
    }
    if device_type == "flipper":
        values.update(vid=0x0483, pid=0x5740, product="Flipper Zero")
    elif device_type == "rfnano":
        values.update(vid=0x1A86, pid=0x7523, product="USB Serial")
    values.update(changes)
    return SimpleNamespace(**values)


class RFNanoTests(unittest.TestCase):
    def test_selection_verifies_identity_then_transmits(self):
        fake = FakeRFNanoSerial({
            "status": "OK VER=0.2.0 BOARD=RFNANO PC=1 MODE=HOP NEXT=C3 RADIO=OK PWR=1",
            "pc 2": "OK VER=0.2.0 PC=2 SEQ=C3 SENT=24/24 TOTAL=24 LAST=OK",
        })
        result, stdout, stderr, writes, opening = run_main(
            fake, ["--device", "rfnano", "--port", "/dev/fake", "2"]
        )
        self.assertEqual(result, 0, stderr)
        self.assertEqual(writes, ["status", "pc 2"])
        self.assertIn("PC=2", stdout)
        self.assertEqual(opening.call_args.args[1], 115200)
        self.assertTrue(fake.closed)

    def test_status_uses_identity_verification_response(self):
        fake = FakeRFNanoSerial({
            "status": "OK VER=0.2.0 BOARD=RFNANO PC=1 NEXT=C3 RADIO=OK PWR=1",
        })
        result, stdout, stderr, writes, _ = run_main(
            fake, ["--device", "rfnano", "--port", "/dev/fake", "status"]
        )
        self.assertEqual(result, 0, stderr)
        self.assertEqual(writes, ["status"])
        self.assertIn("BOARD=RFNANO", stdout)

    def test_late_boot_retries_status(self):
        class LateBootFake(FakeRFNanoSerial):
            def __init__(self, responses):
                super().__init__(responses, boot=False)
                self.boot_pending = True

            def write(self, data):
                command = data.decode("ascii").strip()
                if command == "status" and self.boot_pending:
                    self.boot_pending = False
                    self.writes.append(command)
                    self.incoming.extend(b"OK RFNANO VER=0.2.0 RADIO=OK\r\n")
                    return len(data)
                return super().write(data)

        fake = LateBootFake({"status": "OK VER=0.2.0 BOARD=RFNANO RADIO=OK"})
        result, stdout, stderr, writes, _ = run_main(
            fake,
            ["--device", "rfnano", "--port", "/dev/fake", "--timeout", "0.05", "status"],
        )
        self.assertEqual(result, 0, stderr)
        self.assertEqual(writes, ["status", "status"])
        self.assertIn("BOARD=RFNANO", stdout)

    def test_wrong_identity_never_sends_selection(self):
        fake = FakeRFNanoSerial({"status": "OK OTHER DEVICE"})
        result, _, stderr, writes, _ = run_main(
            fake, ["--device", "rfnano", "--port", "/dev/fake", "2"]
        )
        self.assertEqual(result, 1)
        self.assertEqual(writes, ["status"])
        self.assertIn("did not identify as an RF-Nano", stderr)

    def test_debug_commands_are_forwarded_without_flipper_prefix(self):
        cases = [
            (("payload", "C30077C2807F05FA"), "payload C30077C2807F05FA"),
            (("channel", "54"), "channel 54"),
            (("hops",), "hops"),
        ]
        for words, expected in cases:
            with self.subTest(words=words):
                fake = FakeRFNanoSerial({
                    "status": "OK BOARD=RFNANO",
                    expected: "OK debug",
                })
                result, _, stderr, writes, _ = run_main(
                    fake,
                    ["--device", "rfnano", "--port", "/dev/fake", *words],
                )
                self.assertEqual(result, 0, stderr)
                self.assertEqual(writes, ["status", expected])

    def test_exit_is_rejected_without_opening_serial(self):
        with mock.patch.object(kvm_sw.serial, "Serial") as opening:
            stderr = io.StringIO()
            with contextlib.redirect_stderr(stderr):
                result = kvm_sw.main(["--device", "rfnano", "--port", "/dev/fake", "exit"])
        self.assertEqual(result, 2)
        opening.assert_not_called()
        self.assertIn("only to the Flipper", stderr.getvalue())

    def test_error_response_returns_failure(self):
        fake = FakeRFNanoSerial({
            "status": "OK BOARD=RFNANO",
            "pc 4": "ERR unknown command",
        })
        result, _, stderr, _, _ = run_main(
            fake, ["--device", "rfnano", "--port", "/dev/fake", "4"]
        )
        self.assertEqual(result, 1)
        self.assertIn("ERR unknown command", stderr)


class FlipperTests(unittest.TestCase):
    def test_opens_selects_and_closes(self):
        fake = FakeFlipperSerial({
            "loader info": "No application is running",
            'loader open "/ext/apps/GPIO/pc_switch.fap"': "OK opened",
            "pc 2": "OK VER=0.3.0 PC=2 SEQ=D3 SENT=24/24",
            "loader close": "OK closed",
        })
        result, stdout, stderr, writes, _ = run_main(
            fake, ["--device", "flipper", "--port", "/dev/fake", "2"]
        )
        self.assertEqual(result, 0, stderr)
        self.assertIn("OK VER=0.3.0 PC=2", stdout)
        self.assertEqual(writes, [
            "", "loader info", 'loader open "/ext/apps/GPIO/pc_switch.fap"',
            "pc 2", "pc exit", "loader info",
        ])
        self.assertTrue(fake.closed)

    def test_already_running_is_not_reopened_but_is_closed(self):
        fake = FakeFlipperSerial({
            "loader info": ['Application "PC Switch" is running', "No application is running"],
            "pc 1": "OK PC=1",
            "pc exit": "OK exiting",
        })
        result, _, stderr, writes, _ = run_main(
            fake, ["--device", "flipper", "--port", "/dev/fake", "1"]
        )
        self.assertEqual(result, 0, stderr)
        self.assertNotIn('loader open "/ext/apps/GPIO/pc_switch.fap"', writes)
        self.assertEqual(writes[-2:], ["pc exit", "loader info"])

    def test_other_app_requires_force_and_is_not_closed(self):
        fake = FakeFlipperSerial({"loader info": 'Application "Other App" is running'})
        result, _, stderr, writes, _ = run_main(
            fake, ["--device", "flipper", "--port", "/dev/fake", "1"]
        )
        self.assertEqual(result, 1)
        self.assertIn("--force", stderr)
        self.assertNotIn("loader close", writes)

    def test_force_closes_other_app_before_opening(self):
        fake = FakeFlipperSerial({
            "loader info": ['Application "Other App" is running', "No application is running"],
            "loader close": "OK closed",
            'loader open "/ext/apps/GPIO/pc_switch.fap"': "OK opened",
            "pc 3": "OK PC=3",
            "pc exit": "OK exiting",
        })
        result, _, stderr, writes, _ = run_main(
            fake,
            ["--device", "flipper", "--port", "/dev/fake", "--force", "3"],
        )
        self.assertEqual(result, 0, stderr)
        self.assertEqual(writes.count("loader close"), 1)
        self.assertLess(writes.index("loader close"), writes.index('loader open "/ext/apps/GPIO/pc_switch.fap"'))
        self.assertEqual(writes[-2:], ["pc exit", "loader info"])

    def test_command_error_still_closes_app(self):
        fake = FakeFlipperSerial({
            "loader info": ['Application "PC Switch" is running', "No application is running"],
            "pc 4": "ERR invalid command",
            "pc exit": "OK exiting",
        })
        result, _, stderr, writes, _ = run_main(
            fake, ["--device", "flipper", "--port", "/dev/fake", "4"]
        )
        self.assertEqual(result, 1)
        self.assertIn("ERR invalid command", stderr)
        self.assertEqual(writes[-2:], ["pc exit", "loader info"])

    def test_status_leaves_app_running(self):
        fake = FakeFlipperSerial({
            "loader info": 'Application "PC Switch" is running',
            "pc status": "OK ready",
        })
        result, stdout, stderr, writes, _ = run_main(
            fake, ["--device", "flipper", "--port", "/dev/fake", "status"]
        )
        self.assertEqual(result, 0, stderr)
        self.assertEqual(stdout, "OK ready\n")
        self.assertEqual(writes[-1], "pc status")
        self.assertNotIn("pc exit", writes)

    def test_keep_open_selection_does_not_exit(self):
        fake = FakeFlipperSerial({
            "loader info": 'Application "PC Switch" is running',
            "pc 2": "OK PC=2",
        })
        result, _, stderr, writes, _ = run_main(
            fake,
            ["--device", "flipper", "--port", "/dev/fake", "--keep-open", "2"],
        )
        self.assertEqual(result, 0, stderr)
        self.assertEqual(writes[-1], "pc 2")
        self.assertNotIn("pc exit", writes)


class DiscoveryTests(unittest.TestCase):
    def test_auto_selects_either_device_type(self):
        flipper = port("/dev/ttyACM0", "flipper")
        rfnano = port("/dev/ttyUSB0", "rfnano")
        other = port("/dev/other")
        with mock.patch.object(kvm_sw.list_ports, "comports", return_value=[flipper, other]):
            self.assertEqual(kvm_sw.select_device(None), ("flipper", "/dev/ttyACM0"))
        with mock.patch.object(kvm_sw.list_ports, "comports", return_value=[rfnano, other]):
            self.assertEqual(kvm_sw.select_device(None), ("rfnano", "/dev/ttyUSB0"))

    def test_both_devices_require_disambiguation(self):
        devices = [port("/dev/ttyACM0", "flipper"), port("/dev/ttyUSB0", "rfnano")]
        with mock.patch.object(kvm_sw.list_ports, "comports", return_value=devices):
            with self.assertRaisesRegex(kvm_sw.KvmSwError, "--device"):
                kvm_sw.select_device(None)
            self.assertEqual(kvm_sw.select_device(None, "flipper"), ("flipper", "/dev/ttyACM0"))
            self.assertEqual(kvm_sw.select_device("/dev/ttyUSB0"), ("rfnano", "/dev/ttyUSB0"))

    def test_unknown_explicit_port_requires_device_type(self):
        with mock.patch.object(kvm_sw.list_ports, "comports", return_value=[]):
            with self.assertRaisesRegex(kvm_sw.KvmSwError, "--device"):
                kvm_sw.select_device("/dev/fake")
        self.assertEqual(
            kvm_sw.select_device("/dev/fake", "rfnano"),
            ("rfnano", "/dev/fake"),
        )

    def test_multiple_candidates_are_rejected_before_probing(self):
        devices = [port("/dev/one", "rfnano"), port("/dev/two", "rfnano")]
        with mock.patch.object(kvm_sw.list_ports, "comports", return_value=devices):
            with self.assertRaisesRegex(kvm_sw.KvmSwError, "Multiple supported devices"):
                kvm_sw.select_device(None)

    def test_list_shows_both_types(self):
        devices = [port("/dev/ttyACM0", "flipper"), port("/dev/ttyUSB0", "rfnano")]
        stdout = io.StringIO()
        with mock.patch.object(kvm_sw.list_ports, "comports", return_value=devices):
            with contextlib.redirect_stdout(stdout):
                result = kvm_sw.main(["--list"])
        self.assertEqual(result, 0)
        self.assertIn("flipper /dev/ttyACM0", stdout.getvalue())
        self.assertIn("rfnano /dev/ttyUSB0", stdout.getvalue())


class CommandTests(unittest.TestCase):
    def test_command_mapping(self):
        cases = {
            ("status",): ("status", None),
            ("select", "4"): ("select", 4),
            ("2",): ("select", 2),
            ("payload", "0123456789ABCDEF"): ("payload", "0123456789ABCDEF"),
            ("channel", "125"): ("channel", 125),
            ("hops",): ("hops", None),
            ("exit",): ("exit", None),
            ("list",): ("list", None),
        }
        for words, expected in cases.items():
            with self.subTest(words=words):
                self.assertEqual(kvm_sw.parse_command(words), expected)

    def test_invalid_commands_are_rejected(self):
        cases = [
            (),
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
                with self.assertRaises(kvm_sw.UsageError):
                    kvm_sw.parse_command(words)


if __name__ == "__main__":
    unittest.main()
