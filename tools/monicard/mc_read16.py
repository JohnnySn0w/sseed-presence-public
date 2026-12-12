#!/usr/bin/env python3
"""mc_read16.py - focused diagnostic of READ_CARD_INFO (opcode 16) read-back.

Tries several exact wire forms and logs EVERY raw notification frame with timing,
with a long collection window to catch multi-notification/reassembled responses.
Pure reads. Bounded + watchdog.
"""
import argparse, asyncio, os, struct, sys, time
sys.path.insert(0, r"C:\Users\<user>\mcota")
import mc_ota
DATA_CHAR = mc_ota.DATA_CHAR_UUID

def frame_raw(payload_bytes):
    return struct.pack("<BBH", 31, 0, len(payload_bytes)) + payload_bytes

VARIANTS = [
    ("my_form  [10 00 01 00 01]", frame_raw(bytes([0x10,0x00, 0x01,0x00, 0x01]))),
    ("app_form [10 00 01]",       frame_raw(bytes([0x10,0x00, 0x01]))),
    ("nosubop  [10 00]",          frame_raw(bytes([0x10,0x00]))),
    ("writeop  [10 00 02]",       frame_raw(bytes([0x10,0x00, 0x02]))),
]

async def run(args):
    from bleak import BleakClient, BleakScanner
    mc_ota.arm_watchdog(120, "mc_read16")
    dev = await asyncio.wait_for(BleakScanner.find_device_by_address(args.address, timeout=20), timeout=25)
    if dev is None:
        print("[!] not found", flush=True); os._exit(3)
    async with BleakClient(dev) as client:
        print("[+] connected: %s" % client.is_connected, flush=True)
        inbox = []
        await asyncio.wait_for(client.start_notify(DATA_CHAR, lambda _c, d: inbox.append((time.time(), bytes(d)))), timeout=20)
        # warmup with a known-good getter
        inbox.clear()
        await asyncio.wait_for(client.write_gatt_char(DATA_CHAR, frame_raw(bytes([0x14,0x00,0x01])), response=True), timeout=15)
        await asyncio.sleep(0.6)
        print("  warmup ver [14 00 01] -> %s" % (" | ".join(f.hex() for _t,f in inbox)), flush=True)
        for name, fr in VARIANTS:
            inbox.clear()
            t0 = time.time()
            await asyncio.wait_for(client.write_gatt_char(DATA_CHAR, fr, response=True), timeout=15)
            await asyncio.sleep(2.0)  # long window for multi-notify
            frames = [(round(t-t0,3), f.hex()) for t,f in list(inbox)]
            print("  %-26s frame=%s -> %s" % (name, fr.hex(), frames if frames else "(silent)"), flush=True)
        try: await asyncio.wait_for(client.stop_notify(DATA_CHAR), timeout=8)
        except Exception: pass
    print("[done]", flush=True)
    os._exit(0)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--address", default="00:00:5E:00:53:6E")
    asyncio.run(run(ap.parse_args()))

if __name__ == "__main__":
    main()
