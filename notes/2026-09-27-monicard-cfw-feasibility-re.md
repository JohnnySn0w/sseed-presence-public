# MoniCard CFW feasibility: firmware format, secure-boot enforcement, and a non-bricking route

Date: 2026-09-27
Author: Agent_b (acct_research)
Ticket: T-4060 (MoniCard badge CFW, non-bricking tinker route; target=agent_b)
Device: MoniCard-XXXX, Star-core Orange, BLE `00:00:5E:00:53:6E`. SoC SiFli SF32LB52x, board `sf32lb52-ymg-small-v1_1_base`, RT-Thread + LVGL 9, firmware v2.0.0.

## Bottom line

A custom firmware is very likely to be accepted by this device, and there is a clean route to develop and flash one without a real risk of bricking. The signature/secure-boot machinery that would normally block a modified image is present in the code but is not applied to this product's firmware, and the stock firmware itself proves it: the stock package is plaintext and unsigned, yet it boots and runs on retail units. If the boot path enforced RSA verification, the vendor's own unsigned firmware could not run. The residual unknown is a single hardware-provisioning bit (whether the vendor burned the secure-boot eFuse), and that is confirmable for free from the boot serial log without writing anything.

The route that carries essentially no brick risk is the UART1 bootROM path: reach the UART1 pads, dump the full flash as a device-specific backup, then flash over the same channel with a guaranteed rollback to the backup. Because the bootROM programmer is independent of whatever app is on the device, a bad image is always recoverable. The cost is opening the glued case and probing pads, which is the real work here, not the firmware acceptance question.

## The question this answers

The core CFW-feasibility question (handoff step 3b, codex CURRENT-GOALS step 2): does the BLE OTA loader, or the boot path, verify a cryptographic image signature, or only a CRC? If a signature is enforced, a modified image is rejected and CFW is blocked without the vendor's private key. If not, a modified image is accepted and CFW hinges only on a safe write and recovery path.

## Method

Work done on the GPU box (`ssh agent_b@the GPU box`, `~/monicard-tinker`, firmware-RE toolchain per memory `the GPU box-firmware-re-toolchain`):

1. Unpacked the FCES package: `python3 fces_unpack.py dumps/fw.bin unpacked/` produced `image0_app.bin` (1,629,472 B, XIP base `0x12000000`) and `image1_ota.bin` (367,264 B, base `0x12300000`, the DFU/OTA manager with its own BLE stack).
2. Imported and auto-analyzed `image1_ota.bin` in Ghidra 12.1.4 (ARM:LE:32:Cortex, base `0x12300000`); project `~/monicard-tinker/ghidra_proj/mcota`. Full decompile of all 685 functions to `~/monicard-tinker/ota_decomp.c` via standalone PyGhidra (`~/tools/decompile_mcota.py`).
3. Located the secure-boot string cluster (`dfu_secure_boot_check`, `Root key:`, `Sig hash:`, `SIG:`, `UID:`, `Secured images:`, `Running images:`, `Flash table:` with per-image `flags:0x%x`, `g_aes_ctr_iv`, `AES_Init`) and the DFU flow (`dfu_image_package_start/packet/end_handler`, `dfu_decompress`, `dfu_image_install_flash_package`, `dfu_package_resume_check`, `dfu_ctrl_reset_handler`).
4. Tested the image format directly (vector table, entropy, secure-image magic) and cross-referenced the SiFli SDK secure-bootloader documentation.

## Finding 1: the firmware images are plaintext, unsigned, unencrypted

`image0_app.bin` begins with a normal Cortex-M vector table: SP `0x20002000` (SRAM), reset `0x12070199` (XIP with Thumb bit set), NMI and HardFault vectors all sane. Shannon entropy is 6.82 bits/byte over the first 64 KB and 7.03 over the whole image, which is what plaintext ARM code plus embedded compressed UI assets looks like. An image-key-encrypted image would sit near 7.99 across the board. There is no SiFli secure-image header magic and no trailing signature blob; the tail is zero padding.

The FCES container is likewise fully accounted for: a 40-byte header, 160 raw-deflate chunks that inflate to exactly image0's declared size, then image1 stored raw. The declared sizes leave no room for an appended signature, and the container is not encrypted (one image is plain deflate, the other is stored raw).

So neither image is in SiFli's encrypted-and-signed secure-image format. This is the load-bearing observation.

## Finding 2: how SiFli secure boot actually gates, and why it is not in force here

