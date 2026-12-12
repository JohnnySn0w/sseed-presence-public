"""Static guard (T-4574): every explicit BLE scan must be wall-clock bounded.

An unbounded bleak/WinRT BleakScanner.discover() / find_device_by_address() hung for ~8 hours on
The operator's laptop and leaked the Bluetooth driver's nonpaged pool to ~8 GB (T-4028). The rule: such a
call must sit inside asyncio.wait_for (same line or the two lines before it). Prefer the disposed
pattern (async with BleakScanner() ...) used by r09_laptop_poller.py and probe.py.

No Bluetooth, bleak or network needed: this only reads the repo's Python sources.
"""

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CALL = re.compile(r"BleakScanner\.discover\(|\.find_device_by_address\(")


def unbounded_calls(root=ROOT):
    hits = []
    for path in sorted(root.rglob("*.py")):
        if ".git" in path.parts or path.name == Path(__file__).name:
            continue
        lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
        for i, line in enumerate(lines):
            if not CALL.search(line) or line.lstrip().startswith("#"):
                continue
            window = "\n".join(lines[max(0, i - 2):i + 1])
            if "wait_for(" not in window:
                hits.append(f"{path.relative_to(root)}:{i + 1}: {line.strip()}")
    return hits


class BoundedScanTests(unittest.TestCase):
    def test_no_unbounded_ble_scans(self):
        hits = unbounded_calls()
        self.assertEqual(hits, [], "unbounded BLE scan (wrap in asyncio.wait_for, T-4028/T-4574):\n"
                         + "\n".join(hits))

    def test_guard_catches_a_bare_call(self):
        bare = "devs = await BleakScanner.discover(timeout=8)"
        bounded = "devs = await asyncio.wait_for(BleakScanner.discover(timeout=8), timeout=13)"
        self.assertTrue(CALL.search(bare))
        self.assertIn("wait_for(", bounded)


class ProbeTimeoutTests(unittest.TestCase):
    """probe.py's address lookup must give up on time even if the scanner never sees the target."""

    def test_find_gives_up_and_disposes(self):
        import asyncio, sys, types
        from types import SimpleNamespace
        state = {"exited": False}

        class SilentScanner:  # advertises nothing, forever: the T-4028 hang shape
            async def __aenter__(self):
                return self

            async def __aexit__(self, *exc):
                state["exited"] = True

            async def advertisement_data(self):
                while True:
                    await asyncio.sleep(3600)
                    yield None

        fake = types.ModuleType("bleak")
        fake.BleakScanner, fake.BleakClient = SilentScanner, object
        saved = sys.modules.get("bleak")
        sys.modules["bleak"] = fake
        sys.path.insert(0, str(Path(__file__).parent))
        try:
            import importlib
            probe = importlib.import_module("probe")
            importlib.reload(probe)
            args = SimpleNamespace(address="00:00:5E:00:53:FF", name=None, timeout=0.2)
            with self.assertRaisesRegex(RuntimeError, "not advertising"):
                asyncio.run(asyncio.wait_for(probe.probe(args), timeout=5))
            self.assertTrue(state["exited"], "scanner was not disposed on timeout")
        finally:
            sys.path.pop(0)
            sys.modules.pop("probe", None)
            if saved is None:
                sys.modules.pop("bleak", None)
            else:
                sys.modules["bleak"] = saved


if __name__ == "__main__":
    unittest.main()
