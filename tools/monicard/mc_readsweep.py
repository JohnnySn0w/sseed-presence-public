#!/usr/bin/env python3
"""mc_readsweep.py - READ-ONLY raw sweep of CONTROL opcodes 0..45.

Sends each opcode as a read (sub-opcode 1) and logs EVERY raw notify frame verbatim,
so we see exactly what the device answers right now. Pure reads. Bounded + watchdog.
"""
import argparse, asyncio, os, struct, sys, time
sys.path.insert(0, r"C:\Users\<user>\mcota")
import mc_ota
DATA_CHAR = mc_ota.DATA_CHAR_UUID

def enc(cat, cmd, data=b""):
    m = struct.pack("<HH", cmd, len(data)) + data
    return struct.pack("<BBH", cat, 0, len(m)) + m

async def run(args):
    from bleak import BleakClient, BleakScanner
    mc_ota.arm_watchdog(240, "mc_readsweep")
    print("[*] scanning ...", flush=True)
    dev = await asyncio.wait_for(BleakScanner.find_device_by_address(args.address, timeout=20), timeout=25)
    if dev is None:
        print("[!] not found", flush=True); os._exit(3)
    async with BleakClient(dev) as client:
        print("[+] connected mtu-ish (bleak): %s" % client.is_connected, flush=True)
        inbox = []
        await asyncio.wait_for(client.start_notify(DATA_CHAR, lambda _c, d: inbox.append((time.time(), bytes(d)))), timeout=20)
        # try both a single-byte and two-byte read arg per opcode
        for cmd in range(0, 46):
            for arg in (bytes([1]), bytes([1, 0])):
                inbox.clear()
                await asyncio.wait_for(client.write_gatt_char(DATA_CHAR, enc(31, cmd, arg), response=True), timeout=15)
                await asyncio.sleep(0.6)
                frames = [f.hex() for _t, f in list(inbox)]
                if frames:
                    print("  cmd=%2d arg=%-4s -> %s" % (cmd, arg.hex(), " | ".join(frames)), flush=True)
            # brief gap between opcodes
            await asyncio.sleep(0.05)
        try:
            await asyncio.wait_for(client.stop_notify(DATA_CHAR), timeout=8)
        except Exception:
            pass
    print("[done]", flush=True)
    os._exit(0)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--address", default="00:00:5E:00:53:6E")
    asyncio.run(run(ap.parse_args()))

if __name__ == "__main__":
    main()
