#!/usr/bin/env python3
"""
r09_temp.py - read skin/body TEMPERATURE from a Colmi R09 ring over stock BLE.

Body temperature is the R09's headline sensor and needs NO custom firmware: the
stock ring already exposes it over its reverse-engineered BLE protocol. Two paths:

  HISTORICAL (default, no worn ring needed): the ring stores ~8 days of half-hourly
    skin temperature and serves it over the "big-data V2" service. We request the
    big-data types and parse the block whose dataId is 0x25 (temperature).
  LIVE (--live N): while connected, the ring pushes unsolicited device-notify
    packets (cmd 115, subtype 5) carrying the current reading. We passively drain
    them for N seconds. This is only populated when the ring is WORN and its
    all-day temperature measurement is enabled -- either in the phone app or via
    --enable-temp below.
  ENABLE (--enable-temp / --disable-temp): turn the ring's all-day temperature
    measurement on/off over BLE with NO phone app, by writing the
    CMD_AUTO_TEMP_PREF (0x3a) preference to the UART command characteristic. This
    is the T-3976 addition; command is grounded byte-for-byte in the Gadgetbridge
    YawellRing protocol (YawellRingDeviceSupport.buildPacket + CMD_AUTO_TEMP_PREF).

Decode (per stansz/smart-ring temp.py + Gadgetbridge, RT0x/Realtek-3.x family):
  historical big-data (dataId 0x25): per-day 50-byte block = 1 daysAgo byte +
    1 skip byte (0x1e) + 48 data bytes (t00,t30 per hour x 24h); each raw byte
    -> degC = raw/10 + 20  (raw 0 = no sample).
  live push (cmd 115 subtype 5): degC = uint16_le(pkt[2:4]) / 100.0.

Channels (GATT):
  UART service   6e40fff0-b5a3-f393-e0a9-e50e24dcca9e   (device-notify / cmd 115)
    TX notify    6e400003-b5a3-f393-e0a9-e50e24dcca9e   (ring -> app pushes)
  big-data svc   de5bf728-d711-4e47-af26-65e3012a5dc7
    CMD write    de5bf72a-d711-4e47-af26-65e3012a5dc7   (app -> ring request)
    NOTIFY_V2    de5bf729-d711-4e47-af26-65e3012a5dc7   (ring -> app, multi-packet)

Big-data request (raw, NOT 16-byte framed): bc <type> 01 00 ff 00 ff, for type in
0x22..0x2c (skip 0x2a = SpO2); response header is 6 bytes, [1]=dataId,
[2:4]=uint16_le payload length, complete when len(buf) >= length + 6.

SAFE: this client only sends big-data READ requests and, with --enable-temp/
--disable-temp, one measurement-preference config write (CMD_AUTO_TEMP_PREF). It
never flashes firmware. The temp read paths are live-verified (2026-09-24). The
--enable-temp write path was LIVE-VERIFIED 2026-10-07 against our CFW R09 (fw 3.10.21)
from the Windows laptop: the ring echoed 3a030201...40. On Windows/WinRT a stale GATT
cache can hide the UART RX char (BleakCharacteristicNotFoundError); connect with
winrt={"use_cached_services": False}. The ring advertises intermittently, so retry.
Deps: `pip install bleak` (use a venv, e.g. ~/.venvs/re).

Usage:
  python3 r09_temp.py --address <MAC>              # historical temp history
  python3 r09_temp.py --scan                       # scan, pick first R09/RT09
  python3 r09_temp.py --address <MAC> --live 60    # passive live drain, 60s
  python3 r09_temp.py --self-test                  # offline decoder check, no BLE
"""
import argparse
import asyncio
import struct
import sys
from datetime import datetime, timedelta

# UART (device-notify / cmd 115)
UART_SVC = "6e40fff0-b5a3-f393-e0a9-e50e24dcca9e"
UART_TX = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"   # notify (ring -> app)
UART_RX = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"   # write (app -> ring, 16-byte framed cmds)

# 16-byte-framed command protocol (Gadgetbridge YawellRing)
CMD_AUTO_TEMP_PREF = 0x3A   # all-day temperature measurement preference
TEMP_SUBCMD = 0x03          # temp-specific sub-selector (read+write both carry it)
PREF_READ = 0x01
PREF_WRITE = 0x02

