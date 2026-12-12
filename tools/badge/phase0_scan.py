"""Phase 0 BLE discovery for the SSEED badge-hacking arc.
Runs on Windows via native bleak. Usage: py phase0_scan.py [seconds]
Lists every advertising BLE device with RSSI, address (MAC), name, service UUIDs.
Read-only: scans only, connects to nothing."""
import asyncio
import sys

try:
    from importlib.metadata import version
    print("bleak version:", version("bleak"), flush=True)
except Exception as e:
    print("bleak version: (unknown)", e, flush=True)

from bleak import BleakScanner

DUR = float(sys.argv[1]) if len(sys.argv) > 1 else 12.0


async def main():
    print(f"Scanning {DUR:.0f}s (read-only)...", flush=True)
    items = []
    # T-4029: hard wall-clock ceiling past bleak's internal timeout -- discover() can hang
    # past it on WinRT and leak the BT driver's nonpaged pool (the T-4028 near-brick). The
    # TypeError fallback (older bleak with no return_adv) is preserved; a real hang surfaces
    # as a loud TimeoutError instead of pinning the adapter.
    try:
        found = await asyncio.wait_for(
            BleakScanner.discover(timeout=DUR, return_adv=True), timeout=DUR + 5)
        for addr, (dev, adv) in found.items():
            name = dev.name or adv.local_name or ""
            items.append((adv.rssi, addr, name, list(adv.service_uuids)))
    except TypeError:
        devs = await asyncio.wait_for(BleakScanner.discover(timeout=DUR), timeout=DUR + 5)
        for d in devs:
            items.append((getattr(d, "rssi", None), d.address, d.name or "", []))
    items.sort(key=lambda r: (r[0] is None, -(r[0] or -999)))
    print(f"Found {len(items)} device(s):", flush=True)
    for rssi, addr, name, svcs in items:
        rssi_s = f"{rssi:>5}" if rssi is not None else "  n/a"
        print(f"  {rssi_s} dBm  {addr}  name={name!r}  svcs={svcs}", flush=True)


asyncio.run(main())