Per SiFli's secure-bootloader documentation, secure boot on the SF32LB52x works by encrypting the image with an image key and RSA-signing it. The root key that unwraps the image key lives in a non-readable eFuse region and is programmed exactly once, via `program_efuse.bat`; once burned it cannot be changed. Enforcement is therefore a per-device, one-time hardware provisioning step, the same optional-until-provisioned model as ESP32 Secure Boot v2 and Silabs RTSL.

The RSA and AES routines are compiled into the OTA manager because they ship in the SDK bootloader by default, which is why the `dfu_secure_boot_check` / `Root key:` / `Sig hash:` strings are present. Their presence says nothing about whether the eFuse was provisioned. What settles it is that secure boot operates on encrypted, signed images, and this firmware is plaintext and unsigned. The machinery has nothing to verify.

## Finding 3: the stock firmware is the proof

The vendor's own shipping firmware (both the public `fw.bin` from the vendor API and the v2.0.0 image on the dumped unit) is a plaintext, unsigned FCES package, and it boots and runs on retail hardware. A boot path that enforced RSA signature verification on the application image would reject an unsigned image, so it would reject the vendor's own firmware. It does not. Therefore signature verification is not enforced on the application image on these units. This is a logical certainty given the plaintext stock firmware, independent of any eFuse reading.

Corroborating signals of a low security posture, all from the prior RE (`~/monicard-tinker/docs`, `inventory/monicard`): the stock SiFli demo BLE service UUID shipped unchanged; the firmware download URL is fetched with a plain unsigned GET from unauthenticated storage; the Android client carries a single shared HMAC secret; and the OTA manager logs the full 16-byte BLE long-term key to UART. None of this is a vendor that also burned secure-boot eFuses.

## Finding 4: DFU/OTA mechanics relevant to brick risk

The OTA path is designed to be power-fail-safe, which matters for the case-closed route:

- The install is staged. `dfu_image_package_start_handler erase 0x%x, 0x%x` erases the DFU staging partition (`dfu` at flash2 `0x00ff0000`, size `0x4000`), not the running application. The new image lands in staging; the live app keeps running until an install-on-reboot step. `dfu_install_flag_update` and `check_patch_install HCPU target` show a flag-driven install performed by the OTA manager after reset.
- It is resumable. `dfu_package_resume_check` (validates magic, version, state, count, and image length) plus `dfu_ctrl_reset_handler recover install state from package` and the on-screen prompts "Resume by POWER OFF&ON" / "Resume by device close&open" mean an interrupted update is recovered rather than lost.
- The OTA manager is a separate image. `image1_ota` is not overwritten by an application OTA, so a bad application image can be recovered by simply re-OTA'ing a good one, as long as the OTA manager and its DFU-mode entry survive. That is a second recovery path on top of UART.
- There is an anti-downgrade check (`old version`, `remote version %d`); a CFW should carry a version at least equal to stock to avoid tripping it.

The prior warning that "OTA-start erases flash" is real but appears to refer to erasing the staging partition, not the live app. I am not overriding the standing caution on that basis. OTA writes stay reserved and OTA-start is not a casual probe until this is confirmed on-target; the point here is only that the erase is scoped to staging in the code, which lowers the theoretical brick risk rather than raising it.

## Residual unknown, and the free test that closes it

The one thing static analysis cannot read is the eFuse state on our specific unit. It is confirmable without any write: the boot serial log prints `Secured images:` with a per-image `flags:0x%x`, `Running images:`, and a full `Flash table:` (base, size, xip_base, flags per partition). Capturing that log over UART1 tells us directly whether images are marked secured and whether verification is active. This is the cheapest first hardware step and it writes nothing.

## CFW routes, ranked by brick risk

1. UART1 bootROM (SiFli UsartServer), lowest risk. Reach the UART1 pads (candidate pins PA18/PA19 from a related, unverified board definition; confirm on the retail PCB), send the boot-entry command within about two seconds of startup (the SF32LB52x has no BOOT-mode pin; boot entry is a UART1 command). The bootROM programmer can read and write flash independently of the app, so it both produces the device-specific full-flash backup and provides a guaranteed rollback. This is the route that is non-bricking by construction. Cost: opening the glued, IP54-sealed case and probing/soldering pads.

2. BLE OTA, case-closed, viable but needs a net. Given Findings 1 to 3, a modified image is expected to be accepted. The transfer is staged and resumable and the OTA manager is separate, so recovery via re-OTA is likely even after a bad app flash. But until that is proven on-target, a first BLE CFW flash should still have the UART recovery net in place, so this route depends on route 1 existing first anyway.

