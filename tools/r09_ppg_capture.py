#!/usr/bin/env python3
"""r09_ppg_capture.py -- R09 battery-drain logger + raw-PPG capture (T-3973).

Two uses, same tool (so baseline and treatment are apples-to-apples):
  * BASELINE (stock FW, now): logs battery drain under a sustained connection + realtime HR.
    No a1 06 packets appear (no CFW), but the drain is the watermark.
  * TREATMENT (post-CFW): same run, now also counts/decodes the a1 06 raw-PPG stream.

Built for a long UNATTENDED run (1-2 h): samples battery on an interval (a drain CURVE, not
just endpoints), keeps realtime HR alive, AUTO-RECONNECTS if the BLE link blips, tolerates
per-op errors, and logs everything timestamped to a file.

Packet formats:
  a1 06 raw-PPG (our emit): byte0=0xa1 byte1=0x06 [2:4]=rawA(u16 LE) [4:6]=rawB(u16 LE)
    [6:15]=0 [15]=sum(0..14)&0xff.  rawA/rawB = raw pre-VC30F optical counts.
  CMD_BATTERY 0x03 reply (UART notify): byte0=0x03 (async bit may be set), byte1=level%, byte2=charging.

The PPG frame runs while the ring measures HR; --trigger-hr starts realtime HR (CMD 0x1e) and
re-sends it as a keepalive. Worn ring required for a real optical signal. Vendor-cmd + reads
only, no flashing. Deps: bleak.

Example (baseline, ~90 min, sample every 5 min):
  py r09_ppg_capture.py --address 00:00:5E:00:53:02 --trigger-hr --seconds 5400 --sample-interval 300
"""
import argparse, asyncio, os, sys, time
from datetime import datetime

UART_TX = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"   # notify (ring -> app)
UART_RX = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"   # write (app -> ring)

A1, SUBTYPE_RAWPPG = 0xA1, 0x06
CMD_BATTERY, CMD_REALTIME_HR = 0x03, 0x1E
CMD_START_REAL_TIME = 105          # 0x69: [reading_type, action] -- action 1 = START
RT_HEART_RATE, RT_ACTION_START = 1, 1
RT_CONTINUE_BYTE = 0x33            # CMD_REALTIME_HR keepalive payload ('3'), per colmi real_time.py


def build_cmd(*payload: int) -> bytes:
    pkt = bytearray(16)
    for i, b in enumerate(payload):
        pkt[i] = b & 0xFF
    pkt[15] = sum(pkt[:15]) & 0xFF
    return bytes(pkt)


def decode_a106(pkt: bytes):
    """Return (rawA, rawB) from an a1 06 packet (checksum-verified), or None."""
    if len(pkt) < 16 or pkt[0] != A1 or pkt[1] != SUBTYPE_RAWPPG:
        return None
    if pkt[15] != (sum(pkt[:15]) & 0xFF):
        return None
    return (pkt[2] | (pkt[3] << 8), pkt[4] | (pkt[5] << 8))


def parse_battery(pkt: bytes):
    """Return (level_pct, charging) from a CMD_BATTERY reply, or None."""
    if len(pkt) < 3 or (pkt[0] & 0x7F) != CMD_BATTERY:
        return None
    return pkt[1], bool(pkt[2] == 1)


async def _read_battery(client, tx_queue):
    while not tx_queue.empty():
        tx_queue.get_nowait()
    await client.write_gatt_char(UART_RX, build_cmd(CMD_BATTERY), response=False)
    try:
        while True:
            pkt = await asyncio.wait_for(tx_queue.get(), timeout=6.0)
            b = parse_battery(pkt)
            if b is not None:
                return b
    except asyncio.TimeoutError:
        return None


