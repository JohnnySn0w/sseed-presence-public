#!/usr/bin/env python3
"""r09_rawppg_stream.py -- RECEIVE side for the T-3973 option-4 raw-PPG CFW.

Contract (both sides must agree; the CFW stub in the option-4 builder emits this):
  The CFW hook, on every optical-sample tick during a realtime-HR session, calls
  FUN_0082c4e0(&frame, len) -- the overlay-resident, UNGATED GATT-notify used by
  the 0xbc big-data path, which egresses on de5bf729 (PROVEN by r09_full_sync.py).
  Frame = a big-data BC frame carrying the live raw optical sample from 0x209ccc:

      BC  F0  08 00  <crc_lo> <crc_hi>  <ch0 LE u32>  <ch1 LE u32>      (14 bytes)
      |   |   |____|  |_____________|   |__________________________|
      |   |   len=8    crc16-modbus      payload: two optical channels
      |   opcode 0xF0 (private; unused by stock so it won't collide)
      BC big-data frame marker

  Channels are full u32 (the 0x209ccc buffer holds u32 per channel; the AFE may
  exceed 16 bits, so we carry the whole word rather than truncate).

  crc is optional for us (we do NOT validate it -- stock on_bd parsers don't
  either); the CFW may emit crc=0. We parse purely on the BC/0xF0/len shape.

WHY this path (see sseed-presence notes/2026-09-26-r09-native-ppg-re.md, section
"EGRESS RESOLVED"): the SEND_FN ring (a1-XX frames) is ROM-drained and does not
reach BLE for a1; de5bf729 via FUN_0082c4e0 does. This receiver rides that.

To keep raw PPG flowing the ring's optical loop must be running, so this tool
starts a realtime-HR session (cmd-105 type-1) for the capture window, then stops
it (cmd-106). Ring must be WORN for a non-zero optical signal (unworn = flatline,
but the frame plumbing still validates).

BLE-ops discipline (memory feedback-remote-ble-ops-bound-and-dispose, cause of
T-4028): direct connect by address (NO scan/discover), async-with dispose,
wait_for bounds on every await, and a hard os._exit watchdog so the process can
never orphan and leak the host BT stack. Run on the lab VM (agent_b@203.0.113.198 via
ssh -J root@198.51.100.24); venv ~/colmi/bin/python (bleak 0.22.3).
"""
import argparse, asyncio, os, struct, sys, threading, time
from bleak import BleakClient

RING_MAC = "00:00:5E:00:53:02"
UART_TX = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"   # notify (cmd responses)
UART_RX = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"   # write (16-byte cmds)
BD_NOTIFY = "de5bf729-d711-4e47-af26-65e3012a5dc7"  # big-data notify (our egress)

RAWPPG_OPCODE = 0xF0   # must match the CFW stub


def uart_packet(cmd, data=b""):
    """16-byte UART command: [cmd, data..., cksum=sum(bytes[0..14])&0xFF]."""
    pkt = bytearray(16)
    pkt[0] = cmd & 0xFF
    for i, b in enumerate(bytes(data)[:14]):
        pkt[1 + i] = b & 0xFF
    pkt[15] = sum(pkt[:15]) & 0xFF
    return bytes(pkt)


START_HR_T1 = uart_packet(0x69, bytes([0x01]))  # cmd-105 StartHeartRate type 1
STOP_HR = uart_packet(0x6A)                      # cmd-106 StopHeartRate


def parse_bd_stream(buf, samples):
    """Consume as many complete BC frames as are buffered; append our raw-PPG
    (ch0, ch1) samples. Returns leftover bytes. Non-0xF0 BC frames are skipped
    (length-framed) so a concurrent stock sync doesn't desync us."""
    i = 0
    n = len(buf)
    while n - i >= 6:
        if buf[i] != 0xBC:
            i += 1  # resync
            continue
        length = struct.unpack_from("<H", buf, i + 2)[0]
        frame_end = i + 6 + length
        if frame_end > n:
            break  # wait for more bytes
        if buf[i + 1] == RAWPPG_OPCODE and length >= 8:
            ch0 = struct.unpack_from("<I", buf, i + 6)[0]
            ch1 = struct.unpack_from("<I", buf, i + 10)[0]
            samples.append((time.time(), ch0, ch1))
        i = frame_end
    return buf[i:]


