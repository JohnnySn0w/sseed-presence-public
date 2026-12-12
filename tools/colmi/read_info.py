#!/usr/bin/env python3
"""Read-only: pull the ring's identity + readable vendor characteristics to
fingerprint the chip/firmware and the OTA candidate services. NO writes."""
import asyncio
from colmi_r02_client.client import Client

MAC = "00:00:5E:00:53:02"

# (uuid, label) for readable characteristics of interest
READS = [
    ("00002a27-0000-1000-8000-00805f9b34fb", "HW Revision"),
    ("00002a25-0000-1000-8000-00805f9b34fb", "Serial Number"),
    ("00002a26-0000-1000-8000-00805f9b34fb", "FW Revision"),
    ("00002a23-0000-1000-8000-00805f9b34fb", "System ID"),
    ("00002a29-0000-1000-8000-00805f9b34fb", "Manufacturer"),
    ("00002a24-0000-1000-8000-00805f9b34fb", "Model Number"),
    ("00002a00-0000-1000-8000-00805f9b34fb", "Device Name"),
    ("00002a01-0000-1000-8000-00805f9b34fb", "Appearance"),
    ("00002a04-0000-1000-8000-00805f9b34fb", "Pref Conn Params"),
    ("0000fec9-0000-1000-8000-00805f9b34fb", "FEE7/FEC9"),
    ("0000fea1-0000-1000-8000-00805f9b34fb", "FEE7/FEA1"),
    ("0000fea2-0000-1000-8000-00805f9b34fb", "FEE7/FEA2"),
    ("00002a4b-0000-1000-8000-00805f9b34fb", "HID Report Map"),
    ("00002a4a-0000-1000-8000-00805f9b34fb", "HID Information"),
]


async def main():
    for attempt in range(1, 9):
        try:
            c = Client(MAC)
            await c.bleak_client.connect()
            await asyncio.sleep(2)
            print("CONNECTED")
            for uuid, label in READS:
                try:
                    v = await c.bleak_client.read_gatt_char(uuid)
                    b = bytes(v)
                    ascii_ = b.decode("ascii", "replace").replace("�", ".")
                    print(f"{label:18} {uuid[:8]}  hex={b.hex()}  ascii={ascii_!r}")
                except Exception as e:
                    print(f"{label:18} {uuid[:8]}  read failed: {e}")
            print("READ_DONE")
            try:
                await c.bleak_client.disconnect()
            except Exception:
                pass
            return
        except Exception as e:
            print(f"[attempt {attempt}] failed: {e!r}")
            await asyncio.sleep(2)
    print("READ_FAILED")


asyncio.run(main())
