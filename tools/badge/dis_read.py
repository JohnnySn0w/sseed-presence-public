"""Read the Device Information Service + battery from a BLE device (read-only).
Usage: py dis_read.py <MAC>
Reads static identity strings only; writes nothing."""
import asyncio
import sys
from bleak import BleakClient

MAC = sys.argv[1]
DIS = {
    "00002a29-0000-1000-8000-00805f9b34fb": "Manufacturer",
    "00002a24-0000-1000-8000-00805f9b34fb": "Model Number",
    "00002a25-0000-1000-8000-00805f9b34fb": "Serial Number",
    "00002a26-0000-1000-8000-00805f9b34fb": "Firmware Rev",
    "00002a27-0000-1000-8000-00805f9b34fb": "Hardware Rev",
    "00002a28-0000-1000-8000-00805f9b34fb": "Software Rev",
    "00002a23-0000-1000-8000-00805f9b34fb": "System ID",
    "00002a2a-0000-1000-8000-00805f9b34fb": "IEEE RegCert",
    "00002a50-0000-1000-8000-00805f9b34fb": "PnP ID",
}
BATT = "00002a19-0000-1000-8000-00805f9b34fb"


async def main():
    print(f"Reading identity from {MAC} (read-only)...", flush=True)
    async with BleakClient(MAC, timeout=20.0) as c:
        for uuid, label in DIS.items():
            try:
                val = await c.read_gatt_char(uuid)
                try:
                    s = val.decode("utf-8").strip("\x00")
                    if not s.isprintable():
                        s = val.hex()
                except Exception:
                    s = val.hex()
                print(f"  {label:14} {s!r}", flush=True)
            except Exception as e:
                print(f"  {label:14} (n/a: {type(e).__name__})", flush=True)
        try:
            b = await c.read_gatt_char(BATT)
            print(f"  {'Battery %':14} {int(b[0]) if b else '?'}", flush=True)
        except Exception as e:
            print(f"  {'Battery %':14} (n/a: {type(e).__name__})", flush=True)
    print("Disconnected.", flush=True)


asyncio.run(main())
