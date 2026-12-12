#!/usr/bin/env python3
"""qix_diag.py -- BLE diagnostic for the QIX badge command channel (no firmware flash).

Purpose: the push connects cleanly (MTU 517) but EVERY command times out with no
notification back -- both 0xDA (getPictureSize) and 0xC0 (start). This tool turns that
silence into data. It:
  1. connects and enumerates every GATT service + characteristic (uuid + properties),
  2. subscribes to EVERY notify/indicate characteristic (tagging which one fires) -- the
     real response characteristic may not be FD01 (this service also exposes FD03/FD05),
  3. sends 0xDA getPictureSize on FD02, then (optionally) a second probe,
  4. logs every notification with its SOURCE characteristic + raw bytes.

If some characteristic replies, we learn the real notify char. If nothing replies anywhere,
the badge needs an init/bind before it answers (or the write char is wrong) -- next step is
the ZRun source's on-connect sequence.

Reuses the verbatim frame codec from qix_push.py (single source of truth). Bounded-BLE
discipline (T-4028): connect timeout, `async with BleakClient` dispose, hard watchdog
os._exit so nothing orphans and leaks the BT driver.
"""
from __future__ import annotations

import argparse
import os
import sys
import threading

# Laptop env: bleak + PIL live in r09lib; qix_push.py sits alongside this file. Make both
# importable without a wrapper (harmless no-op off the laptop).
for _p in (r"C:\Users\<user>\r09lib", os.path.dirname(os.path.abspath(__file__))):
    if os.path.isdir(_p) and _p not in sys.path:
        sys.path.insert(0, _p)


def arm_watchdog(seconds: float):
    t = threading.Timer(seconds, lambda: os._exit(2))  # noqa: force one-shot exit (T-4028)
    t.daemon = True
    t.start()
    return t


async def diag(address: str, *, connect_timeout: float, listen: float, mtu_chunk: int,
               also_c0: bool) -> int:
    import asyncio
    from bleak import BleakClient
    from qix_push import (build_cmd_frame, build_frame, parse_frames, _Serial,
                          OP_REQ_PICTURE_SIZE, OP_GET_PUSH_DIAL, OP_REQ_UPDATE, FD02,
                          generate_file_header, generate_image_header)

    serial = _Serial()
    events: list[tuple[str, bytes]] = []
    bufs: dict[str, bytearray] = {}

    def make_cb(uuid: str):
        b = bufs.setdefault(uuid, bytearray())

        def cb(_char, data: bytearray) -> None:
            raw = bytes(data)
            events.append((uuid, raw))
            print(f"  <<< NOTIFY [{uuid}] {raw.hex()}")
            b.extend(raw)
            for op, payload in parse_frames(b):
                print(f"      parsed frame op=0x{op:02x} payload={payload.hex()}")
        return cb

    print(f"connecting to {address} ...")
    async with BleakClient(address, timeout=connect_timeout) as client:
        print(f"connected; mtu_size={getattr(client, 'mtu_size', '?')}")

        notify_chars: list[str] = []
        write_chars: list[str] = []
        print("--- GATT enumeration ---")
        for svc in client.services:
            print(f"service {svc.uuid}")
            for ch in svc.characteristics:
                props = ",".join(ch.properties)
                print(f"  char {ch.uuid}  [{props}]")
                if "notify" in ch.properties or "indicate" in ch.properties:
                    notify_chars.append(ch.uuid)
                if "write" in ch.properties or "write-without-response" in ch.properties:
                    write_chars.append(ch.uuid)

        subscribed: list[str] = []
        for uuid in notify_chars:
            try:
                await client.start_notify(uuid, make_cb(uuid))
                subscribed.append(uuid)
            except Exception as e:  # noqa: keep probing the rest
                print(f"  subscribe {uuid} FAILED: {e!r}")
        print(f"subscribed to {len(subscribed)} notify chars: {subscribed}")
        print(f"write-capable chars: {write_chars}")

        async def wr(frame: bytes, char: str = FD02) -> None:
            for i in range(0, len(frame), mtu_chunk):
                await client.write_gatt_char(char, frame[i:i + mtu_chunk], response=True)
                await asyncio.sleep(0.005)

        print(f"\n>>> sending 0xDA getPictureSize on {FD02} ...")
        await wr(build_cmd_frame(OP_REQ_PICTURE_SIZE, b"", serial))
        await asyncio.sleep(listen)

        print(f">>> sending 0x1C getPushDialInfo (request-config) on {FD02} ...")
        await wr(build_cmd_frame(OP_GET_PUSH_DIAL, b"", serial, request=True))
        await asyncio.sleep(listen)

        if also_c0:
            # A real 0xC0 start with a tiny 8x8 dummy blob -- just to see if the UPDATE
            # channel answers 0xC1 when the COMMAND channel is silent. No data window follows.
            print(">>> sending 0xC0 start (8x8 dummy head) on FD02 ...")
            try:
                body = generate_image_header(8, 8) + b"\x00" * (8 * 8 * 2)
                head = generate_file_header(body, 5, 0)
                await wr(build_frame(OP_REQ_UPDATE, head, serial))
            except Exception as e:  # noqa
                print(f"  0xC0 probe skipped: {e!r}")
            await asyncio.sleep(listen)

        print(f"\n=== total notifications: {len(events)} ===")
        by_char: dict[str, int] = {}
        for uuid, _ in events:
            by_char[uuid] = by_char.get(uuid, 0) + 1
        for uuid, n in by_char.items():
            print(f"  {uuid}: {n} notification(s)")
        if not events:
            print("  NONE -- no characteristic replied. Badge needs an init/bind before it")
            print("  answers, or the write char is wrong. See ZRun on-connect sequence.")

        for uuid in subscribed:
            try:
                await client.stop_notify(uuid)
            except Exception:
                pass
    return 0 if events else 1


def main() -> int:
    ap = argparse.ArgumentParser(description="QIX badge command-channel diagnostic (no flash).")
    ap.add_argument("--address", required=True, help="badge BLE MAC (H01 00:00:5E:00:53:8C)")
    ap.add_argument("--connect-timeout", type=float, default=25.0)
    ap.add_argument("--listen", type=float, default=8.0, help="seconds to wait for notifications after each probe")
    ap.add_argument("--mtu-chunk", type=int, default=180)
    ap.add_argument("--also-c0", action="store_true", help="also send a dummy 0xC0 start to test the update channel")
    ap.add_argument("--watchdog", type=float, default=120.0, help="hard process kill after N seconds (T-4028)")
    a = ap.parse_args()

    print("=" * 70)
    print("QIX DIAGNOSTIC -- read-only enumeration + subscribe-all + 0xDA/0x1C probe.")
    print("Preconditions: badge awake + broadcasting, phone Bluetooth OFF, one client only.")
    print("=" * 70)

    import asyncio
    arm_watchdog(a.watchdog)
    try:
        rc = asyncio.run(diag(a.address, connect_timeout=a.connect_timeout, listen=a.listen,
                              mtu_chunk=a.mtu_chunk, also_c0=a.also_c0))
    except Exception as e:  # noqa: surface + guaranteed exit
        print(f"diag failed: {e!r}", file=sys.stderr)
        os._exit(1)
    os._exit(rc)


if __name__ == "__main__":
    sys.exit(main())
