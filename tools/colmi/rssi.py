import asyncio
from bleak import BleakScanner
MAC = "00:00:5E:00:53:02"
rssis = []
def cb(dev, adv):
    if dev.address.upper() == MAC:
        rssis.append(adv.rssi)
        print("RSSI", adv.rssi, "dBm")
async def main():
    # T-4029: async-with guarantees the scanner is stopped + disposed even if the body throws;
    # the bare start()/stop() leaked the BLE watcher on any exception (the T-4028 footgun class).
    async with BleakScanner(detection_callback=cb):
        await asyncio.sleep(14)
    if rssis:
        print(f"SUMMARY min={min(rssis)} max={max(rssis)} avg={sum(rssis)/len(rssis):.0f} n={len(rssis)}")
    else:
        print("no advertisements seen (ring may be off/away)")
asyncio.run(main())
