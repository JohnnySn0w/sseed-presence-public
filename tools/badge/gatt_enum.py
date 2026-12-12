"""Read-only GATT enumeration for the SSEED badge arc.
Usage: py gatt_enum.py <MAC>
Connects, lists services + characteristics + properties, disconnects.
Does NOT read characteristic values and writes nothing (safe recon)."""
import asyncio
import sys
from bleak import BleakClient

MAC = sys.argv[1]


async def main():
    print(f"Connecting to {MAC} (read-only GATT enum)...", flush=True)
    try:
        async with BleakClient(MAC, timeout=20.0) as client:
            print("Connected:", client.is_connected, flush=True)
            for svc in client.services:
                print(f"[service] {svc.uuid}  {svc.description}", flush=True)
                for ch in svc.characteristics:
                    props = ",".join(ch.properties)
                    print(f"    [char] {ch.uuid}  ({props})", flush=True)
        print("Disconnected cleanly.", flush=True)
    except Exception as e:
        print(f"GATT enum failed: {type(e).__name__}: {e}", flush=True)


asyncio.run(main())
