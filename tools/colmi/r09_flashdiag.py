#!/usr/bin/env python3
"""r09_flashdiag.py -- diagnose the option-4 raw-PPG CFW (T-3973) after flashing.

Answers three questions in one connection, worn:
  1. Does realtime HR actually run?  -> 0x69 frames on 6e400003 with a nonzero HR
     (confirms the optical loop / FUN_00826aaa mode is active, and the ring is healthy).
  2. Does the vendor big-data channel de5bf729 egress AT ALL?  -> send stock big-data
     requests (temp 0x25, spo2 0x2A) and watch de5bf729 for ANY BC frame. This is the
     egress premise the whole option-4 rides (was never confirmed in-harness pre-flash).
  3. Does our CFW emit appear?  -> any BC opcode 0xF0 on de5bf729.

Tallies every frame per characteristic so we can see exactly what egresses.
Run on the laptop (WinRT bleak): python -u r09_flashdiag.py [--hr-seconds 30]
"""
import argparse, asyncio, struct, sys

RING = "00:00:5E:00:53:02"
UART_TX = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"   # notify (cmd responses)
UART_RX = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"   # write (16-byte cmds)
BD_NOTIFY = "de5bf729-d711-4e47-af26-65e3012a5dc7"  # big-data notify (option-4 egress)
BD_CMD = "de5bf72a-d711-4e47-af26-65e3012a5dc7"     # big-data write


def uart(cmd, data=b""):
    p = bytearray(16)
    p[0] = cmd & 0xFF
    for i, b in enumerate(bytes(data)[:14]):
        p[1 + i] = b & 0xFF
    p[15] = sum(p[:15]) & 0xFF
    return bytes(p)


def bd_req(t):
    return bytes([0xBC, t & 0xFF, 0x01, 0x00, 0xFF, 0x00, 0xFF])


async def main(hr_seconds):
    from bleak import BleakClient
    uart_tally = {}
    bd_tally = {}          # BC opcode -> count
    bd_other = 0           # non-BC bytes on de5bf729
    hr_vals = []
    last = {"uart": None, "bd": None}

    def on_uart(_c, d):
        d = bytes(d)
        if not d:
            return
        uart_tally[d[0]] = uart_tally.get(d[0], 0) + 1
        last["uart"] = d[:16].hex()
        # cmd-105 StartHeartRateRsp: 69 <type> <err> <HR> ...
        if d[0] == 0x69 and len(d) > 3 and d[3]:
            hr_vals.append(d[3])

    def on_bd(_c, d):
        nonlocal bd_other
        d = bytes(d)
        if d and d[0] == 0xBC and len(d) >= 2:
            bd_tally[d[1]] = bd_tally.get(d[1], 0) + 1
        else:
            bd_other += 1
        last["bd"] = d[:16].hex()

    async def do_work(c):
        print("connected:", c.is_connected, flush=True)
        await c.start_notify(UART_TX, on_uart)
        await c.start_notify(BD_NOTIFY, on_bd)
        # (2) big-data egress test: stock history requests
        print("big-data egress test: temp(0x25) + spo2(0x2A) ...", flush=True)
        for t in (0x25, 0x2A):
            await c.write_gatt_char(BD_CMD, bd_req(t), response=False)
            await asyncio.sleep(3)
        print("  after big-data: de5bf729 BC opcodes =",
              {hex(k): v for k, v in bd_tally.items()}, "other =", bd_other, flush=True)
        # (1)+(3) realtime HR + watch for 0xF0
        print(f"realtime HR (cmd105 type1) for {hr_seconds}s ...", flush=True)
        await c.write_gatt_char(UART_RX, uart(0x69, bytes([0x01])), response=False)
        await asyncio.sleep(hr_seconds)
        try:
            await c.write_gatt_char(UART_RX, uart(0x6A), response=False)
        except Exception:
            pass
    for attempt in range(1, 7):
        try:
            async with BleakClient(RING, timeout=20) as c:
                await do_work(c)
            break
        except Exception as e:
            print(f"[connect attempt {attempt}] {e}", flush=True)
            if attempt == 6:
                raise
            await asyncio.sleep(2)
    print("=== RESULT ===", flush=True)
    print("UART(6e400003) frames:", {hex(k): v for k, v in uart_tally.items()}, flush=True)
    print("HR values seen:", hr_vals[:20], ("... n=%d" % len(hr_vals)) if hr_vals else "(none)", flush=True)
    print("de5bf729 BC opcodes:", {hex(k): v for k, v in bd_tally.items()}, "non-BC:", bd_other, flush=True)
    print("0xF0 (our CFW emit) on de5bf729:", bd_tally.get(0xF0, 0), flush=True)
    print("last uart:", last["uart"], "| last bd:", last["bd"], flush=True)


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--hr-seconds", type=float, default=30.0)
    a = ap.parse_args()
    try:
        sys.stdout.reconfigure(line_buffering=True)
    except Exception:
        pass
    asyncio.run(main(a.hr_seconds))
