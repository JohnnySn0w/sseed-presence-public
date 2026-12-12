# R09 ring — recovery + custom-flash GAME PLAN (paused on hardware, 2026-09-22)

**Status:** The operator is holding off on buying the sacrificial rings for now. This is the turnkey plan to execute when he resumes. **All software prep is done; the arc is gated only on hardware arriving.** Nothing is lost by pausing.

**Goal:** raw-PPG-capable custom firmware on the Colmi R09 (the biosignal-capture input for SSEED / the acct_exo), gated behind a wire-recovery net so a bad flash is recoverable, never a hard brick.

## Why it is safe to attempt (the recovery net)

The RTL8762E carries an **immutable ROM bootloader** that enters MP/download mode when the LOG pin is held low at boot, before any flash code runs, regardless of flash state. So a bad OTA is **wire-recoverable, not a true brick** — as long as the physical LOG/RESET/UART pads are reachable. That reachability is the one hard prerequisite, and it is why we rehearse on sacrificial R10s before ever touching the R09. Full mechanism: `2026-09-22-r09-recovery-net-recon.md`.

## Kit to buy (when resuming)

- **Sacrificial rings — buy R09s, not R10s (revised 2026-09-22, the operator: R10 ≈ R09 price).** The R10 was only ever a stand-in chosen for *assumed* lower cost; at price parity, sacrificial **R09s** are the strictly-better proxy — exact same hardware as the target, so the pad map found IS the R09 map (no cross-model "should transfer" assumption). If ever substituting an R10-family unit, it must read **"RTL8762 ESF"** (NOT R12, which drops the ESF qualifier). **How many:** two sacrificial (one to destroy finding pads, one to rehearse dump → bad-flash → unbrick) plus the worn R09 as the keep unit; **OR cut to ONE sacrificial R09** by validating the toolchain on the ESF EVB first (below). Cheapest safe path ≈ **1 sacrificial R09 + the EVB**, vs 2 sacrificial rings.
- **UART adapter with DTR + RTS** — the operator has the blue FT232 board; solder the 6-pin header onto the `DTR#/RTS#/RI#/DSR#/DCD#/CTS#` row and set the level jumper to **3.3V**. Use a **genuine FT232** (Realtek recommends it for the 1 Mbaud MP flash; clones cap at ~115200 and risk the Windows driver), or run rtltool from **Linux** to sidestep the clone-driver issue.
- **Already on hand:** ST-Link V2 (SWD read-only dump path).
- **An RTL8762E EVB (now cost-justified, not just optional):** any RTL8762E dev board with SWD/UART broken out validates the full rtltool + stub + image-format chain on clean pads before any teardown — **family-level is fine, no need to match the R09's exact "SF" variant** (the MP protocol, Bee3 stub, chipkey, and image format are shared across the E variants + a unified SDK; SKUs differ only in flash-size/package — ring SF = QFN24 / 512 KB / 11 GPIO, EKF-EVB = QFN48 / 1 MB / 34 GPIO, per agent_f spec groundwork). With rings at R09 prices, the EVB roughly pays for itself by cutting the sacrificial count from two rings to one. **Options:** The operator found an **RTL8762EKF-EVB on Alibaba** (BT5.2, 34-GPIO, ~$10-100 MOQ range, qty 1) — cheap + self-contained, endorsed. **Board photos (the operator) CONFIRM it breaks out `LOG` + `RST` + UART (`TX3`/`RX3`) + full SWD (`CLK`/`IO`/`RST`/`SWO`) + I2C/SPI/mic/rails, all on labeled headers.** So the rtltool path is jumper-wires only — from the FT232: **DTR→LOG, RTS→RST, TX→RX3, RX→TX3, GND** — no soldering, no pad-hunt (the `LOG` pin, rtltool's DTR-toggled download-entry, is on its own header). Remaining check: the real qty-1 price. (agent_f relay; answered the operator.) Alternative: Parry Tech's RTL8762E**SF** daughter+mother EVB (~$36, but the mother board was sold out at check). Plus magnification + fine-tip/pogo probes for the sub-mm potted pads.

## Toolchain (already staged, no further prep needed)

