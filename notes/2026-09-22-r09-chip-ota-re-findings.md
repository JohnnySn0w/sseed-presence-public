# Colmi R09 — chip ID + OTA/RE findings (research pass)

Date: 2026-09-22 (overnight). Owner: Agent_b. Ticket: T-3930 (FW internals/OTA)
under T-3924. Source: a commissioned multilingual web-research pass (the operator TG
2675). Facts are web-sourced; trust levels noted. This is scoping/research, NOT
a green light to flash — flashing stays RESERVED (the operator present + explicit go).

## Chip

**Realtek RTL8762E family** (community-transcribed marking "RTL8762ESF").
Confidence HIGH for the family, MEDIUM for the exact suffix.
- BLE 5.2 + ARM Cortex-M0+ = RTL8762E (the 8762C is BLE 5.0 / Cortex-M4F, ruled
  out by the R09's BLE 5.2). Sensors: **Vcare VC30F** PPG/HR, **STK8321** accel.
- Our unit's `RT09_3.10.22_260420` / `RT09_V3.1` sits in the same Realtek
  "3.1 firmware family" the RE community documents as RT02R (Nosh118).
- Our enumerated GATT (Nordic-UART QRing + `de5bf728` DFU + Tencent `0xFEE7`)
  confirms this is the **QRing/Realtek SKU** (vs the BlueX RF03 R02 variant, or
  Yucheng/YCBT units). Identify by GATT/DeviceInfo, never by the box model.
- Caveat: "ESF" is not a documented Realtek suffix and no FCC die photo was
  found; the solid claim is "RTL8762E family."

## OTA / DFU — this is the firmware-intercept surface

The DFU rides **our enumerated custom service** `de5bf728-d711-4e47-af26-65e3012a5dc7`
(write `de5bf72a`, notify `de5bf729`). Two nested layers:

**QRing OTA container** (Nosh118, reverse-engineered, RT02R 3.1 = our family):
| Offset | Field |
|---|---|
| 0x0000 | 80-byte wrapper header, magic `0x81BDC3E5` |
| 0x000C | wrapper checksum = LE byte-sum over file 0x50 -> EOF |
| 0x0010 | firmware version string |
| 0x0030 | hardware-gate string (app compatibility check) |
| 0x0050 | nested Realtek image header (`T_IMG_HEADER_FORMAT`) |
| 0x0450 | application payload |

**DFU transport frame:** magic `0xbc` + command + 2B payload-len (LE) + 2B
**CRC16-MODBUS** (init 0xffff, reflected poly 0xa001) + payload; sliced into
240-byte BLE writes. Commands: `0x01` start, `0x02` init-metadata (9B: type
`0x04` + 4B fw length + 2B CRC + 2B checksum), `0x03` send-chunk (2B index +
<=1024B), `0x04` verify, `0x05` finalize.

**Realtek Bee OTA (generic 8762C/D/E):** 1KB image header; `payload_length`
excludes header; check field 0=CRC / 1=SHA256; `image_id` (SCCD/OCCD/FactoryCode
are NOT OTA-updatable); **dual-bank flash** `OEM Config | OTA Bank0 | OTA Bank1 |
FTL | OTA TMP | APP`.

### Undersized "recon firmware" (the operator's idea) — FEASIBLE, fails-safe

- Validation is **internal consistency** (declared length + CRC16 + nested
  SHA-256 must match the actual bytes), NOT a fixed size, so a deliberately small
  image passes if its declared metadata matches.
- To boot a custom/undersized image (Nosh118): refresh the nested Realtek payload
  **SHA-256**, clear the **`not_ready` control bit** (flags `0x0981`->`0x0901`),
  rebuild the 80-byte wrapper checksum over 0x50->EOF, and use DFU init **type
  `0x04`** to bypass the hardware-gate string. A refreshed-SHA-but-`not_ready`
  image "transfers but does not boot" = fails safe.
- **Dual-bank is the brick insurance:** a bad image lands in the inactive bank
  and only activates on validation pass; failure leaves the old bank running.
  Preserve the DFU service in any custom build so re-flash is always possible.
- Risk flags: avoid file offset `0x007ed4` (harms later OTA recovery); newer
  BlueX RY02 3.0 firmware rejects modified images via an unidentified boot-time
  check (atc1441 #43) - vendors are tightening validation, so prototype on a
  SACRIFICIAL ring, not our R09.

## Raw PPG (the "golden egg")

- **Not exposed by stock firmware.** The real-time channel (cmd `0x69`, kinds
  1-10; stop `0x6a`) returns processed HR/SpO2 only. Raw streaming that exists
  today is **accelerometer** (Nosh118 `A103` path, ~25 Hz) via NOPing send sites,
  not PPG.
- Raw PPG needs a **custom-fw patch of the PPG producer** (analogous to atc1441's
  R02 `FasterRawValuesMOD`, re-derived for the Realtek 3.1 VC30F pipeline). No
  published raw-PPG stream for the Realtek RT##/R09 family yet = greenfield.

## Reusable resources

- **Nosh118/colmi-ring-tools** (github) - SAME family (RT02R/RT02CR 3.1): firmware
  images (`rt02r-stock-restore.bin`, `-recovery.bin`, `-low-latency.bin`), DFU
  protocol, OTA discovery, byte-level patch offsets. The single most reusable
  resource; read its `docs/` in full.
- **tahnok/colmi_r02_client** (github) - canonical client/protocol our stack
  subclasses. notes.tahnok.ca = raw RE notebook.
- **atc1441/ATC_RF03_Ring** (github) - BlueX RF03 variant: SWD-pad method, unsigned
  OTA on older units, `FasterRawValuesMOD`. Concepts transfer, binaries do NOT
  (different silicon).
- **Gadgetbridge** (Codeberg Freeyourgadget) - R02/R03/R06 "same hardware"; R11/R12
  issues.
- **PulseLoop** (foureight84/PulseLoopAndroid, sakshambhutani PulseLoopiOS) -
  R09-active project.
- **RTL8762C OTA User Manual** (usermanual.wiki, EN + CN) - authoritative Bee OTA
  image-format spec. **cyber-murmel/rtl8762c-gcc-examples** - GCC build toolchain
  (re-target linker/mem map for 8762E). **wuwbobo2021/rtltool** - UART ROM
  bootloader tool (physical dump/recovery fallback).
- Same-chip hardware to prototype on: **Colmi R10/R12** (RTL8762E "ESF" variant,
  dual red+green PPG + skin temp). R11 is different (AB2026). Whitelabel siblings:
  boAt ring (India), Blaupunkt, KSIX, iGET, Kogan, EVOLVEO, SEEKEN, MERLIN.

## Top leads to pursue next

1. Clone Nosh118/colmi-ring-tools; read `docs/` (protocol/flashing/findings) in
   full - exact-family OTA/DFU + patch offsets.
2. Pull the RTL8762C OTA User Manual + RTL87x2x Quick Start for the exact nested
   `T_IMG_HEADER_FORMAT` byte layout + dual-bank commit logic (to hand-build a
   valid undersized header). Confirm 8762E flash/RAM map (differs from 8762C).
3. Stand up cyber-murmel/rtl8762c-gcc-examples, re-target for 8762E - route to a
   compiled recon-APP image.
4. Locate R09 SWD pads / UART ROM bootloader (rtltool) as a physical dump +
   recovery fallback before any OTA write.
5. Acquire a sacrificial R10/R12 to prototype the undersized-image OTA and the
   raw-PPG producer patch before touching our R09.

Trust: Nosh118 / tahnok / atc1441 / Gadgetbridge / PulseLoop = primary RE (high).
Merchant spec pages = moderate (agree across three, "ESF" unverified vs die
photo). Generic Realtek OTA spec is documented for 8762C; 8762E shares the Bee
architecture but confirm exact field sizes against the 8762E SDK before relying
on a hand-built header.
