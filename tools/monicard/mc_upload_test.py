#!/usr/bin/env python3
"""mc_upload_test.py - headless end-to-end test of the FILE upload path used by the GUI.

Imports the pure protocol functions from mc_swapgui (no Tk instantiated on import) and
uploads one small solid PNG, printing each step's status + total time. Bounded + watchdog.
Proves the GUI's upload logic works before we launch the GUI.
"""
import asyncio, os, sys, time, struct
sys.path.insert(0, r"C:\Users\<user>\mcota")
import mc_ota  # arm_watchdog only
import mc_swapgui as G

ADDR = G.ADDR
DATA_CHAR = G.DATA_CHAR

async def send_serial(client, cat, payload, max_write):
    for pkt in G.fragment_payload(cat, payload, max_write):
        await asyncio.wait_for(client.write_gatt_char(DATA_CHAR, pkt, response=True), timeout=15)

async def run():
    from bleak import BleakClient, BleakScanner
    mc_ota.arm_watchdog(120, "mc_upload_test")
    dev = await asyncio.wait_for(BleakScanner.find_device_by_address(ADDR, timeout=20), timeout=25)
    if dev is None:
        print("[!] not found"); os._exit(3)
    reasm = G.Reassembler(); responses = []
    def on_notify(_c, d):
        for cm in reasm.feed(bytes(d)):
            responses.append(cm)
    async with BleakClient(dev) as client:
        print("[+] connected:", client.is_connected)
        mw = 244
        try:
            m = getattr(client, "mtu_size", 0) or 0
            if m > 7: mw = min(512, m - 3)
        except Exception: pass
        print("[+] max_write =", mw, " mtu =", getattr(client, "mtu_size", "?"))
        await asyncio.wait_for(client.start_notify(DATA_CHAR, on_notify), timeout=20)

        async def file_cmd(msg, expected, deadline=15.0):
            for r in [x for x in responses if x[0]==G.CAT_FILE]:
                responses.remove(r)
            await send_serial(client, G.CAT_FILE, msg, mw)
            t0=time.time()
            while time.time()-t0 < deadline:
                for cat,m2 in list(responses):
                    if cat==G.CAT_FILE:
                        cmd,body=G.parse_file_resp(m2)
                        if cmd==expected:
                            responses.remove((cat,m2))
                            st=int.from_bytes(body[:2],"little") if len(body)>=2 else 0
                            return st, body
                await asyncio.sleep(0.01)
            return None, b""

        raw = G.solid_png((220,40,40))
        payload = G.prepare_transfer(raw)
        nchunks = (len(payload)+G.DEFAULT_CHUNK-1)//G.DEFAULT_CHUNK
        print("[*] png=%d B transfer=%d B chunks=%d" % (len(raw), len(payload), nchunks))
        t0=time.perf_counter()
        st,body = await file_cmd(G.enc_start(len(payload)), 1)
        print("  START ->", st, body.hex())
        if st!=0: print("[!] START failed"); os._exit(2)
        st,_ = await file_cmd(G.enc_file_info(nchunks), 14); print("  FILE_INFO ->", st)
        st,_ = await file_cmd(G.enc_send_start(len(payload), "test01.png"), 3); print("  SEND_START ->", st)
        for i in range(nchunks):
            chunk = payload[i*G.DEFAULT_CHUNK:(i+1)*G.DEFAULT_CHUNK]
            st,_ = await file_cmd(G.enc_data(i, chunk), 5, deadline=20.0)
            print("  DATA[%d] -> %s" % (i, st))
            if st!=0: print("[!] DATA failed at",i); os._exit(2)
        st,_ = await file_cmd(G.enc_send_end(), 7, deadline=8.0); print("  SEND_END ->", st)
        st,_ = await file_cmd(G.enc_end(), 9, deadline=8.0); print("  END ->", st)
        dt=(time.perf_counter()-t0)*1000
        print("[done] total upload %.0f ms" % dt)
        try: await asyncio.wait_for(client.stop_notify(DATA_CHAR), timeout=8)
        except Exception: pass
    os._exit(0)

if __name__ == "__main__":
    asyncio.run(run())
