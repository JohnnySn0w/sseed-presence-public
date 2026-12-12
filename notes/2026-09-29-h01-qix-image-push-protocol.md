# H01 badge image-push BLE protocol — the QIX stack (no-flash display drive) — 2026-09-29

*agent_b. Reverse-engineered from the jadx-decompiled ZRun app (`com/qix/library`, on the GPU box
`~/tools/zrun-src/sources/`) with corroboration from the decrypted H01 firmware
(`badge_trans_task`, `storage/nor_ui/C/`). This is the authoritative path for pushing an
image to the H01 (and E92) screen over stock BLE with no flashing. Line refs are into the
decompiled tree.*

## Headline

The ZRun display push does **not** use the JieLi RCSP / `AE00` stack. It uses ZRun's own
vendor stack ("QIX", `com/qix/library`) over the `C2E6FD00` service, and **there is no
jlauth / crypto auth gate on this path**. That is why the open-source `e87_badge` client
(which speaks the JieLi FE-frame / `AE01` windowed protocol) stalls and never renders: it is
the wrong dialect for this badge family. The correct client is a small bleak client speaking
QIX. The H01 GATT is byte-identical to the E92, so one client drives both.

## 1. GATT surface (the image path is the QIX one)

- Service `C2E6FD00-E966-1000-8000-BEF9C223DF6A` (`bluetooth/ConstantsUUID.java:9`)
- `C2E6FD01` NOTIFY — badge to app responses (`:10`)
- `C2E6FD02` WRITE (with response) — app to badge, both commands AND file data (`:11`)
- `C2E6FD03` a second notify/write char, used by the *other* OTA path, not the dial push (`:12`)
- Ignore for images: `00003802` main, `00004a02` (payment cert only), and the JieLi RCSP
  `0000ae00/ae01/ae02` in `com/jieli` (that is the `e87_badge` path).
- MTU: app calls `requestMtu(512)`, then sets its GATT-write chunk size to `negotiatedMtu - 6`
  (`bluetooth/BLEBluetooth.java:305,313`). Default 20 before negotiation.

## 2. Connect / handshake / auth

Order (`BLEBluetooth.java`): connect → CONNECTED → sleep 100ms → `discoverServices()` (:285) →
subscribe the notify chars {FD01, FD03} one CCCD at a time → `requestMtu(512)` → ready.
- Subscribe quirk (:637-646): it checks the NOTIFY property but writes the CCCD indication
  value. For bleak, `start_notify(FD01)` is enough; FD01 carries the responses we need.
- **Auth: none.** A grep of `com/qix/library` for jlauth / challenge / encrypt / aes / verify
  / handshake is empty (the only crypto is unrelated payment-cert on `4a02`). The `BIND`
  command (`COMMAND_REQ_BIND` 0x60, `sdk/BTCommandManager.java:148`) only sends an app
  timestamp / language token and is not required to push. Precondition for a push is only:
  connected + FD01 notify enabled + MTU negotiated.

## 3. RCSP frame (the QIX command envelope)

Builder `sdk/BTCommandManager.java:98 sendCommandData(cmd, payload)`:
```
[0] 0x9E            magic (COMMAND_MARK)
[1] checksum        8-bit additive sum of bytes [2..end], & 0xFF
[2] flags+seq       bit7 = request; bits3..6 = 4-bit rolling seq (0..15);
                    bit2 = payload spans >20 bytes; bit1 = cmd path / bit0 = OTA path
[3] opcode          CommandCode.*
[4] len_lo          payload length, little-endian 16-bit
[5] len_hi
[6..] payload
```
Total length = payload + 6. Receiver / reassembler: `bluetooth/ReceiveCommandCheck.java:41
commandCheck()` — same layout, verifies the additive checksum, and reassembles multi-BLE-
packet frames into one (4096B buffer, 1000ms inter-fragment timeout). Response opcode is at
frame byte [3]. (Byte-exact builder + flags + checksum are being pulled verbatim for the port.)

## 4. Image push (JPG to display) — the load-bearing path

The image is not an RCSP payload. It is built into a self-contained blob and streamed by the
OTA engine (`UpdateManager`) reused with firmwareMode=false.

### (a) Build the blob — `sdk/DialTool.java`
`sendDialFile(path, w, h, dialIndex)` (:111) builds:
```
blob = [27-byte fileHeader] + [8-byte imageHeader] + [RGB565 pixels]
```
- imageHeader (`:64 generateImageHeader`): `42 4D` ("BM") · w(LE16) · h(LE16) · `10 80`
- pixels (`utils/ImageCacheUtils.java`): RGB565, **2 bytes/pixel, BIG-ENDIAN** (hi byte first,
  `:11 RGB888ToRGB565`, `:37 shortToByteArray`), row-major after zoom to w×h (`:21 bitmap2RGB`).
- fileHeader (`:38 generateFileHeader`, 27 bytes): `[0]=0xBC [1]=0xAF` magic · `[2]=fileType` ·
  `[3..4]=dialIndex (LE16)` · `[13..16]=bodyLen (LE32)` where body = imageHeader+pixels ·
  `[25..26]=CRC16(body) (LE)`. (Bytes 5..12 and 17..24 being pulled verbatim.)
  fileType: **5 = dial/watchface**, 7 = wechatCard, 8 = wechatPay, 9 = alipay, 10 = healthy,
  11 = bootAnim, 12 = video, 13 = map.
