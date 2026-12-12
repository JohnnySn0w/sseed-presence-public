#!/usr/bin/env python3
# Note: the database ingest pipeline that consumes these rows is not included in this public snapshot.
"""r09_metrics.py -- decode R09 biosignal metrics into ring_biosignals rows (T-3977).

Extends the temperature path (T-3974/T-3976) to sleep, spo2 (big-data V2) and stress,
hrv (UART SYNC cmds). Every decoder is grounded byte-for-byte in the current
Gadgetbridge YawellRing packet handler (devices/yawell/ring/YawellRingPacketHandler).

  metric       source          decode
  temperature  big-data 0x25   per-day 50B block: 1 daysAgo + 1 skip(0x1e) + 48 (t00,t30 x24h); degC=raw/10+20
  spo2         big-data 0x2a   per day: daysAgo + 24x(min,max); spo2=round((min+max)/2) per hour
  sleep        big-data 0x27   per day: daysAgo,dayBytes,start(u16),end(u16)=min-after-midnight, then (stage,minutes) pairs
  stress       UART sync 0x37  multi-packet: pkt1 from byte3 (12 vals), pkt>1 from byte2 (13 vals); 30-min spacing; 0=no sample
  hrv          UART sync 0x39  same shape as stress; value in ms

Emits ring_biosignals dicts (ts, device, metric, value, unit, raw) for the T-3926 Postgres
pipeline (tools/colmi/ring_schema.sql -- long format, no migration). Decoders are pure and
self-tested offline (--selftest). The live BLE sync + DB write reuse r09_temp.py's connect-fix
and ring_ingest.py's DB env; they need the ring at the hypervisor (T-3926 marginal-link dependency), so
verify in a live-sync session.
"""
import argparse, os, struct, sys
from datetime import datetime, timedelta
from zoneinfo import ZoneInfo

DEVICE = "R09_XXXX"

# The ring keeps wall-clock LOCAL time (set by the operator's laptop, not by us), so every
# "minutes after midnight" / daysAgo field is in the wearer's zone. Anchor day boundaries
# there and emit tz-aware ts, so Postgres (timestamptz) stores the true instant instead of
# local wall-clock labelled UTC. The reader host (the lab VM) runs UTC, which also made the
# daysAgo=0 anchor roll to the wrong day. Override with R09_TZ.
RING_TZ = ZoneInfo(os.environ.get("R09_TZ", "UTC"))

# big-data V2 dataIds / UART sync cmds
BD_TEMP, BD_SLEEP, BD_SPO2 = 0x25, 0x27, 0x2A
CMD_SYNC_STRESS, CMD_SYNC_HRV = 0x37, 0x39


def u16le(a, b):
    return (b << 8) | a  # Gadgetbridge BLETypeConversions.toUint16(lo, hi)


def _midnight(days_ago, now=None):
    """Local midnight `days_ago` days back, tz-aware in RING_TZ. Adding a timedelta to the
    result is wall-clock arithmetic and zoneinfo resolves the offset per wall time, which
    matches how the ring counts minutes from its own local midnight."""
    d = ((now or datetime.now(RING_TZ)).astimezone(RING_TZ) - timedelta(days=days_ago)).date()
    return datetime(d.year, d.month, d.day, tzinfo=RING_TZ)


def _row(ts, metric, value, unit, raw=None):
    return {"ts": ts, "device": DEVICE, "metric": metric,
            "value": float(value), "unit": unit, "raw": raw}


# ---------- big-data decoders ----------
def decode_temperature(data):
    """dataId 0x25: per-day 50B block, degC = raw/10 + 20 (raw 0 = no sample)."""
    if len(data) < 6 or data[1] != BD_TEMP:
        return []
    length = struct.unpack_from("<H", data, 2)[0]
    if length < 50:
        return []
    rows, idx = [], 6
    while idx + 50 <= 6 + length and idx + 50 <= len(data):
        days_ago = data[idx]; idx += 1
        idx += 1  # skip byte (0x1e)
        for hour in range(24):
            for minute, raw in ((0, data[idx]), (30, data[idx + 1])):
                if raw > 0:
                    ts = _midnight(days_ago) + timedelta(hours=hour, minutes=minute)
                    rows.append(_row(ts, "temperature", round(raw / 10.0 + 20, 1), "degC", raw))
            idx += 2
    return rows