# big-data V2 (sleep / SpO2 / temperature history)
BD_SVC = "de5bf728-d711-4e47-af26-65e3012a5dc7"
BD_CMD = "de5bf72a-d711-4e47-af26-65e3012a5dc7"    # write (request)
BD_NOTIFY = "de5bf729-d711-4e47-af26-65e3012a5dc7"  # notify (multi-packet response)

TEMP_ID = 0x25       # big-data dataId for temperature
SPO2_TYPE = 0x2A     # skip this big-data type (SpO2, not temp)
CMD_DEVICE_NOTIFY = 115
NOTIFY_TEMPERATURE = 5  # cmd-115 subtype for a live temperature push


def bd_request(data_type: int) -> bytes:
    """CMD_BIG_DATA_V2 read request for one data type (raw, unframed)."""
    return bytes([0xBC, data_type & 0xFF, 0x01, 0x00, 0xFF, 0x00, 0xFF])


def build_cmd(contents: bytes) -> bytes:
    """16-byte framed UART command (Gadgetbridge YawellRing buildPacket).

    contents (<=15 bytes) go at the front; byte 15 = sum(contents) & 0xFF.
    """
    if len(contents) > 15:
        raise ValueError("command contents exceed 15 bytes")
    pkt = bytearray(16)
    pkt[: len(contents)] = contents
    pkt[15] = sum(contents) & 0xFF
    return bytes(pkt)


def temp_pref_cmd(enable: bool) -> bytes:
    """The all-day temperature-measurement enable/disable command packet."""
    return build_cmd(bytes([CMD_AUTO_TEMP_PREF, TEMP_SUBCMD, PREF_WRITE,
                            0x01 if enable else 0x00]))


def parse_temp_history(data: bytes) -> list:
    """Parse a big-data temperature response (dataId 0x25).

    Per-day 50-byte blocks: daysAgo + 0x1e skip + 48 data (t00,t30 x 24h).
    degC = raw/10 + 20; raw 0 = no sample. daysAgo 0 = today (valid, not a
    terminator). Returns [{'ts': datetime, 'temp_c': float}, ...].
    """
    if len(data) < 6 or data[1] != TEMP_ID:
        return []
    length = struct.unpack_from("<H", data, 2)[0]
    if length < 50:
        return []
    records = []
    idx = 6
    local_now = datetime.now()
    while idx + 50 <= 6 + length and idx + 50 <= len(data):
        days_ago = data[idx]; idx += 1
        idx += 1  # skip byte (observed 0x1e)
        target_date = (local_now - timedelta(days=days_ago)).date()
        for hour in range(24):
            for minute, raw in ((0, data[idx]), (30, data[idx + 1])):
                if raw > 0:
                    temp_c = round(raw / 10.0 + 20, 1)
                    ts = datetime.combine(
                        target_date,
                        datetime.min.time().replace(hour=hour, minute=minute),
                    )
                    records.append({"ts": ts, "temp_c": temp_c})
            idx += 2
    return records


def decode_live_temp(pkt: bytes):
    """Return degC from a cmd-115 subtype-5 device-notify push, or None.

    Live push packets arrive on the UART TX notify with the async/error bit set
    (pkt[0] high bit), so mask it before matching command 115.
    """
    if len(pkt) < 4:
        return None
    if (pkt[0] & 0x7F) != CMD_DEVICE_NOTIFY or pkt[1] != NOTIFY_TEMPERATURE:
        return None
    raw = struct.unpack_from("<H", pkt, 2)[0]
    if raw <= 0:
        return None
    temp_c = raw / 100.0
    return temp_c if 30 < temp_c < 45 else None


