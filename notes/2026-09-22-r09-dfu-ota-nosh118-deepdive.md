# Colmi R09 DFU/OTA — Nosh118 deep-dive (build-session reference)

Date: 2026-09-22 (overnight). Owner: Agent_b. Ticket: T-3930 under T-3924.
Source: deep read of **Nosh118/colmi-ring-tools** (github, commit bf68bf4;
live flasher nosh118.github.io/colmi-ring-tools). One RE'er's public, sanitised
RT02R/RT02CR "3.1 firmware family" work; byte-level claims were spot-checked
against the actual `.bin` files and matched exactly (raises confidence).
READ-ONLY research; nothing flashed or written to any device. Flashing REMAINS
RESERVED (the operator present + explicit go).

## What transfers DIRECTLY to our R09 (same QRing/Realtek vendor stack)

- **DFU GATT service = our enumerated `de5bf728-d711-4e47-af26-65e3012a5dc7`**
  (write `de5bf72a`, notify `de5bf729`). Identical -> strong lineage signal.
- **DFU transport (reusable as-is):** frame = `0xBC` + cmd(1) + payload-len(2 LE)
  + CRC16-MODBUS(2 LE, init 0xFFFF / poly 0xA001) + payload; each frame sliced
  into **240-byte** BLE writes (~12ms apart). Commands: `0x01` Start,
  `0x02` Init, `0x03` Data, `0x04` Check, `0x05` End.
  - Init (0x02) 9-byte payload: `initType(1)` + whole-file length(4 LE) +
    whole-file CRC16-MODBUS(2 LE) + whole-file byte-sum mod 0x10000 (2 LE).
    `initType 0x04` = catalogue (skips the app hardware-string gate);
    `0x01` = recovery mode.
  - Data (0x03): `chunkIndex(2 LE, 1-based)` + <=1024 bytes.
  - Handshake: Start -> Init -> Data 1..N (each waits for matching-cmd reply,
    status 0 = OK, 20s timeout) -> Check -> End (no reply; ring reboots).
    Any non-zero status / bad CRC / timeout / disconnect ABORTS (no retry).
  - Status codes: 0 OK, 1 DATA_SIZE, 2 DATA_CONTENT, 3 CMD_STATUS,
    4 CMD_FORMAT, 5 INNER, 6 LOW_BATTERY.

## QRing OTA container format (verified on stock bytes; RT02R sample)

| Field | Offset | Notes |
|---|---|---|
| Wrapper magic | 0x00 | `0x81BDC3E5` (LE `e5 c3 bd 81`) |
| Wrapper-body length (x2) | 0x04, 0x08 | = filesize - 0x50 |
| **Outer body byte-sum** | 0x0c | 32-bit sum of bytes 0x50->EOF; rebuild after any edit |
| Outer fw/version string | 0x10 (32B) | e.g. `RT02R12_3.12.00_251125` |
| Outer hardware-gate string | 0x30 (32B) | e.g. `RT02R_V3.1` (checked under initType 1) |
| Nested Realtek image header | 0x50 | `T_IMG_HEADER_FORMAT`-style |
| - Realtek control flags | 0x52 (2B) | `0x0981`; the `not_ready` boot gate |
| - inner payload length | 0x58 (4B) | = filesize - 0x450 |
| - **Realtek payload SHA-256** | 0x1c4-0x1e3 | see GATING UNKNOWN below |
| Realtek application payload | 0x450 | ARM Thumb code |

## Activation recipe for a custom image (Nosh's finding)

1. Refresh the Realtek payload SHA-256 at 0x1c4-0x1e3.
2. Clear the `not_ready` bit: 0x52 `0x0981` -> `0x0901` (byte 0x52 `81`->`01`).
3. Recompute the outer body byte-sum at 0x0c (bytes 0x50->EOF).
4. Transfer with **initType 0x04** (skips the app hardware-string gate).
Empirical: refreshed-SHA but `not_ready` still set -> transfers but does NOT boot
(fails safe); refreshed-SHA + cleared `not_ready` -> boots.

## TWO HARD GATES on the undersized-recon-fw plan

