#!/usr/bin/env python3
"""mc_swapgui.py - MoniCard image-swap latency tester (Tkinter GUI, Windows).

Stock BLE has no "show image N" command, so a swap = uploading an image. This holds
ONE BLE connection open and, on a button press, uploads a 240x320 image via the FILE
category and reports the full transfer time (START..END). Watch the badge for the
visual swap; the ms readout is the BLE transfer time.

Protocol reimplemented inline (no external deps) from the tested reference client
bmanturner/monicard-cli, cross-checked on-device. Safety (T-4028): every BLE op is
bounded (asyncio.wait_for); connection cleanly disposed on close; no unbounded scans.
bleak runs in a background asyncio loop; Tkinter only touches widgets via an
after()-polled queue.

Run detached with pythonw (run_swapgui.cmd). PYTHONPATH must include the bleak target.
"""
import asyncio, threading, queue, struct, time, zlib, os, sys
import tkinter as tk
from tkinter import ttk, filedialog

ADDR = "00:00:5E:00:53:6E"
DATA_CHAR = "00000000-0000-0200-6473-5f696c666973"
CAT_FILE = 0x04
CAT_CONTROL = 0x1F
FILE_TYPE_MEDIA = 1
PHONE_ANDROID = 2
DEFAULT_CHUNK = 10240

# ---------- serial packet layer (SiFli BLE Serial Transfer) ----------
def encode_packet(cat, payload, flag=0x00, declared=None):
    if flag in (0x00, 0x01):
        total = len(payload) if declared is None else declared
        return bytes((cat, flag)) + total.to_bytes(2, "little") + payload
    return bytes((cat, flag)) + payload

def fragment_payload(cat, payload, max_write_size):
    if len(payload) + 4 <= max_write_size:
        return [encode_packet(cat, payload)]
    first_cap = max_write_size - 4
    rest_cap = max_write_size - 2
    pkts = [encode_packet(cat, payload[:first_cap], flag=0x01, declared=len(payload))]
    off = first_cap
    while off < len(payload):
        nxt = min(off + rest_cap, len(payload))
        flag = 0x03 if nxt == len(payload) else 0x02
        pkts.append(encode_packet(cat, payload[off:nxt], flag=flag))
        off = nxt
    return pkts

class Reassembler:
    def __init__(self):
        self.buf = {}
    def feed(self, raw):
        """Return list of (category, complete_message_payload)."""
        if len(raw) < 2:
            return []
        cat, flag = raw[0], raw[1]
        if flag in (0x00, 0x01):
            if len(raw) < 4:
                return []
            payload = raw[4:]
            if flag == 0x00:
                return [(cat, payload)]
            self.buf[cat] = bytearray(payload)
            return []
        payload = raw[2:]
        if flag == 0x02:
            self.buf.setdefault(cat, bytearray()).extend(payload)
            return []
        if flag == 0x03:
            msg = bytes(self.buf.pop(cat, bytearray()) + payload)
            return [(cat, msg)]
        return []

# ---------- watchface (FILE) message layer ----------
def u16(v): return int(v).to_bytes(2, "little")
def u32(v): return int(v).to_bytes(4, "little")
def file_msg(cmd, payload=b""): return u16(cmd) + u16(len(payload)) + payload
def enc_start(total, ftype=FILE_TYPE_MEDIA, phone=PHONE_ANDROID):
    return file_msg(0, u16(ftype) + bytes((phone,)) + u32(total))
def enc_file_info(n): return file_msg(13, u32(n))
def enc_send_start(total, name):
    nb = name.encode("utf-8"); return file_msg(2, u32(total) + u16(len(nb)) + nb)
def enc_data(idx, chunk): return file_msg(4, u32(idx) + bytes(chunk))
def enc_send_end(): return file_msg(6, b"\x00\x00")
def enc_end(): return file_msg(8)

def crc32_mpeg2(data):
    crc = 0xFFFFFFFF
    for byte in data:
        crc ^= (byte << 24) & 0xFFFFFFFF
        for _ in range(8):
            crc = ((crc << 1) ^ 0x04C11DB7) & 0xFFFFFFFF if crc & 0x80000000 else (crc << 1) & 0xFFFFFFFF
    return crc & 0xFFFFFFFF

def prepare_transfer(raw):
    aligned = (len(raw) + 3) & ~3
    padded = raw + b"\x00" * (aligned - len(raw))
    crc = crc32_mpeg2(padded)
    return padded + u32(crc)

def parse_file_resp(msg):
    if len(msg) < 2: return None, b""
    return int.from_bytes(msg[:2], "little"), msg[2:]

# ---------- control (carousel) ----------
def ctrl_msg(cmd, payload=b""): return u16(cmd) + payload
def enc_set_carousel(seconds): return ctrl_msg(42, u16(seconds))

