#!/usr/bin/env python3
"""qix_push.py -- push a still image to a ZRun/QIX badge (E92 / H01) over stock BLE.

NO FIRMWARE FLASHING. This drives the badge's stock display path, reverse-engineered from
the decompiled ZRun app (`com/qix/library`) -- see
`sseed-presence/notes/2026-09-29-h01-qix-image-push-protocol.md`. It is the correct stack for
this badge family; the open-source `e87_badge` client speaks the JieLi RCSP/AE01 stack and
stalls here (wrong dialect).

The transfer is ZRun's "QIX" vendor protocol over service C2E6FD00 (write C2E6FD02, notify
C2E6FD01), OTA-style and BADGE-DRIVEN, with NO auth gate:
    0xC0 + 27-byte head  ->  badge 0xC1[status, allowSendLength, startOffset]
      -> loop: app sends ONE 0xC2[len, offset, data] of allowSendLength bytes at the
         badge-reported offset  ->  badge 0xC3[status, nextOffset]  (one chunk per ack)
      -> badge 0xC5[status]  == committed & displayed.
Completion is signalled ONLY by 0xC5; reaching local EOF means nothing (this is exactly the
bug that made e87_badge self-declare done and then refuse the badge's restart).

Every byte layout below is ported verbatim from the decompiled sources (method refs in
comments, under ~/tools/zrun-src/sources/com/qix/library on the GPU box).

LIVE USE IS RESERVED: the first real push to a badge needs the operator present at the laptop and
the badge awake. Run it there (Windows bleak). `--dry-run` builds and inspects the blob with
no radio and is safe to run anywhere with Pillow.

Bounded-BLE discipline (T-4028: a hung bleak/WinRT scan once near-bricked the laptop):
timeouts on connect and every notify wait, `async with BleakClient` guarantees disconnect,
and a hard watchdog force-exits the process so nothing can orphan and leak the BT driver.
"""
from __future__ import annotations

import argparse
import os
import sys
import threading

# ---- GATT (ConstantsUUID.java) -------------------------------------------------
# The ZRun app routes writes per command path (verified in BLEBluetooth.writeRXCharacteristic* +
# A2DQueue.doSendCommand + BTBluetoothManager + UpdateManager.sendCommandData):
#   BTCommandManager.sendCommandData        (bind 0x60, 0xDA, badge_info 0xC6) -> FD02 [a2d]
#   UpdateManager.sendCommandData           (dial push 0xC0/0xC2/0xC4)         -> FD02 [a2d]
#   BTCommandManager.sendRequestConfigCommandData (0x1A getCustomTheme, 0x1C)  -> FD03 [a2d_Request]
# So the DIAL PUSH (0xC0/0xC2) goes to FD02, same as the plain commands; only the request-config
# queries go to FD03. (sendCommand_a2d_OTA->FD03 exists but is the FIRMWARE-OTA path, not dial.)
# The app enables NOTIFY on BOTH FD01 and FD03 and feeds one reassembler.
SVC  = "c2e6fd00-e966-1000-8000-bef9c223df6a"
FD01 = "c2e6fd01-e966-1000-8000-bef9c223df6a"  # NOTIFY_CHAR_UUID: badge -> app responses
FD02 = "c2e6fd02-e966-1000-8000-bef9c223df6a"  # WRITE_CHAR_UUID: commands + dial-push data
FD03 = "c2e6fd03-e966-1000-8000-bef9c223df6a"  # CONTROL_POINT_UUID: notify + write; request-config (0x1A/0x1C)

