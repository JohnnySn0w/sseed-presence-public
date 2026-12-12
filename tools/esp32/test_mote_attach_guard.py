"""T-7114: no attach to the Mote may open the port unless it is verified
no-reset or explicitly coordinated. Every test is offline: fake Serial and a
fake opener record whether open() was ever called."""
import importlib.util
import os
import pathlib
import stat
import sys
import tempfile
import types
import unittest
from unittest import mock

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))


def load(name):
    spec = importlib.util.spec_from_file_location(name, HERE / f"{name}.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


GUARD = load("mote_attach_guard")


class GuardTests(unittest.TestCase):
    def test_registry_starts_empty(self):
        self.assertEqual(GUARD.VERIFIED_NO_RESET, ())

    def test_refuses_without_flags(self):
        with self.assertRaisesRegex(GUARD.AttachRefused, "may reset the Mote"):
            GUARD.check("COM3", "pyserial-dtr-rts-low")

    def test_refuses_with_only_one_flag(self):
        with self.assertRaises(GUARD.AttachRefused):
            GUARD.check("COM3", "b", reset_ok=True)
        with self.assertRaises(GUARD.AttachRefused):
            GUARD.check("COM3", "b", coord="T-7114")

    def test_refuses_bad_coord(self):
        for bad in ("7114", "T-", "operator", "operator:tg:", "T-7114; rm", "ok"):
            with self.assertRaisesRegex(GUARD.AttachRefused, "not a ticket id"):
                GUARD.check("COM3", "b", reset_ok=True, coord=bad)

    def test_allows_coordinated_override(self):
        for good in ("T-7114", "operator:tg:776"):
            line = GUARD.check("COM3", "b", reset_ok=True, coord=good)
            self.assertIn(f"coord={good}", line)
            self.assertIn("reset-capable", line)

    def test_registry_hit_needs_no_flags(self):
        reg = (("win32", "pyserial-dtr-rts-low", r"COM\d+"),)
        line = GUARD.check("com3", "pyserial-dtr-rts-low", platform="win32", registry=reg)
        self.assertIn("verified-no-reset", line)
        with self.assertRaises(GUARD.AttachRefused):   # other OS, other backend
            GUARD.check("COM3", "pyserial-dtr-rts-low", platform="linux", registry=reg)
        with self.assertRaises(GUARD.AttachRefused):
            GUARD.check("COM3", "linux-termios", platform="win32", registry=reg)

    def test_record_is_owner_only(self):
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "mote.log")
            GUARD.record(p, "attach COM3 backend=b path=reset-capable coord=T-7114")
            self.assertIn(b"coord=T-7114", pathlib.Path(p).read_bytes())
            if os.name == "posix":
                self.assertEqual(stat.S_IMODE(os.stat(p).st_mode), 0o600)


class FakeSerial:
    opened = 0

    def __init__(self):
        self.port = None

    def open(self):
        FakeSerial.opened += 1
        raise SystemExit("opened")   # stop before any real I/O


def fake_serial_module():
    mod = types.ModuleType("serial")
    mod.Serial = FakeSerial
    mod.SerialException = Exception
    tools = types.ModuleType("serial.tools")
    lp = types.ModuleType("serial.tools.list_ports")
    lp.comports = lambda: []
    tools.list_ports = lp
    mod.tools = tools
    return {"serial": mod, "serial.tools": tools, "serial.tools.list_ports": lp}


class MonitorGuardTests(unittest.TestCase):
    def setUp(self):
        FakeSerial.opened = 0
        self.tmp = tempfile.TemporaryDirectory()
        self.log = os.path.join(self.tmp.name, "m.log")
        with mock.patch.dict(sys.modules, fake_serial_module()):
            self.mon = load("mote_monitor")

    def tearDown(self):
        self.tmp.cleanup()

    def run_main(self, *args):
        argv = ["mote_monitor.py", "--port", "COM3", "--log", self.log, *args]
        with mock.patch.object(sys, "argv", argv), \
                mock.patch.object(self.mon.serial, "Serial", FakeSerial):
            try:
                return self.mon.main()
            except SystemExit as e:
                return str(e)

    def test_interactive_refuses_without_open(self):
        self.assertEqual(self.run_main(), 3)
        self.assertEqual(FakeSerial.opened, 0)
        self.assertFalse(os.path.exists(self.log))

    def test_one_shot_refuses_without_open(self):
        self.assertEqual(self.run_main("--cmd", "recstat"), 3)
        self.assertEqual(FakeSerial.opened, 0)

    def test_bad_coord_refuses_without_open(self):
        self.assertEqual(self.run_main("--reset-ok", "--coord", "soon"), 3)
        self.assertEqual(FakeSerial.opened, 0)

    def test_coordinated_override_logs_then_opens_once(self):
        self.assertEqual(self.run_main("--reset-ok", "--coord", "T-7114"), "opened")
        self.assertEqual(FakeSerial.opened, 1)
        self.assertIn(b"coord=T-7114", pathlib.Path(self.log).read_bytes())


class TtyReadGuardTests(unittest.TestCase):
    def setUp(self):
        self.tty = load("mote_tty_read")
        self.calls = []
        self.tmp = tempfile.TemporaryDirectory()
        self.log = os.path.join(self.tmp.name, "t.log")

    def tearDown(self):
        self.tmp.cleanup()

    def opener(self, *a):
        self.calls.append(a)
        raise SystemExit("opened")

    def test_refuses_without_open(self):
        rc = self.tty.main(["/dev/ttyACM9", ">recstat", "1", "--log", self.log],
                           opener=self.opener)
        self.assertEqual(rc, 3)
        self.assertEqual(self.calls, [])

    def test_coordinated_override_opens(self):
        with self.assertRaisesRegex(SystemExit, "opened"):
            self.tty.main(["/dev/ttyACM9", "", "1", "--log", self.log,
                           "--reset-ok", "--coord", "operator:tg:776"], opener=self.opener)
        self.assertEqual(len(self.calls), 1)
        self.assertIn(b"linux-termios", pathlib.Path(self.log).read_bytes())


if __name__ == "__main__":
    unittest.main()