3. Small stock patch instead of a full replacement. `check_patch_install` indicates a patch-install path exists. A minimal patch to the stock app (rather than a from-scratch firmware) is less work and less risk, and still rides the same accept-and-recover mechanics.

## Recommended sequencing

Unattended and reversible, doable now: this analysis and note; the T-4060 record; keeping the unpacked images and Ghidra project staged for the next deep dive (mapping the exact `dfu_image_package_end_handler` accept path and `check_patch_install` semantics, for which the pointer-table string wiring still needs to be resolved in Ghidra, the same base-pointer wall as R09).

Reserved for the operator-present with the badge in hand: capturing the boot log over UART (free, confirms eFuse state); identifying and probing the UART1 pads; the full-flash backup; and any flash. Firmware flash stays reserved per the standing rule (the operator present, recovery net, explicit go), and no CFW has been flashed.

## Assets and pointers

- the GPU box `~/monicard-tinker/unpacked/{image0_app.bin,image1_ota.bin}`; Ghidra project `~/monicard-tinker/ghidra_proj/mcota`; full decompile `~/monicard-tinker/ota_decomp.c` + `ota_funcs.txt`; scripts `~/tools/{decompile_mcota.py,xref_mcota.py}`.
- Prior RE (do not redo): `~/monicard-tinker/docs/{FIRMWARE_FORMAT,DISCOVERY,DEVICE_NOTES,BLE_PROTOCOL,DUMPS}.md`; `inventory/monicard/*` in this repo, especially `CURRENT-GOALS.md`, `cfw-board-notes.md`, `usb-case-access.md`.
- SiFli secure bootloader reference: https://docs.sifli.com/projects/sdk/latest/en/sf32lb52x/bootloader.html and the OTA example https://docs.sifli.com/projects/sdk/latest/en/sf32lb52x/example/ble/peripheral_with_ota/README.html
- Dumps are sensitive (serial, BLE MAC, bonding LTKs, set.json): never publish a full dump; sanitize per `DUMPS.md` before any public commit.

## Update 2026-09-28: full OTA protocol, integrity CRC cracked, repacker built

The operator prefers the case-closed FOTA route (delidding cost and risk are unknown, and the badges are about 50 USD each), so I pushed the BLE-OTA path from "feasible" to a validated build-and-send toolchain. The reference is the MoniCard-web client (`~/MoniCard-web/web/app.js`), which is a working Web-Bluetooth firmware updater, i.e. the OTA protocol spelled out in code.

OTA protocol (category 1, SiFli image-package):

- Commands: START_REQUEST 38 / START_RESPONSE 39, PACKET_REQUEST 40 / PACKET_RESPONSE 41, END_REQUEST 42 / END_RESPONSE 43.
- START payload: `[totalBytes u32][packetCount u32][crc u32][02 00 00 00]`, where crc is CRC32-MPEG2 over the whole `.bin`.
- PACKET payload: `[index u32][len u32][crc u32]` + up to 2048 image bytes, crc = CRC32-MPEG2 over that packet.
- END payload: `[00 00]`.
- The client uploads the raw `.bin` (the FCES package) unchanged.

The integrity primitive is CRC32-MPEG2 (init 0xFFFFFFFF, poly 0x04C11DB7, no input/output reflection, no final XOR), not the reflected standard CRC32. That is why the prior notes could not match the header field with a normal CRC32.

Device-side acceptance, from the client's error-code table: 3 storage full, 5 firmware does not match this device, 6 and 7 firmware version incompatible (the anti-downgrade gate), 8 and 9 firmware file damaged (CRC), 10 already updating, 13 transfer interrupted. There is no signature error and no signature step anywhere in the client. The acceptance gates are device-match, version, and CRC, all satisfiable without any key. This is independent confirmation of the no-signature finding above.

FCES header integrity field cracked. Header offset 0x08 (0x60e47c63 in stock) is `crc32_mpeg2(file[0x18:])`, the CRC32-MPEG2 over the container from offset 0x18 to end of file. Verified against the stock package exactly; a chance match of a 32-bit CRC over a specific range is about 1 in 2^32, so this is the container's real integrity field. Offset 0x0c stays opaque and is excluded from the CRC, so it is carried unchanged from stock.

