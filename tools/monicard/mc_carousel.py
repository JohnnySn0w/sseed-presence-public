#!/usr/bin/env python3
"""mc_carousel.py - SET_CAROUSEL (opcode 42) writer with read-back via READ_CAROUSEL (44).

Writer frame (general CONTROL writer form, per mc-re): payload = [cmd:u16][subop:u8][value].
Reads opcode 44 before + after so the effect is proven. Bounded + disposed + watchdog.

  --value N     value to write (default 0 = attempt "off")
  --subop B     write sub-opcode byte (default 2)
  --width W     value byte-width 1 or 2 (default 2, little-endian; 0 = no value bytes)
  --dry-run     print frame bytes only
"""
import argparse, asyncio, os, struct, sys, time
sys.path.insert(0, r"C:\Users\<user>\mcota")
import mc_ota
DATA_CHAR = mc_ota.DATA_CHAR_UUID

def frame_raw(payload):  # payload = bytes after [cat][00][plen]
    return struct.pack("<BBH", 31, 0, len(payload)) + payload

def dec(f):
    if len(f) < 6: return None, b""
    _c, _z, plen = struct.unpack_from("<BBH", f, 0)
    p = f[4:4 + plen]
    if len(p) < 2: return None, b""
    return struct.unpack_from("<H", p, 0)[0], p[2:]

async def read_op(client, inbox, cmd, want, deadline=2.5):
    inbox.clear()
    await asyncio.wait_for(client.write_gatt_char(DATA_CHAR, frame_raw(struct.pack("<H", cmd) + bytes([1])), response=True), timeout=15)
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

async def run(args):
    from bleak import BleakClient, BleakScanner
    mc_ota.arm_watchdog(120, "mc_carousel")
    # reference client (monicard-cli): encode_control(42, u16le(seconds)) -- NO sub-op byte
    payload = struct.pack("<HH", 42, args.value & 0xFFFF)
    frame = frame_raw(payload)
    print("[frame] SET_CAROUSEL seconds=%d -> payload=%s frame=%s"
          % (args.value, payload.hex(), frame.hex()), flush=True)
    if args.dry_run:
        print("[dry-run] not connecting.", flush=True); os._exit(0)
    dev = await asyncio.wait_for(BleakScanner.find_device_by_address(args.address, timeout=20), timeout=25)
    if dev is None:
        print("[!] not found (wake the badge)", flush=True); os._exit(3)
    async with BleakClient(dev) as client:
        print("[+] connected: %s" % client.is_connected, flush=True)
        inbox = []
        await asyncio.wait_for(client.start_notify(DATA_CHAR, lambda _c, d: inbox.append(bytes(d))), timeout=20)
        await read_op(client, inbox, 20, 21)  # warmup
        rc, rd = await read_op(client, inbox, 44, 45)
        print("  [BEFORE] READ_CAROUSEL/44 resp=%s value=%s" % (rc, rd.hex()), flush=True)
        print("[*] writing SET_CAROUSEL ...", flush=True)
        inbox.clear()
        await asyncio.wait_for(client.write_gatt_char(DATA_CHAR, frame, response=True), timeout=15)
        await asyncio.sleep(0.8)
        for e in list(inbox):
            wc, wd = dec(e)
            if wc is not None:
                print("    write resp: cmd=%s data=%s" % (wc, wd.hex()), flush=True)
        rc2, rd2 = await read_op(client, inbox, 44, 45)
        print("  [AFTER]  READ_CAROUSEL/44 resp=%s value=%s" % (rc2, rd2.hex()), flush=True)
        try: await asyncio.wait_for(client.stop_notify(DATA_CHAR), timeout=8)
        except Exception: pass
    print("[done]", flush=True)
    os._exit(0)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--address", default="00:00:5E:00:53:6E")
    ap.add_argument("--value", type=lambda x: int(x, 0), default=0)
    ap.add_argument("--subop", type=lambda x: int(x, 0), default=2)
    ap.add_argument("--width", type=int, default=2)
    ap.add_argument("--dry-run", action="store_true")
    asyncio.run(run(ap.parse_args()))

if __name__ == "__main__":
    main()