- CRC16 (`:73 getCRC16`): a nonstandard bit-twiddle, seed 0xFFFF — port it verbatim, do not
  assume CRC-16/CCITT.

### (b) Transfer — `sdk/UpdateManager.java` (drivers `mo/p.java:134`, `mo/c0.java:455`: `init(listener,false)` then `startUpdate(blob)`)
1. `startUpdate` (:180): split blob into head = first 27 bytes, data = the rest. Send
   **START = opcode 0xC0** (`COMMAND_REQ_UPDATE`) with the 27-byte head as payload.
2. Badge NOTIFYs **0xC1** (`RET_UPDATE`), payload = `[status][allowSendLength LE32][offset LE32]`
   (`:82 responseUpdateRequest`). status==1 ⇒ proceed. `allowSendLength` = the device-advertised
   window.
3. Send **DATA = opcode 0xC2** (`COMMAND_SEND_UPDATE_DATA`) (`:135 sendNextPackageData`),
   payload = `[chunkLen LE32][offset LE32][ data[offset : offset+allowSendLength] ]`.
4. Badge NOTIFYs **0xC3** (`RET_UPDATE_DATA`), payload = `[status][nextOffset LE32]`
   (`:61 responseUpdateData`). status==0 ⇒ loop step 3 at nextOffset. The device drives the
   offset, so it supports resume.
5. Badge NOTIFYs **0xC5** (`RET_UPDATE_RESULT`), payload[0]==0 ⇒ success and **the image is
   committed and displayed** (`:100 responseUpdateResult`). Abort = 0xC4 with `{3}`
   (`stopUpdate :232`).

Two chunk layers: the app window is `allowSendLength` (per 0xC2, device-acked by 0xC3); each
0xC2 frame is then sliced into (MTU-6)-byte GATT writes to FD02, paced by write-response
callbacks plus small sleeps (`BLEBluetooth.java:145-200`). All commands and data go over
FD02; all responses over FD01.

This resolves the `e87_badge` stall: the E92/H01 want the device-driven `0xC0/0xC2/0xC3`
window loop of the QIX stack, not the FE-frame `0x1D` window loop of the JieLi RCSP stack.

### GIF / AVI delta
`DialTool.java:123 sendVideoFile` / `:47 generateVideoHeader` — same 27B + 8B + body blob and
the same UpdateManager transport, but body = **raw file bytes** (not RGB), fileType = 12, and
the 8-byte header magic is `41 56` ("AV", AVI) or `30 56` ("0V") instead of "BM". Map and boot
animation are also raw-file over UpdateManager. GIF is most likely the video path (animated);
confirm which DialTool builder the GIF picker feeds (see gaps).

## 5. Key classes for the client

1. `com/qix/library/sdk/UpdateManager.java` — the transfer state machine (0xC0/0xC2/0xC3/0xC5).
2. `com/qix/library/sdk/DialTool.java` — blob layout (27B fileHeader + 8B "BM" header + RGB565).
3. `com/qix/library/utils/ImageCacheUtils.java:11,21,37` — RGB565 big-endian packing.
4. `com/qix/library/sdk/BTCommandManager.java:98,69` — frame builder + flags + checksum.
5. `com/qix/library/bluetooth/BLEBluetooth.java:145-200,285,305,411,637` — connect/MTU/notify + chunk pacing.
6. `com/qix/library/bluetooth/ReceiveCommandCheck.java:41` — response parse / reassembly.
7. `com/qix/library/bluetooth/ConstantsUUID.java` — the UUIDs.
8. `com/qix/library/command/CommandCode.java` — opcode table (0xDA REQ_PICTURE_SIZE, 0x1C SET_PUSH_DIAL, ...).

## 6. Gaps to resolve on hardware (all read-only / a stock push, no flash)

- `allowSendLength` and the negotiated MTU are device-defined — capture them live from the
  0xC1 response and the MTU result.
- Slot / dialIndex: the app queries `COMMAND_REQ_PICTURE_SIZE` (0xDA) and scans a
  `supportBgValue` bitmask (0..31) for a free slot (`mo/p.java:110-130`;
  `ReceiveCommandParse.java:867 pictureSizeReturnParse`). Confirm the H01's real w×h (expected
  360×360) and its free-slot bitmask via 0xDA before the first push; a fixed slot may work for
  a first try.
- CRC16 seed/reflect: port `DialTool.getCRC16` verbatim.
- GIF exact route (video vs bootAnim): verify which builder the GIF picker uses.
- Firmware side: to nail the 0xC0/0xC2 semantics and the "BM"/`10 80` header meaning, the next
  Ghidra step is the `badge_trans_task` update-command dispatcher (where allowSendLength and the
  render/commit are decided).

## Plan / status

- **Client:** a Python/bleak client implementing the above (connect → subscribe FD01 → MTU 512
  → build blob RGB565-BE → 0xC0(head) → loop 0xC2 windows acked by 0xC3 → 0xC5) is the next
  artifact, ported from the verbatim methods. It will live under `tools/badge/`.
- **Live test is RESERVED:** the first real push to the H01 needs the operator present at the laptop
  and the H01 awake, run as a bounded BLE op (T-4028 discipline: wait_for + async-with + a
  one-shot exit watchdog; kill any hung session-0 python by PID). No firmware is touched.
- Supersedes the `e87_badge` `protocol.py` windowing effort (wrong stack). Grounding:
  `notes/2026-09-21-badge-hacking-runbook.md`, `notes/2026-09-29-h01-firmware-architecture.md`.
