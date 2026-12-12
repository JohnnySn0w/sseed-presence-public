# R09 independent hardware-recovery path — recon findings

Date: 2026-09-22
Ticket: T-3948 (parent T-3930 FW/OTA golden-egg), **read-only recon half only**
Scope: web research only. No device touched, nothing purchased, no ring writes, no sub-agent fan-out. **FLASHING stays RESERVED** (the operator present + explicit go; rehearse on a sacrificial unit first).
Confidence tags: **[CONFIRMED]** = documented for the exact target; **[INFERRED]** = derived from the RTL8762 family / RF03 analogue, verify empirically on the actual R09 (ideally first on a sacrificial R10).

## TL;DR

- **A bad OTA is wire-recoverable, not a true brick.** The RTL8762E carries an immutable ROM bootloader that enters MP/download mode when the LOG pin is held low at boot, before any flash code runs, regardless of flash state. This validates the whole safety-net premise and answers the operator's "is a bad flash recoverable" question. [CONFIRMED for RTL8762C; strong-inferred for E]
- **Primary wire-recovery path = ROM-UART via `rtltool`** (`read_flash` to dump, `write_flash`/`verify_flash` to unbrick). SWD is good for *dumping* but not for *writing* (no known RTL8762E OpenOCD/pyOCD flash loader), so ROM-UART is preferred for the unbrick step.
- **The one hard blocker is physical:** no R09 SWD/UART pad map exists anywhere. It must be found by teardown under a microscope. Do the destructive pad-hunt on a **sacrificial R10** (shares the exact chip + PCB + BOM with the R09), then reuse the map on the operator's R09.

## 0. Chip correction (load-bearing)

The widely-cited atc1441 scrape-epoxy SWD work targets a **different chip** than our R09. There is a generational split in the Colmi line:

- Older R02–R06 → **BlueX Micro RF03** SoC. This is what atc1441's `ATC_RF03_Ring` and most famous "hackable smart ring" writeups reverse-engineered. Their pads are RF03 pads: `P00 = SWCK`, `P01 = SWD`. [CONFIRMED — ATC_RF03_Ring lists "SoC: BlueX Micro RF03"]
- Current R09/R10 → **Realtek RTL8762 "ESF"** (our RTL8762E, BLE 5.2). [CONFIRMED — Colmi R09 spec lists "RealTek RTL8762 ESF processor, Bluetooth v5.2 BLE"; PulseLoop hardware table lists R10 = "RTL8762 ESF"]

Consequence: the RF03 pinout, its ESP32 readout bypass, and the RF03 SWD-scrape photos do **not** transfer pad-for-pad. Only the general physical technique transfers (scrape potting, find test pads, attach probe). Everything RTL8762-specific below is drawn from Realtek RTL8762C/D docs and the `rtltool` project, not from the RF03 ring work.

## 1. SWD test pads

- **Documented for the R09 specifically: nothing.** No teardown, PCB photo, or SWD-pad map for the R09 (or RTL8762-based R10) exists in any source found. The R09-focused repos are BLE-protocol clients with zero hardware content. [CONFIRMED absence]
- The R09 PCB is potted with epoxy (Colmi spec: "advanced low-temperature potting technology") — same mechanical obstacle as the RF03 rings, so the same exposure approach applies. [INFERRED]
- On RTL8762, SWD = **SWDIO + SWCLK** (2-wire ARM SW-DP), plus GND, the **CEN** reset pad, and a stable VCC injection point. Not the RF03's `P00/P01` labels. [CONFIRMED interface; INFERRED pad locations]
- **R09 and R10 share the same PCB + BOM** (Colmi teardown page, corroborated by PulseLoop), so a pad map found on an R10 is directly reusable on the R09. Strongest lever: do the destructive pad-hunt on a sacrificial R10, not the target R09. [CONFIRMED shared BOM; INFERRED pad reuse]

## 2. RTL8762E ROM-UART bootloader path (primary wire-recovery)

