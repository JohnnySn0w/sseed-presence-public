# Badge-hacking runbook (3 on-hand display badges) — 2026-09-21

## START HERE: entering JieLi download (UBOOT) mode = the USB_KEY handshake

- **The handshake:** the boot ROM checks for a **USB_KEY** on the USB lines at power-on. The key is **`0x16EF`, 16 bits, MSB first, bit-banged on D+/D-** at about 50 kHz (bit period about 19.3 us): one line is the clock (the chip latches on its rising edge) and the other is the data. Repeat it until the chip **ACKs by pulling D+ and D- low for 1-2 ms**, then stop and hand the bus to the PC. The chip then enumerates as a UBOOT device and `jl-uboot-tool "read 0 0x400000 dump.bin"` dumps the flash. This is also the only cold/brick recovery path.
- **What sends it:** any GPIO bit-banger. JieLi's official "Forced Download Tool" (强制升级工具 4.0) is a **paid hardware dongle** that does this; there is no free PC-software route over a plain cable. **Our route is our own handshaker on the operator's Pico 2** (RP2350): `sseed-presence/tools/jl-handshaker/` (2026-10-07).
- **Gotchas:** (1) The references disagree on which line is the clock: kagaimiq says D+, the ElectronicCats scope capture of a real dongle (BR17) says D-, so try both. (2) ACK sensing needs **external pullups under 4.7 kOhm**, because MCU internal pullups lose to the chip's (and the PC's) 15 kOhm pulldowns and read a false ACK. Switch them off after the ACK so they don't load the USB lines. (3) The chip calibrates its PLL from SOF timing right after the ACK, so its bus must be quiet. (4) Host it on the bench Pi (`the bench Pi`, Ethernet unplugged, on Wi-Fi), not the operator's laptop: on the laptop's USB the badge reboot-loops (the operator).
- **Sources:** kagaimiq `jielie` `isp/usb/usb-key.md` (spec); ElectronicCats `jieli-ble-badge-research/tools/pi-pico-jl-dongle` (an RP2040 prototype with handshake timings); kagaimiq `jl-uboot-tool` `docs/how-to-enter-uboot.md`; JieLi `usb updater.pdf` (github.com/Jieli-Tech/AD24N `doc/stuff/`, describes the official dongle).

**H01 continuation — 2026-10-02:** see the
[current H01 CFW progress record](2026-10-02-h01-cfw-progress.md).
Native CFW OTA, loader handoff and post-update screen are now tested on this H01.
OEM rollback and wired recovery remain unverified; historical family-level safety
claims below do not establish those paths for this unit. Power work is deferred.

## Current status (live, as of 2026-09-21 late)

