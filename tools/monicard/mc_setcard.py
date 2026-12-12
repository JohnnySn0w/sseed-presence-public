#!/usr/bin/env python3
"""mc_setcard.py - set the MoniCard OWN card via SET_CARD_INFO (CONTROL opcode 14).

Per mc3.py (the RE author's client): opcode 14 takes a RAW UTF-8 string, no sub-opcode.
This reads the card state BEFORE, sends ONE write, reads AFTER, so the effect is proven
by read-back. Bounded (wait_for) + disposed (async-with) + os._exit watchdog (T-4028).

  --text "..."        the string to write (default the target link)
  --prepend-subop     prepend a 0x02 write sub-opcode byte (alternative convention)
  --dry-run           print the exact frame bytes, do NOT connect/write
"""
import argparse, asyncio, os, struct, sys, time
sys.path.insert(0, r"C:\Users\<user>\mcota")
import mc_ota
DATA_CHAR = mc_ota.DATA_CHAR_UUID

def enc(cat, cmd, data=b""):
    m = struct.pack("<HH", cmd, len(data)) + data
    return struct.pack("<BBH", cat, 0, len(m)) + m

def dec(f):
    if len(f) < 6: return None, b""
    cat, _, plen = struct.unpack_from("<BBH", f, 0)
    p = f[4:4 + plen]
    if len(p) < 2: return None, b""
    return struct.unpack_from("<H", p, 0)[0], p[2:]

async def read_op(client, inbox, cmd, want, deadline=2.5):
    inbox.clear()
    await asyncio.wait_for(client.write_gatt_char(DATA_CHAR, enc(31, cmd, bytes([1])), response=True), timeout=15)
    t0 = time.time()
    while time.time() - t0 < deadline:
        await asyncio.sleep(0.05)
        for e in list(inbox):
            rc, rd = dec(e)
            if rc == want: return rc, rd
    for e in list(inbox):
        rc, rd = dec(e)
        if rc is not None: return rc, rd
    return None, b""

async def snap(client, inbox, tag):
    r14 = await read_op(client, inbox, 14, 15)
    r16 = await read_op(client, inbox, 16, 17)
    r38 = await read_op(client, inbox, 38, 39)
    def show(name, r):
        rc, rd = r
        try: a = rd.decode("utf-8")
        except Exception: a = ""
        print("    %-16s resp=%s hex=%s utf8=%r" % (name, rc, rd.hex(), a), flush=True)
    print("  [%s]" % tag, flush=True)
    show("SET_CARD_INFO/14", r14); show("READ_CARD_INFO/16", r16); show("CARD_BY_ID/38", r38)
    return {"14": r14, "16": r16, "38": r38}

def enc_nolen(cat, cmd, data=b""):
    # opcode-14 write per mc-re: payload = [cmd:u16] + data, NO inner data_len field
    m = struct.pack("<H", cmd) + data
    return struct.pack("<BBH", cat, 0, len(m)) + m

async def run(args):
    from bleak import BleakClient, BleakScanner
    mc_ota.arm_watchdog(120, "mc_setcard")
    content = args.text.replace("\\n", "\n")
    payload = content.encode("utf-8")
    if args.prepend_subop:
        payload = bytes([2]) + payload
    frame = enc_nolen(31, 14, payload) if args.no_datalen else enc(31, 14, payload)
    print("[frame] SET_CARD_INFO text=%r prepend_subop=%s" % (args.text, args.prepend_subop), flush=True)
    print("[frame] data=%s (%d bytes)  full_frame=%s" % (payload.hex(), len(payload), frame.hex()), flush=True)
    if args.dry_run:
        print("[dry-run] not connecting.", flush=True); os._exit(0)
    print("[*] scanning ...", flush=True)
    dev = await asyncio.wait_for(BleakScanner.find_device_by_address(args.address, timeout=20), timeout=25)
    if dev is None:
        print("[!] not found (wake the badge)", flush=True); os._exit(3)
    async with BleakClient(dev) as client:
        print("[+] connected: %s" % client.is_connected, flush=True)
        inbox = []
        await asyncio.wait_for(client.start_notify(DATA_CHAR, lambda _c, d: inbox.append(bytes(d))), timeout=20)
        await read_op(client, inbox, 20, 21)  # warmup
        before = await snap(client, inbox, "BEFORE")
        print("[*] writing SET_CARD_INFO ...", flush=True)
        inbox.clear()
        await asyncio.wait_for(client.write_gatt_char(DATA_CHAR, frame, response=True), timeout=15)
        await asyncio.sleep(0.8)
        wresp = [e.hex() for e in list(inbox)]
        print("    WRITE RESPONSE frames: %s" % (" | ".join(wresp) if wresp else "(none)"), flush=True)
        for e in list(inbox):
            rc, rd = dec(e)
            if rc is not None:
                print("    write resp decoded: cmd=%s data=%s" % (rc, rd.hex()), flush=True)
        after = await snap(client, inbox, "AFTER")
        try: await asyncio.wait_for(client.stop_notify(DATA_CHAR), timeout=8)
        except Exception: pass
    print("[done]", flush=True)
    os._exit(0)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--address", default="00:00:5E:00:53:6E")
    ap.add_argument("--text", default="X:example")
    ap.add_argument("--prepend-subop", action="store_true")
    ap.add_argument("--no-datalen", action="store_true", help="omit inner u16 data_len (mc-re's opcode-14 format)")
    ap.add_argument("--dry-run", action="store_true")
    asyncio.run(run(ap.parse_args()))

if __name__ == "__main__":
    main()
