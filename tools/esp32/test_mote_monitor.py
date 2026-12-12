import importlib.util
import pathlib
import unittest


MODULE_PATH = pathlib.Path(__file__).with_name("mote_monitor.py")
SPEC = importlib.util.spec_from_file_location("mote_monitor", MODULE_PATH)
MOTE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MOTE)


class FakeTime:
    def __init__(self):
        self.value = 0.0

    def monotonic(self):
        return self.value

    def sleep(self, seconds):
        self.value += seconds


class PortWaitTests(unittest.TestCase):
    def test_normalizes_windows_crlf_and_case(self):
        self.assertEqual(MOTE.port_names(["COM3\r\n", " com7 "]), {"com3", "com7"})

    def test_detects_present_and_absent_transitions(self):
        clock = FakeTime()
        samples = iter([[], ["COM3\r"], ["COM3"], []])
        current = []

        def ports():
            nonlocal current
            current = next(samples, current)
            return current

        elapsed = MOTE.wait_for_port("COM3", True, 2.0, ports, clock.monotonic, clock.sleep)
        self.assertEqual(elapsed, 0.25)
        elapsed = MOTE.wait_for_port("COM3", False, 2.0, ports, clock.monotonic, clock.sleep)
        self.assertEqual(elapsed, 0.25)

    def test_timeout_is_loud_and_bounded(self):
        clock = FakeTime()
        with self.assertRaisesRegex(TimeoutError, "COM3.*present"):
            MOTE.wait_for_port("COM3", True, 0.5, lambda: [], clock.monotonic, clock.sleep)
        self.assertLessEqual(clock.value, 0.75)


if __name__ == "__main__":
    unittest.main()