# ---- opcodes (CommandCode.*, resolved to bytes) --------------------------------
OP_REQ_UPDATE       = 0xC0  # COMMAND_REQ_UPDATE  (start; payload = 27-byte head)
OP_SEND_UPDATE_DATA = 0xC2  # COMMAND_SEND_UPDATE_DATA (one window of file bytes)
OP_STOP_UPDATE      = 0xC4  # COMMAND_REQ_UPDATE_CON (abort; payload {3})
RET_UPDATE          = 0xC1  # badge -> [status, allowSendLength LE32, startOffset LE32]
RET_UPDATE_DATA     = 0xC3  # badge -> [status, nextOffset LE32]
RET_UPDATE_RESULT   = 0xC5  # badge -> [status]  (0 = success, displayed)
# Pre-transfer query commands (BTCommandManager path -- a DIFFERENT flag byte than the
# 0xC0/0xC2 update frames): the app queries the badge's dial dimensions before building the
# image, and the badge rejects a wrong-size transfer. This is the pre-0xC0 handshake.
OP_REQ_PICTURE_SIZE = 0xDA  # command_a2d_getPictureSize (empty payload); response opcode 0xDB
RET_PICTURE_SIZE    = 0xDB  # badge -> BE16 dims; dial = bytes[12:14] x [14:16] (album [4:6]x[6:8])
OP_GET_PUSH_DIAL    = 0x1C  # command_a2d_getPushDialInfo (empty, request-config frame); echoes 0x1C
OP_GET_VIDEO_DIAL  = 0x49  # command_a2d_getVideoDialInfo (request-config -> FD03). The VIDEO-badge
                           # analog of getCustomThemeData; response carries width/height (+ slot).
OP_GET_CUSTOM_THEME = 0x1A  # command_a2d_getCustomThemeData (request-config -> FD03). RESPONSE (case 26)
                            # = width LE16 + height LE16 + supportCustom LE16 (slot bitmask) + customState
                            # LE16. mo/p.java builds ThemeConfig from this; the push dims + free slot
                            # come from HERE, not getPictureSize (which returned zeros).
OP_REQ_BADGE_INFO   = 0xC6  # command_a2d_req_badge_info (payload {1}); sendCommandData -> FD02.
                            # RESPONSE badgeInfoReturnParse: [0]==1 valid; width=LE16[1:3]; height=LE16[3:5];
                            # pictureWidth=LE16[5:7]; pictureHeight=[8]<<8|[7]; memory=int32[9:13].
OP_REQ_BIND         = 0x60  # COMMAND_REQ_BIND -- the on-connect GATE. qn/j.java J2(state==2) posts
                            # command_a2d_bindRequest 1550ms after connect; the badge honors NO
                            # command until bound. sendCommandData path (command frame) -> FD02.
                            # payload[13] = [flags] + token(LE6) + token(LE6).
MARK                = 0x9E  # COMMAND_MARK (frame magic)

FILETYPE_DIAL = 5  # DialTool.sendDialFile -> fileType 5 (dial/watchface)


# ---- little-endian helpers (TypeConversion.java: intToBytes/bytes2Int = LE) -----
def le32(b: bytes) -> int:
    return b[0] | (b[1] << 8) | (b[2] << 16) | (b[3] << 24)


def le32_bytes(v: int) -> bytes:
    return bytes((v & 0xFF, (v >> 8) & 0xFF, (v >> 16) & 0xFF, (v >> 24) & 0xFF))