Drives the chip's own flash driver in immutable ROM, so it works even if flash/BLE is dead.

- Tool: `rtltool` (cyber-murmel original; more-maintained fork wuwbobo2021/rtltool). esptool-style Python UART programmer for the RTL8762 family. [CONFIRMED]
- **Force ROM (MP/download) mode:** pull the **LOG pin (default P0_3) to GND before power-on/reset**. ROM samples it at boot: high → run flash code; low → bypass flash, run ROM code. Release + reset to return. [CONFIRMED — RTL8762C Memory User Guide]
  - Pin-name caveat: Realtek docs say `P0_3`; some community notes say `P3_0` — almost certainly the same LOG/UART pad under two conventions, but verify against the RTL8762E datasheet before touching the ring. [INFERRED which label is canonical for E]
  - RESET = **CEN** pin (tie to GND = held in reset). [CONFIRMED]
- **UART:** standard 3.3V, TX↔RX crossed. Starts 115200 bps, negotiates up to ~1 Mbaud. Use a solid regulated 3.3V rail, not the adapter's weak 3.3V pin (flash writes brown out on droopy supplies). [CONFIRMED]
- **Command set:** `read_mac`, `read_flash`, `erase_flash`, `erase_region`, `write_flash`, `verify_flash` (`chip_id` is flagged not-implemented). So it can dump the running image (`read_flash`) and reflash to unbrick (`write_flash` + `verify_flash`). [CONFIRMED — rtltool README]
- **RTL8762E gotcha:** rtltool is written/named for the RTL8762C and its bundled MP stub comes from the C-variant kit. The ROM MP protocol is shared across the 8762 family so it is *likely* to work, but the correct MP stub for the E variant may need pulling from Realtek's RTL8762E MP Tool Kit (realmcu.com). [INFERRED — verify on the sacrificial R10 first]
- Fallback vendor tool: Realtek MPCli / MP Pack Tool (image download, MAC edit, flash erase, **eFuse burn**), Win/Linux/macOS, same protocol, more official. [CONFIRMED] It can burn eFuse — see §5.

## 3. Off-device dump procedure (capture exact 3.10.22 baseline)

Preferred path = ROM-UART/rtltool (uses the ROM flash driver, no chip-specific algorithm needed):

1. Expose pads on a **sacrificial R10 first** to build the pad map (UART TX, UART RX, LOG/P0_3, CEN/reset, GND, 3.3V injection). Then repeat on the R09.
2. Wire: adapter-TX→ring-RX, adapter-RX→ring-TX, common GND, regulated 3.3V to VCC, LOG(P0_3)→GND, a way to toggle CEN/reset.
3. Enter MP mode: hold LOG low, pulse reset (CEN), release.
4. Confirm link: `rtltool.py … read_mac`.
5. Dump: `rtltool.py … read_flash <base> <length> r09_stock_3.10.22.bin`. Read the **full flash** (OTA header, both banks, NV/FTL config), not just the app.
6. Verify: second independent read + diff, or `verify_flash` the dump back. Keep two matching reads.

Flash layout [INFERRED, verify on-chip]: RTL8762-family parts carry ~512 KB–1 MB embedded flash, memory-mapped for XIP; ROM occupies `[0x0, 0x60000)`. **Concrete part specs (agent_f spec groundwork, 2026-09-22): the R09 = `RTL8762ESF` (QFN24 3x4, 24-pin, 512 KB flash, 11 GPIO), Cortex-M0+ @40MHz, 104 KB SRAM, BT5.2.** So the R09 is a **512 KB** part (not the 1 MB max of the D/E-series ceiling); still verify the exact base/size at dump time (read flash ID or over-read and trim), but budget for 512 KB. NB the RTL8762E**KF** EVB is a different SKU (QFN48 6x6, 48-pin, **1024 KB**, 34 GPIO) — same family + unified SDK, but its flash map is 1 MB, so do not port EVB flash-map assumptions to the ring's 512 KB directly.