async def read_history(address: str) -> list:
    from bleak import BleakClient

    buf = {"data": None, "length": 0}
    queue: asyncio.Queue = asyncio.Queue()

    def on_bd(_char, data: bytes):
        # multi-packet reassembly: header[2:4] = uint16 total payload length
        if buf["data"] is not None:
            buf["data"].extend(data)
            data = buf["data"]
        if len(data) < 6:
            buf["data"] = bytearray(data)
            return
        length = struct.unpack_from("<H", data, 2)[0]
        if len(data) < length + 6:
            buf["data"] = bytearray(data)
            buf["length"] = length
            return
        buf["data"] = None
        buf["length"] = 0
        queue.put_nowait(bytes(data))

    async with BleakClient(address) as client:
        print(f"connected: {client.is_connected}  ({address})")
        await asyncio.sleep(1.5)  # let services settle (matches colmi/temp_probe2)
        if client.services.get_service(BD_SVC) is None:
            raise SystemExit("big-data V2 service not present -- wrong ring/firmware?")
        # Prime the connection like the working colmi clients: subscribe the UART
        # TX notify FIRST, then the big-data notify. Subscribing the big-data notify
        # cold fails with ATT 0x0e on RT09_3.10.21 (observed 2026-09-24) -- the ring
        # wants the standard UART channel active before it accepts big-data notify.
        try:
            await client.start_notify(UART_TX, lambda _c, _d: None)
            await asyncio.sleep(0.3)
        except Exception as e:
            print("warn: UART TX notify:", e, file=sys.stderr)
        await client.start_notify(BD_NOTIFY, on_bd)

        records: list = []
        for data_type in range(0x22, 0x2D):
            if data_type == SPO2_TYPE:
                continue
            # reset the accumulator before each request (shared buffer)
            buf["data"] = None
            buf["length"] = 0
            while not queue.empty():
                queue.get_nowait()
            await client.write_gatt_char(BD_CMD, bd_request(data_type), response=False)
            try:
                resp = await asyncio.wait_for(queue.get(), timeout=15.0)
            except asyncio.TimeoutError:
                continue
            got = parse_temp_history(resp)
            if got:
                records.extend(got)
        await client.stop_notify(BD_NOTIFY)

    # de-dup + sort (types 0x23-0x2b rotate the day->slot mapping)
    seen = {}
    for r in records:
        seen[r["ts"]] = r["temp_c"]
    out = [{"ts": ts, "temp_c": seen[ts]} for ts in sorted(seen)]
    return out


async def read_live(address: str, seconds: float) -> None:
    from bleak import BleakClient

    def on_tx(_char, data: bytes):
        t = decode_live_temp(data)
        if t is not None:
            print(f"[{datetime.now():%H:%M:%S}] live temp = {t:.2f} C")

    async with BleakClient(address) as client:
        print(f"connected: {client.is_connected}  ({address})")
        await client.start_notify(UART_TX, on_tx)
        print(f"draining live cmd-115 temperature pushes for {seconds:g}s "
              "(needs a WORN ring with temp measurement enabled) ...")
        try:
            await asyncio.sleep(seconds)
        finally:
            try:
                await client.stop_notify(UART_TX)
            except Exception as e:
                print("cleanup warning:", e, file=sys.stderr)


async def set_temp_measurement(address: str, enable: bool) -> bool:
    """Enable/disable the ring's all-day temperature measurement over BLE.

    Writes CMD_AUTO_TEMP_PREF to the UART command characteristic and waits for
    the ring's preference echo (cmd 0x3a) to confirm. Returns True if confirmed.
    This is a config WRITE (not a flash) -- the only write this client makes.
    """
    from bleak import BleakClient

    pkt = temp_pref_cmd(enable)
    state = {"echo": None}

    def on_tx(_char, data: bytes):
        if len(data) >= 1 and (data[0] & 0x7F) == CMD_AUTO_TEMP_PREF:
            state["echo"] = bytes(data)
            print(f"ring confirmed temp pref: {data.hex()}")

    async with BleakClient(address) as client:
        print(f"connected: {client.is_connected}  ({address})")
        await asyncio.sleep(1.5)  # let services settle
        try:
            await client.start_notify(UART_TX, on_tx)
            await asyncio.sleep(0.3)
        except Exception as e:
            print("warn: UART TX notify:", e, file=sys.stderr)
        await client.write_gatt_char(UART_RX, pkt, response=False)
        action = "ENABLE" if enable else "DISABLE"
        print(f"wrote temp-measurement {action}: {pkt.hex()}")
        for _ in range(50):  # up to ~5s for the echo
            if state["echo"] is not None:
                break
            await asyncio.sleep(0.1)
        try:
            await client.stop_notify(UART_TX)
        except Exception:
            pass

    if state["echo"] is None:
        print("note: no pref echo seen. The write is response-less, so it may still "
              "have applied; re-run without --enable-temp (or --live) to verify.")
        return False
    return True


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