# ---------- pure-python solid-color PNG (240x320) ----------
def solid_png(rgb, w=240, h=320):
    def chunk(typ, data):
        c = typ + data
        return len(data).to_bytes(4, "big") + c + zlib.crc32(c).to_bytes(4, "big")
    sig = b"\x89PNG\r\n\x1a\n"
    ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
    row = b"\x00" + bytes(rgb) * w
    raw = row * h
    idat = zlib.compress(raw, 9)
    return sig + chunk(b"IHDR", ihdr) + chunk(b"IDAT", idat) + chunk(b"IEND", b"")

PRESETS = [
    ("RED",    (220, 40, 40)),
    ("GREEN",  (40, 180, 80)),
    ("BLUE",   (50, 90, 230)),
    ("YELLOW", (240, 210, 40)),
]

# ==========================================================================
class Ble:
    def __init__(self, out_q):
        self.out = out_q
        self.client = None
        self.reasm = Reassembler()
        self.responses = []   # list of (category, message)
        self.max_write = 244
        self.loop = asyncio.new_event_loop()
        threading.Thread(target=self._run, daemon=True).start()

    def _run(self):
        asyncio.set_event_loop(self.loop); self.loop.run_forever()

    def submit(self, coro): return asyncio.run_coroutine_threadsafe(coro, self.loop)
    def _emit(self, k, v): self.out.put((k, v))

    def _on_notify(self, _c, data):
        for cat, msg in self.reasm.feed(bytes(data)):
            self.responses.append((cat, msg))

    async def connect(self):
        try:
            from bleak import BleakClient, BleakScanner
            self._emit("status", "scanning...")
            dev = await asyncio.wait_for(BleakScanner.find_device_by_address(ADDR, timeout=20), timeout=25)
            if dev is None:
                self._emit("status", "device not found (wake the badge)"); return
            self._emit("status", "connecting...")
            self.client = BleakClient(dev)
            await asyncio.wait_for(self.client.connect(), timeout=25)
            try:
                mtu = getattr(self.client, "mtu_size", 0) or 0
                if mtu > 7:
                    self.max_write = min(512, mtu - 3)
            except Exception:
                pass
            self.reasm = Reassembler(); self.responses.clear()
            await asyncio.wait_for(self.client.start_notify(DATA_CHAR, self._on_notify), timeout=20)
            self._emit("status", "connected (mtu write=%d)" % self.max_write)
            self._emit("conn", True)
        except Exception as e:
            self._emit("status", "connect error: %s" % e)

    async def _send_serial(self, cat, payload):
        for pkt in fragment_payload(cat, payload, self.max_write):
            await asyncio.wait_for(self.client.write_gatt_char(DATA_CHAR, pkt, response=True), timeout=15)

    async def _await_file_resp(self, expected_cmd, deadline=15.0):
        t0 = time.time()
        while time.time() - t0 < deadline:
            for cat, msg in list(self.responses):
                if cat == CAT_FILE:
                    cmd, body = parse_file_resp(msg)
                    if cmd == expected_cmd:
                        self.responses.remove((cat, msg))
                        return body
            await asyncio.sleep(0.01)
        raise TimeoutError("no FILE resp %d" % expected_cmd)

    async def _file_cmd(self, msg, expected_cmd, deadline=15.0):
        self.responses = [r for r in self.responses if r[0] != CAT_FILE]
        await self._send_serial(CAT_FILE, msg)
        body = await self._await_file_resp(expected_cmd, deadline)
        status = int.from_bytes(body[:2], "little") if len(body) >= 2 else 0
        if status not in (0,):
            raise RuntimeError("cmd %d -> status %d" % (expected_cmd, status))
        return body

    async def upload(self, raw, name):
        if not (self.client and self.client.is_connected):
            self._emit("status", "not connected"); return
        try:
            payload = prepare_transfer(raw)
            nchunks = (len(payload) + DEFAULT_CHUNK - 1) // DEFAULT_CHUNK
            self._emit("status", "uploading %s (%d B, %d chunks)..." % (name, len(raw), nchunks))
            t0 = time.perf_counter()
            start_body = await self._file_cmd(enc_start(len(payload)), 1)
            # START_RESPONSE: [status u16][max_chunk u16][field u16][block u16][free u32]
            if len(start_body) >= 12:
                block = int.from_bytes(start_body[6:8], "little")
                free = int.from_bytes(start_body[8:12], "little")
                self._emit("free", (free, block))
            await self._file_cmd(enc_file_info(nchunks), 14)
            await self._file_cmd(enc_send_start(len(payload), name), 3)
            for i in range(nchunks):
                chunk = payload[i * DEFAULT_CHUNK:(i + 1) * DEFAULT_CHUNK]
                await self._file_cmd(enc_data(i, chunk), 5, deadline=20.0)
                self._emit("progress", (i + 1, nchunks))
            await self._file_cmd(enc_send_end(), 7, deadline=8.0)
            await self._file_cmd(enc_end(), 9, deadline=8.0)
            dt = (time.perf_counter() - t0) * 1000
            self._emit("done", (name, dt, len(raw)))
        except Exception as e:
            self._emit("status", "upload error: %s" % e)

    async def set_carousel(self, seconds):
        if not (self.client and self.client.is_connected):
            self._emit("status", "not connected"); return
        try:
            self.responses = [r for r in self.responses if r[0] != CAT_CONTROL]
            await self._send_serial(CAT_CONTROL, enc_set_carousel(seconds))
            self._emit("status", "carousel set to %ds%s" % (seconds, " (off)" if seconds == 0 else ""))
        except Exception as e:
            self._emit("status", "carousel error: %s" % e)

    async def disconnect(self):
        try:
            if self.client and self.client.is_connected:
                await asyncio.wait_for(self.client.disconnect(), timeout=10)
        except Exception:
            pass

