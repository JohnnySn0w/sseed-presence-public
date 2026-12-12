#!/usr/bin/env python3
"""r09_bond_test.py -- T-3973 wake-hunt: does a BONDED/ENCRYPTED connection open the a1-06 gate?

Hypothesis (from the nRF sniff 2026-09-26: QRing uses an encrypted bonded link; static RE said the
raw-PPG gate bit is 'set by the BLE stack'): the a1-06 raw-PPG emit is gated on an ENCRYPTED link,
not on a magic app command. A raw (unencrypted) poller connection leaves conn-state != 0x02.

Test: connect -> client.pair() (BlueZ SMP -> encryption/bond) -> start realtime HR -> watch for a1-06.
Positive result = a1-06 count > 0 => bonding is the fix (no wake command needed).

Bounded + one-shot (T-4028 discipline): async-with client, wait_for on the connect, a hard os._exit
watchdog so this can never hang past its window and pin/leak the adapter.
"""
import argparse, asyncio, os, sys, threading, time
from datetime import datetime

UART_TX = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"   # notify (ring -> app)
UART_RX = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"   # write (app -> ring)
A1, SUBTYPE_RAWPPG = 0xA1, 0x06
CMD_REALTIME_HR = 0x1E
CMD_START_REAL_TIME = 105
RT_HEART_RATE, RT_ACTION_START = 1, 1
RT_CONTINUE_BYTE = 0x33


def build_cmd(*payload):
    pkt = bytearray(16)
    for i, b in enumerate(payload):
        pkt[i] = b & 0xFF
    pkt[15] = sum(pkt[:15]) & 0xFF
    return bytes(pkt)


def is_a106(pkt):
    return len(pkt) >= 16 and pkt[0] == A1 and pkt[1] == SUBTYPE_RAWPPG and \
        pkt[15] == (sum(pkt[:15]) & 0xFF)


def log(msg):
    print(f"{datetime.now():%H:%M:%S}  {msg}", flush=True)


async def run(address, seconds, do_pair):
    from bleak import BleakClient
    a106 = [0]
    other = {}          # byte0 -> count, to see what the ring DOES send
    a1_subtypes = {}    # a1 XX subtype histogram
    samples = {}        # byte0 -> up to 4 sample hex payloads (to read HR values etc.)

    def on_tx(_c, data):
        d = bytes(data)
        if is_a106(d):
            a106[0] += 1
            if a106[0] <= 3:
                log(f"  a1-06 #{a106[0]}: rawA={d[2] | (d[3] << 8)} rawB={d[4] | (d[5] << 8)}")
        else:
            b0 = d[0] if d else -1
            other[b0] = other.get(b0, 0) + 1
            s = samples.setdefault(b0, set())     # DISTINCT payloads (catch HR changing)
            if len(s) < 16:
                s.add(d.hex())
            if b0 == 0x69 and len(d) >= 4:        # realtime-HR reply: log a nonzero reading live
                if d[3] != 0:
                    log(f"  HR reading: {d[3]} bpm  (raw {d.hex()})")
            if b0 == A1 and len(d) > 1:
                a1_subtypes[d[1]] = a1_subtypes.get(d[1], 0) + 1

    log(f"connecting to {address} (pair={do_pair}) ...")
    async with BleakClient(address, timeout=20.0) as client:
        log(f"connected={client.is_connected}")
        if do_pair:
            try:
                ok = await asyncio.wait_for(client.pair(), timeout=25.0)
                log(f"pair() -> {ok}  (BlueZ SMP; link should now be encrypted/bonded)")
            except Exception as e:
                log(f"pair() FAILED: {e!r}  (continuing on the unencrypted link)")
        await client.start_notify(UART_TX, on_tx)
        log("started notify; sending realtime-HR START (105,[1,1])")
        await client.write_gatt_char(
            UART_RX, build_cmd(CMD_START_REAL_TIME, RT_HEART_RATE, RT_ACTION_START), response=False)
        t_end = time.monotonic() + seconds
        last_ka = 0.0
        while time.monotonic() < t_end and client.is_connected:
            now = time.monotonic()
            if now - last_ka >= 15.0:
                try:
                    await client.write_gatt_char(UART_RX, build_cmd(CMD_REALTIME_HR, RT_CONTINUE_BYTE),
                                                 response=False)
                except Exception as e:
                    log(f"keepalive err: {e}")
                last_ka = now
            await asyncio.sleep(2.0)
        try:
            await client.stop_notify(UART_TX)
        except Exception:
            pass

    log("=== RESULT ===")
    log(f"a1-06 raw-PPG frames: {a106[0]}   ({'GATE OPEN -> bonding is the fix' if a106[0] else 'still 0 -> gate NOT opened by bonding'})")
    log(f"a1-XX subtypes seen: { {hex(k): v for k, v in a1_subtypes.items()} }")
    log(f"other byte0 seen: { {hex(k): v for k, v in other.items()} }")
    for b0, hexes in samples.items():
        log(f"  distinct {hex(b0)} ({len(hexes)}): {sorted(hexes)}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--address", default="00:00:5E:00:53:02")
    ap.add_argument("--seconds", type=float, default=75.0)
    ap.add_argument("--no-pair", action="store_true", help="baseline: connect WITHOUT pairing")
    a = ap.parse_args()

    # Hard one-shot watchdog: whatever happens in bleak/BlueZ, this process dies by deadline.
    deadline = a.seconds + 60.0
    def _watchdog():
        time.sleep(deadline)
        log(f"WATCHDOG: exceeded {deadline:.0f}s, hard-exiting")
        os._exit(2)
    threading.Thread(target=_watchdog, daemon=True).start()

    try:
        asyncio.run(run(a.address, a.seconds, not a.no_pair))
    except Exception as e:
        log(f"FATAL: {e!r}")
        os._exit(1)
    os._exit(0)


if __name__ == "__main__":
    main()