# ---- CRC16 (DialTool.getCRC16 :73) -- nonstandard, ported verbatim -------------
def qix_crc16(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        i11 = ((((crc << 8) & 0xFFFF) | ((crc >> 8) & 0xFFFF)) & 0xFFFF) ^ (b & 0xFF)
        i12 = i11 ^ (((i11 & 0xFF) >> 4) & 0xFFFF)
        i13 = i12 ^ ((i12 << 12) & 0xFFFF)
        crc = i13 ^ (((i13 & 0xFF) << 5) & 0xFFFF)
    return crc & 0xFFFF


# ---- blob layout (DialTool.java + ImageCacheUtils.java) ------------------------
def generate_image_header(w: int, h: int) -> bytes:
    # DialTool.generateImageHeader :64  -> { 0x42,0x4D, w_lo,w_hi, h_lo,h_hi, 0x10,0x80 }
    return bytes((0x42, 0x4D, w & 0xFF, (w >> 8) & 0xFF, h & 0xFF, (h >> 8) & 0xFF, 0x10, 0x80))


def generate_file_header(body: bytes, file_type: int, dial_index: int) -> bytes:
    # DialTool.generateFileHeader :38 -- 27 bytes, zero-filled; only these indices written.
    # CRC16 is over `body` (imageHeader + pixels), NOT over the header itself.
    h = bytearray(27)
    crc = qix_crc16(body)
    h[0] = 0xBC                       # PSSSigner.TRAILER_IMPLICIT
    h[1] = 0xAF                       # COMMAND_TEST_GET_USER_CONFIG
    h[2] = file_type & 0xFF
    h[3] = dial_index & 0xFF          # dialIndex LE16
    h[4] = (dial_index >> 8) & 0xFF
    h[13:17] = le32_bytes(len(body))  # body length LE32 (bytes 13..16)
    h[25] = crc & 0xFF                # CRC16 LE (bytes 25..26)
    h[26] = (crc >> 8) & 0xFF
    # bytes 5..12 and 17..24 are reserved, left zero (verbatim: never written).
    return bytes(h)


def image_to_rgb565_be(path: str, w: int, h: int) -> bytes:
    # ImageCacheUtils.bitmap2RGB :21 (+ zoomBitmap): row-major top-left, RGB565 BIG-ENDIAN.
    from PIL import Image
    img = Image.open(path).convert("RGB").resize((w, h))
    px = img.tobytes()               # R,G,B,... row-major top-left (== Android getPixels order)
    out = bytearray(w * h * 2)
    o = 0
    for i in range(0, len(px), 3):
        r, g, b = px[i], px[i + 1], px[i + 2]
        # RGB888ToRGB565 :11  == (R>>3)<<11 | (G>>2)<<5 | (B>>3)
        v = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
        out[o] = (v >> 8) & 0xFF     # shortToByteArray :37 -- HIGH byte first (big-endian)
        out[o + 1] = v & 0xFF
        o += 2
    return bytes(out)


def build_dial_blob(path: str, w: int, h: int, dial_index: int, file_type: int = FILETYPE_DIAL) -> bytes:
    # DialTool.fileToBytes :15 -> blob = fileHeader(27) + imageHeader(8) + rgb.
    rgb = image_to_rgb565_be(path, w, h)
    body = generate_image_header(w, h) + rgb          # = the "data" region (offset space)
    return generate_file_header(body, file_type, dial_index) + body


FILETYPE_VIDEO = 12  # DialTool.sendVideoFile -> fileType 12 (video/AVI). These badges are GIF/video
                     # badges: a still is pushed as a short mjpeg AVI, NOT a raw dial (fileType 5).


def generate_video_header(w: int, h: int, animated: bool = True) -> bytes:
    # DialTool.generateVideoHeader :54 -- animated (z10) -> "AV" (0x41 0x56); else "0V" (0x30 0x56).
    magic0 = 0x41 if animated else 0x30
    return bytes((magic0, 0x56, w & 0xFF, (w >> 8) & 0xFF, h & 0xFF, (h >> 8) & 0xFF, 0x10, 0x80))


def build_video_blob(avi_path: str, w: int, h: int, dial_index: int, animated: bool = True) -> bytes:
    # DialTool.videoToBytes :135 -> blob = fileHeader(27) + videoHeader(8) + raw AVI/MP4 file bytes.
    with open(avi_path, "rb") as f:
        vid = f.read()
    body = generate_video_header(w, h, animated) + vid
    return generate_file_header(body, FILETYPE_VIDEO, dial_index) + body


# ---- QIX frame codec (UpdateManager's own getFlagStatus/getCheck/sendCommandData) ----
class _Serial:
    """UpdateManager.serialNumber: 0..15 rolling, reset to 0 when it reaches 16."""
    def __init__(self) -> None:
        self.n = 0

    def next(self) -> int:
        if self.n == 16:
            self.n = 0
        v = self.n
        self.n += 1
        return v


def build_frame(opcode: int, payload: bytes, serial: _Serial) -> bytes:
    # UpdateManager.sendCommandData :110 + getFlagStatus :32 + getCheck.
    # flags = (spans>20 ? 1<<2 : 0) | (seq<<3) | 1        (no request bit, no bit1)
    z10 = (len(payload) + 6) > 20
    seq = serial.next()
    flags = (((1 if z10 else 0) << 2) | (seq << 3) | 1) & 0xFF
    inner = bytes((flags, opcode & 0xFF, len(payload) & 0xFF, (len(payload) >> 8) & 0xFF)) + payload
    check = sum(inner) & 0xFF          # additive sum over [flags,opcode,len_lo,len_hi,payload]
    return bytes((MARK, check)) + inner


def build_cmd_frame(opcode: int, payload: bytes, serial: "_Serial", request: bool = False) -> bytes:
    """BTCommandManager query frame (0xDA/0x1C) -- DIFFERENT flag byte than the update frames:
    getFlagStatus(request, spans>20, bit1=1, bit0=0) => flags = req<<7 | spans<<2 | seq<<3 | 1<<1.
    `request=True` (sendRequestConfigCommandData) sets bit7. Same 0x9E envelope + additive check."""
    z10 = (len(payload) + 6) > 20
    seq = serial.next()
    flags = (((1 if request else 0) << 7) | ((1 if z10 else 0) << 2) | (seq << 3) | (1 << 1)) & 0xFF
    inner = bytes((flags, opcode & 0xFF, len(payload) & 0xFF, (len(payload) >> 8) & 0xFF)) + payload
    check = sum(inner) & 0xFF
    return bytes((MARK, check)) + inner


def build_bind_payload(token: int = 0, twelve_hour: bool = True, non_chinese: bool = True) -> bytes:
    """command_a2d_bindRequest (BTCommandManager :148): 13-byte payload.
    [0] flags: bit2 = 12-hour format, bit1 = non-Chinese locale, bit0 = 0.
    [1:7] token as little-endian 6 bytes (TypeConversion.longToBytes = LE6); [7:13] same token again."""
    flags = (((1 if twelve_hour else 0) << 2) | ((1 if non_chinese else 0) << 1)) & 0xFF
    t = bytes(((token >> (8 * i)) & 0xFF for i in range(6)))  # LE 6 bytes
    return bytes((flags,)) + t + t


def parse_frames(buf: bytearray):
    """ReceiveCommandCheck.commandCheck :41 -- pull complete [9E,chk,flags,op,len16,payload]
    frames out of a reassembly buffer. Yields (opcode, payload); leaves partial tail in buf."""
    out = []
    while len(buf) >= 6:
        if buf[0] != MARK:
            del buf[0]                 # resync
            continue
        length = buf[4] | (buf[5] << 8)
        total = 6 + length
        if len(buf) < total:
            break                      # wait for more notifications
        frame = bytes(buf[:total])
        del buf[:total]
        if (sum(frame[2:total]) & 0xFF) != frame[1]:
            continue                   # bad checksum: drop, keep scanning
        out.append((frame[3], frame[6:total]))
    return out


# ---- dry-run inspection --------------------------------------------------------
def inspect_blob(path: str, w: int, h: int, dial_index: int) -> None:
    blob = build_dial_blob(path, w, h, dial_index)
    body = blob[27:]
    crc = qix_crc16(body)
    print(f"image           : {path}  ->  {w}x{h}")
    print(f"blob total      : {len(blob)} bytes  (27 header + {len(body)} body)")
    print(f"body (offset sp): {len(body)} bytes  (8 imageHeader + {len(body) - 8} rgb565)")
    print(f"rgb565 expected : {w * h * 2} bytes  -> {'OK' if len(body) - 8 == w * h * 2 else 'MISMATCH'}")
    print(f"CRC16(body)     : 0x{crc:04x}")
    print(f"fileHeader[0:5] : {blob[0:5].hex(' ')}   (BC AF type dialLo dialHi)")
    print(f"fileHeader[13:17]: {blob[13:17].hex(' ')}  (bodyLen LE32 = {le32(blob[13:17])})")
    print(f"fileHeader[25:27]: {blob[25:27].hex(' ')}  (CRC16 LE = 0x{blob[25] | (blob[26] << 8):04x})")
    print(f"imageHeader[27:35]: {blob[27:35].hex(' ')}  (42 4D w w h h 10 80)")
    # frame preview for the 0xC0 start
    s = _Serial()
    f = build_frame(OP_REQ_UPDATE, blob[:27], s)
    print(f"0xC0 start frame: {len(f)} bytes  head={f[:8].hex(' ')}...")


# ---- live push (RESERVED: The operator present + laptop) ----------------------------
async def push_image(address: str, image_path: str, *, width: int, height: int, slot: int,
                     mtu_chunk: int, connect_timeout: float, notify_timeout: float,
                     is_video: bool = False) -> bool:
    import asyncio
    from bleak import BleakClient

    serial = _Serial()
    buf = bytearray()
    inbox: "asyncio.Queue" = asyncio.Queue()

    def on_notify(_char, data: bytearray) -> None:
        buf.extend(bytes(data))
        for op, payload in parse_frames(buf):
            inbox.put_nowait((op, payload))

    async def write_frame(frame: bytes, char: str = FD02) -> None:
        # App slices each frame into (mtu-6) GATT writes; the badge reassembles by the
        # length field. Replicate: sequential write-with-response chunks. The write
        # CHARACTERISTIC depends on the command path (see the GATT block up top): 0xDA on
        # FD02, but the OTA transfer (0xC0/0xC2) and 0x1C on FD03 (CONTROL_POINT).
        for i in range(0, len(frame), mtu_chunk):
            await client.write_gatt_char(char, frame[i:i + mtu_chunk], response=True)
            await asyncio.sleep(0.005)

    async def get_frame(timeout=None):
        return await asyncio.wait_for(inbox.get(), timeout=timeout or notify_timeout)

    print(f"connecting to {address} ...")
    async with BleakClient(address, timeout=connect_timeout) as client:
        print(f"connected; mtu_size={getattr(client, 'mtu_size', '?')}, mtu_chunk={mtu_chunk}")
        # App enables notify on BOTH FD01 and FD03 and feeds one reassembler; OTA responses
        # (0xC1/0xC3/0xC5) arrive on the CONTROL_POINT (FD03) notify.
        await client.start_notify(FD01, on_notify)
        await client.start_notify(FD03, on_notify)

        # --- on-connect BIND (0x60): the gate. qn/j.java J2(state==2) posts
        # command_a2d_bindRequest 1550ms after connect, and the badge honors NO command until
        # bound. This is why every prior probe (0xDA/0x1C/0xC0) was silent. ---
        import time as _time
        await asyncio.sleep(1.6)  # mirror the app's 1550ms post-connect delay
        bind_pl = build_bind_payload(token=int(_time.time()) & 0xFFFFFFFFFFFF)
        await write_frame(build_cmd_frame(OP_REQ_BIND, bind_pl, serial), FD02)
        print(f"sent BIND 0x60 payload={bind_pl.hex()} on FD02; awaiting bind ack ...")
        try:
            op, pl = await get_frame(timeout=6)
            print(f"bind response: 0x{op:02x} {pl.hex()}")
        except Exception as e:
            print(f"no explicit bind ack ({e!r}); continuing")
        await asyncio.sleep(0.3)

        dial_w, dial_h = width, height
        use_slot = slot

        # --- badge_info (0xC6 -> FD02): the badge's real screen width/height. getPictureSize
        # returned zeros on this unit, so use badge_info as the authoritative size. ---
        try:
            await write_frame(build_cmd_frame(OP_REQ_BADGE_INFO, bytes((1,)), serial), FD02)
            print("sent 0xC6 badge_info; awaiting response ...")
            for _ in range(8):
                op, pl = await get_frame(timeout=6)
                if op == OP_REQ_BADGE_INFO and len(pl) >= 5 and pl[0] == 1:
                    bw = pl[1] | (pl[2] << 8); bh = pl[3] | (pl[4] << 8)
                    pw = (pl[5] | (pl[6] << 8)) if len(pl) >= 7 else 0
                    ph = ((pl[8] << 8) | pl[7]) if len(pl) >= 9 else 0
                    mem = int.from_bytes(pl[9:13], "little") if len(pl) >= 13 else 0
                    print(f"0xC6 badgeInfo: screen={bw}x{bh} picture={pw}x{ph} mem={mem} raw={pl.hex()}")
                    # These badges have NO dial region (getPictureSize dial=0); the pushable image
                    # is the PICTURE buffer size (368), not the 360 screen. Prefer picture dims.
                    if 0 < pw <= 1024 and 0 < ph <= 1024:
                        dial_w, dial_h = pw, ph
                    elif 0 < bw <= 1024 and 0 < bh <= 1024:
                        dial_w, dial_h = bw, bh
                    break
                print(f"  (skip 0x{op:02x} {pl.hex()} awaiting 0xC6)")
            else:
                print("no 0xC6 response; keeping fallback dims")
        except Exception as e:
            print(f"badge_info best-effort skip: {e!r}")

        # --- slot/dims query: getVideoDialInfo (0x49) for video badges, else getCustomThemeData
        # (0x1A). request-config -> FD03. Response carries width/height + supportCustom (free-slot
        # bitmask); scan for the first SET bit = the dialIndex to push into. ---
        slot_op = OP_GET_VIDEO_DIAL if is_video else OP_GET_CUSTOM_THEME
        try:
            await write_frame(build_cmd_frame(slot_op, b"", serial, request=True), FD03)
            print(f"sent 0x{slot_op:02x} slot/dims query; awaiting response ...")
            for _ in range(8):
                op, pl = await get_frame(timeout=6)
                if op == slot_op and len(pl) >= 6:
                    cw = pl[0] | (pl[1] << 8); ch = pl[2] | (pl[3] << 8)
                    support_custom = pl[4] | (pl[5] << 8)
                    print(f"0x{slot_op:02x} info: {cw}x{ch} supportCustom=0x{support_custom:04x} raw={pl.hex()}")
                    if 0 < cw <= 1024 and 0 < ch <= 1024:
                        dial_w, dial_h = cw, ch
                    free = [b for b in range(32) if support_custom & (1 << b)]
                    if free:
                        use_slot = free[0]
                        print(f"free slot bits of supportCustom: {free} -> dialIndex={use_slot}")
                    else:
                        print("supportCustom has NO free-slot bits; keeping requested slot")
                    break
                print(f"  (skip 0x{op:02x} {pl.hex()} awaiting 0x{slot_op:02x})")
            else:
                print(f"no 0x{slot_op:02x} response; using fallback dims/slot")
        except Exception as e:
            print(f"slot/dims query best-effort skip: {e!r}")

        # --- build the blob + start the transfer ----------------------------------------
        if is_video:
            blob = build_video_blob(image_path, dial_w, dial_h, use_slot)
        else:
            blob = build_dial_blob(image_path, dial_w, dial_h, use_slot)
        head, body = blob[:27], blob[27:]
        print(f"blob {dial_w}x{dial_h}: {len(blob)}B (body {len(body)}B) slot {use_slot}; sending 0xC0 on FD02 ...")
        await write_frame(build_frame(OP_REQ_UPDATE, head, serial), FD02)

        allow = None
        try:
            while True:
                op, payload = await get_frame()
                if op == RET_UPDATE:                     # 0xC1
                    if len(payload) != 9:
                        print(f"0xC1 unexpected len {len(payload)}"); return False
                    status, allow, offset = payload[0], le32(payload[1:5]), le32(payload[5:9])
                    print(f"0xC1 status={status} allowSendLength={allow} startOffset={offset}")
                    if status != 1:
                        print("badge rejected start (status != 1)"); return False
                    await _send_window(client, write_frame, build_frame, serial, body, allow, offset)
                elif op == RET_UPDATE_DATA:              # 0xC3
                    if len(payload) != 5:
                        print(f"0xC3 unexpected len {len(payload)}"); return False
                    status, nxt = payload[0], le32(payload[1:5])
                    if status != 0:
                        print(f"badge data-ack error status={status}"); return False
                    await asyncio.sleep(0.005)           # UpdateManager :66
                    await _send_window(client, write_frame, build_frame, serial, body, allow, nxt)
                elif op == RET_UPDATE_RESULT:            # 0xC5
                    ok = len(payload) == 1 and payload[0] == 0
                    print(f"0xC5 result: {'SUCCESS - image displayed' if ok else 'ERROR ' + payload.hex()}")
                    return ok
                else:
                    print(f"ignoring frame opcode 0x{op:02x} payload={payload.hex()}")
        finally:
            for _ch in (FD01, FD03):
                try:
                    await client.stop_notify(_ch)
                except Exception:
                    pass
    return False


async def _send_window(client, write_frame, build_frame_fn, serial, body, allow, offset) -> None:
    # UpdateManager.sendNextPackageData :135 -- ONE 0xC2 of min(allow, remaining) bytes.
    remaining = len(body) - offset
    length = min(allow, remaining)
    if length <= 0:
        # Badge asked at/past EOF: do NOT send an empty chunk; wait for 0xC5 (the fix note).
        print(f"offset {offset} at/past body EOF {len(body)}; waiting for 0xC5")
        return
    payload = le32_bytes(length) + le32_bytes(offset) + body[offset:offset + length]
    await write_frame(build_frame_fn(OP_SEND_UPDATE_DATA, payload, serial), FD02)
    pct = 100.0 * (offset + length) / len(body)
    print(f"  0xC2 offset={offset} len={length}  ({pct:5.1f}%)")


# ---- watchdog + CLI ------------------------------------------------------------
def arm_watchdog(seconds: float):
    t = threading.Timer(seconds, lambda: os._exit(2))  # noqa: force one-shot exit (T-4028)
    t.daemon = True
    t.start()
    return t


def main() -> int:
    ap = argparse.ArgumentParser(description="Push a still image to a ZRun/QIX badge over stock BLE (no flash).")
    ap.add_argument("image", help="path to the image file (any Pillow-readable format)")
    ap.add_argument("--address", help="badge BLE MAC (e.g. H01 00:00:5E:00:53:8C, E92 00:00:5E:00:53:4A)")
    ap.add_argument("--width", type=int, default=360)
    ap.add_argument("--height", type=int, default=360)
    ap.add_argument("--slot", type=int, default=0, help="dialIndex slot (default 0; auto-slot via 0xDA is a follow-up)")
    ap.add_argument("--mtu-chunk", type=int, default=0, help="GATT write slice size; 0 = derive from negotiated MTU (mtu-6)")
    ap.add_argument("--video", action="store_true", help="treat `image` as a pre-made AVI/MP4 and push it as fileType 12 (video badge)")
    ap.add_argument("--dry-run", action="store_true", help="build+inspect the blob, no BLE")
    ap.add_argument("--connect-timeout", type=float, default=20.0)
    ap.add_argument("--notify-timeout", type=float, default=30.0)
    ap.add_argument("--watchdog", type=float, default=180.0, help="hard process kill after N seconds (T-4028)")
    a = ap.parse_args()

    if a.dry_run:
        inspect_blob(a.image, a.width, a.height, a.slot)
        return 0

    if not a.address:
        print("ERROR: --address is required for a live push (or use --dry-run)", file=sys.stderr)
        return 2

    print("=" * 70)
    print("LIVE BLE PUSH -- this writes to the badge over BLE (no firmware flash).")
    print("Preconditions: badge awake, the operator's phone Bluetooth OFF, one client only.")
    print("=" * 70)

    import asyncio
    mtu_chunk = a.mtu_chunk
    arm_watchdog(a.watchdog)
    try:
        # derive mtu_chunk after connect if not given; use a safe default for the request path
        chunk = mtu_chunk if mtu_chunk > 0 else 506  # 512-6; overridable if the badge negotiates lower
        ok = asyncio.run(push_image(
            a.address, a.image, width=a.width, height=a.height, slot=a.slot, mtu_chunk=chunk,
            connect_timeout=a.connect_timeout, notify_timeout=a.notify_timeout, is_video=a.video,
        ))
    except Exception as e:  # noqa: surface + guaranteed exit
        print(f"push failed: {e!r}", file=sys.stderr)
        os._exit(1)
    os._exit(0 if ok else 1)


if __name__ == "__main__":
    sys.exit(main())
