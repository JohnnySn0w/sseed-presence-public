"""ble_adscan.py -- read BLE advertisements, live. Trigger it right when you start
BLE on the badge to capture what it advertises during the discovery window.

Prints every advertiser's address, name, RSSI, advertised service UUIDs,
manufacturer data, service data, and tx power. Lines from the H01 badge (by MAC or
name) are flagged. Bounded scan + os._exit watchdog per the T-4028 BLE discipline.

Usage: python ble_adscan.py [seconds] [name_or_mac_filter]
   e.g. python ble_adscan.py 45
"""
from __future__ import annotations

import asyncio
import os
import sys
import threading
import time

sys.path.insert(0, r"C:\Users\<user>\r09lib")  # working bleak (+async_timeout)

from bleak import BleakScanner  # noqa: E402

DURATION = float(sys.argv[1]) if len(sys.argv) > 1 else 30.0
FILTER = sys.argv[2].lower() if len(sys.argv) > 2 else ""
BADGE_MARKS = ("h01", "00:00:5E:00:53:8c", "00:00:5E:00:53:4a")  # H01 + E92

_seen: dict = {}


def _is_badge(addr: str, name: str) -> bool:
    a = (addr or "").lower()
    n = (name or "").lower()
    return any(m in a or m in n for m in BADGE_MARKS)


def _fmt_adv(addr, adv) -> str:
    name = adv.local_name or ""
    uuids = ",".join(adv.service_uuids) if adv.service_uuids else "-"
    mfr = "; ".join(f"{cid:#06x}={data.hex()}" for cid, data in adv.manufacturer_data.items()) or "-"
    svc = "; ".join(f"{u}={d.hex()}" for u, d in adv.service_data.items()) or "-"
    tx = adv.tx_power if adv.tx_power is not None else "-"
    return (f"[{time.strftime('%H:%M:%S')}] {addr}  rssi={adv.rssi}  tx={tx}  name={name!r}\n"
            f"    uuids: {uuids}\n    mfr:   {mfr}\n    svc:   {svc}")


def _cb(device, adv) -> None:
    addr = device.address
    name = adv.local_name or device.name or ""
    if FILTER and FILTER not in addr.lower() and FILTER not in name.lower():
        return
    # Print a device on first sight, and again if its name/uuids/mfr change.
    key = (addr, adv.local_name, tuple(sorted(adv.service_uuids or [])),
           tuple(sorted(adv.manufacturer_data.keys())))
    if key in _seen:
        return
    _seen[key] = True
    mark = "  <<<<< BADGE" if _is_badge(addr, name) else ""
    print(_fmt_adv(addr, adv) + mark, flush=True)


async def _run() -> None:
    print(f"scanning {DURATION:.0f}s ... start BLE on the badge NOW", flush=True)
    scanner = BleakScanner(detection_callback=_cb)
    await scanner.start()
    try:
        await asyncio.sleep(DURATION)
    finally:
        try:
            await scanner.stop()
        except Exception:
            pass
    badges = [k for k in _seen if _is_badge(k[0], k[1] or "")]
    print(f"\ndone. {len(_seen)} distinct advertiser states, "
          f"{len(badges)} from the badge.", flush=True)


def main() -> None:
    def _watchdog() -> None:
        time.sleep(DURATION + 15)
        print("[watchdog] hard exit", file=sys.stderr, flush=True)
        os._exit(2)

    threading.Thread(target=_watchdog, daemon=True).start()
    try:
        asyncio.run(_run())
    except Exception as exc:
        print(f"[error] {exc}", file=sys.stderr, flush=True)
        os._exit(1)
    sys.stdout.flush()
    os._exit(0)


if __name__ == "__main__":
    main()