def decode_spo2(data):
    """dataId 0x2a: per day daysAgo + 24x(min,max) bytes; spo2 = round((min+max)/2)."""
    if len(data) < 6 or data[1] != BD_SPO2:
        return []
    length = struct.unpack_from("<H", data, 2)[0]
    rows, idx, days_ago = [], 6, -1
    while days_ago != 0 and idx - 6 < length and idx < len(data):
        days_ago = data[idx]; idx += 1
        for hour in range(24):
            if idx + 1 >= len(data):
                break
            mn, mx = data[idx], data[idx + 1]; idx += 2
            if mn > 0 and mx > 0:
                ts = _midnight(days_ago) + timedelta(hours=hour)
                rows.append(_row(ts, "spo2", round((mn + mx) / 2.0), "pct", {"min": mn, "max": mx}))
            if idx - 6 >= length:
                break
    return rows


def decode_sleep(data):
    """dataId 0x27: sessions + stages. Emits sleep_session (duration min) + sleep_stage rows."""
    if len(data) < 7 or data[1] != BD_SLEEP:
        return []
    length = struct.unpack_from("<H", data, 2)[0]
    if length < 2:
        return []
    rows = []
    days = data[6]
    idx = 7
    for _ in range(days):
        if idx + 6 > len(data):
            break
        days_ago = data[idx]; idx += 1
        day_bytes = data[idx]; idx += 1
        sleep_start = u16le(data[idx], data[idx + 1]); idx += 2   # minutes after midnight
        sleep_end = u16le(data[idx], data[idx + 1]); idx += 2
        base = _midnight(days_ago)
        start_dt = base + timedelta(minutes=sleep_start - (1440 if sleep_start > sleep_end else 0))
        end_dt = base + timedelta(minutes=sleep_end)
        dur = int((end_dt - start_dt).total_seconds() // 60)
        rows.append(_row(start_dt, "sleep_session", dur, "min",
                         {"start": sleep_start, "end": sleep_end}))
        stage_dt = start_dt
        j = 4
        while j < day_bytes and idx + 1 < len(data):
            stage, minutes = data[idx], data[idx + 1]; idx += 2; j += 2
            if minutes > 0:
                rows.append(_row(stage_dt, "sleep_stage", stage, "type", {"minutes": minutes}))
                stage_dt += timedelta(minutes=minutes)
    return rows


# ---------- UART multi-packet sync decoders (stress / hrv) ----------
def _decode_sync(packets, metric, unit, days_ago=0, now=None):
    """Shared shape for stress(0x37)/hrv(0x39): pkt[1]=nr (0=header, 0xff=empty);
    pkt1 data from byte 3 (12 vals), later pkts from byte 2 (13 vals); 30-min spacing.
    Slots later than `now` are dropped: the ring returns all 48 slots, and the ones not yet
    reached today still hold yesterday's readings. Stored, they block today's real reading
    under the ON CONFLICT DO NOTHING insert (2026-10-07: 34 such rows, all equal to day-1)."""
    now = now or datetime.now(RING_TZ)
    rows = []
    for pkt in packets:
        if len(pkt) < 3:
            continue
        nr = pkt[1]
        if nr in (0x00, 0xFF):
            continue
        start = 3 if nr == 1 else 2
        prev = (12 * 30 + (nr - 2) * 13 * 30) if nr > 1 else 0
        for i in range(start, len(pkt) - 1):
            v = pkt[i]
            if v == 0:
                continue
            ts = _midnight(days_ago, now) + timedelta(minutes=prev + (i - start) * 30)
            if ts > now:
                continue
            rows.append(_row(ts, metric, v, unit, {"packet": nr, "byte": i}))
    return rows


def decode_stress(packets, days_ago=0, now=None):
    return _decode_sync(packets, "stress", "level", days_ago, now)


def decode_hrv(packets, days_ago=0, now=None):
    return _decode_sync(packets, "hrv", "ms", days_ago, now)


# ---------- self-test (offline gate) ----------
def _bd(data_id, payload):
    return bytes([0xBC, data_id]) + struct.pack("<H", len(payload)) + b"\x00\x00" + payload


def self_test():
    global RING_TZ
    RING_TZ = ZoneInfo("Etc/GMT-9")  # pinned fixed offset (UTC+9, no DST); the offsets asserted below assume it
    # temperature: t00=37.0 (raw170), t30=37.5 (raw175)
    blk = bytearray([0x00, 0x1E]) + bytearray(48); blk[2] = 170; blk[3] = 175
    r = decode_temperature(_bd(BD_TEMP, bytes(blk)))
    assert [x["value"] for x in r] == [37.0, 37.5], r
    assert r[0]["metric"] == "temperature" and r[0]["unit"] == "degC"

    # spo2: one day (daysAgo=0), hour0 min=95 max=99 -> 97
    payload = bytearray([0x00]) + bytearray(48)  # 1 day byte + 24x(min,max)
    payload[1], payload[2] = 95, 99
    r = decode_spo2(_bd(BD_SPO2, bytes(payload)))
    assert len(r) == 1 and r[0]["value"] == 97.0 and r[0]["metric"] == "spo2", r

    # sleep: 1 day, start 1320 (22:00), end 420 (07:00 next day), one stage type2 60min
    day = bytearray([0x00, 4 + 2])                 # daysAgo, dayBytes (4 for start/end + 2 for one stage)
    day += struct.pack("<H", 1320) + struct.pack("<H", 420)
    day += bytes([2, 60])                          # stage type=2, 60 min
    payload = bytearray([0x01]) + bytes(day)       # days-in-packet = 1
    r = decode_sleep(_bd(BD_SLEEP, bytes(payload)))
    sess = [x for x in r if x["metric"] == "sleep_session"]
    stg = [x for x in r if x["metric"] == "sleep_stage"]
    assert len(sess) == 1 and sess[0]["value"] == 540.0, sess   # 22:00 -> 07:00 = 540 min
    assert len(stg) == 1 and stg[0]["value"] == 2.0 and stg[0]["raw"]["minutes"] == 60, stg

    # stress: packet 1 (from byte 3), values [40,0,55] -> 40 at 0min, 55 at 60min (skip 0)
    eod = datetime(2026, 9, 25, 23, 59, tzinfo=RING_TZ)            # pinned: every slot is past
    pkt1 = bytes([CMD_SYNC_STRESS, 0x01, 0x00, 40, 0, 55, 0x00])
    r = decode_stress([pkt1], now=eod)
    assert [x["value"] for x in r] == [40.0, 55.0], r
    assert (r[1]["ts"] - r[0]["ts"]) == timedelta(minutes=60)   # 2 slots * 30 min

    # hrv: packet 2 (from byte 2), first value at 12*30=360 min
    pkt2 = bytes([CMD_SYNC_HRV, 0x02, 42, 0x00])
    r = decode_hrv([pkt2], now=eod)
    assert len(r) == 1 and r[0]["value"] == 42.0 and r[0]["unit"] == "ms", r
    assert r[0]["ts"] == _midnight(0, eod) + timedelta(minutes=360), r

    # not-yet-reached slots (stale day-1 values in the ring buffer) are dropped: at 00:45 only
    # the 00:00 slot is past, so the 01:00 reading in pkt1 is not stored
    early = datetime(2026, 9, 25, 0, 45, tzinfo=RING_TZ)
    assert [x["value"] for x in decode_stress([pkt1], now=early)] == [40.0]
    assert decode_hrv([pkt2], now=early) == []

    # tz: every ts is aware and anchored to RING_TZ local midnight (not the host's UTC day)
    assert all(x["ts"].tzinfo is not None for x in r)
    late = datetime(2026, 9, 26, 3, 30, tzinfo=ZoneInfo("UTC"))   # 12:30 on 09-26 in the pinned zone
    m = _midnight(0, now=late)
    assert (m.year, m.month, m.day, m.hour) == (2026, 9, 26, 0) and m.utcoffset() == timedelta(hours=9), m
    assert _midnight(0, now=datetime(2026, 1, 15, 12, tzinfo=ZoneInfo("UTC"))).utcoffset() == timedelta(hours=9)

    # empty/header packets ignored
    assert decode_stress([bytes([CMD_SYNC_STRESS, 0x00, 0x04]), bytes([CMD_SYNC_STRESS, 0xFF])]) == []
    print("self-test OK (temperature + spo2 + sleep + stress + hrv decoders, tz-aware)")


def main():
    ap = argparse.ArgumentParser(description="R09 biosignal metric decoders (T-3977)")
    ap.add_argument("--selftest", action="store_true", help="run offline decoder self-test and exit")
    args = ap.parse_args()
    self_test()
    if args.selftest:
        return
    print("live BLE sync + Postgres write: run in a live-sync session (ring at the hypervisor). "
          "Decoders validated above; wire to r09_temp.py's reader + ring_ingest.py's DB env.")


if __name__ == "__main__":
    main()
