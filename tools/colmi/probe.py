"""Discover BLE devices or inspect one explicit target without GATT writes."""

import argparse
import asyncio
import json
import os
import sys
import threading
import time
from datetime import datetime, timezone
from pathlib import Path

from bleak import BleakClient, BleakScanner


def uuid16(value):
    return f"0000{value}-0000-1000-8000-00805f9b34fb"


IDENTITY = {uuid16(code): name for code, name in {
    "2a24": "model", "2a26": "firmware", "2a27": "hardware",
    "2a28": "software", "2a29": "manufacturer",
}.items()}


def _install_hard_watchdog(seconds):
    """Force-exit after `seconds` no matter what. A WinRT scan that hangs past every asyncio
    timeout would otherwise pin the BT adapter and leak the driver's nonpaged pool (T-4028)."""
    def _kill():
        time.sleep(seconds)
        print("BLE probe: hard watchdog fired, exiting", file=sys.stderr, flush=True)
        os._exit(2)
    threading.Thread(target=_kill, daemon=True).start()


async def _scan(seconds):
    """Bounded by the caller's wait_for and always disposed by async-with; never bare discover()."""
    async with BleakScanner() as scanner:
        await asyncio.sleep(seconds)
        return dict(scanner.discovered_devices_and_advertisement_data)


async def _find(address):
    """Return the advertising device with this address; the caller bounds it with wait_for."""
    target = address.replace(":", "").upper()
    async with BleakScanner() as scanner:
        async for device, _adv in scanner.advertisement_data():
            if device.address.replace(":", "").upper() == target:
                return device
    return None


async def probe(args):
    report = {"captured_at": datetime.now(timezone.utc).isoformat()}
    if not args.address:
        found = await asyncio.wait_for(_scan(args.timeout), timeout=args.timeout + 5)
        report["devices"] = [
            {"address": device.address, "name": adv.local_name or device.name,
             "rssi": adv.rssi, "service_uuids": adv.service_uuids}
            for device, adv in found.values()
            if not args.name or args.name.casefold() in
            (adv.local_name or device.name or "").casefold()
        ]
        return report

    try:
        device = await asyncio.wait_for(_find(args.address), timeout=args.timeout)
    except asyncio.TimeoutError:
        device = None
    if device is None:
        raise RuntimeError("Target not advertising. Wake the ring and close Q Ring, then retry.")
    report.update(address=device.address, name=device.name, services=[])
    async with BleakClient(device, timeout=args.timeout) as client:
        for service in client.services:
            entry = {"uuid": service.uuid, "characteristics": []}
            for char in service.characteristics:
                item = {"uuid": char.uuid, "handle": char.handle,
                        "properties": list(char.properties)}
                # Read only standard identification fields, never vendor commands.
                if (service.uuid == uuid16("180a") and char.uuid in IDENTITY
                        and "read" in char.properties):
                    item["field"] = IDENTITY[char.uuid]
                    try:
                        value = await asyncio.wait_for(client.read_gatt_char(char), args.timeout)
                        item["value"] = bytes(value).decode("utf-8", errors="replace").rstrip("\0")
                        item["hex"] = bytes(value).hex()
                    except Exception as exc:
                        item["read_error"] = str(exc)
                entry["characteristics"].append(item)
            report["services"].append(entry)
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--address", help="Explicit BLE address to connect to; otherwise scan only")
    parser.add_argument("--name", help="Case-insensitive name filter for scan output")
    parser.add_argument("--timeout", type=float, default=15)
    parser.add_argument("--output", type=Path, help="Save JSON locally (use ignored scratch/)")
    args = parser.parse_args()
    if not 0 < args.timeout <= 120:
        parser.error("--timeout must be greater than zero and at most 120 seconds")
    if args.address and args.name:
        parser.error("Use --address or --name, not both")
    # Scan + connect + up to five identity reads, each bounded by --timeout, plus margin.
    _install_hard_watchdog(8 * args.timeout + 30)
    try:
        result = json.dumps(asyncio.run(probe(args)), indent=2)
        if args.output:
            args.output.parent.mkdir(parents=True, exist_ok=True)
            args.output.write_text(result + "\n", encoding="utf-8")
        print(result)
    except Exception as exc:
        print(f"BLE probe failed: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
