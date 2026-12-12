"""De-noised BLE reader: aggregate N scan windows, median RSSI + seen-count, and capture
manufacturer-company-IDs, service-data, service-UUIDs, tx_power for fingerprinting amid a
noisy beacon field. Read-only (passive+active discovery), no connect, no writes."""
import asyncio, statistics
from collections import defaultdict
from bleak import BleakScanner

N = 5
WIN = 6.0
# Known persistent neighbours from earlier scans (filtered to a NEIGHBORS tag, not hidden).
KNOWN = {
    "00:00:5E:00:53:F0": "Flipper", "00:00:5E:00:53:02": "R09-ring",
    "00:00:5E:00:53:8C": "H01-badge", "00:00:5E:00:53:4A": "E92-badge",
    "00:00:5E:00:53:B9": "wyze_hub", "00:00:5E:00:53:2C": "RHT-sensor",
}

async def main():
    agg = defaultdict(lambda: {"rssi": [], "name": "", "mfg": {}, "svc": set(), "sd": set(), "txp": None})
    for i in range(N):
        # T-4029: hard wall-clock ceiling past bleak's internal timeout -- discover() can hang
        # past it on WinRT and leak the BT driver's nonpaged pool (the T-4028 near-brick).
        try:
            devs = await asyncio.wait_for(
                BleakScanner.discover(timeout=WIN, return_adv=True), timeout=WIN + 5)
        except asyncio.TimeoutError:
            print(f"window {i+1}/{N}: scan hung past timeout, skipping window")
            continue
        for a, (d, adv) in devs.items():
            e = agg[a.upper()]
            if adv.rssi is not None:
                e["rssi"].append(adv.rssi)
            nm = adv.local_name or d.name
            if nm:
                e["name"] = nm
            for cid, val in (adv.manufacturer_data or {}).items():
                e["mfg"][cid] = val[:6].hex()
            for s in (adv.service_uuids or []):
                e["svc"].add(s[4:8])
            for s in (adv.service_data or {}):
                e["sd"].add(s[4:8])
            if adv.tx_power is not None:
                e["txp"] = adv.tx_power
        print(f"window {i+1}/{N}: {len(devs)} devices")
    print(f"\n=== aggregated over {N} x {WIN:.0f}s, sorted by median RSSI ===")
    rows = []
    for a, e in agg.items():
        med = statistics.median(e["rssi"]) if e["rssi"] else -999
        rows.append((med, a, len(e["rssi"]), e["name"], e["mfg"], e["svc"], e["sd"], e["txp"]))
    for med, a, seen, nm, mfg, svc, sd, txp in sorted(rows, key=lambda x: -x[0]):
        mfgs = ";".join(f"0x{c:04x}:{h}" for c, h in sorted(mfg.items())) if mfg else "-"
        tag = f"  <<NEIGHBOR:{KNOWN[a]}>>" if a in KNOWN else ""
        stab = "STABLE" if seen == N else ("transient" if seen == 1 else f"{seen}/{N}")
        print(f"{a} med={med:>4.0f} [{stab:>9}] name='{nm}' tx={txp} mfg=[{mfgs}] svc=[{','.join(sorted(svc))}] sd=[{','.join(sorted(sd))}]{tag}")

asyncio.run(main())