SWD alternative for dumping only: a debug probe + OpenOCD/pyOCD can halt the M4F and raw-read the XIP-mapped flash region (generic Cortex-M read). But there is no known RTL8762E OpenOCD/pyOCD flash driver, so SWD is reliable for *reading* while SWD *writing* needs a custom flash loader — hence ROM-UART for reflash/unbrick. [INFERRED]

## 4. Hardware shopping recommendation — RESERVED for operator (nothing purchased)

Approx USD, Sept 2026. Money-spend = the operator's decision; this is a recommendation only.

- **SWD probe** (SWD dump, generic Cortex-M4F): CMSIS-DAP / DAPLink clone (best OpenOCD+pyOCD support) $6–15; alt ST-Link V2 clone $3–8; alt J-Link EDU Mini ~$20.
- **USB-UART adapter, 3.3V** (the PRIMARY recovery path): CP2102 / CP2104 / FT232RL $4–10.
- **Regulated 3.3V supply** (avoid brownout on flash write): AMS1117-3.3 module or bench PSU $2–15.
- **Magnification** (sub-mm pads): USB microscope ~$30, or stereo microscope ~$150–300.
- **Fine-tip probes / pogo jig** (contact tiny pads without soldering): pogo-pin set + helping-hands $6–20.
- ⚠ **Sacrificial practice ring — REVISED 2026-09-22 (the operator: R10 ≈ R09 price): buy sacrificial R09s, not R10s.** The R10 was only a stand-in chosen for *assumed* lower cost; at price parity the sacrificial unit should be an **R09** (exact same hardware as the target → the pad map found is directly the target's, no cross-model transfer assumption). Two sacrificial R09s (one to destroy finding pads, one to rehearse dump→bad-flash→unbrick), OR cut to **one** by validating the toolchain on the RTL8762ESF EVB first (the EVB then roughly pays for itself). Original R10 note kept for reference: "RTL8762 ESF," same chip/PCB/BOM, ~$40 official / ~$15–25 3rd-party, prefer R10 over R12 (R12 drops the ESF qualifier). **See the consolidated `2026-09-22-r09-recovery-game-plan.md` for the current kit.**

## 5. Do-not-touch / genuine-brick risks

- **Immutable ROM bootloader — CONFIRMED.** ROM at `[0x0, 0x60000)` holds the bootloader + flash driver; the MP-mode decision is made in ROM by sampling LOG at boot, before any flash runs. Corrupt/blank flash still enters MP mode when LOG is low. A bad OTA is wire-recoverable, not a brick. [CONFIRMED for C; strong-inferred for E]
- Reassuring corollary: a bad OTA **app** image rewrites only app/bank flash; it does not touch eFuse and does not enter the LOG-pin/MP decision path. The exact failure guarded against (bad flash kills BLE advertising) leaves ROM-UART recovery fully intact. [INFERRED from mechanism]
- **Never modify:** the OTA header + active-bank/valid-bit region (RTL8762 analogue of our load-bearing DFU reassembly routine; corrupting it breaks OTA self-recovery — fall back to wire). R09-build-specific offset is undocumented; capture it in the §3 dump and treat as read-only. Also preserve the **NV/FTL config region** (BT bond keys, calibration, MAC) — erasing can de-pair/de-calibrate even with good firmware.
- **Ways to make it genuinely UNrecoverable — flag loudly:**
  1. **eFuse burn (one-way).** MPCli / MP Pack Tool can burn eFuse (secure-boot enable, debug-lock). Irreversible; can disable SWD and potentially lock MP-mode flash access. **Never run any eFuse / secure-boot / OTP command.** Normal OTA cannot do this — risk is entirely operator-introduced. [CONFIRMED eFuse-burn exists; INFERRED exact lock semantics for E]
  2. **Config-region "disable SWD / readout-protect" flags.** Do not set any disable-debug/readout-protect flag in anything flashed. (MP mode via LOG still bypasses SWD-disable, but do not risk it.)
  3. **Physical:** sub-mm potted pads; over-aggressive epoxy removal can lift a pad or sever a trace — a mechanical brick no firmware path fixes. The real reason to rehearse on the R10.
- atc1441's "chip likely has software-protection bits" + ESP32 bypass are RF03-specific and do **not** describe the RTL8762E's protection state — don't assume the R09 is either locked or unlocked from that.

## 6. Confidence & gaps

**Confirmed for R09 specifically:**
- Chip = Realtek RTL8762 "ESF" (RTL8762E), BLE 5.2. R10 shares exact chip + PCB + BOM (ideal sacrificial twin).
- ROM-UART recovery via rtltool exists with dump (`read_flash`) and reflash (`write_flash`/`verify_flash`); MP mode via LOG-low at boot; 115200→~1 Mbaud.
- Immutable ROM bootloader → bad OTA is wire-recoverable, not a brick. Validates the safety-net premise.

**Inferred from RTL8762 family / RF03 — verify empirically (ideally on a sacrificial R10):**
- R09 SWD + UART + LOG/CEN pad locations — no map exists anywhere; destructive pad-hunting.
- Exact LOG-pin label for the E variant (P0_3 vs P3_0) and whether stock rtltool + its C-variant MP stub actually drives the RTL8762E (may need the E-variant MP Tool Kit stub).
- R09 flash size, base address, OTA-header/NV offsets (capture from the dump).
- Whether the shipped R09 already has eFuse/readout protection set (test-read on the R10 first).

**Single most important unknown:** the physical R09 SWD/UART pad map — locating SWDIO/SWCLK/UART-TX/RX/LOG/CEN under the potting. Everything else has a documented mechanism; this one must be discovered with a microscope on a sacrificed R10 before the target R09 is ever opened. Resolve it first, on the practice ring, and the rest of the recovery path is well-supported.

## Sequencing implication

The custom-firmware flash (recipe in `2026-09-22-r09-sha-cracked-custom-image-recipe.md`) stays gated behind this net. Concrete order once the operator greenlights money-spend: buy 2× R10 + UART adapter (+ probe, microscope) → find pads on R10 #1 → dump R10 stock via ROM-UART → rehearse a bad-flash + ROM-UART unbrick on R10 #2 → only then transfer the pad map to the R09, dump its exact 3.10.22 baseline, and (with the operator present) attempt the custom flash.

## Sources

- Colmi R09 spec (chip = "RealTek RTL8762 ESF"): manuals.plus R09 spec page.
- PulseLoop hardware table (R10 = "RTL8762 ESF"): sakshambhutani.xyz/PulseLoopiOS/hardware/.
- atc1441 ATC_RF03_Ring (RF03 chip, RF03 SWD pads): github.com/atc1441/ATC_RF03_Ring; Hackaday "New Part Day: A Hackable Smart Ring" (2024-06-16).
- rtltool (RTL8762 UART programmer): github.com/wuwbobo2021/rtltool (fork of cyber-murmel/rtltool).
- Realtek RTL8762C Memory User Guide + RTL8762C hardware docs (ROM map, LOG-pin MP mode, UART baud) via ManualsLib RTL8762C.
- Realtek RTL8762E MP Tool Kit / MPCli (MP Pack Tool, eFuse burn): realmcu.com RTL8762E-Series.
- Colmi teardown page (shared PCB/BOM across the line): colmi.com/smart-ring-teardown/.

## Operator sourcing status (2026-09-22, the operator)

The operator is sourcing the hardware himself ("I'll work on sourcing"); the R10 money-spend stays his action. On-hand and gaps:

- **Has: several ST-Link V2 emulators (Adafruit).** Covers the SWD side = halt the M4F + raw-read the XIP-mapped flash for a read-only baseline dump. Does NOT cover reflash: there is no known RTL8762E SWD flash-writer, so SWD-writing needs a custom flash loader (see §3). A nice bonus for dumping, not sufficient for unbrick.
- **Still needs (the two must-haves):** (1) a sacrificial **R10** (ideally 2) for the destructive pad-hunt + rehearsal, and (2) one **3.3V USB-UART adapter** (CP2102/CP2104/FT232, a few $) — the ROM-UART bootloader is the actual unbrick/reflash path and the ST-Links don't provide it.
- Nice-to-have: magnification (sub-mm pads) + fine-tip/pogo probes.

Everything downstream (pad-hunt, dump, any flash) stays gated on the operator present + explicit go.

## Toolchain staged + code-verified (2026-09-22, Agent_b seat)

Staged `rtltool` (wuwbobo2021 fork) to `~/rtl8762-tools/rtltool` and read its code. This resolves several [INFERRED] items above with actual-code evidence rather than analogy:

- **rtltool names the RTL8762C, but is stub-driven and thus adaptable.** It uploads an MP-mode RAM stub `firmware0.bin` over UART, extracted from Realtek's "RTL8762x MP Tool Kit" (BeeMPTool) zip. The README states that dropping a different `BeeMPTool_kits_v*.zip` into `rtl8762c/` makes the tool load THAT stub instead. **⇒ the RTL8762E path is: obtain the RTL8762E MP Tool Kit from realmcu.com and swap in its `firmware0.bin`** (or drop its zip in `rtl8762c/`). The MP protocol is likely shared across the 8762 family, but the tool's protocol logic is C-authored, so this must be verified on the sacrificial R10.
- **MP entry is AUTOMATED via RTS/DTR, not a manual LOG-to-GND jumper** (this refines §2 above). `_assert_state(FLASH)` drives **RTS = RESET** (rts=True → RESET low) and **DTR = LOG** (dtr=True → LOG low = enter download mode). So the UART adapter's DTR must wire to the ring's LOG pad and RTS to the RESET/CEN pad, and **the adapter must break out DTR + RTS** (many 5-pin CP2102 boards do not expose them). Surfaced to the operator before purchase: buy the DTR+RTS variant.
- **Flash map (RTL8762C defaults, verify on E):** flash base `0x00800000`, sector `0x1000` (4 KiB), MAC at `0x00801409`; baud 115200 default / 921600 max; MP stub uploaded in 252-byte frames. The tool auto-detects flash size via `system_report()` after stub load, which resolves the "read the flash ID/size at dump time" open item. Do not assume these hold for the E variant until confirmed on the R10.
- **Commands present for the whole flow:** `read_flash` (baseline dump), `write_flash`+`verify_flash` (per-sector erase→write→verify reflash, verify built in), `erase_region`, `read_mac`. `chip_id` is stubbed ("not implemented").

**Remaining empirical gates (all on the sacrificial R10 first):** (1) does the RTL8762E MP Tool Kit `firmware0.bin` load + handshake through this tool (the protocol-shared assumption), (2) the E's actual flash base/size, (3) the physical LOG/RESET/UART/SWD pad map under the potting. The software side is now staged; the blockers are the E-variant stub and the physical pad-hunt, both gated on the operator's R10s arriving.

### MP-stub + adapter research (2026-09-22, web — Bee MP Tool docs + realmcu.com)

- **RTL8762C = "Bee2", RTL8762E = "Bee3"** (Realtek codenames), i.e. different chip generations. So the C's bundled MP stub `firmware0.bin` is not guaranteed to drive the E; whether the family-shared UART ROM protocol lets the C stub work on the E is the empirical question. **Test the bundled (Bee2/C) stub on the R10 first; if the handshake fails, we need the Bee3/E stub.** Flash size also differs (C max 16 MB; D/E max 32 MB), so the C flash-map defaults above are genuinely E-unverified.
- **The RTL8762E MP Tool Kit (Bee3 `firmware0.bin`) is behind a Realtek login** at realmcu.com/en/Resources/sdk/RTL8762E-Series (SDK v1.5.0 and all resources require an account to download). Not auto-fetchable without creating a Realtek account (out of scope for unattended). ⇒ Execution-time task: try the bundled C stub first; if it fails, the operator pulls the Bee3 stub with a Realtek account, or we find a community mirror of `BeeMPTool_kits`. Not a blocker to buying the hardware.
- **Adapter: Realtek recommends authentic FT232 boards** for the MP UART flash, which runs at **1 Mbaud**; other serial chips (e.g. CP2102) are advised to stay ≤ 115200 baud. ⇒ the operator's FT232RL is the OPTIMAL adapter here (supports 1M baud AND is Realtek-recommended), and the counterfeit caveat is Realtek's own guidance. This supersedes the earlier "CP2102 is the pragmatic pick" lean **for this chip family specifically**: genuine FT232 is the better choice for RTL8762E MP flashing. (rtltool's `MAX_BAUD` is 921600, close to the 1M target.)

Sources: docs.realmcu.com Bee MP Tool (BLE SoC Tool) docs; realmcu.com RTL8762E-Series resources; ManualsLib RTL87x2 Quick Start (C=Bee2/E=Bee3, flash sizes, FT232 + baud guidance).

### Validation platform (EVB / dev board) options (2026-09-22, the operator asked)

A clean breakout with accessible SWD/UART pads would let us validate the full rtltool + stub + UART-flash chain on the RIGHT chip BEFORE any ring teardown, isolating the software/stub risk from the physical pad-hunt.

- **Official Realtek EVB (exact chip match):** the RTL8762x two-board kit = a shared mother board + an RTL8762E daughter board that carries the **RTL8762ESF-CG** (the exact R09 variant) among RF/JF/MF/KF/KO. Parry Technology (India, retail, no business account): E daughter board ~₹2,032 (~$24, 1 in stock), mother board ~₹975 (~$12) but SOLD OUT there at time of check; both are required. Ships from India. Also worth checking LCSC / AliExpress / Taobao for the mother board or other RTL8762x EVBs / RTL8762E modules.
- **RTL8762EKF-EVB on Alibaba (endorsed 2026-09-22, via agent_f relay + the operator):** The operator found a BT5.2, 34-GPIO RTL8762E dev board, ~$10-100 (MOQ range), qty 1. **Family-level (KF) is fine** — the MP protocol, Bee3 stub, chipkey, and image format are shared across the E variants; KF vs our SF differs only in flash-size/package (verified on hardware anyway). Cheaper + self-contained vs the Parry two-board kit, and it does NOT require matching the exact SF. **Board photos (the operator) CONFIRM `LOG`/`RST`/UART(`TX3`/`RX3`)/SWD(`CLK`/`IO`/`RST`/`SWO`) + I2C/SPI/mic/rails on labeled headers** — so the rtltool path is jumper-wires only (DTR→LOG, RTS→RST, TX↔RX3/TX3), no soldering. Remaining check: real qty-1 price. **This is the recommended validation platform** (supersedes the Parry ESF kit given that kit's sold-out mother board).
- **Community open-hardware:** `simplexion/rtl8762c-dev-board` (GitHub) is a self-fab RTL8762**C** (Bee2) board; validates the tool mechanics + the C stub, not the E-specific Bee3 stub. Companion refs: `cyber-murmel/rtl8762c-gcc-examples`, `wuwbobo2021/rtl8762c-ble-uart`.
- **Assessment:** the ESF EVB is a genuine convenience (clean early validation → any R10-teardown failure is then wiring, not tooling), but it does NOT replace the R10 (the ring's potted pads still need mapping), and since a torn-down R10 is the same ESF chip, it is optional, not essential. Surfaced to the operator.

Sources (validation platforms): parrytech.net RTL8762E/RTL8762x EVB store pages; realmcu.com EVBs-and-Tools; github.com/simplexion/rtl8762c-dev-board.
