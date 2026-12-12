#!/usr/bin/env python3
"""r09_ecg_measure.py -- trigger the R09 NATIVE single-measure ECG/PPG (T-3973).

Reverse-engineered from the QRing app (com.app.cq.ring, Oudmon SDK LargeDataHandler):
the raw waveform is a stock capability, NOT the CFW a1-06 emit. It rides the SEPARATE
serial-port BLE service (de5bf728), not the UART. Protocol:

  transport (BleConsumer): frame = BC | opcode | len(LE16) | CRC16-Modbus(payload)(LE16) | payload
    written raw (no per-chunk header) to SPP_WRITE de5bf72a in <=mPackageLength(20) slices;
    responses arrive the same way on SPP_NOTIFY de5bf729 and are reassembled by BC/len.
  start:  addHeader(120, [1, 0, i_lo, i_hi])   (stopFlag=0)     i=32 in the app
  stop:   addHeader(120, [1, 1, i_lo, i_hi])
  response frame body (offset 6): [6]=measureType [7]=status [8]=heartRate [9]=dataWidth
    [10:12]=dataLen(LE16) [12:12+dataLen]=samples (LE signed; 2 bytes if width==1, 4 if width==2)
  status flags seen in app: NOT_WORN / NOT_CALIBRATED / CHARGING / ok.

Bounded + one-shot (T-4028 discipline): async-with client, bounded window, os._exit watchdog.
"""
import argparse, asyncio, os, sys, threading, time
from datetime import datetime

SPP_NOTIFY = "de5bf729-d711-4e47-af26-65e3012a5dc7"   # serial-port notify (ring -> app)
SPP_WRITE  = "de5bf72a-d711-4e47-af26-65e3012a5dc7"   # serial-port write  (app -> ring)
UART_TX    = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"   # UART notify (backup visibility)
OP_SINGLE_ECG = 120


def crc16_modbus(data):
    if not data:
        return 0xFFFF
    crc = 0xFFFF
    for b in data:
        crc ^= b & 0xFF
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if (crc & 1) else crc >> 1
    return crc & 0xFFFF


def add_header(op, payload):
    if not payload:
        return bytes([0xBC, op & 0xFF, 0, 0, 0xFF, 0xFF])
    ln = len(payload)
    c = crc16_modbus(payload)
    return bytes([0xBC, op & 0xFF, ln & 0xFF, (ln >> 8) & 0xFF, c & 0xFF, (c >> 8) & 0xFF]) + bytes(payload)


def build_payload(stop, i):
    return bytes([1, 1 if stop else 0, i & 0xFF, (i >> 8) & 0xFF])


def log(m):
    print(f"{datetime.now():%H:%M:%S} {m}", flush=True)


def parse_frame(fr):
    if len(fr) < 12:
        return None
    width = fr[9]
    dlen = fr[10] | (fr[11] << 8)
    raw = fr[12:12 + dlen]
    ssz = 2 if width == 1 else 4 if width == 2 else 0
    samples = []
    if ssz and len(raw) % ssz == 0:
        for k in range(0, len(raw), ssz):
            samples.append(int.from_bytes(raw[k:k + ssz], "little", signed=True))
    return dict(op=fr[1], mtype=fr[6], status=fr[7], hr=fr[8], width=width,
                dlen=dlen, nsamp=len(samples), samples=samples)


async def run(addr, seconds, i):
    from bleak import BleakClient
    buf = bytearray()
    frames = []
    all_samples = []
    raw_spp = []
    raw_uart = []

    def spp_handler(_char, data):
        d = bytes(data)
        raw_spp.append(d.hex())
        buf.extend(d)
        # reassemble BC-framed packets
        while True:
            while len(buf) >= 1 and buf[0] != 0xBC:
                del buf[0]            # resync to frame start
            if len(buf) < 6:
                break
            ln = buf[2] | (buf[3] << 8)
            if ln == 0 and buf[4] == 0xFF and buf[5] == 0xFF:
                frames.append(bytes(buf[:6])); del buf[:6]; continue
            total = 6 + ln
            if len(buf) < total:
                break
            fr = bytes(buf[:total]); del buf[:total]
            frames.append(fr)
            p = parse_frame(fr)
            if p and p["op"] == OP_SINGLE_ECG:
                all_samples.extend(p["samples"])
                if len([f for f in frames]) <= 8 or p["nsamp"]:
                    log(f"  ECG frame: type={p['mtype']} status={p['status']} hr={p['hr']} "
                        f"width={p['width']} dlen={p['dlen']} nsamp={p['nsamp']} first={p['samples'][:8]}")

    def uart_handler(_char, data):
        raw_uart.append(bytes(data).hex())

    log(f"connecting {addr} ...")
    async with BleakClient(addr, timeout=20.0) as c:
        log(f"connected={c.is_connected}")
        await c.start_notify(SPP_NOTIFY, spp_handler)
        try:
            await c.start_notify(UART_TX, uart_handler)
        except Exception as e:
            log(f"UART notify skip: {e}")
        start = add_header(OP_SINGLE_ECG, build_payload(False, i))
        log(f"START -> {start.hex()}  (payload {build_payload(False,i).hex()}, crc16 ok)")
        await c.write_gatt_char(SPP_WRITE, start, response=False)
        t_end = time.monotonic() + seconds
        while time.monotonic() < t_end and c.is_connected:
            await asyncio.sleep(1.0)
        stop = add_header(OP_SINGLE_ECG, build_payload(True, i))
        log(f"STOP  -> {stop.hex()}")
        try:
            await c.write_gatt_char(SPP_WRITE, stop, response=False)
        except Exception as e:
            log(f"stop write err: {e}")
        await asyncio.sleep(1.0)
        for ch in (SPP_NOTIFY, UART_TX):
            try:
                await c.stop_notify(ch)
            except Exception:
                pass

    log("=== RESULT ===")
    log(f"BC frames={len(frames)}  total_samples={len(all_samples)}  spp_notifs={len(raw_spp)}  uart_notifs={len(raw_uart)}")
    if all_samples:
        log(f"sample stats: n={len(all_samples)} min={min(all_samples)} max={max(all_samples)}")
        log(f"first 30 samples: {all_samples[:30]}")
    if frames and not all_samples:
        log("got frames but no samples -- first frames (hex):")
        for fr in frames[:8]:
            log(f"  {fr.hex()}")
    if not frames:
        log("NO BC frames on serial-port. raw spp notifs:")
        for h in raw_spp[:15]:
            log(f"  spp: {h}")
        log("raw uart notifs (backup):")
        for h in raw_uart[:8]:
            log(f"  uart: {h}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--address", default="00:00:5E:00:53:02")
    ap.add_argument("--seconds", type=float, default=35.0)
    ap.add_argument("--i", type=int, default=32)
    a = ap.parse_args()

    deadline = a.seconds + 60.0
    def _wd():
        time.sleep(deadline); log(f"WATCHDOG: exceeded {deadline:.0f}s, hard-exit"); os._exit(2)
    threading.Thread(target=_wd, daemon=True).start()

    try:
        asyncio.run(run(a.address, a.seconds, a.i))
    except Exception as e:
        log(f"FATAL: {e!r}"); os._exit(1)
    os._exit(0)


if __name__ == "__main__":
    main()
