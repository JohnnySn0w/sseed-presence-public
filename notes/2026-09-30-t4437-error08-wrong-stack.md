# T-4437: the 0xC5 ERROR 08 is a wrong-protocol symptom, not a badge-wide image reject

**2026-09-30, Agent_b.** T-4437 asked why a still-image push to the H01 fails at commit with
`0xC5 result ERROR 08`, and whether the badge accepts any still (fileType 5) push at all. The
answer came from diffing the working uploader against the failing one, grounded in the e87lib
source on the laptop, before any pi32v2 disassembly. No firmware RE was needed to reach it.

## The two upload paths are different application protocols

Both the working and the failing uploads happen to write on the same badge, but they speak
different protocols, and only one of them is the QIX dial-push path that returns error-08.

**Failing path (09-30) — qix_push.py, QIX dial-push, error-08.**
`qix_push.py` (default, no `--video`) drives ZRun's own "QIX" vendor protocol on service
`c2e6fd00` characteristic `fd02`: `0xC0 REQ_UPDATE` (27-byte dial head, fileType 5) then
`0xC2` windows then a `0xC5` result. This is `DialTool.sendDialFile`, a watchface/dial
transfer. It commits into a dial slot. This name-badge has no dial region (getPictureSize
dial=0, getPushDialInfo 0x1C unimplemented, getCustomTheme returns no slot bitmask, all
confirmed in the 2026-09-30 T-4312 live test), so the dial-push commit has nowhere to land and
the handler returns status 08.

**Working path (09-29) — push_avi.py via e87_badge, no error.**
`push_avi.py` calls `E87Client._send_blob(data, extension=EXTENSION_ANIMATED)`. In e87lib that
runs an `UploadSession(write_ae01, write_fd02, bus)` (e87_badge/protocol.py) which is the JieLi
RCSP file-transfer: primary writes go to `AE_WRITE_UUID = 0000ae01` (service `0000ae00`, notify
`0000ae02`), with `fd02` as a best-effort secondary. `UploadSession.run(data, extension)` takes
`extension` in {`jpg`, `avi`} and frames the transfer itself. The AVI displayed and played audio.

So error-08 belongs to the ZRun DialTool dial-push handler specifically. It is not the badge
refusing all image loads. The proven-working uploader is a separate stack (RCSP over AE01+FD02)
that never touches the 0xC0/0xC2/0xC5 dial-push opcodes.

## Correction to the earlier "state-dependent" reading

The T-4437 filing annotation framed error-08 as state-dependent, on the premise that "a still
push worked 09-29." Re-checking the sources: the 09-29 success was `push_avi.py` with
`EXTENSION_ANIMATED` (an AVI over the RCSP UploadSession), not a fileType-5 still over the QIX
dial-push path. There is no recorded instance of a fileType-5 QIX dial push ever succeeding on
this unit. The cleaner attribution is protocol/stack, not badge state: the QIX dial push has
always had no slot to commit into here.

## e87lib already has the still path (this is the fix)

`e87_badge/const.py`: `EXTENSION_STATIC = "jpg"`, `EXTENSION_ANIMATED = "avi"`. `client.py`
exposes `send_static(image)` and `send_text(...)`, both of which encode a JPEG and call
`_send_blob(jpeg, extension=EXTENSION_STATIC)` over the exact UploadSession that already
displayed the AVI. So a still emote does not need the QIX dial-push path at all.

## The cheap confirming experiment (bounded live BLE, the operator-gated)

Run on the laptop, badge awake, phone Bluetooth off, as a bounded one-shot (T-4028: wait_for +
async-with + os._exit watchdog, all already in push_avi.py's harness):

1. `E87Client.send_static(<368x368 jpg>)`. If the still displays, T-4437 is resolved with no
   flash and no disasm, and the emote-load path is the RCSP static upload.
2. If (1) fails (possible if the firmware's decode path is avi-only, consistent with the
   avi_play_task architecture note), fall back to a one-frame or short-loop AVI via
   `send_slideshow([jpg])` / `send_gif`. This rides the exact proven animated path, so it is the
   robust floor for showing an arbitrary still.

Only if both fail is a pi32v2 disasm of the RCSP file-complete handler warranted. The QIX
0xC0/0xC5 handler is no longer worth disassembling: it is the wrong path for this badge.

## Implication for T-4312 (jump-to-emote)

The RCSP static/animated upload replaces the current display; it is not a numbered persistent
slot store (same as the QIX finding, just via a different stack). So "preload a gallery, jump by
index instantly" still has no stock random-access mechanism. The realistic stock model is
re-push on demand (send_static latency per switch) or a cycling slideshow AVI; true
instant-index-select remains a CFW question. T-4437 only establishes that loading any single
image is a solved, stock, no-flash operation over the RCSP path.

## Grounding

- `sseed-presence/tools/badge/push_avi.py` (working, EXTENSION_ANIMATED), `qix_push.py` (failing,
  fileType 5 QIX dial push).
- Laptop `C:\Users\<user>\e87lib\e87_badge\{const.py, client.py, protocol.py}` (read 2026-09-30):
  UUIDs, `_send_blob`, `UploadSession`, `send_static`/`EXTENSION_STATIC`.
- `notes/2026-09-30-t4312-stock-set-push-dial-index.md` (LIVE TEST: no dial region, error-08).
- memory `badge-voice-out-avi-works` (avi_play_task decode path).