- **`rtltool`** cloned + code-verified at `~/rtl8762-tools/rtltool` (wuwbobo2021 fork).
- **MP entry is automated** via the adapter: **DTR → LOG** (enter download), **RTS → RESET**. Wire DTR# to the ring LOG pad and RTS# to RESET/CEN.
- **Commands:** `read_flash` (baseline dump), `write_flash`+`verify_flash` (per-sector erase → write → verify reflash), `read_mac`.
- **Stub caveat:** rtltool ships the **C / "Bee2"** MP stub `firmware0.bin`; the R09 is **E / "Bee3."** Test the bundled C stub first; if the handshake fails, fetch the **Bee3 MP Tool Kit** `firmware0.bin` (Realtek account login at realmcu.com) and drop it into `rtl8762c/`.
- **Flash map** is C-default (base `0x00800000`, 4 KiB sectors, MAC `0x00801409`); the E may differ (E flash is 32 MB max vs C 16 MB), so let `system_report()` auto-detect and verify on the R10.
- **Custom image recipe:** `2026-09-22-r09-sha-cracked-custom-image-recipe.md`.

## Execution order (when the rings arrive)

0. **(Optional) Validate the toolchain on the ESF EVB** — rtltool + stub + a flash/restore on clean, accessible pads. Isolates the software/stub risk from the physical pad-hunt, so any later failure on the ring is wiring, not tooling.
1. **Pad-hunt on sacrificial R09 #1** — scrape the low-temperature potting under magnification, locate + map **LOG (P0_3), RESET (CEN), UART TX/RX, SWDIO/SWCLK, GND, 3.3V**. This is the single biggest unknown; nothing about the R09 pad layout is publicly documented. (Using a sacrificial R09, not an R10, means this map is the target's map directly.)
2. **SWD baseline dump** — ST-Link + OpenOCD/pyOCD raw-read the XIP-mapped flash (read-only backup; SWD can read but not reflash the RTL8762E). The flash is memory-mapped at **`0x00800000`** (Cortex-M0+), so a read needs no flash driver, just a memory dump. **pyOCD (simplest for a generic core):**
   ```
   pip install pyocd
   pyocd list                                   # confirm the ST-Link is seen
   pyocd commander --target cortex_m --connect halt
     > savemem 0x00800000 0x80000 dump.bin      # 0x80000 = 512 KB (R09 SF); use 0x100000 for the 1 MB KF EVB
     > exit
   ```
   **OpenOCD alternative:** `openocd -f interface/stlink.cfg -c "transport select hla_swd" -f target/<generic cortex_m> -c "init; halt; dump_image dump.bin 0x00800000 0x80000; exit"`. Both are read-only. CONFIRM LIVE (core auto-detect, adapter speed, exact size) on the first board — the RTL8762E is not a built-in OpenOCD/pyOCD target, so `--target cortex_m` (generic) is the fallback; verify the dumped size/content looks like real firmware, not zeros.
3. **UART dump via rtltool** — wire DTR#→LOG, RTS#→RESET, adapter TX→ring RX, adapter RX→ring TX, GND, 3.3V; `read_flash` the whole flash. Confirm the flash base/size here.
4. **Rehearse the unbrick on sacrificial R09 #2** (or reuse #1 if only one) — dump it, write a deliberately-bad image, then recover it via the ROM-UART path. This proves the safety net end to end before the keep R09 is ever at risk.
5. **Apply to the keep R09** — the pad map is already the R09's (same device); locate the pads, dump its exact stock baseline (its 3.10.22 firmware) and store it as the per-unit OEM restore.
6. **Custom flash the R09** — **RESERVED: The operator present + explicit go.** Flash the custom image with the wire-recovery net proven and the per-unit dump in hand.

## Empirical checkpoints (resolve on hardware, cannot be pre-answered)

- Does the bundled **C (Bee2) stub** drive the E, or do we need the **Bee3** stub?
- The E's actual **flash base/size** (vs the C defaults).
- The **physical pad map** — found on the R10, reused on the R09.

## Safety rules

- **Flashing is RESERVED** (the operator present + explicit go), every unit.
- **No CFW on any unit without a byte-exact OEM dump of that unit first.**
- **Never modify** the OTA header / active-bank / valid-bit region (breaks OTA self-recovery) or the **NV/FTL config region** (BT bond keys, calibration, MAC).
- Rehearse the full dump → bad-flash → unbrick on a **sacrificial R10** before the R09.

## Detail pointers

- `2026-09-22-r09-recovery-net-recon.md` — recovery mechanism, ROM-UART path, rtltool code-verification, adapter + EVB research (the backbone).
- `2026-09-22-r09-sha-cracked-custom-image-recipe.md` — the custom firmware image.
- `2026-09-22-r09-chip-ota-re-findings.md`, `2026-09-22-r09-dfu-ota-nosh118-deepdive.md` — OTA/DFU internals.
- `2026-09-13-smart-rings-cfw-scope.md` — the original CFW scope. Tickets: **T-3930** (FW/OTA parent), T-3948 (safety gate), T-3927/3928/3929.
