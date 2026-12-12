#!/usr/bin/env python3
"""r09_a1_egress_check.py -- T-3973 PRE-FLASH validation of the option-2 premise.

The option-2 CFW patch emits a1-06 by riding the a1-01 send in the realtime-HR handler
(SEND_FN 0x82c8ac). That only reaches BLE if the firmware's A1 channel actually egresses to a
BLE notify characteristic. In every prior test we saw ZERO 0xa1-prefixed frames (only 0x69/0x9e/
0x73) on UART-TX 6e400003 + serial de5bf729 -- but we never subscribed to EVERY notify char.

This tool: connect -> enumerate + subscribe to ALL notify/indicate characteristics -> start
realtime HR (cmd 105 type 1) + keepalive -> log every frame with its source char, flag any 0xa1.
If ANY 0xa1 (a1-01/02/03/05) appears anywhere -> A1 egresses to BLE -> option 2 is viable.
If NONE -> SEND_FN does NOT reach BLE -> the whole CFW/SEND_FN premise is wrong (deeper RE needed).

Needs realtime HR active (unworn is fine: FUN_00826aaa sends a1-01 each cycle regardless of HR lock).
Bounded + one-shot (T-4028): async-with client, os._exit watchdog. Read + benign vendor cmds only.
"""
import argparse, asyncio, os, sys, threading, time
from datetime import datetime

UART_WR = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"
CMD_START_REAL_TIME, RT_HR, RT_START = 105, 1, 1
CMD_KEEPALIVE, KEEP_BYTE = 0x1E, 0x33


def uart_cmd(*payload):
    pkt = bytearray(16)
    for i, b in enumerate(payload):
        pkt[i] = b & 0xFF
    pkt[15] = sum(pkt[:15]) & 0xFF
    return bytes(pkt)


def log(m):
    print(f"{datetime.now():%H:%M:%S} {m}", flush=True)


async def run(addr, seconds):
    from bleak import BleakClient
    per_char = {}          # char_uuid -> {byte0: count}
    a1_hits = []           # (char, hex) for any 0xa1 frame
    subscribed = []

    def mk(uuid):
        def h(_c, data):
            d = bytes(data)
            b0 = d[0] if d else -1
            per_char.setdefault(uuid, {})
            per_char[uuid][b0] = per_char[uuid].get(b0, 0) + 1
            if d and d[0] == 0xA1:
                a1_hits.append((uuid, d.hex()))
                if len(a1_hits) <= 20:
                    log(f"  *** A1 frame on {uuid[-4:]}: {d.hex()}")
        return h

    log(f"connecting {addr} ...")
    async with BleakClient(addr, timeout=20.0) as c:
        log(f"connected={c.is_connected}")
        # enumerate + subscribe to EVERY notify/indicate characteristic
        for svc in c.services:
            for ch in svc.characteristics:
                props = ch.properties
                if "notify" in props or "indicate" in props:
                    try:
                        await c.start_notify(ch, mk(ch.uuid))
                        subscribed.append(ch.uuid)
                    except Exception as e:
                        log(f"  sub fail {ch.uuid[-4:]}: {e}")
        log(f"subscribed to {len(subscribed)} notify chars: {[u[-4:] for u in subscribed]}")

        await c.write_gatt_char(UART_WR, uart_cmd(CMD_START_REAL_TIME, RT_HR, RT_START), response=False)
        log("started realtime HR (cmd 105,[1,1])")
        t_end = time.monotonic() + seconds
        last = 0.0
        while time.monotonic() < t_end and c.is_connected:
            if time.monotonic() - last >= 15:
                try:
                    await c.write_gatt_char(UART_WR, uart_cmd(CMD_KEEPALIVE, KEEP_BYTE), response=False)
                except Exception as e:
                    log(f"keepalive err: {e}")
                last = time.monotonic()
            await asyncio.sleep(2.0)
        try:
            await c.write_gatt_char(UART_WR, uart_cmd(106), response=False)  # stop HR
        except Exception:
            pass
        for u in subscribed:
            try: await c.stop_notify(u)
            except Exception: pass

    log("=== RESULT ===")
    log(f"A1 (0xa1) frames seen: {len(a1_hits)}   ({'*** A1 EGRESSES TO BLE -> option 2 viable ***' if a1_hits else 'NONE -> SEND_FN does NOT reach BLE; option-2 premise WRONG'})")
    for u, h in a1_hits[:20]:
        log(f"  A1 {u[-4:]}: {h}")
    log("per-char byte0 histogram:")
    for u, hist in per_char.items():
        log(f"  {u}: { {hex(k): v for k, v in hist.items()} }")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--address", default="00:00:5E:00:53:02")
    ap.add_argument("--seconds", type=float, default=45.0)
    a = ap.parse_args()
    deadline = a.seconds + 70.0
    def _wd():
        time.sleep(deadline); log(f"WATCHDOG hard-exit {deadline:.0f}s"); os._exit(2)
    threading.Thread(target=_wd, daemon=True).start()
    try:
        asyncio.run(run(a.address, a.seconds))
    except Exception as e:
        log(f"FATAL: {e!r}"); os._exit(1)
    os._exit(0)


if __name__ == "__main__":
    main()