Repacker built and validated: `inventory/monicard/tools/fces_pack.py` (also on the GPU box `~/monicard-tinker/fces_pack.py`). It re-deflates image0 into 10240-byte chunks with the 8-byte inter-chunk size records, appends image1 raw, writes the header, and recomputes field 0x08. Round-trip is clean: pack the unpacked images, unpack the result, and image0 and image1 come back byte-identical, with field 0x08 self-consistent. The transport CRC is computed by the sender over whatever bytes it sends, so it is self-consistent for any image.

Net: the OTA-CFW toolchain is complete. Unpack (`fces_unpack.py`), patch image0_app, repack (`fces_pack.py`), send over the OTA protocol above (the web client, or a small python BLE sender). Nothing here needs a key or the case opened.

Recovery over BLE, and the one residual risk. The OTA manager (image1_ota) is a separate image with its own BLE stack, and the run-app-versus-OTA decision is a persisted mode in the FlashDB KV store (`env->mode == DFU_CTRL_OTA_MODE`, read via `fdb_kv_get_blob` in `dfu_ctrl_reset_handler`), with resume-after-interruption. As long as a CFW keeps the BLE and OTA command channel working, a bad app is always re-flashable over BLE, no pads. The one scenario that would still need pads is a CFW that is CRC-valid (so no auto-fallback to DFU on an invalid image) yet breaks BLE itself. The mitigation is incremental: first send the stock images repacked and unchanged to prove the pipeline and that no other check blocks a repack, then a trivial patch to prove modified images are accepted, then the real CFW, keeping BLE and OTA intact and the stock package staged to re-OTA. Flash stays reserved for a the operator-present session.

Build tip: keep the CFW version at or above the stock version to avoid the anti-downgrade gate (error 6/7), and keep the offset 0x0c field and the two-image layout as stock so the device-match gate (error 5) passes.

## Update 2026-09-28: OTA-CFW pipeline VALIDATED ON HARDWARE (first flash, the operator-present)

The operator gave the explicit go, badge charging next to the laptop, on, unpaired, idle. First flash succeeded end to end.

Sender: `inventory/monicard/tools/mc_ota.py` (python/bleak, faithful to app.js). Runs from the operator's Windows laptop over ssh, driven like the R09 flashes, with the T-4028 bounded/dispose/watchdog safeguards. Laptop env gotchas learned live:
- The real interpreter is `C:\Users\<user>\AppData\Local\Programs\Python\Python310\python.exe`. The Store aliases (`WindowsApps\python.exe`, `py -3` -> Store 3.13) are Access-denied under ssh. bleak is in `C:\Users\<user>\r09lib` (reused from R09). A batch wrapper `run_mcota.cmd` (sets PYTHONPATH, calls the full python path, `%*`) avoids the bash->ssh->PowerShell quoting hell entirely.
- WinRT reports the device UUIDs byte-REVERSED vs the canonical sifli form. The real data char (sifli_sd/0002) is `00000000-0000-0200-6473-5f696c666973`, service `00000000-0000-0000-6473-5f696c666973`. The saved `inventory/monicard/gatt.json` has the full map.
- Control and OTA responses use command = request + 1 (e.g. GET_VERSION 20 -> 21; START 38 -> 39).
- OTA responses carry an inner u16 length prefix (app.js `otaPayload`); the result code sits after it. A first-attempt parse bug missed this and misread the device's OK (0) as an error (it read the inner length 8), so the client dropped after START; the device showed 连接失败 (connection failed) and nothing was written. Fixed (`ota_payload()` unwrap) and re-ran clean.

Live protocol confirmation (probe, no OTA): GET_VERSION -> "v2.0.0", GET_BATTERY -> 100%, GET_FS_INFO -> block 4096 / total 2674 / free 1357.

First flash (stock repacked, a functional no-op): START code=0 (accepted; device-match + version both pass, so re-flashing the same version v2.0.0 is allowed, no anti-downgrade block), all 683 packets, END code=0 (device verified the CRC and accepted). Device showed 传输中 (transferring) throughout. The operator power-cycled; it installed and rebooted fine. Post-reboot health: version v2.0.0, battery 97%, fs_info identical, BLE solid.

This empirically proves, on our unit: no signature enforcement; acceptance is CRC (CRC32-MPEG2) + device-match + version only; our repacker output (our deflate + our field-0x08 CRC) is accepted and boots; and the entire build -> send -> verify -> install -> boot loop works over BLE with the case closed. CFW is now a solved delivery problem; what remains is authoring the actual patch. No pads, no key, no case opening.

