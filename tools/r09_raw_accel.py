#!/usr/bin/env python3
"""
r09_raw_accel.py - stream RAW 3-axis accelerometer from a Colmi R09 ring over BLE.

The accel air-keyboard (T-3975) needs NO custom firmware: the STOCK ring already
streams raw accelerometer over its Nordic-UART-style command channel. This client
enables the raw stream and decodes it. (Protocol per Nosh118/colmi-ring-tools, the
same RT0x/Realtek-3.x family as the R09.)

Channel (GATT):
  service  6e40fff0-b5a3-f393-e0a9-e50e24dcca9e   (Colmi UART)
  RX write 6e400002-b5a3-f393-e0a9-e50e24dcca9e   (app -> ring)
  TX notify6e400003-b5a3-f393-e0a9-e50e24dcca9e   (ring -> app)

Commands (16-byte packets, last byte = sum(first 15) & 0xFF):
  raw ON : a1 04 04 00..00  (checksum a9)
  raw OFF: a1 02 00..00     (checksum a3)

Raw-motion notification (begins a1 03), signed 12-bit per axis, g = raw/2048*4:
  Y = (pkt[2] << 4) | (pkt[3] & 0x0f)
  Z = (pkt[4] << 4) | (pkt[5] & 0x0f)
  X = (pkt[6] << 4) | (pkt[7] & 0x0f)

NOTE: writes only the benign realtime raw-on/off toggles (NOT a config change, NOT
flashing). Not yet live-verified against our R09 hardware -- run when the ring is in
BLE range. Deps: `pip install bleak` (use a venv, e.g. ~/.venvs/re).

Usage:
  python3 r09_raw_accel.py --address <MAC>        # connect to a known ring
  python3 r09_raw_accel.py --scan                 # scan and pick the first R09/RT09
  python3 r09_raw_accel.py --address <MAC> --seconds 20
"""
import argparse
import asyncio
import sys

SVC = "6e40fff0-b5a3-f393-e0a9-e50e24dcca9e"
RX = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"   # write
TX = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"   # notify


def build_cmd(*payload: int) -> bytes:
    """16-byte Colmi command: payload padded to 15 bytes + checksum(sum & 0xFF)."""
    pkt = bytearray(16)
    for i, b in enumerate(payload):
        pkt[i] = b & 0xFF
    pkt[15] = sum(pkt[:15]) & 0xFF
    return bytes(pkt)


RAW_ON = build_cmd(0xA1, 0x04, 0x04)
RAW_OFF = build_cmd(0xA1, 0x02)


def s12(v: int) -> int:
    """interpret a 12-bit value as signed."""
    return v - 4096 if v & 0x800 else v


def decode_a103(pkt: bytes):
    """Return (x, y, z) raw signed-12 or None if not an a1 03 packet."""
    if len(pkt) < 8 or pkt[0] != 0xA1 or pkt[1] != 0x03:
        return None
    y = s12((pkt[2] << 4) | (pkt[3] & 0x0F))
    z = s12((pkt[4] << 4) | (pkt[5] & 0x0F))
    x = s12((pkt[6] << 4) | (pkt[7] & 0x0F))
    return x, y, z


def to_g(raw: int) -> float:
    return raw / 2048.0 * 4.0


def self_test() -> None:
    """Offline decoder check -- no BLE. a1 03 signed-12 unpack + command framing."""
    ex = bytes.fromhex("a1030008ff0d0002")
    assert decode_a103(ex) == (2, 8, -3), decode_a103(ex)
    assert s12(0x800) == -2048 and s12(0x7FF) == 2047
    assert decode_a103(b"\xa1\x02" + bytes(6)) is None        # non-a103 rejected
    assert RAW_ON[:3] == bytes([0xA1, 0x04, 0x04]) and RAW_ON[15] == 0xA9
    assert RAW_OFF[:2] == bytes([0xA1, 0x02]) and RAW_OFF[15] == 0xA3
    print("self-test OK (a1 03 decoder + signed-12 + command framing)")


async def run(address: str, seconds: float):
    from bleak import BleakClient

    def on_notify(_char, data: bytes):
        axes = decode_a103(data)
        if axes:
            x, y, z = axes
            print(f"raw x={x:5d} y={y:5d} z={z:5d}   g x={to_g(x):+.3f} y={to_g(y):+.3f} z={to_g(z):+.3f}")
        else:
            print("notify:", data.hex(" "))

    async with BleakClient(address) as client:
        print(f"connected: {client.is_connected}  ({address})")
        await client.start_notify(TX, on_notify)
        await client.write_gatt_char(RX, RAW_ON, response=False)
        print("raw motion ON; streaming a1 03 ...  (Ctrl-C to stop)")
        try:
            await asyncio.sleep(seconds)
        finally:
            try:
                await client.write_gatt_char(RX, RAW_OFF, response=False)
                await asyncio.sleep(0.2)
                await client.write_gatt_char(RX, RAW_OFF, response=False)  # sent twice, per Nosh118
                await client.stop_notify(TX)
            except Exception as e:
                print("cleanup warning:", e, file=sys.stderr)
            print("raw motion OFF")


async def scan_pick() -> str:
    from bleak import BleakScanner

    print("scanning 8s for an R09/RT09 ring ...", file=sys.stderr)
    # T-4029: hard wall-clock ceiling past bleak's internal timeout -- discover() can hang
    # past it on WinRT and leak the BT driver's nonpaged pool (the T-4028 laptop near-brick).
    try:
        devs = await asyncio.wait_for(BleakScanner.discover(timeout=8.0), timeout=13.0)
    except asyncio.TimeoutError:
        raise SystemExit("BLE scan hung past its timeout (aborted); pass --address")
    for d in devs:
        name = (d.name or "").upper()
        if "R09" in name or "RT09" in name or "COLMI" in name:
            print(f"found {d.address}  name={d.name}", file=sys.stderr)
            return d.address
    raise SystemExit("no R09/RT09 ring found in scan; pass --address")


def main():
    ap = argparse.ArgumentParser(description="Colmi R09 raw-accelerometer BLE client")
    ap.add_argument("--address", help="ring BLE address (MAC/UUID)")
    ap.add_argument("--scan", action="store_true", help="scan and use the first R09/RT09")
    ap.add_argument("--seconds", type=float, default=15.0, help="stream duration")
    ap.add_argument("--self-test", action="store_true", help="run offline decoder self-test and exit")
    args = ap.parse_args()

    self_test()  # always gate on the offline decoder check first
    if args.self_test:
        return

    if not args.address and not args.scan:
        ap.error("give --address or --scan (or --self-test)")

    addr = args.address
    if args.scan and not addr:
        addr = asyncio.run(scan_pick())
    asyncio.run(run(addr, args.seconds))


if __name__ == "__main__":
    main()
