#!/usr/bin/env python3
# Note: the database ingest pipeline this tool feeds is not included in this public snapshot.
"""r09_full_sync.py -- pull ALL R09 metrics into ring_biosignals (T-3977 live wiring).

Combines r09_readall.py's big-data + UART-sync collection, r09_metrics.py's decoders,
and ring_ingest.py's Postgres write. Big-data (temp 0x25, sleep 0x27, spo2 0x2a) over the
de5bf728 service; stress 0x37 / hrv 0x39 over the 6e40fff0 UART. Marginal-link hardened
(retry connect + settle + start_notify retry). Idempotent insert (ON CONFLICT DO NOTHING).
Run on the lab VM (ring at the hypervisor), alongside r09_metrics.py.
"""
import argparse, asyncio, json, os, struct, datetime
from bleak import BleakClient
import r09_metrics as M

RING_MAC = "00:00:5E:00:53:02"
UART_TX = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"
UART_RX = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"
BD_SVC = "de5bf728-d711-4e47-af26-65e3012a5dc7"
BD_CMD = "de5bf72a-d711-4e47-af26-65e3012a5dc7"
BD_NOTIFY = "de5bf729-d711-4e47-af26-65e3012a5dc7"
ENV_PATH = os.path.expanduser("~/ring_db.env")


def _crc16_modbus(data):
    c = 0xFFFF
    for b in data:
        c ^= b
        for _ in range(8):
            c = (c >> 1) ^ 0xA001 if c & 1 else c >> 1
    return c


def bd_request(t, payload=b"\xff"):
    """QRing LargeDataHandler.addHeader: BC type len16 crc16(payload) payload, little-endian.
    The default payload [0xFF] (all days) gives the old fixed request BC t 01 00 FF 00 FF."""
    payload = bytes(payload)
    return bytes([0xBC, t & 0xFF]) + struct.pack("<HH", len(payload), _crc16_modbus(payload)) + payload


# Per-type request payload on firmware 3.10.21 (notes/2026-10-08-r09-qring-bigdata-request-map.md):
# sleep needs the app's [all-days, new-protocol] pair or the ring returns zero days.
BD_PAYLOAD = {0x25: b"\xff", 0x27: b"\xff\x01", 0x2A: b"\xff"}


def make_packet(cmd, data=b""):
    pkt = bytearray(16)
    pkt[0] = cmd & 0xFF
    for i, b in enumerate(bytes(data)[:14]):
        pkt[1 + i] = b & 0xFF
    pkt[15] = sum(pkt[:15]) & 0xFF
    return bytes(pkt)


def load_env():
    env = {}
    with open(ENV_PATH) as fh:
        for line in fh:
            line = line.strip()
            if line and not line.startswith("#") and "=" in line:
                k, _, v = line.partition("=")
                env[k] = v
    return env


def insert_samples(env, rows):
    if not rows:
        return 0
    import psycopg
    norm = []
    for r in rows:
        rr = dict(r)
        rr["raw"] = json.dumps(rr["raw"]) if rr.get("raw") is not None else None
        norm.append(rr)
    conn = psycopg.connect(host=env["RING_DB_HOST"], dbname=env["RING_DB_NAME"],
                           user=env["RING_DB_USER"], password=env["RING_DB_PW"], connect_timeout=10)
    with conn, conn.cursor() as cur:
        cur.executemany(
            "INSERT INTO ring_biosignals (ts, device, metric, value, unit, raw) "
            "VALUES (%(ts)s, %(device)s, %(metric)s, %(value)s, %(unit)s, %(raw)s) "
            "ON CONFLICT (device, metric, ts) DO NOTHING", norm)
    conn.close()
    return len(norm)


