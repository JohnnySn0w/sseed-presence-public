#!/usr/bin/env python3
"""r09_raw_probe.py -- T-3973 probe for a RAW-PPG route the QRing app never uses.

Over ONE connection (UART cmds are 16B, byte15 = sum(bytes[0..14]) & 0xFF):
  - enable notify on UART TX (6e400003) + serial-port notify (de5bf729)
  - FORCE + CONFIRM encryption: read a HID (0x1812) characteristic (encryption-required)
  - query cmd 60 DEVICE_FUNCTION_SUPPORT (what the ring claims to support)
  - wake optical: cmd 105 realtime HR  [105, 1, 0]  (getSimpleReq(1))
  - ECG start (uncalled in app): [105, 16, 1]  (StartHeartRateReq.getEcgReqStartAndStop true)
  - experimental cmd 108 HEALTH_ECG_START (payload unknown -> guess [108,1] then [108,1,1])
  - keepalive cmd 30 (0x1e) payload 0x33
Log EVERY notify frame; decode/count: a1-06 (CFW raw), cmd 110 (0x6e PpgDataRspCmd rate+ppgValue),
cmd 109 (0x6d ECG data), cmd 115 (0x73 device-notify), cmd 105 (0x69) responses.

Bounded + one-shot (T-4028): async-with client, os._exit watchdog. Diagnostic; benign vendor cmds + reads.
"""
import argparse, asyncio, os, sys, threading, time
from datetime import datetime

UART_WR  = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"
UART_TX  = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"
SPP_NOTIFY = "de5bf729-d711-4e47-af26-65e3012a5dc7"
HID_SVC  = "00001812-0000-1000-8000-00805f9b34fb"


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
    counts = {}
    distinct = {}
    highlights = []

    def note(tag, d):
        b0 = d[0] if d else -1
        counts[b0] = counts.get(b0, 0) + 1
        s = distinct.setdefault(b0, set())
        if len(s) < 20:
            s.add(d.hex())
        # decode interesting types
        if len(d) >= 2 and d[0] == 0xA1 and d[1] == 0x06:
            highlights.append(("A1-06 CFW-raw", d.hex()))
        elif d and d[0] == 0x6E:   # 110 PPG_DATA -> PpgDataRspCmd: rate=b[1], ppgValue=int(b[2:])
            rate = d[1] if len(d) > 1 else None
            ppg = int.from_bytes(d[2:6], "little", signed=False) if len(d) >= 6 else None
            highlights.append((f"CMD110 PPG rate={rate} ppg={ppg}", d.hex()))
        elif d and d[0] == 0x6D:   # 109 ECG_DATA
            highlights.append(("CMD109 ECG", d.hex()))
        elif d and d[0] == 0x73:   # 115 DEVICE_NOTIFY
            highlights.append(("CMD115 devnotify", d.hex()))

    def uart_h(_c, data): note("uart", bytes(data))
    def spp_h(_c, data): note("spp", bytes(data))

    log(f"connecting {addr} ...")
    async with BleakClient(addr, timeout=20.0) as c:
        log(f"connected={c.is_connected}")
        await c.start_notify(UART_TX, uart_h)
        try:
            await c.start_notify(SPP_NOTIFY, spp_h)
        except Exception as e:
            log(f"spp notify skip: {e}")

        # force + confirm encryption via a HID (encryption-required) char read
        enc = "unknown"
        try:
            svcs = c.services
            hid = svcs.get_service(HID_SVC)
            if hid:
                for ch in hid.characteristics:
                    if "read" in ch.properties:
                        try:
                            v = await c.read_gatt_char(ch)
                            enc = f"encrypted-read OK ({ch.uuid}={bytes(v).hex()[:16]})"
                            break
                        except Exception as e:
                            enc = f"HID read failed: {e!r}"
            else:
                enc = "no HID(0x1812) service"
        except Exception as e:
            enc = f"enc-probe err: {e!r}"
        log(f"ENCRYPTION probe: {enc}")

        async def w(*p, label=""):
            try:
                await c.write_gatt_char(UART_WR, uart_cmd(*p), response=False)
                log(f"sent {label}: {uart_cmd(*p).hex()}")
            except Exception as e:
                log(f"send {label} err: {e}")
            await asyncio.sleep(1.2)

        await w(60, label="cmd60 device-support")
        await w(105, 1, 0, label="cmd105 HR realtime")
        await asyncio.sleep(3)
        await w(105, 16, 1, label="cmd105 ECG-start [16,1]")
        await w(108, 1, label="cmd108 HEALTH_ECG_START [1]")
        await w(108, 1, 1, label="cmd108 [1,1]")

        t_end = time.monotonic() + seconds
        last = 0.0
        while time.monotonic() < t_end and c.is_connected:
            if time.monotonic() - last >= 15:
                await w(30, 0x33, label="keepalive")
                last = time.monotonic()
            await asyncio.sleep(2.0)

        # stop ecg + hr
        await w(105, 16, 4, label="cmd105 ECG-stop")
        await w(106, label="cmd106 stop-HR")
        for ch in (UART_TX, SPP_NOTIFY):
            try: await c.stop_notify(ch)
            except Exception: pass

    log("=== RESULT ===")
    log(f"frame byte0 counts: { {hex(k): v for k, v in counts.items()} }")
    log(f"a1-06 seen: {sum(1 for t,_ in highlights if t.startswith('A1-06'))}  "
        f"cmd110 seen: {sum(1 for t,_ in highlights if t.startswith('CMD110'))}  "
        f"cmd109: {sum(1 for t,_ in highlights if t.startswith('CMD109'))}  "
        f"cmd115: {sum(1 for t,_ in highlights if t.startswith('CMD115'))}")
    for t, h in highlights[:40]:
        log(f"  HL {t}: {h}")
    for b0, s in distinct.items():
        log(f"  distinct {hex(b0)} ({len(s)}): {sorted(s)[:8]}")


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
