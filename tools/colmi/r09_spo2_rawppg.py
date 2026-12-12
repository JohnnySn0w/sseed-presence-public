#!/usr/bin/env python3
"""r09_spo2_rawppg.py -- T-3973 decisive test: fire a1-06 raw PPG via SpO2/SPOT mode.

Firmware RE (2026-09-26) showed the CFW a1-06 hook (FUN_00835bd6 raw-read tick) runs ONLY on the
SpO2/spot-measurement path (FUN_00833de0), NOT during realtime HR. The conn-state 0x02 "gate" is
just GAP-CONNECTED and is already open. So: start a SpO2 (and health-check) SPOT measurement over
the flashed CFW and the a1-06 emit should fire (regs 5/6 raw optical). No new firmware patch.

UART cmd 105 (StartHeartRateReq {type, sub}, sub=0 if type<3 else BCD(25)=0x25):
  SpO2 spot   = [105, 3, 0x25]   (TYPE_BLOODOXYGEN)
  one-key/HC  = [105, 5, 0x25]   (TYPE_HEALTHCHECK)
a1-06 = a1 06 <rawA u16 LE> <rawB u16 LE> 00.. <cksum=sum[0..14]&0xff>, egresses on UART TX 6e400003.

Bounded + one-shot (T-4028): async-with client, os._exit watchdog. Benign vendor cmds + reads only.
"""
import argparse, asyncio, os, sys, threading, time
from datetime import datetime

UART_WR = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"
UART_TX = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"
SPP_NOTIFY = "de5bf729-d711-4e47-af26-65e3012a5dc7"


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
    a106 = []
    a1_sub = {}
    other = {}

    def note(_c, data):
        d = bytes(data)
        if len(d) >= 16 and d[0] == 0xA1 and d[1] == 0x06 and d[15] == (sum(d[:15]) & 0xFF):
            rawA = d[2] | (d[3] << 8); rawB = d[4] | (d[5] << 8)
            a106.append((rawA, rawB))
            if len(a106) <= 12:
                log(f"  *** a1-06 #{len(a106)}: rawA={rawA} rawB={rawB}  ({d.hex()})")
        elif d and d[0] == 0xA1 and len(d) > 1:
            a1_sub[d[1]] = a1_sub.get(d[1], 0) + 1
        elif d:
            other[d[0]] = other.get(d[0], 0) + 1

    log(f"connecting {addr} ...")
    async with BleakClient(addr, timeout=20.0) as c:
        log(f"connected={c.is_connected}")
        await c.start_notify(UART_TX, note)
        try:
            await c.start_notify(SPP_NOTIFY, note)
        except Exception as e:
            log(f"spp notify skip: {e}")

        async def w(*p, label=""):
            try:
                await c.write_gatt_char(UART_WR, uart_cmd(*p), response=False)
                log(f"sent {label}: {uart_cmd(*p).hex()}")
            except Exception as e:
                log(f"send {label} err: {e}")

        await w(105, 3, 0x25, label="SpO2 spot [105,3,0x25]")
        # let the SpO2 spot measurement run; check a1-06 mid-way
        half = seconds * 0.55
        t0 = time.monotonic()
        while time.monotonic() - t0 < half and c.is_connected:
            await asyncio.sleep(2.0)
        log(f"[t={time.monotonic()-t0:.0f}s] a1-06 so far: {len(a106)}")
        # second trigger: one-key health check
        await w(105, 5, 0x25, label="health-check [105,5,0x25]")
        while time.monotonic() - t0 < seconds and c.is_connected:
            await asyncio.sleep(2.0)

        await w(105, 3, 0x04, label="SpO2 stop [105,3,4]")
        for ch in (UART_TX, SPP_NOTIFY):
            try: await c.stop_notify(ch)
            except Exception: pass

    log("=== RESULT ===")
    log(f"a1-06 raw-PPG frames: {len(a106)}   ({'*** RAW PPG FLOWING ***' if a106 else 'still 0'})")
    if a106:
        As = [x[0] for x in a106]; Bs = [x[1] for x in a106]
        log(f"rawA: n={len(As)} min={min(As)} max={max(As)}  rawB: min={min(Bs)} max={max(Bs)}")
        log(f"first 15: {a106[:15]}")
    log(f"other a1-XX subtypes: { {hex(k): v for k, v in a1_sub.items()} }")
    log(f"other byte0: { {hex(k): v for k, v in other.items()} }")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--address", default="00:00:5E:00:53:02")
    ap.add_argument("--seconds", type=float, default=50.0)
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
