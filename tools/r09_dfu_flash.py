#!/usr/bin/env python3
"""r09_dfu_flash.py - BLE-DFU flasher for the Colmi R09 (RTL8762E, Realtek Bee dual-bank).

Grounded in the Nosh118 colmi-ring-tools RE (byte-spot-checked against stock .bin);
see notes/2026-09-22-r09-dfu-ota-nosh118-deepdive.md. Same QRing/Realtek DFU stack
our R09 enumerates (service de5bf728, write de5bf72a, notify de5bf729).

Transport:
  frame = 0xBC + cmd(1) + payloadLen(2 LE) + CRC16-MODBUS(2 LE, init 0xFFFF/poly 0xA001)
          over payload + payload; each frame sliced into 240-byte BLE writes (~12ms apart).
  cmds: 0x01 Start, 0x02 Init, 0x03 Data, 0x04 Check, 0x05 End.
  Init(0x02) 9B payload: initType(1) + fileLen(4 LE) + fileCRC16(2 LE) + fileByteSum&0xffff(2 LE).
    initType 0x04 = catalogue (skips app hw-string gate); 0x01 = recovery mode.
  Data(0x03): chunkIndex(2 LE, 1-based) + <=1024 bytes.
  Handshake: Start -> Init -> Data 1..N (each awaits matching-cmd reply, status 0=OK,
    20s timeout) -> Check -> End (no reply; ring reboots). Any non-zero/bad-CRC/timeout
    /disconnect ABORTS with no retry.
  Status: 0 OK, 1 DATA_SIZE, 2 DATA_CONTENT, 3 CMD_STATUS, 4 CMD_FORMAT, 5 INNER, 6 LOW_BATTERY.

CROSS-CHECKED 2026-09-25 against Nosh118 colmi-ring-tools site/src (dfu.ts, ringBle.ts, main.ts):
  Start has an EMPTY payload (matches), Init layout matches, 240B slices / 12ms, End without
  a reply (matches). Reply parsing now mirrors their parseDfuResponse (validate magic/len/CRC,
  match the command, status = payload[0]) and skips foreign notifies on the shared de5bf729.
  Still only confirmable live: whether the R09 honours initType 0x04 -> use --probe first.

SAFETY (mechanism, not just a note): --dry-run is the DEFAULT and needs no device -- it
computes and prints every frame. Actually transmitting requires BOTH --flash AND
--confirm. Flashing is RESERVED: The operator present + explicit go, on the SACRIFICIAL
second R09 (not the daily ring), image = an offline-verified build (r09_build_rawppg.py).
Recovery posture: notes/2026-09-22-r09-recovery-game-plan.md.

POST-FLASH (T-4147): a flash resets device settings to defaults, so any
off-by-default setting the pipeline relies on must be re-asserted afterward or it
silently stops producing data (temperature reverted to OFF after the T-3973 CFW
flash). Run the post-flash re-assert checklist in
notes/2026-09-22-r09-sha-cracked-custom-image-recipe.md (# Post-flash) once the
ring re-pairs. Not yet automated here (the periodic-temperature enable opcode is
not RE'd in our tools).
"""
import argparse
import asyncio
import struct
import sys

DFU_SVC = "de5bf728-d711-4e47-af26-65e3012a5dc7"
DFU_WRITE = "de5bf72a-d711-4e47-af26-65e3012a5dc7"
DFU_NOTIFY = "de5bf729-d711-4e47-af26-65e3012a5dc7"

FRAME_MAGIC = 0xBC
CMD_START, CMD_INIT, CMD_DATA, CMD_CHECK, CMD_END = 0x01, 0x02, 0x03, 0x04, 0x05
INIT_TYPE_CATALOGUE = 0x04
INIT_TYPE_RECOVERY = 0x01
CHUNK = 1024
BLE_SLICE = 240

STATUS = {0: "OK", 1: "DATA_SIZE", 2: "DATA_CONTENT", 3: "CMD_STATUS",
          4: "CMD_FORMAT", 5: "INNER", 6: "LOW_BATTERY"}


