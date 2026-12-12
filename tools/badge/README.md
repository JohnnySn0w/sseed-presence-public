# tools/badge — BLE badge scripts (SSEED-presence)

> Note: the `.patch` files referenced here are not included in this public snapshot.

Small, self-contained scripts used to identify and drive the display badges (see `inventory/` for the devices and `notes/2026-09-21-badge-hacking-runbook.md` for the plan/findings). They run on the machine that has a Bluetooth radio near the badges (currently the operator's Windows 11 laptop, native `bleak` — no BlueZ/WSL needed).

**Interpreter:** on the Store-Python laptop use the launcher `py` (real Python 3.13); `python`/`python3`/`pip` are Store stubs, so use `py -m pip`.

## Read-only recon (safe — scans/reads only, no writes)

- `phase0_scan.py [seconds]` — BLE scan; lists every advertising device with RSSI, MAC, name, service UUIDs. `py phase0_scan.py 10`
- `gatt_enum.py <MAC>` — connect and list a device's GATT services + characteristics (no value reads, no writes). `py gatt_enum.py 00:00:5E:00:53:4A`
- `dis_read.py <MAC>` — read the Device Information Service strings (manufacturer/model/serial/firmware) + battery. `py dis_read.py 00:00:5E:00:53:5B`

Install for these: `py -m pip install bleak` (or use the isolated lib below, which already includes bleak).

## Driving a ZRun badge (stock protocol, Tier 1 — display content, NOT firmware)

`run_e87.py` is a thin wrapper around the `e87` CLI (`jumpingmushroom/e87_badge`). **Install e87 isolated** so it never disturbs the machine's global Python (on this laptop a global install upgraded `bleak` and broke `esphome`):

```
py -m pip install --target tools/badge/e87lib git+https://github.com/jumpingmushroom/e87_badge@v0.1.14
```

Then run (the wrapper adds `./e87lib` to `sys.path`, or set `E87LIB` to point elsewhere):

```
py tools/badge/run_e87.py info    --address 00:00:5E:00:53:4A
py tools/badge/run_e87.py text    "HELLO" --address 00:00:5E:00:53:4A
py tools/badge/run_e87.py image   pic.png --address 00:00:5E:00:53:4A
```

`e87lib/` is a pip target dir (machine-specific, gitignored) — do not commit it.

### `qix_push.py` — image push over ZRun's QIX stack (the one that actually renders on E92/H01)

`e87` speaks the JieLi RCSP/AE01 stack and stalls on the image push for this badge family. The
ZRun app actually pushes images over its own **QIX** stack (service `C2E6FD00`, write `FD02`,
notify `FD01`), an OTA-style badge-driven transfer with **no auth gate**. `qix_push.py`
implements that, ported byte-for-byte from the decompiled app. Full protocol +
provenance: [`notes/2026-09-29-h01-qix-image-push-protocol.md`](../../notes/2026-09-29-h01-qix-image-push-protocol.md).

Inspect the blob it will send, no radio (needs only Pillow — safe anywhere):
```
python3 tools/badge/qix_push.py pic.png --dry-run --width 360 --height 360
```
Live push (RESERVED — the operator present, badge awake, his phone Bluetooth OFF, one client only):
```
py -3.10 -m pip install --target C:\Users\<user>\qixpushlib bleak pillow   # once, isolated
$env:PYTHONPATH="C:\Users\<user>\qixpushlib"
& C:\Users\<user>\AppData\Local\Programs\Python\Python310\python.exe tools\badge\qix_push.py `
    pic.png --address 00:00:5E:00:53:8C --width 360 --height 360
```
Bounded-BLE guards are built in (connect/notify timeouts, `async with` disconnect, a hard
`--watchdog` force-exit) per the T-4028 near-brick lesson. GIF/AVI use the same transport with
a raw-file body and fileType 12 (not yet wired into this CLI; see the note). No firmware is
touched by this tool.

Known badge MACs: E92 `00:00:5E:00:53:4A`, H01 `00:00:5E:00:53:8C`, SuperBand BG02 `00:00:5E:00:53:5B`.

**Safety:** everything here is read-only recon or stock-protocol display pushes. No custom firmware is flashed to any unit before a byte-exact OEM dump of that unit exists (see the runbook's Phase 2 gate).

## Building custom firmware (sudo-free, on the Linux build seat)

The DG01/E87 custom firmware is built from the ElectronicCats `jieli-ble-badge-research` repo (JieLi SDK submodule + `badge-menu.patch` + pi32v2 clang), on the Linux build seat, not the laptop. Its scripts and the SDK Makefile assume the toolchain lives at `/opt/jieli`, created by a `sudo` symlink. On a seat without passwordless sudo, apply `jieli-build-sudofree.patch` to the ecats clone so the build honors a `JIELI_ROOT` env var instead. (The SDK Makefile builds `CC := $(TOOL_DIR)/clang` as an absolute path, so the patch also passes `TOOL_DIR=` on the make line, where a command-line assignment overrides the makefile's `:=`.)

```
git -C <ecats-clone> apply /path/to/jieli-build-sudofree.patch
cd <ecats-clone>
git submodule update --init --depth 1 tools/community-re/jieli-sdks/e_badge_707_sdk_200
./scripts/setup-jieli-toolchain.sh                              # extracts to tools/jieli-toolchain (symlink now best-effort)
./scripts/setup-badge-build.sh --skip-toolchain --chipkey none  # applies badge-menu.patch + downloads postbuild tools
JIELI_ROOT=$PWD/tools/jieli-toolchain \
  ./scripts/build-badge-fw.sh --board dg01 --ota --chipkey b165
```

Output: `firmware-builds/custom-fw-dg01-<utc>.ufw` (RCSP path, `qix rcsp-flash`) plus a `-qix.ufw` (Qix custom-to-custom, no battery gate). Full journey in the runbook's "Phase 2/3 build" section. Note: the post-build tools ARE required for DG01, whose OTA image is the native `update.ufw` (only the E87 app-only path can skip them).

## Status (2026-09-29)

Phase 0 (identify) done. Phase 1 stock display push RESOLVED: the `e87` stall was the wrong
stack, not a windowing quirk — the ZRun image push is the QIX protocol, now implemented in
`qix_push.py` (byte-building + frame codec validated by dry-run and a build→parse round-trip;
the live push to a badge is reserved for the operator-at-laptop). Phase 2/3: the first DG01
custom-firmware image is built and verified on the Linux seat (geometry check passed). SuperBand
V1.5 flash attempt bricked-to-BLE-unreachable on the V1.1 profile gap; E92 is the clean CFW
target (e87 prebuilt staged). Flashing remains RESERVED; no firmware written this arc.