def self_test() -> None:
    """Offline decoder check -- no BLE. Synthesizes known packets."""
    # historical: one day-block, hour 00:00 = 37.0 C (raw 170), 00:30 = 37.5 C (raw 175)
    block = bytearray([0x00, 0x1E]) + bytearray(48)
    block[2] = 170   # t00 -> 17.0 + 20 = 37.0
    block[3] = 175   # t30 -> 17.5 + 20 = 37.5
    length = len(block)  # 50
    resp = bytearray([0xBC, TEMP_ID]) + struct.pack("<H", length) + bytearray([0x00, 0x00]) + block
    recs = parse_temp_history(bytes(resp))
    temps = [r["temp_c"] for r in recs]
    assert temps == [37.0, 37.5], temps

    # a non-temp dataId must parse to nothing
    assert parse_temp_history(bytes([0xBC, 0x23, 0x02, 0x00, 0, 0, 1, 2])) == []

    # live push: 36.5 C -> 3650 -> uint16_le 42 0e, cmd 115 async bit set (0xF3), subtype 5
    live = bytes([0xF3, 0x05]) + struct.pack("<H", 3650) + bytes(12)
    assert decode_live_temp(live) == 36.5, decode_live_temp(live)
    # out-of-range sanity clamp
    assert decode_live_temp(bytes([0xF3, 0x05]) + struct.pack("<H", 9900) + bytes(12)) is None
    # wrong subtype ignored
    assert decode_live_temp(bytes([0xF3, 0x06]) + struct.pack("<H", 3650) + bytes(12)) is None

    # temp-enable command packet (grounded in Gadgetbridge YawellRing:
    # buildPacket + {CMD_AUTO_TEMP_PREF 0x3a, 0x03, PREF_WRITE 0x02, en})
    en = temp_pref_cmd(True)
    assert len(en) == 16
    assert en[:4] == bytes([0x3A, 0x03, 0x02, 0x01]) and en[4:15] == bytes(11)
    assert en[15] == 0x40, en.hex()          # 0x3a+0x03+0x02+0x01
    dis = temp_pref_cmd(False)
    assert dis[3] == 0x00 and dis[15] == 0x3F, dis.hex()
    # checksum wrap sanity
    assert build_cmd(bytes([0xFF, 0x02]))[15] == 0x01
    print("self-test OK (historical + live decoders + temp-enable cmd)")


def main():
    ap = argparse.ArgumentParser(description="Colmi R09 body-temperature BLE reader")
    ap.add_argument("--address", help="ring BLE address (MAC/UUID)")
    ap.add_argument("--scan", action="store_true", help="scan and use the first R09/RT09")
    ap.add_argument("--live", type=float, metavar="SECONDS",
                    help="passively drain live cmd-115 temperature pushes for N seconds")
    ap.add_argument("--enable-temp", action="store_true",
                    help="enable all-day temp measurement over BLE (no phone app)")
    ap.add_argument("--disable-temp", action="store_true",
                    help="disable all-day temp measurement over BLE")
    ap.add_argument("--self-test", action="store_true", help="run offline decoder self-test and exit")
    args = ap.parse_args()

    # always run the offline decoder check first (cheap, hardware-free gate)
    self_test()
    if args.self_test:
        return

    if not args.address and not args.scan:
        ap.error("give --address or --scan (or --self-test)")

    addr = args.address
    if args.scan and not addr:
        addr = asyncio.run(scan_pick())

    if args.enable_temp or args.disable_temp:
        if args.enable_temp and args.disable_temp:
            ap.error("choose one of --enable-temp / --disable-temp")
        ok = asyncio.run(set_temp_measurement(addr, args.enable_temp))
        print("confirmed" if ok else "sent (unconfirmed)")
    elif args.live is not None:
        asyncio.run(read_live(addr, args.live))
    else:
        records = asyncio.run(read_history(addr))
        if not records:
            print("no temperature history returned "
                  "(ring may have none stored, or temp measurement was never enabled)")
        for r in records:
            print(f"{r['ts']:%Y-%m-%d %H:%M}  {r['temp_c']:.1f} C")
        print(f"\n{len(records)} sample(s)")


if __name__ == "__main__":
    main()