def crc16_modbus(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            if crc & 1:
                crc = (crc >> 1) ^ 0xA001
            else:
                crc >>= 1
    return crc & 0xFFFF


def build_frame(cmd: int, payload: bytes = b"") -> bytes:
    return (bytes([FRAME_MAGIC, cmd]) + struct.pack("<H", len(payload))
            + struct.pack("<H", crc16_modbus(payload)) + payload)


def build_init_payload(image: bytes, init_type: int = INIT_TYPE_CATALOGUE) -> bytes:
    return (bytes([init_type]) + struct.pack("<I", len(image))
            + struct.pack("<H", crc16_modbus(image))
            + struct.pack("<H", sum(image) & 0xFFFF))


def data_frames(image: bytes):
    """Yield (1-based index, data-frame bytes) for each <=1024-byte chunk."""
    n = (len(image) + CHUNK - 1) // CHUNK
    for i in range(n):
        chunk = image[i * CHUNK:(i + 1) * CHUNK]
        yield i + 1, build_frame(CMD_DATA, struct.pack("<H", i + 1) + chunk)


def slice_ble(frame: bytes):
    for i in range(0, len(frame), BLE_SLICE):
        yield frame[i:i + BLE_SLICE]


def plan(image: bytes, init_type: int = INIT_TYPE_CATALOGUE):
    """Full ordered frame plan (Start, Init, Data..., Check, End)."""
    frames = [("Start", build_frame(CMD_START)),
              ("Init", build_frame(CMD_INIT, build_init_payload(image, init_type)))]
    for idx, fr in data_frames(image):
        frames.append((f"Data#{idx}", fr))
    frames.append(("Check", build_frame(CMD_CHECK)))
    frames.append(("End", build_frame(CMD_END)))
    return frames


def dry_run(image: bytes, init_type: int) -> None:
    init_p = build_init_payload(image, init_type)
    print(f"image: {len(image)} bytes  crc16={crc16_modbus(image):#06x}  "
          f"bytesum&0xffff={sum(image) & 0xFFFF:#06x}")
    print(f"init(0x02) payload[9] (type {init_type:#04x}): {init_p.hex()}")
    frames = plan(image, init_type)
    ndata = sum(1 for n, _ in frames if n.startswith("Data"))
    total_writes = sum(len(list(slice_ble(f))) for _, f in frames)
    for name, fr in frames:
        if name.startswith("Data#") and not (name in ("Data#1",) or name == f"Data#{ndata}"):
            continue  # print only first + last data frame in the summary
        print(f"  {name:8} frame {len(fr):5}B ({len(list(slice_ble(fr)))} BLE writes): "
              f"{fr[:12].hex()}{'...' if len(fr) > 12 else ''}")
    print(f"total: {len(frames)} frames ({ndata} data chunks), ~{total_writes} BLE writes")
    print("\nDRY-RUN only. To transmit: --flash --confirm (RESERVED: The operator present + go).")


def parse_reply(resp: bytes):
    """Parse a DFU notification the way Nosh118's parseDfuResponse does (site/src/dfu.ts):
    0xBC magic, payloadLen == len-6, CRC16/MODBUS over the payload, status = payload[0].
    Returns (cmd, status) for a valid DFU frame, else None. The notify char (de5bf729) is
    shared with the big-data service, so non-DFU or other-command packets must be skipped,
    not read as the reply."""
    if len(resp) < 6 or resp[0] != FRAME_MAGIC:
        return None
    plen = resp[2] | (resp[3] << 8)
    if plen != len(resp) - 6:
        return None
    payload = resp[6:]
    if (resp[4] | (resp[5] << 8)) != crc16_modbus(payload):
        return None
    return resp[1], (payload[0] if payload else None)


async def flash(address: str, image: bytes, init_type: int, probe_only: bool = False) -> bool:
    from bleak import BleakClient

    reply: asyncio.Queue = asyncio.Queue()

    def on_notify(_char, data: bytes):
        reply.put_nowait(bytes(data))

    async def send_frame(name: str, frame: bytes, expect_reply: bool, cmd: int) -> bool:
        while not reply.empty():  # like the reference, only replies to THIS write count
            reply.get_nowait()
        for w in slice_ble(frame):
            await client.write_gatt_char(DFU_WRITE, w, response=False)
            await asyncio.sleep(0.012)
        if not expect_reply:
            return True
        loop = asyncio.get_running_loop()
        deadline = loop.time() + 20.0
        while True:
            left = deadline - loop.time()
            if left <= 0:
                print(f"ABORT: {name}: no matching reply (20s timeout)", file=sys.stderr)
                return False
            try:
                resp = await asyncio.wait_for(reply.get(), timeout=left)
            except asyncio.TimeoutError:
                print(f"ABORT: {name}: no matching reply (20s timeout)", file=sys.stderr)
                return False
            parsed = parse_reply(resp)
            if parsed is None or parsed[0] != cmd:
                print(f"  (skipping non-matching notify {resp[:12].hex()})")
                continue
            st = parsed[1]
            if st != 0:
                print(f"ABORT: {name}: status {st} ({STATUS.get(st, '?')}) resp={resp.hex()}",
                      file=sys.stderr)
                return False
            break
        return True

    async with BleakClient(address) as client:
        print(f"connected: {client.is_connected}  ({address})")
        # Go straight to GATT interaction, mirroring the proven r09_raw_accel.py path:
        # no idle sleep (the ring drops an idle DFU connection within ~2s) and no
        # client.services pre-check (bleak's .services getter raises "Service Discovery
        # has not been performed yet" here across 0.22 and 3.x; start_notify resolves the
        # characteristic itself and aborts cleanly below if the DFU service is absent).
        try:
            await client.start_notify(DFU_NOTIFY, on_notify)
        except Exception as e:
            print(f"ABORT: DFU notify subscribe failed ({e}); DFU service/char absent?",
                  file=sys.stderr)
            return False
        if not await send_frame("Start", build_frame(CMD_START), True, CMD_START):
            return False
        if not await send_frame("Init", build_frame(CMD_INIT, build_init_payload(image, init_type)),
                                True, CMD_INIT):
            return False
        if probe_only:
            # Handshake probe: Start + Init answered OK. Disconnect before any Data frame:
            # nothing is written to flash, the ring keeps running its current bank.
            print("PROBE OK: Start + Init accepted (status 0). Disconnecting before any data.")
            return True
        total = (len(image) + CHUNK - 1) // CHUNK
        for idx, fr in data_frames(image):
            if not await send_frame(f"Data#{idx}/{total}", fr, True, CMD_DATA):
                return False
            if idx % 16 == 0 or idx == total:
                print(f"  ...{idx}/{total} chunks")
        if not await send_frame("Check", build_frame(CMD_CHECK), True, CMD_CHECK):
            return False
        await send_frame("End", build_frame(CMD_END), False, CMD_END)
        print("End sent; ring should reboot into the new bank.")
    return True


def self_test() -> None:
    # CRC16/MODBUS canonical check value
    assert crc16_modbus(b"123456789") == 0x4B37, hex(crc16_modbus(b"123456789"))
    # frame structure: 0xBC + cmd + len(LE) + crc(LE) + payload
    f = build_frame(CMD_DATA, b"\x01\x02\x03")
    assert f[0] == 0xBC and f[1] == CMD_DATA
    assert struct.unpack_from("<H", f, 2)[0] == 3
    assert struct.unpack_from("<H", f, 4)[0] == crc16_modbus(b"\x01\x02\x03")
    assert f[6:] == b"\x01\x02\x03"
    # init payload: 9 bytes, type + len + crc + bytesum
    img = bytes(range(256)) * 10  # 2560 bytes
    ip = build_init_payload(img, INIT_TYPE_CATALOGUE)
    assert len(ip) == 9 and ip[0] == 0x04
    assert struct.unpack_from("<I", ip, 1)[0] == 2560
    assert struct.unpack_from("<H", ip, 5)[0] == crc16_modbus(img)
    assert struct.unpack_from("<H", ip, 7)[0] == (sum(img) & 0xFFFF)
    # chunking: 2560 -> 3 chunks (1024,1024,512), 1-based indices
    frs = list(data_frames(img))
    assert len(frs) == 3 and frs[0][0] == 1 and frs[-1][0] == 3
    # last data chunk payload = index(2) + 512 bytes
    assert len(frs[-1][1]) == 6 + 2 + 512
    # 240-byte slicing count for a full 1024 data chunk (frame = 6+2+1024 = 1032 -> 5 writes)
    assert len(list(slice_ble(frs[0][1]))) == 5
    # reply parser (mirrors Nosh118 parseDfuResponse): OK reply, error reply, foreign packets
    ok = build_frame(CMD_INIT, b"\x00")
    assert parse_reply(ok) == (CMD_INIT, 0)
    assert parse_reply(build_frame(CMD_DATA, b"\x06\x09")) == (CMD_DATA, 6)   # status = payload[0], not last byte
    assert parse_reply(bytes([0xBC, 0x25, 0x01, 0x00, 0x00, 0x00, 0x07])) is None  # bad CRC -> skipped
    assert parse_reply(bytes([0xA1, 0x06, 0x00])) is None                          # not a DFU frame
    print("self-test OK (crc16-modbus + frames + init payload + chunking + slicing + reply parser)")


def main():
    ap = argparse.ArgumentParser(description="Colmi R09 BLE-DFU flasher (RESERVED)")
    ap.add_argument("image", nargs="?", help="firmware image to flash (e.g. r09_rawppg.bin)")
    ap.add_argument("--address", help="ring BLE address (MAC/UUID)")
    ap.add_argument("--init-type", type=lambda x: int(x, 0), default=INIT_TYPE_CATALOGUE,
                    help="Init initType byte (default 0x04 catalogue; 0x01 recovery)")
    ap.add_argument("--flash", action="store_true", help="actually transmit over BLE (needs --confirm)")
    ap.add_argument("--confirm", action="store_true",
                    help="required with --flash; you affirm the operator is present and gave the go")
    ap.add_argument("--self-test", action="store_true", help="offline self-test and exit")
    ap.add_argument("--probe", action="store_true",
                    help="with --flash --confirm: send only Start + Init, check the replies, disconnect (no data written)")
    args = ap.parse_args()

    if args.self_test:
        self_test()
        return
    self_test()  # always gate on the offline check

    if not args.image:
        ap.error("give an image path (or --self-test)")
    image = open(args.image, "rb").read()

    if not args.flash:
        dry_run(image, args.init_type)
        return

    if not args.confirm:
        ap.error("--flash requires --confirm (flashing is RESERVED: The operator present + explicit go)")
    if not args.address:
        ap.error("--flash requires --address")
    if args.probe:
        print("*** HANDSHAKE PROBE *** Start + Init only for", args.image, "to", args.address)
    else:
        print("*** LIVE FLASH *** RESERVED action. Flashing", args.image, "to", args.address)
    ok = asyncio.run(flash(args.address, image, args.init_type, probe_only=args.probe))
    if args.probe:
        print("probe: OK" if ok else "probe: FAILED (see ABORT line)")
    else:
        print("flash: SUCCESS (ring rebooting)" if ok else "flash: ABORTED")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
