# Colmi R09 — payload-SHA CRACKED + full custom-image recipe

Date: 2026-09-22. Owner: Agent_b. Tickets: T-3946 + T-3947 (both resolved) under
T-3930. The operator directed the crack. **Flashing REMAINS RESERVED**
(the operator present + explicit go; no hardware-recovery net yet).

## The crack (validated byte-exact on our stock image)

The nested-Realtek-header payload hash at file offset **0x1c4** (32 bytes) is
**plain SHA-256**, but over a **DISCONTIGUOUS** input that skips the ctrl bytes,
the hash field itself, and a reserved gap. Header base `H = 0x50`:

| Seg | File range | Len | Notes |
|----|-----------|-----|-------|
| 1 | `0x5c .. 0x1c4` | 360 | H+12 .. up to the sha field (uuid..end of rsaPubKey) |
| 2 | `0x1e4 .. 0x340` | 348 | H+404, i.e. AFTER the 32B sha field |
| 3 | `0x440 .. EOF` | 16 + payload_len | last 16 header bytes + full payload |

`payload_len` = ctrl_header @ `0x58` (= filesize − 0x450). Validated regenerator:

```python
import hashlib, struct
H = 0x50
payload_len = struct.unpack_from("<I", d, H+8)[0]
seg1 = d[H+12 : H+12+360]
seg2 = d[H+404 : H+404+348]
seg3 = d[H+1008 : H+1008 + 16 + payload_len]
sha = hashlib.sha256(seg1 + seg2 + seg3).digest()   # write to d[0x1c4:0x1e4]
```

Verified on `RT09_3.10.21_251107.bin`: computed == stored
`f91a0a0f78d5ce020727e517a426376c1036ff627db0ddfedce8534b302b8a54` (MATCH).
Why the earlier sweeps failed: they hashed CONTIGUOUS ranges; the real input
excises the sha field (bytes 372-404) and skips header bytes 752-1008.

The image is **UNSIGNED**: `rsaPubKey` is all-zero and the RSA line in the build
script is commented out (`-c sha256` selects the checksum; the `-r rtk_rsa.pem`
variant is disabled). So there is NO signature gate beyond this SHA. The
`crc16` field @0x56 is 0, which is what selects the SHA-256 path over CRC16.

## Full recipe for a bootable custom R09 image

All format/protocol gates are now down. To build + flash a modified image:
1. Modify the application payload (`0x450 .. EOF`).
2. **Regenerate the 0x1c4 SHA** with the function above (the new gate, solved).
3. **Clear the `not_ready` bit**: byte @ `0x52` `0x81 -> 0x01` (flags 0x0981 -> 0x0901).
4. **Rebuild the outer wrapper body-sum** @ `0x0c` = 32-bit little-endian sum of
   bytes `0x50 .. EOF`.
5. **DFU-flash** over service `de5bf728` (write `de5bf72a`, notify `de5bf729`):
   frame magic `0xBC` + cmd + len + CRC16-MODBUS; Init (0x02) with **init type
   `0x04`** + whole-file length/CRC16/byte-sum; 1024-byte chunks in 240-byte BLE
   writes; Start/Init/Data/Check/End. (See the Nosh118 deep-dive note.)

## Provenance / trust

Solved from Realtek's RTL8762 BLE SDK (GitHub mirror `GeFengthe/RTL8762`, ~68MB;
headers marked Realtek-confidential, so a leaked/mirrored SDK). Pedigree is moot:
the scheme reproduces the real stock field byte-for-byte (proof by reproduction).
Source: `src/flash/silent_dfu_flash.c` `slient_dfu_check_sha256()`~L774 /
`silent_check_image_chksum()` L808; `inc/platform/patch_header_check.h`
`T_IMG_HEADER_FORMAT` (image_id 0x2793 = AppPatch, IMG_HEADER_SIZE 1024);
`tool/after_build_common.bat` (`prepend_header.exe -c sha256`). A parallel SDK
agent independently corroborated `DFU_HEADER_SIZE=12` + no-decrypt image read.
Validated script: scratchpad `t3946/validate.py`; SDK clone `t3946/sdk/`.

## Remaining before any flash (all still open)

- **Build the actual recon payload** (the "undersized recon fw" — enumerate +
  dump params). Disassembly of the 0x450+ payload to find entry points is the
  next real work; offsets are RT09-build-specific (do NOT assume RT02R).
- **Hardware-recovery net (SWD / ROM bootloader)** — Nosh118 documents only
  BLE-OTA recovery, which fails if a bad image kills advertising. Stand this up
  BEFORE flashing. Our stock image (`RT09_3.10.21`, one patch behind our ring's
  3.10.22) is the near-baseline; exact 3.10.22 would need an off-device dump.
- **the operator's explicit flash-go** — reserved, brick-risk; prototype on a
  sacrificial R10/R12 first.

## Boot-time-vs-DFU checker (one residual, low-risk)

The validated function is the DFU/silent checker `slient_dfu_check_sha256()`.
The ring's boot-time `check_image_chksum()` implementation is likely in ROM (not
in this SDK tree). Since the build tool WROTE the value this range reproduces,
any checker that accepts stock images must use this same range -> this is the
canonical scheme. Belt-and-suspenders confirmation of a second client-side gate
would need the APK, but Nosh118's DFU RE shows the app sends only whole-file
length/CRC16/byte-sum in Init, not the nested SHA.

## Post-flash: re-assert off-by-default settings (T-4147)

A firmware write (stock OTA or a CFW reflash) resets device settings to their
defaults. Any setting the pipeline depends on that is OFF by default must be
re-asserted after every flash, or it silently stops producing data.

Observed 2026-09-28 (T-4147): after the T-3973 raw-PPG CFW flash, periodic
temperature measurement reverted to OFF (its default), so `r09_full_sync`'s
big-data 0x25 block stopped filling — only app-triggered spot readings landed
(4 rows in 7 days) while every other metric sampled normally.

Post-flash checklist (run once the ring re-pairs, before trusting the pipeline):
1. **Periodic temperature measurement** — re-enable it. The operator toggles it in
   the companion app today; the equivalent is Gadgetbridge's "enable temperature
   measurement" toggle (`notes/2026-09-13-smart-rings-cfw-scope.md`), sent over
   the de5bf728 service.
2. **Any other off-by-default setting the pipeline reads** — audit before each
   flash. As of 2026-09-28 temperature is the only confirmed one; add rows here
   as they are found.
3. **Verify** — within ~24h confirm a fresh 0x25 block appears: new
   `ring_biosignals` rows with `metric='temperature'` dated after the flash, or
   the dashboard's Night-temp panel filling again.

Not yet automated: the flasher (`tools/r09_dfu_flash.py`) sends no setting-write
post-reboot, and the periodic-temperature ENABLE opcode is not RE'd in our tools
(only the 0x25 read/decode path in `r09_metrics.py`). Until it is, this is a
manual runbook step. Wiring an automated re-assert into the flasher is the
follow-on once the enable command is captured (Gadgetbridge is the reference
implementation).
