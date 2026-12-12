#!/usr/bin/env python3
"""r09_readall.py - survey what the Colmi R09 has data for, so you can see which
"scheduled measurement" toggles are on. Read-only (reads + benign query cmds,
no config write / no flash).

Covers BOTH data channels:
  - big-data histories (0xBC sweep): temperature 0x25, sleep 0x27, SpO2 0x2a, ...
  - separate UART query commands: stress 0x37, HRV 0x39 (Gadgetbridge protocol)

Run where the ring has a good BLE link (the laptop next to the worn ring). bleak.

Usage:
  python r09_readall.py --address 00:00:5E:00:53:02
  python r09_readall.py --address <MAC> --lo 0x01 --hi 0x2f --timeout 3
"""
import argparse
import asyncio
import struct
import sys

UART_SVC = "6e40fff0-b5a3-f393-e0a9-e50e24dcca9e"
UART_RX = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"   # write (app->ring)
UART_TX = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"   # notify (ring->app)
BD_SVC = "de5bf728-d711-4e47-af26-65e3012a5dc7"
BD_CMD = "de5bf72a-d711-4e47-af26-65e3012a5dc7"
BD_NOTIFY = "de5bf729-d711-4e47-af26-65e3012a5dc7"

BIGDATA_LABELS = {0x25: "temperature", 0x27: "sleep", 0x2A: "SpO2"}


def bd_request(t: int) -> bytes:
    return bytes([0xBC, t & 0xFF, 0x01, 0x00, 0xFF, 0x00, 0xFF])


def make_packet(cmd: int, data: bytes = b"") -> bytes:
    """16-byte UART command: [cmd, data(<=14), checksum=sum(first15)&0xFF]."""
    pkt = bytearray(16)
    pkt[0] = cmd & 0xFF
    for i, b in enumerate(bytes(data)[:14]):
        pkt[1 + i] = b & 0xFF
    pkt[15] = sum(pkt[:15]) & 0xFF
    return bytes(pkt)


async def run(address: str, lo: int, hi: int, per_timeout: float):
    from bleak import BleakClient

    bd_buf = {"data": None}
    bd_q: asyncio.Queue = asyncio.Queue()
    uart_pkts: list = []

    def on_bd(_c, data: bytes):
        if bd_buf["data"] is not None:
            bd_buf["data"].extend(data)
            data = bd_buf["data"]
        if len(data) < 6:
            bd_buf["data"] = bytearray(data)
            return
        length = struct.unpack_from("<H", data, 2)[0]
        if len(data) < length + 6:
            bd_buf["data"] = bytearray(data)
            return
        bd_buf["data"] = None
        bd_q.put_nowait(bytes(data))

    def on_tx(_c, data: bytes):
        uart_pkts.append(bytes(data))

    async with BleakClient(address) as client:
        print(f"connected: {client.is_connected}  ({address})")
        await asyncio.sleep(1.5)
        if client.services.get_service(BD_SVC) is None:
            raise SystemExit("big-data service not present -- wrong ring/firmware?")
        await client.start_notify(UART_TX, on_tx)
        await asyncio.sleep(0.3)
        await client.start_notify(BD_NOTIFY, on_bd)

        # ---- big-data histories ----
        print(f"\n== big-data histories (req 0x{lo:02x}..0x{hi:02x}) ==")
        print(f"{'req':>4}  {'dataId':>6}  {'len':>5}  data   label")
        print("-" * 46)
        for t in range(lo, hi + 1):
            bd_buf["data"] = None
            while not bd_q.empty():
                bd_q.get_nowait()
            try:
                await client.write_gatt_char(BD_CMD, bd_request(t), response=False)
                resp = await asyncio.wait_for(bd_q.get(), timeout=per_timeout)
            except asyncio.TimeoutError:
                continue
            except Exception as e:
                print(f"0x{t:02x}   (err {e})")
                continue
            if len(resp) < 6:
                continue
            data_id = resp[1]
            length = struct.unpack_from("<H", resp, 2)[0]
            payload = resp[6:6 + length]
            nz = sum(1 for b in payload if b)
            lbl = BIGDATA_LABELS.get(data_id, "")
            mark = "YES" if (length > 1 and nz) else ("flag" if nz else "empty")
            print(f"0x{t:02x}   0x{data_id:02x}   {length:5d}  {mark:5s}  {lbl} (nz {nz})")

        # ---- separate UART query commands: stress 0x37, HRV 0x39 ----
        print("\n== stress / HRV (separate UART commands) ==")
        for cmd, name in ((0x37, "stress"), (0x39, "HRV")):
            uart_pkts.clear()
            try:
                await client.write_gatt_char(UART_RX, make_packet(cmd), response=False)
            except Exception as e:
                print(f"{name} (0x{cmd:02x}): write failed {e}")
                continue
            await asyncio.sleep(3.5)
            pkts = [p for p in uart_pkts if len(p) >= 3 and (p[0] & 0x7F) == cmd]
            if not pkts:
                print(f"{name} (0x{cmd:02x}): no response (likely off/unsupported)")
                continue
            subs = [p[1] for p in pkts]
            header = next((p for p in pkts if p[1] == 0), None)
            if header is not None and header[2] > 0:
                print(f"{name} (0x{cmd:02x}): DATA (~{header[2]} pkts expected, "
                      f"{len(pkts)} received)")
            elif subs and all(s == 0xFF for s in subs):
                print(f"{name} (0x{cmd:02x}): empty (scheduled measurement off / no data)")
            else:
                print(f"{name} (0x{cmd:02x}): {len(pkts)} pkts, sub_types={subs[:6]} "
                      f"(first: {pkts[0].hex(' ')})")

        try:
            await client.stop_notify(BD_NOTIFY)
            await client.stop_notify(UART_TX)
        except Exception:
            pass
        print("\nReal history = 'YES' rows (len>1 with data) + a DATA stress/HRV line. "
              "'flag'/'empty'/'no response' = that metric isn't logging (toggle it on).")


def main():
    ap = argparse.ArgumentParser(description="Colmi R09 data survey (big-data + stress/HRV)")
    ap.add_argument("--address", required=True, help="ring BLE MAC")
    ap.add_argument("--lo", type=lambda x: int(x, 0), default=0x01)
    ap.add_argument("--hi", type=lambda x: int(x, 0), default=0x2F)
    ap.add_argument("--timeout", type=float, default=3.0, help="per big-data type wait (s)")
    a = ap.parse_args()
    asyncio.run(run(a.address, a.lo, a.hi, a.timeout))


if __name__ == "__main__":
    main()
