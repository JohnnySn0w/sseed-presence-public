#!/usr/bin/env python3
"""
SUPERSEDED / HYPOTHESIS DISPROVEN (2026-09-30 live test). This standalone client assumed
SET_PUSH_DIAL(showDial) drives the display and lacks the required on-connect BIND (0x60).
The live test found this badge does NOT implement push-dial and rejects still-image pushes
(error-08); see notes/2026-09-30-t4312-stock-set-push-dial-index.md "LIVE TEST RESULT". Kept
only as a record of the frame builder. For real badge BLE use the laptop qix_push.py stack.

qix_set_dial.py -- H01/E92 badge: read or set the DISPLAYED gallery image by index
over the stock ZRun "QIX" BLE stack. No CFW, no flash.

Background (T-4312, T-4414 RE): the stock firmware exposes SET_PUSH_DIAL (opcode 0x1C)
on the QIX stack (service C2E6FD00, write FD02, notify FD01). Its 4-byte payload is
[type, totalDial, isShow, showDial], where showDial is the index of the stored image to
display. The ZRun app only ever drives the gallery by physical swipe, so this command is
present in firmware but unused by the UI; sending it directly should jump to any index.
Frame + semantics ported verbatim from com/qix/library/sdk/BTCommandManager.java
(sendCommandData / sendRequestConfigCommandData / getFlagStatus / getCheck) and
ReceiveCommandParse.pushDialReturnParse (the 4-byte [type,total,isShow,showDial] layout).

STATUS: the live BLE run is RESERVED (needs the operator at the laptop + the badge awake,
T-4028 discipline). Default is --dry-run, which prints the exact frames without touching
a radio, so the port can be verified with no hardware. A live run requires --live.

Usage:
  python3 qix_set_dial.py --dry-run --index 3            # print the SET frame for index 3
  python3 qix_set_dial.py --dry-run --query              # print the GET frame
  python3 qix_set_dial.py --live --addr 00:00:5E:00:53:8C --query          # read current
  python3 qix_set_dial.py --live --addr 00:00:5E:00:53:8C --index 3        # jump to index 3
"""
import argparse
import sys

# QIX GATT (com/qix/library/bluetooth/ConstantsUUID.java)
SVC  = "c2e6fd00-e966-1000-8000-bef9c223df6a"
FD01 = "c2e6fd01-e966-1000-8000-bef9c223df6a"  # NOTIFY: badge -> app
FD02 = "c2e6fd02-e966-1000-8000-bef9c223df6a"  # WRITE : app -> badge

COMMAND_MARK      = 0x9E
CMD_SET_PUSH_DIAL = 0x1C  # 28

_seq = 0  # 4-bit rolling sequence, mirrors BTCommandManager.serialNumber


def _flag(request: bool, spans20: bool, cmd_path: bool, ota_path: bool) -> int:
    """getFlagStatus: bit7=request, bits3..6=rolling seq(0..15), bit2=spans>20, bit1=cmd, bit0=ota."""
    global _seq
    if _seq == 16:
        _seq = 0
    f = ((1 if request else 0) << 7) | ((_seq & 0xF) << 3) \
        | ((1 if spans20 else 0) << 2) | ((1 if cmd_path else 0) << 1) | (1 if ota_path else 0)
    _seq += 1
    return f & 0xFF


def _check(inner: bytes) -> int:
    """getCheck: 8-bit additive sum of the whole inner frame."""
    s = inner[0]
    for b in inner[1:]:
        s = (s + b) & 0xFF
    return s & 0xFF


def build_frame(opcode: int, payload: bytes, request: bool) -> bytes:
    """Verbatim sendCommandData (request=False) / sendRequestConfigCommandData (request=True)."""
    spans20 = (len(payload) + 6) > 20
    inner = bytes([_flag(request, spans20, True, False), opcode,
                   len(payload) & 0xFF, (len(payload) >> 8) & 0xFF]) + payload
    return bytes([COMMAND_MARK, _check(inner)]) + inner


def set_dial_frame(type_: int, total: int, is_show: int, show_dial: int) -> bytes:
    return build_frame(CMD_SET_PUSH_DIAL,
                       bytes([type_ & 0xFF, total & 0xFF, is_show & 0xFF, show_dial & 0xFF]),
                       request=False)


def get_dial_frame() -> bytes:
    return build_frame(CMD_SET_PUSH_DIAL, b"", request=True)


def parse_push_dial(resp: bytes):
    """ReceiveCommandParse.pushDialReturnParse: the 4-byte payload is [type,total,isShow,showDial].
    resp here is the payload (frame[6:6+len]); returns the dict or None."""
    if len(resp) != 4:
        return None
    return {"type": resp[0], "totalDial": resp[1], "isShow": resp[2], "showDial": resp[3]}


