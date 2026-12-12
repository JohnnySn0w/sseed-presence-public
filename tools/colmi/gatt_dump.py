#!/usr/bin/env python3
"""Read-only GATT profile dump for the Colmi R09 ring. NO writes to the ring.
Maps services/characteristics/descriptors to locate the OTA/DFU surface."""
import asyncio
from bleak import BleakClient, BleakScanner

MAC = "00:00:5E:00:53:02"


async def dump():
    for attempt in range(1, 7):
        try:
            # T-4029: wall-clock ceiling; find_device_by_address is the exact call that hung
            # ~8h on WinRT and leaked the BT driver's nonpaged pool (T-4028). Treat a hang as
            # a failed attempt so the retry loop (and its final give-up) still governs.
            dev = await asyncio.wait_for(
                BleakScanner.find_device_by_address(MAC, timeout=12), timeout=17)
            if dev is None:
                print(f"[attempt {attempt}] not found in scan")
                await asyncio.sleep(2)
                continue
            async with BleakClient(dev, timeout=25) as c:
                await asyncio.sleep(2)  # settle
                print("CONNECTED", MAC)
                for s in c.services:
                    print(f"[service] {s.uuid}  ({s.description})")
                    for ch in s.characteristics:
                        props = ",".join(ch.properties)
                        print(f"   [char] {ch.uuid}  props=[{props}]  ({ch.description})")
                        for d in ch.descriptors:
                            print(f"      [desc] {d.uuid} ({d.description})")
                        # Read the value of readable, safe characteristics only.
                        if "read" in ch.properties:
                            try:
                                val = await c.read_gatt_char(ch)
                                print(f"      value(raw)={bytes(val)!r}")
                            except Exception as e:
                                print(f"      read failed: {e}")
                print("DUMP_DONE")
                return
        except Exception as e:
            print(f"[attempt {attempt}] failed: {e!r}")
            await asyncio.sleep(2)
    print("GATT_DUMP_FAILED")


asyncio.run(dump())
