#!/usr/bin/env python3
"""mc_snapshot.py - READ-ONLY state snapshot of the MoniCard over stock BLE CONTROL.

Captures every no-arg CONTROL getter so we have a pre-write baseline before probing
SET_CARD_INFO (opcode 14). Pure reads: cannot corrupt state. Bounded (asyncio.wait_for),
disposed (async-with), hard os._exit watchdog -- T-4028 discipline.

Frame encoding mirrors mc.py exactly: enc(cat,cmd,data) = [cat][0][len(m):u16] + [cmd:u16][len(data):u16] + data.
Reads use data = bytes([1,0]) (sub-opcode 1 = read), the empirically-proven convention.
"""
import argparse, asyncio, os, struct, sys, json, time
sys.path.insert(0, r"C:\Users\<user>\mcota")
import mc_ota  # arm_watchdog, DATA_CHAR_UUID

DATA_CHAR = mc_ota.DATA_CHAR_UUID

READS = [
    (20, "GET_VERSION"), (18, "GET_SERIAL_NUMBER"), (22, "GET_BATTERY"),
    (24, "CONTROL_INFO"), (16, "READ_CARD_INFO"), (36, "READ_CARDS_COUNT"),
    (32, "GET_FS_INFO"), (44, "READ_CAROUSEL"),
    (10, "undoc10"), (12, "undoc12"), (26, "undoc26"), (28, "undoc28"), (30, "undoc30"),
]

def enc(cat, cmd, data=b""):
    m = struct.pack("<HH", cmd, len(data)) + data
    return struct.pack("<BBH", cat, 0, len(m)) + m

def dec(frame):
    if len(frame) < 6:
        return None, frame
    cat, _, plen = struct.unpack_from("<BBH", frame, 0)
    payload = frame[4:4 + plen]
    if len(payload) < 2:
        return None, payload
    cmd = struct.unpack_from("<H", payload, 0)[0]
    return cmd, payload[2:]

async def run(args):
    from bleak import BleakClient, BleakScanner
    mc_ota.arm_watchdog(220, "mc_snapshot")
    print("[*] scanning for %s ..." % args.address, flush=True)
    dev = await asyncio.wait_for(BleakScanner.find_device_by_address(args.address, timeout=20), timeout=25)
    if dev is None:
        print("[!] device not found (asleep? press a button)", flush=True); os._exit(3)
    snapshot = {"address": args.address, "ts": time.strftime("%Y-%m-%dT%H:%M:%S"), "reads": {}}
    async with BleakClient(dev) as client:
        print("[+] connected: %s" % client.is_connected, flush=True)
        inbox = []
        await asyncio.wait_for(client.start_notify(DATA_CHAR, lambda _c, d: inbox.append(bytes(d))), timeout=20)

        async def read_once(cmd, want, deadline=2.5):
            """Send read cmd (write-with-response), wait for a notify frame whose
            resp_cmd == want, scanning every frame in the inbox. Else (None,b'')."""
            inbox.clear()
            await asyncio.wait_for(client.write_gatt_char(DATA_CHAR, enc(31, cmd, bytes([1])), response=True), timeout=15)
            t0 = time.time()
            while time.time() - t0 < deadline:
                await asyncio.sleep(0.05)
                for entry in list(inbox):
                    rcmd, rdata = dec(entry)
                    if rcmd == want:
                        return rcmd, rdata
            # nothing matched: return the first decodable frame for diagnostics
            for entry in list(inbox):
                rcmd, rdata = dec(entry)
                if rcmd is not None:
                    return rcmd, rdata
            return None, b""

        # warm up the link (first read after connect often drops)
        await read_once(20, 21)
        await asyncio.sleep(0.2)

        for cmd, name in READS:
            want = cmd + 1
            rcmd, rdata = (None, b"")
            for attempt in range(3):
                rcmd, rdata = await read_once(cmd, want)
                if rcmd == want:
                    break
                await asyncio.sleep(0.25)
            hexs = rdata.hex()
            try:
                txt = rdata.decode("utf-8")
            except Exception:
                txt = ""
            ok = "OK" if rcmd == want else "MISS"
            print("  [%2d %-18s] %-4s resp_cmd=%s data=%s  utf8=%r" % (cmd, name, ok, rcmd, hexs, txt), flush=True)
            snapshot["reads"][name] = {"req": cmd, "resp_cmd": rcmd, "hex": hexs, "utf8": txt, "matched": rcmd == want}
        try:
            await asyncio.wait_for(client.stop_notify(DATA_CHAR), timeout=8)
        except Exception:
            pass
    with open(args.out, "w", encoding="utf-8") as f:
        json.dump(snapshot, f, ensure_ascii=False, indent=2)
    print("[done] snapshot -> %s" % args.out, flush=True)
    os._exit(0)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--address", default="00:00:5E:00:53:6E")
    ap.add_argument("--out", default=r"C:\Users\<user>\mcota\mc_state_snapshot.json")
    asyncio.run(run(ap.parse_args()))

if __name__ == "__main__":
    main()