# ==========================================================================
class App:
    def __init__(self, root):
        self.root = root
        self.q = queue.Queue()
        self.ble = Ble(self.q)
        self.presets = {name: solid_png(rgb) for name, rgb in PRESETS}
        self._seq = 0
        root.title("MoniCard image-swap tester")
        root.geometry("480x430")

        ttk.Label(root, text="MoniCard image-swap latency tester", font=("Segoe UI", 12, "bold")).pack(pady=(10, 2))
        self.status = ttk.Label(root, text="starting...", foreground="#555", wraplength=460)
        self.status.pack()

        pf = ttk.LabelFrame(root, text="Upload a preset image (240x320)"); pf.pack(fill="x", padx=12, pady=8)
        row = ttk.Frame(pf); row.pack(pady=6)
        for i, (name, rgb) in enumerate(PRESETS):
            ttk.Button(row, text=name, width=9, command=lambda n=name: self.do_upload(n, self.presets[n])).grid(row=0, column=i, padx=3)
        ttk.Button(pf, text="Pick a file...", command=self.pick_file).pack(pady=(0, 6))

        cf = ttk.LabelFrame(root, text="Carousel (auto-rotation)"); cf.pack(fill="x", padx=12, pady=4)
        crow = ttk.Frame(cf); crow.pack(pady=6)
        ttk.Button(crow, text="OFF (freeze)", command=lambda: self.ble.submit(self.ble.set_carousel(0))).grid(row=0, column=0, padx=3)
        self.sec = tk.IntVar(value=3)
        ttk.Spinbox(crow, from_=1, to=60, width=4, textvariable=self.sec).grid(row=0, column=1, padx=3)
        ttk.Button(crow, text="Set interval (s)", command=lambda: self.ble.submit(self.ble.set_carousel(int(self.sec.get())))).grid(row=0, column=2, padx=3)

        self.prog = ttk.Progressbar(root, length=440, mode="determinate"); self.prog.pack(pady=(8, 2))
        self.lat = ttk.Label(root, text="last swap: --", font=("Consolas", 13)); self.lat.pack(pady=2)
        self.free = ttk.Label(root, text="free space: --", foreground="#666"); self.free.pack()
        ttk.Button(root, text="Reconnect", command=lambda: self.ble.submit(self.ble.connect())).pack(pady=6)

        root.protocol("WM_DELETE_WINDOW", self.on_close)
        self.ble.submit(self.ble.connect())
        self.root.after(50, self.poll)

    def do_upload(self, label, data):
        self._seq += 1
        name = "sw%02d.png" % (self._seq % 100)  # rotate names to limit FS growth
        self.prog.config(value=0)
        self.ble.submit(self.ble.upload(data, name))

    def pick_file(self):
        path = filedialog.askopenfilename(filetypes=[("images", "*.png *.gif *.jpg *.jpeg"), ("all", "*.*")])
        if not path: return
        try:
            with open(path, "rb") as f: data = f.read()
        except Exception as e:
            self.status.config(text="read error: %s" % e); return
        self._seq += 1
        name = os.path.basename(path)
        self.prog.config(value=0)
        self.ble.submit(self.ble.upload(data, name))

    def poll(self):
        try:
            while True:
                k, v = self.q.get_nowait()
                if k == "status": self.status.config(text=str(v))
                elif k == "conn": self.status.config(text="connected", foreground="#1a7f37")
                elif k == "progress":
                    i, n = v; self.prog.config(maximum=n, value=i)
                elif k == "free":
                    free, block = v; self.free.config(text="free space: %.0f KB" % (free * block / 1024))
                elif k == "done":
                    name, dt, sz = v
                    self.lat.config(text="%s: %.0f ms  (%d B)" % (name, dt, sz))
                    self.status.config(text="done - watch the badge for the swap", foreground="#1a7f37")
        except queue.Empty:
            pass
        self.root.after(50, self.poll)

    def on_close(self):
        try: self.ble.submit(self.ble.disconnect()).result(timeout=6)
        except Exception: pass
        self.root.destroy()

if __name__ == "__main__":
    root = tk.Tk(); App(root); root.mainloop()