async def _stream(client, seconds, settle):
    await asyncio.wait_for(asyncio.sleep(settle), timeout=settle + 2)
    samples = []
    acc = bytearray()

    def on_bd(_c, data):
        acc.extend(bytes(data))
        leftover = parse_bd_stream(acc, samples)
        acc.clear()
        acc.extend(leftover)

    for attempt in range(4):
        try:
            await asyncio.wait_for(client.start_notify(BD_NOTIFY, on_bd), timeout=8)
            break
        except Exception as e:
            if attempt == 3:
                raise
            print(f"  start_notify(de5bf729) retry {attempt + 1}: {e}")
            await asyncio.wait_for(asyncio.sleep(1.5), timeout=3)

    await asyncio.wait_for(
        client.write_gatt_char(UART_RX, START_HR_T1, response=False), timeout=8)
    print(f"realtime-HR started; capturing raw-PPG (opcode 0x{RAWPPG_OPCODE:02x}) "
          f"for {seconds}s ...")
    await asyncio.wait_for(asyncio.sleep(seconds), timeout=seconds + 5)

    try:
        await asyncio.wait_for(
            client.write_gatt_char(UART_RX, STOP_HR, response=False), timeout=5)
    except Exception:
        pass
    return samples


async def run(seconds, settle, attempts):
    last = None
    for a in range(1, attempts + 1):
        try:
            async with BleakClient(RING_MAC, timeout=20) as client:
                print(f"[attempt {a}] connected: {client.is_connected}")
                return await _stream(client, seconds, settle)
        except Exception as e:
            last = e
            print(f"[attempt {a}/{attempts}] failed: {e}")
            await asyncio.wait_for(asyncio.sleep(2.0), timeout=4)
    raise last


def watchdog(limit):
    """Hard one-shot exit: nothing keeps this process alive past `limit`."""
    def _kill():
        time.sleep(limit)
        print(f"WATCHDOG: {limit}s exceeded; hard-exit to avoid orphan/leak.",
              file=sys.stderr)
        os._exit(2)
    t = threading.Thread(target=_kill, daemon=True)
    t.start()


def main():
    try:
        sys.stdout.reconfigure(line_buffering=True)  # os._exit skips flush; line-buffer so output survives over a pipe
    except Exception:
        pass
    ap = argparse.ArgumentParser()
    ap.add_argument("--seconds", type=float, default=20.0, help="capture window")
    ap.add_argument("--settle", type=float, default=2.0)
    ap.add_argument("--attempts", type=int, default=4)
    a = ap.parse_args()
    # watchdog budget: connect attempts + settle + window + teardown, generous.
    watchdog(int(a.attempts * 24 + a.settle + a.seconds + 20))
    samples = asyncio.run(run(a.seconds, a.settle, a.attempts))
    print(f"\ncaptured {len(samples)} raw-PPG frames")
    if samples:
        span = samples[-1][0] - samples[0][0]
        rate = (len(samples) - 1) / span if span > 0 else 0
        ch0 = [s[1] for s in samples]
        ch1 = [s[2] for s in samples]
        print(f"  effective rate: {rate:.1f} Hz over {span:.1f}s")
        print(f"  ch0: min={min(ch0)} max={max(ch0)} last={ch0[-1]}")
        print(f"  ch1: min={min(ch1)} max={max(ch1)} last={ch1[-1]}")
        print(f"  first 8: {samples[:8]}")
    else:
        print("  (no 0xF0 frames -- CFW not flashed, ring unworn/flatline, or "
              "hook not on the active optical path)")
    os._exit(0)


if __name__ == "__main__":
    main()