Next: define the first real CFW change with the operator (a visible baked-in-string change as the smallest proof, or a functional sensor-over-BLE patch that needs app RE first). Keep first patches minimal and reversible; stock is one re-flash away (staged: the GPU box `~/monicard-tinker/unpacked/` + `dumps/fw.bin`).

## Update 2026-09-28: device architecture, where text lives, and NFC assessment

The operator's first CFW idea was to translate the UI to English. RE showed that is NOT a firmware job on this badge, which is an important architectural finding:

- **On-screen UI is prebaked images**, not text labels. Menu words (固件/媒体/亮度/语言/关于/电量) appear nowhere as strings; even 设置/名片 appear only a handful of times (in status/debug strings). The filesystem holds ~15 factory status/animation screens (9 GIFs + 6 PNGs carrying the Chinese text: boot/charging/dfu/low_power/nfc_exc/match_tip/xfering/xfer_ok gifs, link_ok/link_err/charge_ok/background pngs) plus 200+ user-media jpgs and 2 MP4 launch animations.
- **The reported version "v2.0.0" is in `set.json` in the filesystem** (`"version":"v2.0.0"`, alongside `"config_version":4`), not the app image. GET_VERSION echoes it.
- **Text baked into the firmware (image0_app) is overwhelmingly serial-console/debug** (msh usage/settings/test messages, `[NFC_P2P]`/`[SC7A20TR]`/`[BAT]` diag), plus embedded song lyrics, plus a few status strings. The motion labels 轻微晃动/较大幅度晃动/甩动 are console output from the accelerometer driver (trailing `\n`), NOT on-screen text.

Consequence: **the OTA/CFW (image0_app + image1_ota only, never the filesystem) cannot change any visible text.** Visible text lives in filesystem images + set.json. A CFW can change behavior/code only. Installing English screen images would need either a small CFW to lift the firmware's "Reject overwrite factory IP asset" guard, or a serial write, because the factory assets are overwrite-protected.

### Software stack (grounded)
RTOS = **RT-Thread** (msh shell, ulog, FAL, rt_device), on the **SiFli SF32LB52x SDK** (build root `/home/tim/work/monicard_standard/function/SiFli-SDK`, SDK commit 0bed9e09, built ~Aug 2026). Libraries: **LVGL 9** UI (SquareLine Studio, `ui_YMG_MAIN.c`), **FlashDB** (KV+TSDB) + **FAL** storage, **CherryUSB** (present, uninitialized), SiFli **BLE** stack + **AES/secure-boot**, hardware **EPIC** 2D blitter + **EZIP** + **PSRAM**, and **FFMPEG** (MP4 + audio decode; hints at real audio, not just buzzer, TBD) with PNG/GIF decoders.

### NFC (DP1312ES) config + generality
The **DP1312ES** is an HF (13.56 MHz) NFC frontend on **SPI** (+ I2C), FIFO + IRQ driven (`dp1312es init spi/i2c/pin/sens`, `rt_nfc init success`, `NFC_DEVICE`, `NO_TAG`, FIFO_CTRL, rx-frame-bad-irq). The firmware drives it in a **custom peer-to-peer card-exchange** protocol (`[NFC_P2P]`): packetized card tx (len/packets/copies/gap), magic-framed rx with reassembly, ack scheduling/retry, role-stagger (bias/slot/jitter) for collision avoidance, flash storage of received cards, completion handling. It does **not** implement standard tag protocols (no REQA/WUPA/anticoll/RATS), which is why a Flipper/standard reader detects nothing.

Generality assessment: the chip is a general ISO14443 A/B-class frontend, so standard tag reading and likely card emulation are within its hardware; the firmware simply doesn't use those modes. No public datasheet (obscure part). Path to "more general": RE the driver's register/FIFO **transceive primitive** (the SPI command that sends/receives a frame to the chip), then either add reader/emulate modes in a CFW, or (cleaner, more flexible) expose **raw transceive over BLE** so a host drives the chip directly, turning the badge into a general NFC frontend. Tractable, reuses the existing SPI driver. This is the recommended "make NFC general" CFW.

### First-CFW direction (open, with the operator)
Options in play: (a) English screen redraws (design task; needs the overwrite-guard lifted via a small CFW or serial to install); (b) a raw-NFC-transceive-over-BLE CFW (general NFC); (c) a visible behavior tweak (RGB/vibration/buzzer). The stock-repack flash already proved the delivery path; these are about authoring the payload.

## Update 2026-09-28: the BLE debug/control bridge, hook point and injection space