def _selftest():
    # Frame construction self-check (no hardware). seq resets so output is deterministic.
    global _seq
    _seq = 0
    f = set_dial_frame(type_=5, total=8, is_show=1, show_dial=3)
    # expected: 9E <chk> <flags> 1C 04 00 05 08 01 03
    inner = bytes([0x00 | (0 << 3) | 0x02, 0x1C, 0x04, 0x00, 5, 8, 1, 3])  # seq=0, cmd path, not request
    exp = bytes([0x9E, _check(inner)]) + inner
    assert f == exp, f"SET frame mismatch: {f.hex()} != {exp.hex()}"
    _seq = 0
    g = get_dial_frame()
    inner_g = bytes([0x80 | (0 << 3) | 0x02, 0x1C, 0x00, 0x00])  # request bit set
    exp_g = bytes([0x9E, _check(inner_g)]) + inner_g
    assert g == exp_g, f"GET frame mismatch: {g.hex()} != {exp_g.hex()}"
    print("selftest OK")
    print(f"  SET index=3 (type5,total8,show=1): {f.hex(' ')}")
    print(f"  GET current dial info           : {g.hex(' ')}")


async def _run_live(addr, index, is_show, type_, total, do_query, timeout):
    import asyncio
    from bleak import BleakClient
    got = {}

    def on_notify(_h, data: bytearray):
        b = bytes(data)
        if len(b) >= 6 and b[0] == COMMAND_MARK and b[3] == CMD_SET_PUSH_DIAL:
            plen = b[4] | (b[5] << 8)
            got["dial"] = parse_push_dial(b[6:6 + plen])
        got.setdefault("raw", []).append(b.hex())

    async with BleakClient(addr, timeout=timeout) as client:
        await asyncio.wait_for(client.start_notify(FD01, on_notify), timeout=timeout)
        # Always query first so we know current [type,total,isShow,showDial].
        await asyncio.wait_for(client.write_gatt_char(FD02, get_dial_frame(), response=True), timeout=timeout)
        await asyncio.sleep(0.6)
        print("current:", got.get("dial"), "raw:", got.get("raw"))
        if not do_query and index is not None:
            cur = got.get("dial") or {}
            t = type_ if type_ is not None else cur.get("type", 5)
            n = total if total is not None else cur.get("totalDial", 0)
            frame = set_dial_frame(t, n, is_show, index)
            print("sending SET:", frame.hex(" "))
            got["raw"] = []
            await asyncio.wait_for(client.write_gatt_char(FD02, frame, response=True), timeout=timeout)
            await asyncio.sleep(0.8)
            print("after set:", got.get("dial"), "raw:", got.get("raw"))
        await asyncio.wait_for(client.stop_notify(FD01), timeout=timeout)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--live", action="store_true", help="actually connect (RESERVED: The operator + badge present)")
    ap.add_argument("--dry-run", action="store_true", help="print frames only, no radio (default)")
    ap.add_argument("--addr", default="00:00:5E:00:53:8C", help="H01 BLE address")
    ap.add_argument("--index", type=int, default=None, help="showDial index to display")
    ap.add_argument("--show", type=int, default=1, help="isShow flag (default 1)")
    ap.add_argument("--type", type=int, default=None, help="dial type byte (default: keep current)")
    ap.add_argument("--total", type=int, default=None, help="totalDial byte (default: keep current)")
    ap.add_argument("--query", action="store_true", help="only read current [type,total,isShow,showDial]")
    ap.add_argument("--timeout", type=float, default=15.0)
    args = ap.parse_args()

    if not args.live:
        _selftest()
        if args.index is not None:
            print(f"  SET (requested) index={args.index} show={args.show}: "
                  f"{set_dial_frame(args.type or 5, args.total or 0, args.show, args.index).hex(' ')}")
        return

    # Live path: strict one-shot exit + watchdog (T-4028: never orphan a BLE op).
    import asyncio, threading, os

    def _watchdog():
        import time
        time.sleep(args.timeout + 10)
        os._exit(2)  # hard-kill if anything hung in bleak/WinRT discover

    threading.Thread(target=_watchdog, daemon=True).start()
    try:
        asyncio.run(asyncio.wait_for(
            _run_live(args.addr, args.index, args.show, args.type, args.total, args.query, args.timeout),
            timeout=args.timeout + 5))
    finally:
        os._exit(0)


if __name__ == "__main__":
    main()