async def _sync_once(client, settle, per_timeout):
    await asyncio.sleep(settle)
    if client.services.get_service(BD_SVC) is None:
        raise RuntimeError("big-data service absent")
    bd_buf = {"data": None}
    bd_q = asyncio.Queue()
    uart_pkts = []

    def on_bd(_c, data):
        data = bytes(data)
        if bd_buf["data"] is not None:
            bd_buf["data"].extend(data)
            data = bytes(bd_buf["data"])
        if len(data) < 6:
            bd_buf["data"] = bytearray(data)
            return
        length = struct.unpack_from("<H", data, 2)[0]
        if len(data) < length + 6:
            bd_buf["data"] = bytearray(data)
            return
        bd_buf["data"] = None
        bd_q.put_nowait(bytes(data))

    def on_tx(_c, data):
        uart_pkts.append(bytes(data))

    for i in range(4):
        try:
            await client.start_notify(UART_TX, on_tx)
            await asyncio.sleep(0.3)
            await client.start_notify(BD_NOTIFY, on_bd)
            break
        except Exception as e:
            if i == 3:
                raise
            print(f"  start_notify retry {i + 1}/3 after: {e}")
            await asyncio.sleep(1.5)

    rows, got = [], {}
    for data_id, decoder, name in ((0x25, M.decode_temperature, "temperature"),
                                   (0x27, M.decode_sleep, "sleep"),
                                   (0x2A, M.decode_spo2, "spo2")):
        bd_buf["data"] = None
        while not bd_q.empty():
            bd_q.get_nowait()
        try:
            await client.write_gatt_char(BD_CMD, bd_request(data_id, BD_PAYLOAD[data_id]), response=False)
            # The ring may answer with several frames (temperature: one per day) plus frames of
            # other types (sleep also sends 0x3E). Keep every frame of this type until quiet.
            frames, wait = [], per_timeout
            while True:
                try:
                    resp = await asyncio.wait_for(bd_q.get(), timeout=wait)
                except asyncio.TimeoutError:
                    break
                if len(resp) > 1 and resp[1] == data_id:
                    frames.append(resp)
                    wait = 1.5
            if not frames:
                got[name] = "timeout"
                continue
            dec = [r for f in frames for r in decoder(f)]
            rows += dec
            got[name] = len(dec)
        except Exception as e:
            got[name] = f"err:{e}"

    for cmd, decoder, name in ((0x37, M.decode_stress, "stress"), (0x39, M.decode_hrv, "hrv")):
        uart_pkts.clear()
        try:
            await client.write_gatt_char(UART_RX, make_packet(cmd), response=False)
            await asyncio.sleep(3.5)
            pkts = [p for p in uart_pkts if len(p) >= 3 and (p[0] & 0x7F) == cmd]
            dec = decoder(pkts)
            rows += dec
            got[name] = len(dec)
        except Exception as e:
            got[name] = f"err:{e}"

    # Drop not-yet-reached slots (a day block can carry stale values, cf. T-4688) and duplicates.
    now = datetime.datetime.now(datetime.timezone.utc)
    seen, kept = set(), []
    for r in rows:
        ts = r["ts"]
        key = (r["metric"], ts)
        if ts > now or key in seen:
            continue
        seen.add(key)
        kept.append(r)
    return kept, got


async def sync(attempts, settle, per_timeout):
    last = None
    for a in range(1, attempts + 1):
        try:
            async with BleakClient(RING_MAC) as client:
                print(f"[attempt {a}] connected: {client.is_connected}")
                return await _sync_once(client, settle, per_timeout)
        except Exception as e:
            last = e
            print(f"[attempt {a}/{attempts}] failed: {e}")
            await asyncio.sleep(2.0)
    raise last


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--attempts", type=int, default=6)
    ap.add_argument("--settle", type=float, default=2.0)
    ap.add_argument("--timeout", type=float, default=4.0)
    ap.add_argument("--dry", action="store_true", help="decode but do not write DB")
    a = ap.parse_args()
    rows, got = asyncio.run(sync(a.attempts, a.settle, a.timeout))
    print("collected:", got)
    by = {}
    for r in rows:
        by[r["metric"]] = by.get(r["metric"], 0) + 1
    print("decoded rows by metric:", by)
    if a.dry:
        print("DRY: not writing")
        return
    n = insert_samples(load_env(), rows)
    print(f"STORED {n} samples: {by}")


if __name__ == "__main__":
    main()