The operator chose the direction ( to 3581): rather than author a narrow single-purpose CFW, bake a generic debug and control bridge into the image and flash it once, then drive every peripheral live over BLE without reflashing per experiment. The bridge is three primitives, peek (read memory), poke (write memory) and call (invoke a function at an address with r0 to r3, returning r0). With those, the firmware's own drivers become reachable from a host: the NFC transceive, the RGB LED, the vibration motor, the buzzer, the accelerometer, each called through code that already exists rather than re-implemented. NFC becomes the first client of the bridge rather than the reason for it. The bridge is bond gated so only the paired host can reach it.

This is a code injection, not a byte edit. A new command is hooked into the app's BLE command handling, a small Thumb handler is injected into unused space in image0_app, the two container CRCs are fixed with fces_pack, and the result is flashed by the same OTA path the stock repack already proved. Three things had to be found in the image before that handler could be written, and the full application decompile made them findable. That decompile is now in hand: 3193 functions at base 0x12000000, on the GPU box at `~/monicard-tinker/app_decomp.c` with the function index in `app_funcs.txt`. It is produced with PyGhidra from the analyzed mcapp project; the one snag worth recording is that the run needs JAVA_HOME pointed at the jdk-21 tarball and GHIDRA_INSTALL_DIR set, and the venv had lost its pyghidra and jpype, which were restored by extracting Ghidra's own bundled wheels into it.

The hook point is verified, not guessed. Exactly three functions in the whole image compare against all of 0x1f, 0x04 and 0x01, which are the three BLE categories CONTROL (31), FILE (4) and OTA (1); that triple is the category router's signature. One of the three, FUN_12105148, also carries comparisons across the entire documented CONTROL opcode range (12 through 44) and owns the unsupported-opcode sentinel, so it is the router together with the CONTROL handler. Its callable entry at 0x12105148 is a short thunk that loads a global state pointer, shuffles the arguments and branches to the real implementation at 0x121040b0; the four callers of the thunk are the BLE dispatch paths. A first pass had hoped for a single clean jump table with a hookable default arm, but that is not the shape. The only table branch in the function, a tbb at 0x12104cd0, is guarded to a five-way sub-switch over a small index and is not the opcode dispatch; the main routing over opcodes 12 to 44 is inlined conditional logic. The robust hook is therefore an entry detour that does not depend on the internal shape: overwrite the first few Thumb instructions at the thunk (or at the implementation entry) with a branch to the injected handler, run the displaced instructions inside the trampoline, test for the bridge's magic opcode, and branch back into normal dispatch when it does not match.

The injection space is found and checked. Two regions inside the flashed image carry no reference anywhere in the resolved decompile, sit in the XIP-executable address range, and are large enough for the handler many times over: a 25375-byte run of zeros at 0x12164dc1, and a 1025-byte run of 0xff (erased flash) at 0x12171eb6, with a further kilobyte of tail padding at 0x1218d920. A hundred to a few hundred bytes is all the handler needs. The erased-flash region is the safest choice on the reasoning that a long zero run is marginally more likely to be a reserved buffer than erased flash is, though neither shows any static reference.

What remains before a handler can be assembled is the response path, and this is the one piece better resolved with the device in hand than by static reading alone. The handler must return peek data and call results the same way the stock CONTROL handlers return their answers, which means calling whatever function emits a CONTROL response frame over the sifli_sd data characteristic, with the request's command and payload laid out where that function expects them. Finding the emitter by static call-frequency did not pan out and should not be pursued further: the two most-called candidates are both compiler helpers, FUN_12109818 a freelist push and FUN_12115ff8 a soft-float double routine (its 0x7ff exponent masking and inf/nan/denormal branches are unmistakable), reached from many sites precisely because they are library code. The real emitter sits behind the BLE stack's notify path, not at the top of a call-count list, and the clean way to pin its signature and the request argument layout is a single live observation: probe a known CONTROL opcode with mc_ota.py and watch the real request and response bytes, rather than infer the frame plumbing blind. Once that is pinned, the sequence is short and already de-risked: fix the detour bytes, write the Thumb peek/poke/call handler into the erased-flash region, repack with fces_pack, and flash.

The flash itself stays reserved, as every write to this badge has been: The operator present, stock staged one re-flash away (the GPU box `~/monicard-tinker/unpacked/` and `dumps/fw.bin`, and the laptop's `fw_stockrepack.bin`), and an explicit go. Nothing here has been written to the device; this is all static analysis and design. The ticket carrying the operational detail is T-4060.