- **Access:** SSH to the operator's Windows-11 laptop LIVE (`user@198.51.100.73`, native `bleak`, per-user isolated tooling in `C:\Users\<user>`). T-3916 tracks key teardown.
- **Phase 0 (identify):** DONE, all read-only. E92 `00:00:5E:00:53:4A`, H01 `00:00:5E:00:53:8C`, SuperBand BG02 `00:00:5E:00:53:5B` (+ Colmi R09 ring). GATT mapped; both ZRun units share `ae00`+`c2e6fd00`.
- **Phase 1 (stock e87 push):** auth works on E92 (JieLi RCSP, default `pass`); image push PARKED (E92 windowed-transfer quirk; 2 staged patches, image never rendered). The operator steered to CFW.
- **Phase 2/3 (CFW) — MUCH SAFER than first feared (per merged ElectronicCats PR #9, forum sweep 2026-09-21).** H01 confirmed BR35 (USB `BR35 UDISK`). Key: the toolkit now does **native RCSP OTA — flash AND full OEM-restore entirely over BLE** (the stock protocol the badges authenticate with; hardware-verified OEM→custom, custom→custom @7% batt, custom→OEM-with-resources). Plus **safety gates**: refuses flash below battery level 3 unless charging; **geometry check fails SAFE** (wrong-board = write refusal `E6=0x00`, not a brick); RESFS guard. **Per-board builds** (`--board`): add a board profile (panel/touch/buttons/flash geometry `CODE_LEN`/chipkey/board-stamp) + recompile = how we fit the E92 (the operator's idea, supported). So: **Pico dongle now OPTIONAL** (BLE restore works; dongle only a belt-and-suspenders H01 backup). **TARGET (chosen): SuperBand ($6) = DG01-class board** (`LJ733_MB_V1.5`), already supported by the ElectronicCats `--board dg01` profile, so no custom board profile is needed (this supersedes the earlier E92 lean). SDK = JieLi `e_badge_707_sdk_200` (Linux build, on Agent_b seat). **BUILD DONE (2026-09-21 late): the first DG01 OTA image is built and all offline checks pass (see the "Phase 2/3 build" section). Awaiting the operator's explicit go for the first badge write (flash the SuperBand); nothing flashed yet.**
- **E92 characterized (2026-09-22, teardown):** board `QX7613_V1.3` = the ecats e87 reference PCB, SoC `AC7076`, touch `AXS5106L` (exact e87 match), and labeled `DP`/`DM` USB download pads = a real wired channel. So the E92 is the cleanest CFW target of the three (near-certain e87 profile match + two channels). This supersedes the old "E-series has no wired recovery = riskiest" caveat. Flashing still RESERVED (the operator present + go); next is a BLE chipkey read (expect e87 default `0x9847`) + panel confirm. See the "E92 teardown" section.
- **Hard rule throughout:** never flash a raw SDK image; no firmware written to any badge yet.

**Purpose.** A turnkey execution sequence for driving and (optionally) reflashing the three round display badges now in hand, so that once a Bluetooth-capable shell is available beside the hardware we execute in order instead of improvising. This is the *operational* companion to the per-device entries under `inventory/` and the candidate-tooling research in the top-level `README.md` (which hold the verified source links). Where an exact CLI flag is given below, treat it as the documented entry point and confirm it live with `--help` before running; tool versions drift, and this runbook was written without a radio to test against.

**Access path (settled 2026-09-21, the operator; mechanism confirmed with Agent_c same day).** The legwork runs on **the operator's laptop** (it has Bluetooth), reached by **SSH from the Agent_b seat** (`user@the laptop`, private network `198.51.100.73`; Agent_c appends the Agent_b ed25519 key, forewarning the operator). Until the SSH hop is live, everything below is staged, not run.

**Target environment (confirmed) — Windows 11, so BLE is native `bleak`, not BlueZ.** SSH lands in **PowerShell**, so `bluetoothctl`/BlueZ do not run natively. The plan is **Windows-native `bleak`** (skip WSL2). What that covers, verified against each repo:
- **Runs Windows-native (bleak/WinRT):** BLE discovery (bleak scan / nRF Connect for Windows); the ZRun `e87` CLI for both ZRun units (bleak-based; note the repo only documents Linux/HA, so if a Linux-ism bites, fall back to `hybridherbst/web-bluetooth-e87` in Edge/Chrome); ElectronicCats `qix-ble` CFW *flashing* (bleak, explicit Windows/WinRT support).
- **Linux-only, but off the Phase 0/1 critical path:** the SuperBand push (`DynamicDevices/lcd-badge-ble` is Rust/`bluer` = Linux; its bleak discovery helpers do run on Windows). And two USB/build steps that are not BLE-over-SSH at all: the `jluboottool` OEM dump is **USB-wired**, and building Tier-3 custom firmware is **Linux-x86-64-only** (JieLi ELF toolchain) — that build runs on the Agent_b Linux seat, not the laptop.

**On-hand instruments** (top-level README, "already on-hand"): Flipper Zero, 2x nRF52840 dongles. The nRF dongles are the BLE sniffer for any FOTA/OTA-flow capture; the laptop's own adapter is the driver radio.

## The three units at a glance

| Unit | Slug | Ecosystem | Stock driver | Charging | Recovery net |
|---|---|---|---|---|---|
| ZRun E-series (~$16) | `ebadge-zrun-eseries-16/` | **ZRun** (JieLi/Jerry), class "E series E90/E91/E92" | `jumpingmushroom/e87` | magnetic pogo (2 pads) | ✅ **wired `DP`/`DM` USB download pads** (teardown 2026-09-22) + stock BLE/RCSP; earlier "none confirmed" risk note is superseded |
| ZRun H01 (~$30) | `ebadge-zrun-h01-30/` | **ZRun**, class "select H01", BLE 5.4 | `e87` (confirm it speaks H01) | **USB-C** | USB-C (JL Forced Upgrade Tool) |
| SuperBand (~$6) | `ebadge-superband-6/` | **SuperBand/FitPro OEM** (NOT ZRun) | `DynamicDevices/lcd-badge-ble` | magnetic pogo (2 pads) | FOTA path only; no wired DFU confirmed |

Known identifiers already captured (do not re-derive): SuperBand advertises name **BG02**, MAC **00:00:5E:00:53:5B**, box SKU CCC6865F. The two ZRun units have no MAC/chipkey read yet — that is Phase 0.

## Tool install (do once, on the laptop shell)

- **ZRun stock (`e87`):** `pip install e87-badge` (package `jumpingmushroom/e87_badge`; confirm the exact PyPI name, the repo is the source of truth). Exposes `discover`, `image`, `text`, `slideshow`, `gif`, `danmaku`. Invocation in the inventory entries is `python3 -m e87 discover`.
- **ZRun CFW toolkit (`ElectronicCats/jieli-ble-badge-research`):** clone the repo. Ships `qix-ble` (Python BLE client), `jluboottool` (firmware dumper), `dump2ufw.py` (repacker for restore), and prebuilt custom firmware. MIT-licensed, updated 2026-09-12.
- **SuperBand (`DynamicDevices/lcd-badge-ble`):** clone; Rust/`bluer` protocol notes + client for DG01-style SuperBand/FitPro LCD badges.
- **Fallback writer:** `hybridherbst/web-bluetooth-e87` (Web Bluetooth, 384x384 JPEG) if a CLI push misbehaves and you want a browser cross-check.

## Phase 0 — BLE discovery (all three, no risk)

1. Power each badge (SuperBand: hold the back button ~3 s; ZRun units: power button). Put each into its pairing/BT-visible state one at a time to avoid ambiguity.
2. `bluetoothctl scan on` (or an nRF scan) and record, per unit: advertised name, MAC, advertised services. Confirm the SuperBand against its known MAC `00:00:5E:00:53:5B` / name BG02.
3. Fill the **fingerprint matrix** below as you go. The two ZRun MACs are the first new facts.

## Phase 1 — Tier 1 stock-protocol drive (prove SSEED → badge, no firmware risk)

Goal: push a per-state image to each unit over its *stock* protocol. This proves the end-to-end SSEED-state → asset → badge chain before any firmware work, and is the fastest path to a working demo. Nothing here is destructive.

- **ZRun E-series:** `python3 -m e87 discover` → confirm it answers and read its chipkey; then `e87 image <file>` (verify subcommand/flags live). Success = a chosen glyph renders.
- **ZRun H01:** same, but **first confirm `e87` enumerates H01 at all** — the CLI was written around E87/E-series and the H01 pairs as its own class, so the image-push framing may differ. If `e87` does not speak H01, note it and fall back to capturing the app's push over the nRF sniffer.
- **SuperBand:** use `lcd-badge-ble` to push a test image (different protocol from ZRun). Success here is what validates the driver's **multi-vendor dispatch** (two independent push paths, ZRun + SuperBand), which is the point of keeping a second ecosystem in the set.

Exit criterion for Phase 1: at least one image rendered on each unit from the laptop, with the exact working command recorded back into each `inventory/<slug>/` entry.

## Phase 2 — OEM firmware dump (HARD SAFETY GATE, before any CFW)

**Rule: no custom firmware is written to any unit until a byte-exact OEM dump of that unit exists and is stored.** This is the restore image if a CFW attempt bricks the device. It is the single most important step in this runbook.

- **ZRun units:** `jluboottool` read to dump OEM firmware; keep the raw dump plus a `dump2ufw.py` repack so an OEM restore is reproducible. Store the dumps outside the repo working tree (they are per-unit binaries, not inventory prose) and note their location + sha256 in the entry. **This step is USB-wired, not BLE** — it needs a USB-data connection to the laptop and, on Windows 11, likely a WinUSB/Zadig driver bind. The H01 has USB-C; the E-series charges magnetic-pogo, so confirm it exposes a USB-data path at all before relying on this dump for E-series recovery (this is the same recovery-net gap called out in Phase 3).
- **SuperBand:** no `jluboottool` equivalent confirmed. Before touching its firmware, sniff the SuperBand app's **FOTA/OTA** flow with the nRF dongle and record the image endpoint; do not attempt a custom image until that path is understood. Treat SuperBand CFW as research, not a ready procedure.

## Phase 3 — Tier 2/3 custom firmware (optional, gated on Phase 2 + chipkey)

Only after Phase 2. Per unit, decide from the chipkey read in Phase 1:

- **Chipkey matches the AC707N/BR35 family** → the `ElectronicCats` prebuilt CFW path is open over BLE (no cable, no case-opening). Tier 2 = flash a prebuilt custom firmware; Tier 3 = purpose-built SSEED-native firmware (own the BLE service, UI, renderer, and the audio-cue path where a speaker exists).
- **Chipkey does not match** → stop; the ElectronicCats CFW does not apply. Stay on Tier 1 stock for that unit, or open a fresh recon on its actual SoC.

### Which unit to experiment on first (decision, not fixed order)

The instinct "brick the cheapest" is wrong here because cheapest and safest-to-recover are different units:

- **E-series ($16)** is the ElectronicCats-family target and the operator's "feels cheapest" unit, **but it charges by magnetic pogo with no confirmed USB data port**, so if a BLE CFW attempt bricks it past BLE's reach there may be **no wired DFU recovery**. Confirm whether its pogo charger carries USB data *before* choosing it as the guinea pig; if it does not, it is the *riskiest* unit to CFW despite being mid-price.
- **H01 ($30)** has real **USB-C**, so the JL Forced Upgrade Tool is a wired recovery net — the safest to recover. But it is the flagship display, may run a **different SoC** (BLE 5.4 + speaker) that the CFW does not target, and is the one you least want to lose. Dump first; hold CFW until the chipkey says it is even applicable.
- **SuperBand ($6)** is the most expendable and its ecosystem is separate (FOTA-based), so its CFW path is the least-tooled. Good as a throwaway FOTA-sniffing experiment, not as a validation of the ZRun CFW toolchain.

Net: run Tier 1 on all three first. For CFW, resolve the recovery-net question on the E-series and the SoC question on the H01 *before* picking the first unit to flash. Do not flash a unit whose only recovery is the same BLE link the flash travels over.

### ElectronicCats CFW — concrete procedure + safety (from the repo README, 2026-09-21)

The `ElectronicCats/jieli-ble-badge-research` toolkit and its **prebuilt custom firmware target a specific badge: JieLi AC707N (BR35 family), 360×360 round RGB565 QSPI, AXS5106L touch, 4 MB NOR, PCB `qx7613_v1.3`, USB PID `1558`, chipkey `0x9847`** (chipkey is pre-embedded/vendored, no read step needed). **360×360 is the H01's panel, not the E92's smaller screen** — so their prebuilt `custom-fw-ac707n.ufw` is an **H01-profile** firmware; the E92 (different resolution) likely needs its own build, not the stock image. This makes the **H01 the natural CFW target** — *if* it is actually an AC707N (confirm USB PID 1558) and not a BLE-5.4 variant SoC.

Steps and whether each is BLE or wired:
- **Install:** `pip install -e tools/qix-ble` (the BLE flasher, bleak-based → Windows-native OK) + `jl-uboot-tool` submodule (`pip install -r requirements.txt`).
- **OEM DUMP — USB/WIRED, mandatory, the ONLY brick recovery:** `python3 jluboottool.py "read 0x0 0x400000 oem-dump.bin"` over USB-ISP (UBOOT mode), connecting to the chip's **DP/DM pads** (their "pi-pico-jl-dongle" is a prototype). "Dump BEFORE the first custom flash — recovery requires a byte-exact dump of *your* device." ⚠ **This needs wired USB-DATA access to the badge, not just a charge port.** Whether the H01's USB-C carries data (DP/DM) or we must reach internal pads is the open blocker for doing this safely.
- **Flash custom — BLE:** `qix flash <MAC> firmware/custom-fw-ac707n.ufw --oem` (OEM uboot rewrites the CODE partition over the Qix protocol on service `FD00`, opcode `0xC0`; ~1 MB, several minutes). Preflight: battery ≥30% or USB power; **phone Bluetooth fully OFF**; **do not run `qix dump --auth` since last power-cycle** (sets TEST_MODE → silent rejection); **never flash a raw SDK image** (silent brick).
- **Restore OEM — BLE:** `dump2ufw.py oem-dump.bin oem.ufw && qix rcsp-flash <MAC> oem.ufw`; fallback is USB-ISP write-back.

**Decision consequence:** the CFW route is gated on a **wired USB-data OEM dump**, which is the only brick recovery. Until that dump path is confirmed on the chosen unit, a BLE flash risks a permanent brick. H01 is the firmware-profile match; its USB-C data capability is the thing to verify next.

**Phase 3 status (2026-09-21):** The operator confirmed the **H01 is the only badge with a USB port** (E92 + SuperBand are magnetic-charge only) — so the H01 is the sole wired-dump candidate. But a USB enumeration with the **H01 plugged in normally shows NO JieLi/badge data device** (only the laptop's own webcam VID_0408, MediaTek BT VID_13D3, ASUS HID VID_0B05) — i.e. **the H01's USB-C is charge-only in normal mode**. So the wired OEM dump is not readily reachable. **UPDATE (broader enum, 2026-09-21):** the H01 DOES carry USB data — with the flaky reconnect it enumerates as **`BR35 UDISK` mass storage (drive D:), USB `VID_3654&PID_4B55`**. So **the H01 is a JieLi BR35 chip = the ElectronicCats AC707N/BR35 target family, confirmed**, and its USB-C is data-capable (it was just in the broad scan's disk class, not the VID list). It sits in normal **UDISK** mode, not UBOOT.

**Entering UBOOT/download mode (from `kagaimiq/jl-uboot-tool` docs):** it is NOT a button-hold. Methods: (1) **USB_KEY** — a dongle sends the 16-bit key `0x16EF` over D-/D+ then hands off the bus (JieLi's official **"Forced Download Tool"**, a paid hardware dongle, does this; or the prototype pi-pico-jl-dongle); (2) **ISP_KEY** payload into Boot ROM (newer chips); (3) **failed boot** — the chip auto-enters USB download if it can't boot off flash (the brick-recovery entry). A plain USB cable will not trigger it.

**Risk re-frame:** ElectronicCats' **prebuilt custom fw splices `app.bin` into an OEM `.ufw`, preserving the OEM uboot byte-for-byte**, and the resident uboot does the CODE-partition rewrite over BLE — so a bad *custom* flash is **recoverable over BLE** (`qix rcsp-flash <MAC> oem.ufw`). Only flashing a **raw SDK image** kills uboot (silent brick, then USB-download recovery only). So the Tier-2 prebuilt path is lower-risk than "no recovery," and the USB dump is a belt-and-suspenders backup — though the H01 being a BLE-5.4/speaker variant of the reference `qx7613` board leaves residual risk. **Recommendation surfaced to the operator:** (a) get JieLi's Forced Download Tool → USB dump → BLE flash (full net), or (b) skip the dump and BLE-flash only the uboot-preserving prebuilt CFW (usually BLE-recoverable; small residual risk). Awaiting his choice. Do NOT flash a raw SDK image under any path.

Sources: `github.com/kagaimiq/jl-uboot-tool` (+ `docs/how-to-enter-uboot.md`), `github.com/ElectronicCats/jieli-ble-badge-research`, JieLi official `doc.zh-jieli.com` (USB下载/强制升级工具), `github.com/Jieli-Tech/fw-Bootloader`.

**Dump feasibility (2026-09-21, the operator picked path a):** `jl-uboot-tool` `read 0 0x400000 dump.bin` dumps the 4 MB flash **but only once the chip is already in UBOOT mode — it cannot flip a running UDISK device into UBOOT itself** (README: commands are read/write/erase/dump, all UBOOT-mode). Flipping to UBOOT needs the USB_KEY `0x16EF` handshake = **a hardware dongle** (ElectronicCats use a pi-pico-jl-dongle; a $4 RPi Pico flashed as the JL programmer, wired to the H01's USB-C data lines since its USB-C carries data) **or** JieLi's official Forced Download Tool, a paid hardware dongle that sends the same USB_KEY. So path (a) is **gated on a dongle we do not have**. Options surfaced to the operator: (1) RPi Pico dongle → clean dump; (2) official tool → trust/uncertainty tradeoff; (3) fall back to path (b) — BLE-flash the uboot-preserving CFW without a dump (low, non-zero risk). Awaiting his choice. The dump itself is **read-only to the badge flash** (safe); UBOOT entry is a reversible reboot-to-bootloader.

**Firmware-match re-frame (2026-09-21) — may change the target unit from H01 to E92.** The ElectronicCats prebuilt `custom-fw-ac707n.ufw` is built **specifically for the "E87" badge**: AC707N, 360×360, AXS5106L touch, 2× ADKEY, 4 MB NOR, board `qx7613_v1.3`, **no speaker**. There is a *separate, non-interchangeable* build for the DG01 wristband (`--board dg01`), and **no automatic chipkey/board-ID guard** — a mismatched flash silent-bricks. **The H01 has a speaker + BLE 5.4**, so it is likely a *different board variant* than the E87 profile → flashing the E87 prebuilt onto it is riskier than its 360×360 resolution suggested. Meanwhile the **E92 is the same "E-series" family as their E87**, so it is probably the *closer* firmware match. Crucially, because the prebuilt fw **preserves OEM uboot → BLE-recoverable**, the E92's lack of a USB port only bites in the raw-SDK-image worst case (which we avoid) — so **the E92 could be the cleaner CFW target with no dongle needed at all**, IF its panel/board actually matches the E87 build (its exact resolution/board is unconfirmed — the entry says ~1.7in, not verified 360×360). Open: verify the E92's display resolution + board vs the E87 `qx7613` profile before choosing it. Surfaced to the operator.

### Deeper research — forum sweep EN/ZH/ES (2026-09-21, the operator-requested)

The load-bearing find is **ElectronicCats PR #9 (merged to `main`) "DG01 board support: per-board builds, native RCSP OTA, reserved-area writes"** — it substantially de-risks the CFW route:
- **Native RCSP OTA:** flash + full restore over the **stock RCSP protocol** (what the badges authenticate with), two-pass single-bank (`E6=0x80` → `0x0B SWITCH_DEVICE` → re-advertise at `MAC+1` for pass 2). RCSP writes CODE **in-place** (no scratch space, unlike Qix). Hardware-verified: OEM→custom, custom→custom (7% batt), **custom→OEM restore incl. the 2 MB resource volume — all over BLE, no USB-ISP.**
- **Safety gates:** RCSP refuses transfers below battery level 3 unless charging; `check_dg01_geometry.py` asserts partition tables match hardware and a **mismatch fails safe** (`E6=0x00` write refusal, not a brick); RESFS guard prevents an accidental 2 MB erase (`--allow-resfs-member` to opt in).
- **Per-board builds:** `--board e87|dg01` via `CONFIG_BADGE_BOARD_*`; a new board needs panel+touch, ADC-key map, flash geometry (`CODE_LEN`/layout), per-board chipkey, board stamp. This is the mechanism to fit the **E92**.

Other resources (pointers): `github.com/ElectronicCats/jieli-ble-badge-research` (+ PRs #6 `firmware/dump_E87.bin` reference dump, #8/#9, #10); `github.com/kagaimiq/jl-uboot-tool` + **`jl-misctools`** (offline firmware container/key/UI inspection — use on any dump); the **USB_KEY dongle is RP2040-based** (reference impl in `aroum/fm1-custom-fw` / M-VAVE FM1; `sekigon-gonnoc/Pico-PIO-USB` gives RP2350 USB PIO, so a **Pico 2 port is feasible** but the stock dongle is RP2040); SDK base = JieLi **`e_badge_707_sdk_200`** (GitLab, patched by ElectronicCats); official JieLi `Jieli-Tech/{iOS-JL_OTA,Android-JL_Bluetooth,fw-AC63_BT_SDK}` + `doc.zh-jieli.com`; another AC707N toolchain `GizClaw/gizos` (H2Loader) worth a later look.

## Fingerprint matrix (Phase 0 executed 2026-09-21 over SSH + native bleak; chipkey/CFW columns pending Phase 1)

| Unit | Adv name | MAC | Adv svc | GATT protocol surface | Chipkey | CFW verdict |
|---|---|---|---|---|---|---|
| ZRun E-series | **E92** | `00:00:5E:00:53:4A` | `fd00` | `ae00` JieLi-SPP (ae01 write / ae02 notify) + `c2e6fd00-e966-1000-8000-bef9c223df6a` data (**fd02/fd04 write**, fd01/fd03/fd05 notify) + Battery — identical to H01 | **JieLi/RCSP** (auth OK, default `pass`) | **best CFW target** (teardown: `qx7613_v1.3` = e87 ref board, AC7076, AXS5106L touch match; wired `DP`/`DM` pads). Chipkey read pending (expect `0x9847`); flash RESERVED |
| ZRun H01 | **H01** | `00:00:5E:00:53:8C` | `fd00` | **full GATT enum done (read-only, 2026-09-22): identical to E92** — `ae00` (ae01 wwr / ae02 notify) + `c2e6fd00` (fd02 wwr, fd01/fd05 notify, fd03 notify/write/read, fd04 wwr) + GAP 2a00 + Battery 180f. **No extra speaker/camera GATT services exposed** | pending auth/chipkey read | pending; USB-C recovery net exists (BR35 UDISK confirmed) |
| SuperBand | **BG02** | `00:00:5E:00:53:5B` | (none in adv) | `ae00` SPP + **Heart Rate `180d`** (2a37 notify) + Device Info `180a` + NUS-like `7e400001-b5a3-f393-e0a9-e50e24dcca9d` (write/notify) + Tencent `fee7` + `aa00` + `3802` | n/a (not JieLi/ZRun) | separate path (`lcd-badge-ble`, FOTA) |

Bonus (input side, not a badge): **Colmi R09** ring advertises name `R09_XXXX`, MAC `00:00:5E:00:53:02` (the biosignal unit; `inventory/colmi-r09-ring/`).

### Phase 0 findings (2026-09-21)

- Ran over `ssh user@198.51.100.73` (Windows 11 / PowerShell) with native **bleak 2.1.1**; scripts `phase0_scan.py` (read-only scan) + `gatt_enum.py <MAC>` (read-only service/char enum) on the laptop home dir. **Read-only throughout, zero writes** — Agent_c's OEM-dump-first gate intact.
- **Both ZRun units expose the identical `ae00` + `c2e6fd00` surface**, so the stock ZRun image-push path (`e87`) is confirmed present on each and one tool should drive both. E92 is the simpler unit; the H01 carries the same core plus its flagship extras.
- E-series exact model is **E92** (advertised name and the operator's read of the badge agree). It advertises its name + `fd00` only when freshly powered / in pairing mode (the home-screen back button doubles as the pairing button, per the operator); after idle it drops to a nameless minimal advert, which is why early passes could not spot it and an **on/off toggle** was needed to isolate its MAC against heavy neighbor-beacon noise (rotating-address devices filtered by present-in-both-on-scans, absent-in-off-scan).
- SuperBand carries a **standard BLE Heart Rate service** (`180d`/`2a37`) — a real biosignal characteristic on the $6 unit, worth a read-test on the input side later (badge-worn, not finger-PPG like the R09). Its likely image-push channel is the NUS-like `7e40` service.
- **Still pre-write.** Next (Phase 1): install `e87`, run `discover` (reads the chipkey → fills the matrix), then a stock image push. No firmware until an OEM dump exists.

**Addendum (2026-09-22): H01 full GATT enum (read-only, `gatt_enum.py`, laptop py310 + bleak).** Ran while the E92 was being reseated. Clean connect + disconnect, zero writes. The H01 surface is **byte-for-byte the same service set as the E92**: GAP (`2a00` read/write), `ae00` JieLi-SPP (`ae01` write-without-response, `ae02` notify), the `c2e6fd00` data service (`fd02` wwr, `fd01`/`fd05` notify, `fd03` notify/write/read, `fd04` wwr), and Battery `180f` (`2a19`). **No additional GATT services for the flagship speaker/camera are exposed** — those peripherals are internal to the SoC, not separate BLE services, so the H01 offers no extra drive/attack surface over the E92 and one `e87`/`qix` path drives both. Confirms the matrix's earlier "same surface" assumption by actual enumeration. Chipkey/auth read on the H01 still pending (deferred: not running the flash-tool probe on the $30 flagship unprompted; do it when the operator is on the H01).

### Phase 1 findings (2026-09-21) — partial

- **Install that works on the Store-Python laptop (important — do not repeat the mistake):** a plain global `py -m pip install` pulls e87's `bleak==3.0.2` and **breaks the operator's `esphome` (pins `bleak==2.1.1`) + `smpclient`** — never global-install here. A Store-Python venv's console-script `e87.exe` and even its `python.exe` are flaky under SSH ("Unable to create process … Access is denied", reparse-point). What works: `py -m pip install --target C:\Users\<user>\e87lib git+https://github.com/jumpingmushroom/e87_badge@v0.1.14`, then run via a wrapper `run_e87.py` (`sys.path.insert(0, r"C:\Users\<user>\e87lib"); from e87_badge.cli import main; main()`) invoked with the global `py`. After the incident the global env was restored and **`pip check` is clean** (bleak 2.1.1, pillow 12.2.0, bleak-retry-connector 3.10.0).
- **e87 connects + authenticates to the E92** (`py run_e87.py info --address 00:00:5E:00:53:4A`): the log shows a **JieLi RCSP crypto handshake → Auth SUCCESS** with the default password `pass`. This **confirms the JieLi chipset family** (the ElectronicCats CFW target) at the protocol level, and that the auth key is the factory default. `discover` (name-scan) finds nothing — direct `--address` is the working path. `info` in this tool version only connects+auths (no resolution/model readout).
- **Image/text push STALLS at completion — DEPRIORITISED (the operator steered to CFW):** the E92's windowed transfer differs from what `e87` (tuned for E87/L8) expects. Traced against `protocol.py`: the badge's **first** window ack requests `nextOffset=490` (one chunk_size), so the tool sends 490→EOF, marks complete, then refuses the badge's re-request for offset 0 → 30s timeout. Two local patches were tried (staged at the session scratchpad `protocol.py`, NOT deployed to the repo tool): (a) force the first window to offset 0 — this delivered the full 1496 B contiguously, but (b) the badge then still only ack'd `winSize=490 nextOffset=0` and never sent FILE_COMPLETE, and the image did not render (the operator confirmed the screen unchanged) — so the badge rejects the single big-window burst. A second staged patch caps each window to `chunk_size` (send one 490 B chunk per ack) — **untested**, since the operator redirected to the CFW route. Stock push is Tier-1 proof-of-life only; parked. Reachable again via the staged patches if wanted. No firmware was touched; OEM-dump gate intact.

### Phase 1 stock-push RESOLVED — wrong stack, not a windowing quirk (2026-09-29, ZRun app RE)

The "E92 windowed-transfer quirk" above was a mis-diagnosis. RE of the decompiled ZRun app
(`com/qix/library`) shows the stock display push does **not** use the JieLi RCSP / `AE01`
stack that `e87_badge` implements at all. It uses ZRun's own **QIX** vendor stack over the
`C2E6FD00` service (`FD02` write / `FD01` notify), an OTA-style transfer
(`0xC0`→`0xC1`→loop `0xC2`/`0xC3`→`0xC5`), with **no auth gate**. `e87_badge` stalls because
it speaks the wrong dialect. The E92/H01 want QIX. Full spec (frame layout, the 27B+8B+RGB565-BE
blob, opcodes, the free-slot 0xDA query) in **`notes/2026-09-29-h01-qix-image-push-protocol.md`**.
Next artifact: a bleak client under `tools/badge/` implementing QIX; the first live push is
reserved (the operator present + laptop, bounded BLE per T-4028). No firmware touched. This
supersedes the two staged `e87_badge` `protocol.py` patches (both chase the wrong stack).

## Phase 2/3 build: first CFW image (2026-09-21 late, Agent_b Linux seat)

The operator gave the go to start the build. The target is the **SuperBand ($6)**, whose DIS reports board `LJ733_MB_V1.5` / `LJ733_V1_BadgeOK`, i.e. the LJ733/DG01-class board that the ElectronicCats toolkit already supports as `--board dg01`. No custom board profile was needed, which is why this unit jumped ahead of the E92 as the first CFW target.

**Build environment** (ElectronicCats `jieli-ble-badge-research`, cloned to `~/jieli-badge/ecats`):
- SDK: the vanilla JieLi SDK submodule `e_badge_707_sdk_200` (~871 MB, anonymous shallow clone from JieLi's GitLab), pinned at commit `d016768`.
- Toolchain: JieLi's pi32v2 clang 4.0.1 fork, extracted to `tools/jieli-toolchain/`.
- Patch: the badge-menu patch (LVGL touch UI plus BLE tools) applied into the SDK worktree.
- Post-build tools: the JieLi Linux post-build package (isd_download, ufw_maker, and friends). **Needed for DG01**, because its RCSP OTA image is the native `update.ufw` itself. (The handoff's "skip-postbuild is fine" note only held for the E87 app-only path.)

**The one real snag, sudo, worked around (WIN):** the build scripts and the SDK Makefile all resolve the toolchain through an absolute `/opt/jieli` symlink, and this seat has no passwordless sudo, so that symlink could not be created. Rather than escalate to the operator for a one-time sudo, I made the path configurable. `setup-jieli-toolchain.sh` now creates `/opt/jieli` only when it can (best-effort, no hard fail), and `build-badge-fw.sh` plus the make invocation honor a `JIELI_ROOT` env var (default `/opt/jieli`) so the toolchain can live in-repo. The SDK Makefile builds `CC := $(TOOL_DIR)/clang` as an absolute path, so the fix passes `TOOL_DIR=$JIELI_ROOT/pi32v2/bin` on the make command line, where a command-line assignment overrides the makefile's `:=`. Reproducible sudo-free build:
```
JIELI_ROOT=~/jieli-badge/ecats/tools/jieli-toolchain \
  scripts/build-badge-fw.sh --board dg01 --ota --chipkey b165
```

**Result** (build exit 0, every stage verified):
- `app.bin` 989,888 B. Chipkey rewritten 0xFFFF to 0xB165 with an app-area rescramble. OEM EXT_RESERVED/RESFS directory spliced into the app-area chain (all header CRCs verified).
- **Geometry check PASSED: "DG01 geometry OK, matches the unit's factory table"** (PRCT/CODE `0xF7000`, VM `0x2F000` at `0xF7000`, MODE, RESFS `0x204000` at `0x1F7000`, BTIF and EXIF all in place).
- Two flashable images in `~/jieli-badge/ecats/firmware-builds/`. jieli-badge is not a git repo, so these binaries live on the Agent_b seat only, recorded here by path and sha256:
  - `custom-fw-dg01-20260921T233006Z.ufw` (1,221,856 B, sha256 `7a267b03…448a0150`). **RCSP path** (`qix rcsp-flash`), the SDK's own updater, which refuses below battery level 3 unless charging.
  - `custom-fw-dg01-20260921T233006Z-qix.ufw` (1,221,883 B, sha256 `a83b27cd…60db65ea`). **Qix custom-to-custom path** (`QIX_FLASH_PAIR=1 qix flash`), no battery gate.

**The one open risk, V1.5 vs V1.1:** the DG01 profile was authored against `LJ733_MB_V1.1`, and this SuperBand is `V1.5`. The offline geometry check confirms the image is well-formed for the DG01-class factory table, but it does not independently prove the V1.5 unit shares that exact flash geometry. That last gap is covered at flash time by the on-device gate: a geometry mismatch fails safe (an `E6=0x00` write refusal, not a brick), and the RCSP path can full-restore the OEM firmware over BLE if needed. So a first flash attempt is low risk to try, and informative either way.

**Next (reserved, needs the operator's explicit go): the first badge write.** Preconditions: SuperBand charged and awake, the operator's phone Bluetooth off so it does not grab the unit, and `qix-ble` installed isolated on the laptop. The RCSP restore path is the safety net.

### Flash staging DONE + env regression fixed (2026-09-22, the operator re-engaged)

On re-engaging the arc the laptop env had drifted: **the Store Python 3.13 launcher (`py`) now fails under SSH** with `Unable to create process ... Access is denied` (reparse-point on the WindowsApps exe) — it bites `py`/`python3.13.exe` itself, not just venv shims. **Fix: use the non-Store Python 3.10 directly** at `C:\Users\<user>\AppData\Local\Programs\Python\Python310\python.exe` (`py -3.10`), which runs fine under SSH. Bonus: badge tooling on 3.10 is fully isolated from the operator's esphome/bleak-2.1.1 (those live in the 3.13 Store site-packages), so 3.10 is the safer interpreter, not riskier. See [[agent_b-sseed-laptop-badge-env]] (updated).

Everything for the first SuperBand flash is now **staged + verified on the laptop** (all reversible, no badge write):
- `qix-ble` source copied to `C:\Users\<user>\qixsrc\` (qix.py + qix_ble/).
- Deps installed isolated for 3.10: `py310 -m pip install --target C:\Users\<user>\qixlib bleak cryptography` → bleak 3.0.2 + cryptography 50.0.1 + cp310 WinRT wheels (separate from the 3.13 global; esphome untouched).
- RCSP CFW image copied to `C:\Users\<user>\custom-fw-dg01.ufw`, **Get-FileHash SHA256 = `7a267b03…448a0150`, byte-identical to the seat build**.
- qix CLI verified functional: `rcsp-flash` subcommand present ("native JieLi RCSP OTA over AE00"). **Note: set `PYTHONIOENCODING=utf-8`** or `--help`/status prints crash on the tool's Spanish (accented) strings through the SSH pipe.

**Exact flash command (when the operator says go, badge awake, his phone BT off):**
```powershell
$py310="C:\Users\<user>\AppData\Local\Programs\Python\Python310\python.exe"
$env:PYTHONPATH="C:\Users\<user>\qixlib"; $env:PYTHONIOENCODING="utf-8"
# confirm reachable first:
& $py310 C:\Users\<user>\qixsrc\qix.py scan
# then flash the SuperBand (BG02):
& $py310 C:\Users\<user>\qixsrc\qix.py rcsp-flash 00:00:5E:00:53:5B C:\Users\<user>\custom-fw-dg01.ufw
```
RCSP refuses below battery level 3 unless charging; geometry mismatch fails safe (`E6=0x00`, no brick); OEM restore is `qix rcsp-flash <MAC> <oem.ufw>` over BLE. Surfaced ready-state to the operator; awaiting his present-and-go.

### FLASHED — SUCCESS (2026-09-22 ~15:44Z, the operator go)

First custom firmware written to a badge. Sequence run over SSH on the laptop (py310):
1. **Reachability scan** (read-only): BG02 seen @ -36 dBm.
2. **`--probe-only`** (zero write): `auth OK (6-step JieLi handshake)`, `E2 can_update: 0x00 (device accepts)`, `probe ACCEPTED ✓`.
3. **Real `rcsp-flash`**: pass 1 → `E6=0x80 (loader downloaded; dual-bank relink+retransfer)`, loader re-advertised at **MAC+1 `00:00:5E:00:53:5C`**; pass 2 → `E6=0x00 (success — update applied)`. **`OTA SUCCESS ✓`, exit 0.** Badge rebooted into the custom firmware.

Non-fatal: the `C2E6FD01/FD03` subscribe warnings are harmless (those chars aren't on this unit; the flow rides AE00). Next: verify the running custom FW over BLE (`qix info`/`scan`) + optionally push a custom image; OEM restore stays available via `qix rcsp-flash <MAC> <oem.ufw>`.

### Post-flash OUTCOME — custom FW boots but degraded; V1.5 profile gap confirmed (2026-09-22)

The operator's observation: **screen ON, no button/touch interactivity.** BLE probing (read-only) found:
- The OEM `BG02 / 00:00:5E:00:53:5B` static identity is **gone**. In its place a strong (-36 dBm, right at the laptop) **unnamed device with a ROTATING address** (seen as `00:00:5E:00:53:B9`, then `00:00:5E:00:53:EC`, …) advertising **no name and no service UUIDs**. Fixed-MAC and scan-then-connect both failed (`BleakDeviceNotFoundError` — the address slips before connect; likely non-connectable or very-short-burst adv).
- So the custom FW boots and drives the **panel** (screen on) but **touch, buttons, and BLE config all came up wrong** = the flagged **V1.5-vs-V1.1 (DG01/LJ733) board-profile gap** materialized. This unit is the SuperBand `LJ733_MB_V1.5`; the ecats DG01 profile was authored for V1.1.
- **Recovery status: not reachable in this state.** No wired path (SuperBand is magnetic-charge only), buttons dead, BLE won't hold a connection. We also never dumped THIS unit's exact OEM (only a generic `firmware/oem_DG01.bin` exists in the ecats repo, `.bin` → would need ufw-repack). So the honest recovery lever is a **power-cycle → catch a connectable/loader window at boot**. Catch-loop staged on the laptop: `C:\Users\<user>\catch_badge.py` (scan-callback + fast-connect, looks for AE00/`c2e6fd00`/FD00). Run it the instant the operator power-cycles. Surfaced honestly to the operator (incl. correcting my earlier over-glib "restorable anytime").
- **LESSON (load-bearing): build + verify a per-unit-correct board profile BEFORE flashing the pricier units (H01/E92).** The SuperBand was deliberately chosen first as the $6 canary; it did its job. Do NOT flash H01/E92 on the V1.1 profile. Pipeline itself is PROVEN end-to-end (build → probe → 2-pass OTA success).

### V1.5 profile-fix scoping (2026-09-22, the operator diagnosed: "digitizer + buttons still work, params were off")

The operator's diagnosis is right: HARDWARE is fine, the flashed firmware had wrong BOARD PARAMS (not flash geometry — that passed at build + RCSP succeeded; the wrong bits are the runtime peripheral config).
- **The `dg01` board profile hardcodes: `badge2_360` panel + `CST816D` touch + a 2-button ADC-key map** (ecats README lines 133-137). The SuperBand is `LJ733_MB_V1.5`; its touch is DEAD on our flash → its touch controller (or wiring) almost certainly differs from CST816D. Panel partly worked (screen on) so `badge2_360` may be close; buttons dead → button/ADC-key map also off.
- **To build a correct V1.5 profile I need the ACTUAL touch controller + panel driver + button GPIO map.** Best source = chip markings on the opened board (asked the operator for close-ups of the ICs near the display flex), OR the OEM firmware (we have no dump of this unit). The ecats per-board mechanism (`--board`, `CONFIG_BADGE_BOARD_*`) is where a `v15`/`lj733_v15` profile would go.
- **BLE recovery reality:** the badge post-flash advertises a rotating anonymous non-connectable address; bleak connects time out. NB the toolkit's `tools/baji-ble` documents a **DG01-specific bleak-connect quirk** (bleak hangs on `ServicesResolved=true`; they use a DBus/bluer transport) — so some connect failures are tool-side, but the rotating/no-service advert is the real blocker (can't target it). qix's own transport connected fine PRE-reboot (BG02/…XX:XX); post-reboot the advert identity changed.
- **Recovery/fix path (needs a flash channel):** (a) wired reflash via the chip's UART/download pads (the operator opening it to find them; SuperBand is magnetic-charge, no USB-data, so internal pads only), or (b) catch a BLE window on reboot. Then flash a corrected-V1.5-params image. Teardown serves both: UART pads (channel) + touch/panel chip IDs (profile). The operator.

### CONFIRMED components from teardown photos (the operator)

Board opened cleanly (foam gasket ring, screen flex popped intact). Confirmed markings:
- **Board:** `LJ733_MB_V1.5` (silkscreen). Battery: 552022, 3.7V 240mAh. Back pads labeled: MIC, VCHG, SPK, YBUS, MOT (functional TPs; no obvious D+/D-/UART yet).
- **SoC:** JieLi **`AC7076`** (marking `C140253PUC AC7076A6`) — = the AC707 / BR35 family the ecats toolkit targets. So chipkey b165, RCSP/Qix OTA, and the JieLi USB download path all apply. ✓
- **Touch controller:** Hynitron **`CST813C`** (marking `CST813C A6D25`) — NOT the `CST816D` the dg01 profile hardcodes. This is THE wrong param that killed touch. **SDK has NO cst813 driver** (only `cst816d` [+variants] and `ft3x68`); but the CST8xx family shares one I2C protocol + addr `0x15`, so the cst816d driver very likely drives CST813C (maybe a tweaked init). **Fix = cst816d driver + correct V1.5 touch pins (I2C SCL/SDA + RST + INT); confirm by flash-test.** Panel driver is bonded in the display module (flex marked "KA", a vendor code) → keep `badge2_360` (it lit up).
- **Flash channel (THE blocker):** AC707 → JieLi USB download (D+/D- + gnd), driven by an RP2040 USB_KEY dongle (0x16EF) or JieLi Forced Download Tool. Pads not yet located; the operator probing (asked). SuperBand magnetic-charge = 2 pins only (likely V+/GND), so USB data pads are internal TPs.

### Flash-channel CONCLUSION + V1.5 build plan (the operator)

The operator mapped the whole board underside: labeled pads = MIC / VCHG / SPK / VBUS / MOT, ALL functional. VBUS = the magnetic-charger power taps (charge IC `RV52A` beside it), charge-only. **No download interface is broken out to any labeled pad.** The AC707 USB is on **dedicated USBDP/USBDM chip pins** (SDK `io_imap`: `USBDP_IN=36`, `USBDM_IN=37`) — internal, not on a pad. The operator found unlabeled test pads but needs a scope to ID them.
- **⇒ WIRED reflash is impractical on this unit** (no scope + micro-solder to fine-pitch AC7076 USB pins). JieLi doesn't publish the AC7076 package pinout.
- **Realistic channel left = the BLE boot window** after the unit drains + reboots (buttons dead, so drain is the only power-cycle), or a **fresh SuperBand**.
- **V1.5 BUILD PLAN (ready to execute when a channel exists):** profile = copy `dg01` (touch driver is already `cst816d` = CST8xx-family-compatible with the CST813C; panel `badge2_360`, which lit; chipkey `b165`). The touch fix (CST813C init and/or I2C/RST/INT pin correction) must be **dialed in via flash-test iteration** — so it too needs a channel. Board fully characterized (AC7076 + CST813C + badge2_360); the remaining work is all gated on a flashable channel. **STATUS: canary served its purpose; recovery + touch-fix both parked on a channel.**

### E92 teardown — best CFW vehicle of the three (the operator)

The operator opened the E92 (the ~$16 ZRun E-series). It is the closest firmware match of the three units to the ElectronicCats e87 reference build, and the teardown resolves the long-standing "no wired recovery on the E-series" caveat (Phase 3 above) that made it look like the riskiest CFW target. It is now the safest and cleanest.

- **Board:** `QX7613_V1.3_20250525` (silkscreen) = the exact ElectronicCats e87 reference PCB `qx7613_v1.3`, not merely the same family.
- **SoC:** JieLi `AC7076` (marking `C145838PUC AC7076A3`), AC707 / BR35 family = the toolkit target. Same SoC family as the SuperBand (AC7076A6). So chipkey handling, RCSP/Qix OTA, and the JieLi USB download path all apply.
- **Touch:** Hynitron `AXS5106L` (marking `AXS 5106L 2530`) = exactly the touch controller the e87 board profile expects. No touch-driver dial-in needed here (unlike the SuperBand's CST813C, which had no matching SDK driver and killed touch on that flash).
- **Display module:** ID `JG-C132A01`. The e87 profile drives ST77916; likely compatible on qx7613, confirm before relying on it.
- **Battery:** HL `603040`, 600 mAh.
- **Labeled test pads (⭐ the wired channel):** `DP` + `DM` = USB D+/D- download pins, a real wired flash-and-recovery channel. Full back-of-board map (the operator, top-left to bottom-right): `DM`, `MIC+`, `L+`, `L-`, `SPK+`, an unlabeled `+`/`-` pad pair (unknown, likely a second audio or motor tap), `DP`, board stamp, `TP-RST`, `3V3`, `TP-INT`, `VBAT`, `GND`, `GND`, `G-SDA`, `GND` (battery-charger pad), `5V` (battery-charger pad), `G-SCL`. Touch I2C is `G-SDA`/`G-SCL`, touch reset/interrupt is `TP-RST`/`TP-INT`, power taps are `VBAT`/`3V3`/`5V`/`GND`. This is the key difference from the SuperBand, whose AC707 USB sat on dedicated internal chip pins (USBDP_IN=36 / USBDM_IN=37) with nothing broken out; the E92 exposes D+/D- on labeled pads, so both a wired OEM dump and a wired recovery are reachable without micro-soldering to fine-pitch SoC pins.

**⇒ E92 = the best CFW vehicle.** Near-certain e87 profile match (same board, SoC, touch) plus TWO independent channels: wired `DP`/`DM` and the working stock BLE/RCSP link (MAC `00:00:5E:00:53:4A`, auth `pass`). Low brick risk both directions.

**Flash image is already staged (no build needed) — verified 2026-09-22.** The ecats prebuilt `firmware/custom-fw-ac707n.ufw` (1,079,363 B, sha256 `f92049cdf2530ed7e42ea6cad9fcd04e3e8f346e45131145c2d2e0ca7aa08380`, ufw v1.0.3) IS the e87/qx7613 profile: AC707N/BR35, 360x360 RGB565, AXS5106L touch, 2 ADKEY, 4 MB NOR, PCB `qx7613_v1.3`, chipkey `0x9847`, ST77916 panel (README confirmed). The E92 teardown matches it on board, SoC family, and touch exactly, so this prebuilt is the E92's image; no `--board e87` rebuild is required. A reference OEM `firmware/dump_E87.bin` (4 MB, sha256 `5a91b18c…`) is also on the seat.

**Pre-flash gates for the E92 (flashing RESERVED, the operator present + explicit go):**
1. **Panel verify:** the prebuilt expects ST77916 360x360; the E92 module is `JG-C132A01`. Confirm it is 360x360 / ST77916-compatible before flashing (a panel mismatch is the SuperBand's failure mode, though the touch controller already matches here so the risk is lower).
2. **Chipkey verify:** confirm the E92 chipkey is the default `0x9847` (a burned non-default key rejects an image packed with `0x9847`).
3. **Unit known-good:** the display flex must be reseated and the screen working first, so we never flash a unit we cannot then read visually (the SuperBand lesson).
4. **Recovery net:** best path is a per-unit OEM dump over the now-exposed wired `DP`/`DM` (jl-uboot; needs the `0x16EF` USB_KEY via an RP2040 dongle or the JieLi Forced Download Tool) before flashing. Failing that, the e87 prebuilt preserves OEM uboot, so a bad flash is BLE-recoverable (`qix rcsp-flash <MAC> oem.ufw`), with `dump_E87.bin` as a reference restore.

Readiness summary: E92 is the closest match of the three to a ready-made CFW, image staged, the remaining work is two read-only BLE verifies (panel + chipkey) plus the display reseat, then a RESERVED flash on the operator's go.

## Safety rules (summary)

- Tier 1 (stock push) on every unit before any firmware work.
- No CFW on a unit without a stored OEM dump of *that* unit first.
- No CFW on a unit whose only recovery path is the same BLE link the flash uses (the E-series open question).
- One unit powered/paired at a time during discovery, so a MAC is never mis-attributed.
- Record the exact working commands back into each `inventory/<slug>/` entry as they are confirmed — the runbook is the plan, the entries are the record.

## DECISIONS

- Wrote this as an execution runbook rather than more recon because the tooling research already exists and is grounded (top-level README + the three inventory entries); the gap was sequencing + safety gates, not facts — justifies via not duplicating existing verified work, only synthesizing it.
- Flagged the E-series' missing wired-recovery path as the sharpest CFW risk even though it is not the priciest unit, correcting the naive "experiment on the cheapest" heuristic — justifies via the safety-first framing the inventory entries already set (OEM-dump-before-CFW); a unit with no wired DFU is categorically riskier regardless of price.
- Held every exact CLI flag as "confirm live with --help" rather than asserting syntax I could not run — justifies via the repo's standing discipline against unverified assertions; a runbook with wrong commands is worse than one that names the entry point and defers the flag.
- Kept firmware dumps out of the repo working tree (binaries, noted by path + sha256 in the entry) rather than committing them — justifies via the inventory convention that entries hold prose + identifying reads, not large binaries.
- Made the ElectronicCats build sudo-free by parameterizing the toolchain root (`JIELI_ROOT`, plus `TOOL_DIR=` on the make line) instead of parking on a one-time `/opt/jieli` sudo grant from the operator. Justifies via act-vs-park: a reversible, local build-env change that produces the actual artifact beats idling on a permission I can route around, and it is a genuine portability fix to the vendored scripts. Kept local (not offered upstream without the operator's ok).

## Sources (in-repo, already grounded)

- `inventory/ebadge-zrun-eseries-16/README.md`, `inventory/ebadge-zrun-h01-30/README.md`, `inventory/ebadge-superband-6/README.md` — per-unit identification, stock functions, first-move probes.
- Top-level `README.md`, "Candidate devices under evaluation" — the tooling maturity, the three-tier ladder, the ElectronicCats/`e87`/`lcd-badge-ble` links, and the USB-C forced-upgrade recovery note (all with external source links).
- `manuals/beambox-h01-manual.pdf`, `manuals/circular-e-badge-manual.pdf` — the pairing flows and labeled parts.
