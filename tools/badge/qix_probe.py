#!/usr/bin/env python3
"""qix_probe.py -- bind, then capture RAW responses to the size/slot queries (no push, no flash).

After the on-connect BIND (0x60) gate, dump every notification (tagged by source characteristic)
for a battery of queries, to resolve the error-08 dial-write rejection:
  - 0xDA getPictureSize (FD02)      -> album/dial/map/preview dims + any slot bitmask
  - 0xC6 badge_info (FD02)          -> screen + picture size (response opcode 0xC7)
  - 0x1A getCustomThemeData on FD02 AND on FD03 -> supportCustom (the free-slot bitmask)
  - 0x1C getPushDialInfo (FD03)
Bounded-BLE (T-4028): connect timeout, async-with dispose, hard watchdog os._exit.
"""
from __future__ import annotations

import argparse
import os
import sys
import threading

for _p in (r"C:\Users\<user>\r09lib", os.path.dirname(os.path.abspath(__file__))):
    if os.path.isdir(_p) and _p not in sys.path:
        sys.path.insert(0, _p)


def arm_watchdog(seconds: float):
    t = threading.Timer(seconds, lambda: os._exit(2))  # noqa: T-4028 one-shot exit
    t.daemon = True
    t.start()
    return t


async def probe(address: str, *, connect_timeout: float, listen: float) -> int:
    import asyncio
    import time as _time
    from bleak import BleakClient
    from qix_push import (build_cmd_frame, build_bind_payload, _Serial, FD01, FD02, FD03,
                          OP_REQ_BIND, OP_REQ_PICTURE_SIZE, OP_REQ_BADGE_INFO,
                          OP_GET_CUSTOM_THEME, OP_GET_PUSH_DIAL)

    serial = _Serial()
    events: list[tuple[str, bytes]] = []

    def make_cb(uuid: str):
        def cb(_c, data: bytearray) -> None:
            events.append((uuid[:8], bytes(data)))
            print(f"  <<< [{uuid[4:8]}] {bytes(data).hex()}")
        return cb

    print(f"connecting to {address} ...")
    async with BleakClient(address, timeout=connect_timeout) as client:
        print(f"connected; mtu_size={getattr(client, 'mtu_size', '?')}")
        await client.start_notify(FD01, make_cb(FD01))
        await client.start_notify(FD03, make_cb(FD03))

        async def wr(frame: bytes, char: str) -> None:
            for i in range(0, len(frame), 180):
                await client.write_gatt_char(char, frame[i:i + 180], response=True)
                await asyncio.sleep(0.005)

        async def step(name: str, frame: bytes, char: str) -> None:
            print(f"\n>>> {name} on {char[4:8]}  frame={frame.hex()}")
            await wr(frame, char)
            await asyncio.sleep(listen)

        # BIND gate first
        await asyncio.sleep(1.6)
        await step("BIND 0x60", build_cmd_frame(OP_REQ_BIND,
                   build_bind_payload(int(_time.time()) & 0xFFFFFFFFFFFF), serial), FD02)
        # size/slot battery
        await step("0xDA getPictureSize", build_cmd_frame(OP_REQ_PICTURE_SIZE, b"", serial), FD02)
        await step("0xC6 badge_info", build_cmd_frame(OP_REQ_BADGE_INFO, bytes((1,)), serial), FD02)
        await step("0x1A getCustomTheme (plain,FD02)", build_cmd_frame(OP_GET_CUSTOM_THEME, b"", serial), FD02)
        await step("0x1A getCustomTheme (req,FD02)", build_cmd_frame(OP_GET_CUSTOM_THEME, b"", serial, request=True), FD02)
        await step("0x1A getCustomTheme (req,FD03)", build_cmd_frame(OP_GET_CUSTOM_THEME, b"", serial, request=True), FD03)
        await step("0x1C getPushDialInfo (req,FD03)", build_cmd_frame(OP_GET_PUSH_DIAL, b"", serial, request=True), FD03)

        print(f"\n=== {len(events)} notifications ===")
        for uuid, data in events:
            print(f"  [{uuid}] {data.hex()}")
        for _ch in (FD01, FD03):
            try:
                await client.stop_notify(_ch)
            except Exception:
                pass
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="QIX bind+query raw probe (no push, no flash).")
    ap.add_argument("--address", required=True)
    ap.add_argument("--connect-timeout", type=float, default=25.0)
    ap.add_argument("--listen", type=float, default=3.5)
    ap.add_argument("--watchdog", type=float, default=120.0)
    a = ap.parse_args()
    print("=" * 70)
    print("QIX PROBE -- bind + raw query capture (read-only; no display write).")
    print("=" * 70)
    import asyncio
    arm_watchdog(a.watchdog)
    try:
        rc = asyncio.run(probe(a.address, connect_timeout=a.connect_timeout, listen=a.listen))
    except Exception as e:  # noqa
        print(f"probe failed: {e!r}", file=sys.stderr)
        os._exit(1)
    os._exit(rc)


if __name__ == "__main__":
    sys.exit(main())
