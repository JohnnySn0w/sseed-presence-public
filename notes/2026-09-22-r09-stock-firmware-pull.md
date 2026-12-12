# Colmi R09 stock firmware — pulled + verified (recovery baseline + RE target)

Date: 2026-09-22. Owner: Agent_b. Ticket: T-3930 under T-3924. The operator approved
the pull. Read-only fetch from the vendor OTA API; nothing flashed.

## What we got

- **File:** `RT09_3.10.21_251107.bin` — 137492 bytes.
- **sha256:** `ac833c69852ccfeae7b4f4ae18b664d26a036f96ecc23e6111f78b88b11c23f2`
- **Location:** the lab VM (`agent_b@203.0.113.198`) `~/firmware/RT09_3.10.21_251107.bin`.
- **Version note:** our ring runs `RT09_3.10.22_260420`, a NEWER factory build
  that is NOT on the OTA channel (the channel's latest for RT09_V3.1 is
  `3.10.21_251107`, uploaded 2026-04-01). So this image is **one patch behind**
  our ring: an exact-hardware RE target and a near recovery-baseline. The EXACT
  3.10.22 image would need an off-device dump (SWD / DFU-read) — a with-the operator
  hardware step.

## Reproducible pull method (QRing OTA API)

The vendor OTA API is `http://api2.qcwxkjvip.com/qcwx/` (plain http; also
api1 / china mirrors). It resolves to an AWS host. Sequence:

1. **Token** (static app key): `GET /qcwx/token/getToken?key=qcwx_android`
   -> `{"data":"<token>","retCode":0}`.
2. **Lookup** the latest OTA: `POST /qcwx/app-update/last-ota` with:
   - header `token: <token>` (MUST be a header; query-param token -> 401
     "Not logged in"; form body -> 415; the token is required for auth).
   - header `Content-Type: application/json`.
   - JSON body: `{"os":1,"hardwareVersion":"RT09_V3.1","romVersion":"<VER>","mac":"00:00:5E:00:53:02"}`
     - `os` MUST be an integer >= 1 (1 = Android). Missing/0 -> retCode 10002
       "Parameter verification failed", field `os`, constraint `Min`.
     - A body with a mistyped field can 400 with an EMPTY message (body-bind
       fail); a well-formed body validates and returns a useful error or data.
   - Trick: our real romVersion `RT09_3.10.22_260420` returns retCode 60001
     "No upgraded version" (it is newer than the channel). Send a **lower**
     `romVersion` (e.g. `RT09_1.0.0_000000`) so the server offers the current
     published image as the "upgrade" -> `data.downloadUrl`.
3. **Download** the `downloadUrl`
   (`http://api2.qcwxkjvip.com/download/ota/RT09_V3.1/RT09_3.10.21_251107.bin`).
   The naive direct-path guess (our romVersion) 404s; the URL must come from
   last-ota. Treat the http download as untrusted until hash-checked.

Recovery-baseline durability: the binary lives on the lab VM, and this method is
reproducible, so it can be re-pulled + hash-checked on demand.

## Structure verification (confirms Nosh118's QRing map applies to R09)

Verified byte-for-byte against `2026-09-22-r09-dfu-ota-nosh118-deepdive.md`:

| Field | Offset | This image | Matches spec? |
|---|---|---|---|
| Wrapper magic | 0x00 | `e5c3bd81` = 0x81BDC3E5 | yes |
| Wrapper-body length | 0x04 | 137412 = filesize − 0x50 | yes |
| Outer body byte-sum | 0x0c | 0xC164F1 | (position matches) |
| Outer fw string | 0x10 | `RT09_3.10.21_251107` | yes |
| Outer hardware-gate string | 0x30 | `RT09_V3.1` (exact HW match) | yes |
| Nested Realtek header | 0x50 | `0c008109` | yes |
| Realtek control flags (`not_ready`) | 0x52 | **0x0981** (== RT02R stock) | yes |
| Inner payload length | 0x58 | 136388 = filesize − 0x450 | yes |

So the QRing container + the nested-Realtek-header layout transfer to R09, and
Nosh118's activation recipe (clear 0x0981->0x0901, refresh payload SHA, rebuild
body-sum, DFU init type 0x04) is the right template — pending the two hard gates
(the undisclosed payload-SHA scheme; no hardware-recovery path).

## Next RE steps (T-3930)

1. Locate on THIS image the exact offsets of: control-flags byte (0x52 here),
   inner-length field, and the payload-SHA field (RT02R had it at 0x1c4 — verify
   on R09) — do not assume RT02R positions.
2. Crack the Realtek payload-SHA scheme (the gating unknown for a bootable
   custom image): the RTL8762E SDK image tool, or reverse the QRing app hasher.
3. Disassemble the payload (0x450+) for the parameter-enumeration entry points
   (the "undersized recon fw" target). Diff against our 3.10.22 once dumped.
4. Stand up an independent hardware-recovery path (SWD / ROM bootloader) BEFORE
   any flash. FLASHING REMAINS RESERVED (the operator present + explicit go).