1. **The Realtek payload-SHA scheme is UNDISCLOSED and not reconstructible from
   the repo.** The agent hashed the payload (0x450->EOF) and many other ranges;
   NONE reproduce the stored value. So the header hash uses a range/transform
   from the Realtek RTL87xx SDK image tool or the QRing app's hasher. Since SHA
   refresh is REQUIRED to boot, **regenerating a valid hash is the single biggest
   blocker for any custom R09 image.** Need the Realtek 8762E SDK signing tool or
   reverse the hasher.
2. **No hardware-recovery path.** Nosh documents ONLY BLE-OTA recovery
   (recovery.bin via initType 0x01), which REQUIRES the ring to still connect. No
   SWD/JTAG/UART-ROM recovery anywhere. If a bad image kills BLE advertising,
   there is no documented way back. **Before flashing anything non-trivial we
   must independently establish an RTL8762E SWD / ROM-bootloader recovery path.**

## What must be RE-DERIVED on our R09 (do not assume RT02R values)

- Every code offset (raw-accel A103 producer `0x2248`, the A101/A102/A105 NOP
  sites, notify-queue tuning `0x7c60-0x7cba`, conn-param NOP `0x9480`, the
  `0x007ed4` DFU-reassembly danger offset, version strings) is RT02R-3.12-build
  specific. R09 fw `RT09_3.10.22` has a different size/layout/code.
- Image size (RT02R = 137540 B; R09 unknown), and the exact nested-header field
  offsets on R09 (the 0x52 flags / 0x1c4 SHA positions are RT02R-header-specific).
- Whether R09 honours initType 0x04 and enforces the SHA.
- **NEVER patch the R09 analogue of `0x007ed4`** (incoming-DFU-frame reassembly;
  lowering it breaks OTA recovery). Keep 240-byte segmentation.

## Firmware images Nosh ships (RT02R only — NOT usable on R09)

`rt02r-stock-restore.bin`, `rt02r-recovery.bin` (initType 1), `rt02r-low-latency.bin`,
`rt02cr-low-latency.bin` (all 137540 B, full images). They are the RE'er's own
RT02R safety net; wrong hardware/code for R09. **Lesson: our safety net is our
own untouched stock R09 image, hash-pinned before any flash.**

## Pulling our stock R09 image (QRing OTA API) — ACTIONABLE, but HELD

The QRing firmware-lookup API (recovered from the Android app) returns a direct
download URL: base `api2.qcwxkjvip.com/qcwx/` (+ api1 / china mirrors), endpoints
`POST app-update/last-ota`, token `GET token/getToken?key=qcwx_android`; request
body carries `hardwareVersion` (`RT09_V3.1`), `romVersion` (`RT09_3.10.22_260420`),
`mac`, `appId`, `uid`, `country`. Example stock URL shape (plain http):
`http://api2.qcwxkjvip.com/download/ota/RT02R_V3.1/RT02R_3.12.00_251125.bin`.
- This is the **software route to obtain our stock R09 image** = recovery
  baseline + RE target (disassemble for offsets + the SHA scheme).
- **HELD pending the operator's ok:** it is an outward-facing request to a third-party
  (Chinese vendor) API carrying the ring's MAC, done unattended. Reversible (just
  a download) and routine for the vendor, but a new external interaction I did not
  do unattended. Surface as a lean; it is not time-critical (pairs with the build
  session). Treat the http download as untrusted until hash-checked.

## Build-session checklist (no flashing until each is satisfied)

1. Pull + hash-pin the untouched stock R09 image (QRing API above, on the operator's
   go; else off-device dump). Only recovery baseline.
2. Establish an INDEPENDENT hardware-recovery path (RTL8762E SWD / ROM-bootloader
   UART) - the repo gives none; BLE-only recovery fails if advertising dies.
3. Read-only DFU-liveness probe: reuse the frame builder to send ONLY a Start
   (`bc010000ffff`) and confirm an OK reply. NOTE this is a WRITE to the DFU char
   -> with-the operator + ring healthy, not unattended.
4. Map the R09 QRing wrapper on the stock image; LOCATE (don't assume) the
   control-flags byte, inner-length field, SHA field.
5. **Solve the SHA scheme first** - gating unknown; custom image won't boot without it.
6. Disassemble the payload for recon entry points; build the minimal image;
   validate OFFLINE (Nosh's `validate-release.mjs` / `verifyFirmwareBytes` reuse)
   before it ever touches the ring.

Attribution: all format/offset facts above are from Nosh118/colmi-ring-tools
(MIT-ish source licence). Re-clone from GitHub for a durable working copy.