async def run_drain(address, total_s, sample_interval, trigger_hr, hr_enable, hr_keepalive, logpath):
    from bleak import BleakClient

    t_start = time.monotonic()
    t_end = t_start + total_s
    samples = []          # (elapsed_s, level, charging)
    total_ppg = [0]
    logf = open(logpath, "a", buffering=1)

    def log(msg):
        line = f"{datetime.now():%Y-%m-%d %H:%M:%S}  {msg}"
        print(line); logf.write(line + "\n")

    log(f"=== drain run: addr={address} total={total_s}s sample={sample_interval}s "
        f"trigger_hr={trigger_hr} ===")

    while time.monotonic() < t_end:
        try:
            async with BleakClient(address, timeout=20.0) as client:
                log(f"connected: {client.is_connected}")
                tx_queue: asyncio.Queue = asyncio.Queue()
                ppg_since = [0]

                def on_tx(_c, data):
                    d = bytes(data)
                    if decode_a106(d) is not None:
                        ppg_since[0] += 1; total_ppg[0] += 1
                    else:
                        tx_queue.put_nowait(d)

                await client.start_notify(UART_TX, on_tx)
                if trigger_hr:  # START the optical measurement; the a1-06 emit only runs while HR measures.
                    await client.write_gatt_char(
                        UART_RX, build_cmd(CMD_START_REAL_TIME, RT_HEART_RATE, RT_ACTION_START),
                        response=False)
                last_hr = 0.0
                last_bat = -1e9
                while time.monotonic() < t_end and client.is_connected:
                    tnow = time.monotonic()
                    if trigger_hr and (tnow - last_hr) >= hr_keepalive:
                        try:  # keepalive: CMD_REALTIME_HR with the continue byte (NOT a start command)
                            await client.write_gatt_char(UART_RX, build_cmd(CMD_REALTIME_HR, RT_CONTINUE_BYTE),
                                                         response=False)
                        except Exception as e:
                            log(f"hr-keepalive err: {e}")
                        last_hr = tnow
                    if (tnow - last_bat) >= sample_interval:
                        bat = await _read_battery(client, tx_queue)
                        elapsed = tnow - t_start
                        n = ppg_since[0]; ppg_since[0] = 0
                        if bat is not None:
                            samples.append((elapsed, bat[0], bat[1]))
                            log(f"t={elapsed:6.0f}s  battery={bat[0]}%%  charging={bat[1]}  "
                                f"ppg_pkts(+{sample_interval:.0f}s)={n}  total_ppg={total_ppg[0]}")
                        else:
                            log(f"t={elapsed:6.0f}s  battery=READ-FAILED  ppg+={n}")
                        last_bat = tnow
                    await asyncio.sleep(min(hr_keepalive, 5.0))
                try:
                    await client.stop_notify(UART_TX)
                except Exception:
                    pass
        except Exception as e:
            log(f"disconnect/err: {e}; reconnecting in 10s")
            await asyncio.sleep(10)

    # ---- summary ----
    log("=== run complete ===")
    if len(samples) >= 2:
        (e0, l0, _), (e1, l1, _) = samples[0], samples[-1]
        dt_h = (e1 - e0) / 3600.0
        drop = l0 - l1
        rate = drop / dt_h if dt_h > 0 else 0.0
        log(f"battery {l0}%% -> {l1}%% over {(e1-e0)/60:.0f} min  = {drop}%% "
            f"({rate:.1f} %%/hr){'  [coarse: drop<=1, run longer]' if drop <= 1 else ''}")
        log(f"total a1 06 raw-PPG packets: {total_ppg[0]}"
            + ("  (0 -> stock FW / not worn / HR idle)" if total_ppg[0] == 0 else ""))
    else:
        log("not enough battery samples for a rate (link never held long enough?)")
    log(f"log saved: {os.path.abspath(logpath)}")
    logf.close()


def self_test():
    pkt = bytes([0xA1, 0x06, 0xCD, 0xAB, 0x34, 0x12]) + bytes(9)
    pkt = pkt + bytes([sum(pkt) & 0xFF])
    assert decode_a106(pkt) == (0xABCD, 0x1234), decode_a106(pkt)
    assert decode_a106(pkt[:15] + b"\x00") is None            # bad checksum
    assert decode_a106(bytes([0xA1, 0x03]) + bytes(14)) is None  # wrong subtype
    assert parse_battery(bytes([0x83, 87, 1])) == (87, True)
    assert parse_battery(bytes([0x03, 100, 0])) == (100, False)
    assert parse_battery(bytes([0x73, 50, 0])) is None
    b = build_cmd(CMD_BATTERY)
    assert len(b) == 16 and b[0] == 0x03 and b[15] == 0x03
    print("self-test OK (a1 06 decode + checksum + battery parse + cmd framing)")


def main():
    ap = argparse.ArgumentParser(description="R09 battery-drain logger + raw-PPG capture")
    ap.add_argument("--address", help="ring BLE address (MAC/UUID)")
    ap.add_argument("--seconds", type=float, default=5400.0, help="total window (default 5400 = 90 min)")
    ap.add_argument("--sample-interval", type=float, default=300.0, help="battery-sample cadence sec (default 300)")
    ap.add_argument("--trigger-hr", action="store_true", help="start + keepalive realtime HR (drives the PPG frame)")
    ap.add_argument("--hr-enable", type=lambda x: int(x, 0), default=0x01, help="realtime-HR enable byte (default 0x01)")
    ap.add_argument("--hr-keepalive", type=float, default=20.0, help="realtime-HR re-send interval sec (default 20)")
    ap.add_argument("--log", help="log file path (default r09_drain_<ts>.log in cwd)")
    ap.add_argument("--self-test", action="store_true", help="offline self-test and exit")
    args = ap.parse_args()

    self_test()
    if args.self_test:
        return
    if not args.address:
        ap.error("give --address (or --self-test)")
    logpath = args.log or f"r09_drain_{datetime.now():%Y%m%d_%H%M%S}.log"
    print(f"logging to {os.path.abspath(logpath)}  (Ctrl-C to stop early)")
    try:
        asyncio.run(run_drain(args.address, args.seconds, args.sample_interval,
                              args.trigger_hr, args.hr_enable, args.hr_keepalive, logpath))
    except KeyboardInterrupt:
        print("\nstopped by user")


if __name__ == "__main__":
    main()
