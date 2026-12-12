import asyncio, os, sys, time
sys.path.insert(0, r"C:\Users\<user>\mcota")
import mc_ota
ADDR="00:00:5E:00:53:6E"; CH=mc_ota.DATA_CHAR_UUID
async def run():
    from bleak import BleakClient, BleakScanner
    mc_ota.arm_watchdog(45,"conntest")
    print("scanning...",flush=True)
    d=await asyncio.wait_for(BleakScanner.find_device_by_address(ADDR,timeout=15),timeout=20)
    print("found:", d is not None, flush=True)
    if not d: os._exit(3)
    async with BleakClient(d) as c:
        print("connected:", c.is_connected, "mtu:", getattr(c,"mtu_size","?"), flush=True)
    print("disconnected ok", flush=True); os._exit(0)
asyncio.run(run())
