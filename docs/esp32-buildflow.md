# ESP32 build flow

**Current validation:** see the [2026-11-01 Mote hardware bring-up](../notes/2026-11-01-mote-p0-hardware-bringup.md). The independent smoke image and dedicated Muse B image now build, flash and boot on the physical unit through the hypervisor/the build host. Serial evidence passes PSRAM and the initial display, touch, audio, Wi-Fi and BLE initialization gates. Visual/manual peripheral checks and AEC remain open.

## the hypervisor headless environment

The operator selected the Linux path on 2026-11-01 and connected the physical 1.85B to the hypervisor. the build host (`badge-cfw`) is the headless build/serial container: Debian 12, 4 vCPU, 4 GB RAM, 30 GB disk, Docker enabled, and the pinned ESP-IDF 6.0.1 image from `tools/esp32/toolchain.json` cached locally. The container remains `onboot=0`; start it deliberately with `pct start 208` when firmware work begins.

The target unit is passed into the build host by its USB serial identity, not a changeable `ttyACM` number:

```text
/dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_00:00:5E:00:53:F4-if00
```

the hypervisor maps that path as the build host `dev0`, owned by root/dialout with mode `0660`. A second Espressif device is present on the host, so scripts must use the by-id path above rather than selecting the first ACM port.

Native serial tools live in `/opt/esp-tools/venv`, pinned to esptool 5.6.0. The LXC device mapping does not expose the host's USB sysfs metadata to pyserial, so esptool cannot infer that this is native USB Serial/JTAG. Pass `--before usb-reset` explicitly; the default reset sequence can open the port but times out on writes:

```bash
/opt/esp-tools/venv/bin/esptool \
  --chip esp32s3 \
  --port /dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_00:00:5E:00:53:F4-if00 \
  --before usb-reset --after hard-reset flash-id
```

the build host's `dev0` passthrough binds the device node's major:minor at container start. If the Mote re-enumerates as a different ttyACM minor (for example after `usb1-port10/disable` on the host), the node in the build host goes stale (ENXIO) and can't be replaced from inside; `pct reboot 208` rebinds it. Disabling the root-hub port does not cut VBUS (the ports are ganged), so it cannot simulate battery operation.

That read-only probe passed on 2026-11-01 and identified ESP32-S3 revision 0.2, 8 MB PSRAM, 16 MB quad flash at 3.3 V, and MAC `00:00:5E:00:53:f4`. It resets and interrogates the ROM loader but does not write flash.

Muse 1.85B (Mote) builds on the build host read the overlay at `/root/esp-build/muse-185b/overlay-ptt`; push `firmware/muse-185b` there with `tools/esp32/build-host/sync-overlay.sh` (`--check` only verifies the hashes), then run `tools/esp32/build-host/build-ptt.sh` (copied to `/root/build-ptt.sh`): it builds the gated image incrementally in the `sseed-presence-muse-185b` docker volume (`TAP=1` adds the debug-tap image) and writes only the flashable package to `/root/esp-build/muse-185b/voice-ptt`. the hypervisor's single SSD has a write budget (T-6059): an unchanged rebuild writes about 7 MB, but switching variants or overlays re-extracts the managed components and forces a full ~3 GB rebuild, so avoid flip-flopping between build configs and keep one-off diagnostic build trees out of the volume once their ELF is saved.

The private repository is staged at `/root/sseed-presence` from a bundle of main. Until the build host receives separate read-only Git credentials, refresh it with a new bundle rather than copying an agent or operator SSH key into the container.

The no-peripheral P0 smoke target built successfully in the pinned container after the setup reboot. Keep generated work outside the repository:

```bash
cd /root/sseed-presence
image=$(python3 -c 'import json; print(json.load(open("tools/esp32/toolchain.json"))["image"])')
install -d -m 0755 /root/esp-build/p0
docker run --rm \
  -v /root/sseed-presence/firmware/esp32-p0:/input:ro \
  -v /root/esp-build/p0:/work \
  "$image" bash -lc \
  'rm -rf /work/source && cp -a /input /work/source && cd /work/source && idf.py build'
```

The smoke image was deliberately flashed after two byte-identical fresh 16 MB factory reads were saved in the build host and copied to the hypervisor host. It booted with stable heartbeats and reported `8386192/8388608` PSRAM bytes free. The current smoke app is 170,240 bytes, SHA-256 `e3922b3219d9414a87e0ac35f6497795858513a49fffa43ae42787f38f2af9b0`.

The fresh recovery image is `/root/esp-backups/mote-factory-<device-mac>-16mb.bin` in both the build host and the hypervisor host, SHA-256 `df08fa129bed3145407b04b46442873a3ae3741f85e8e816b562974b95b34bdc`. It differs from the earlier Windows backup recorded below; the cause was not partition-diffed, but the two fresh reads match exactly. A restore remains untested.

The selected firmware target is Muse with a dedicated 1.85B overlay. Run `./tools/esp32/build-muse.ps1` for that target; see [the port README](../firmware/muse-185b/README.md). This stages the pinned sibling SDK with our tracked B files and builds without a Meta service token. It packages into `scratch/esp-build/muse-185b/package/`. It never uses the C profile as a B target.

`firmware/esp32-p0` remains a hardware-neutral S3 boot/PSRAM smoke image for validating the toolchain. It logs chip/flash/heap information and a heartbeat. It does not exercise the panel, audio, SD, battery gauge or radios. The commands in the next section build this smaller smoke target.

## Build and package

Install/start Docker Desktop with its Linux engine, then run from this repository in PowerShell 7:

```powershell
./tools/esp32/build.ps1 doctor
./tools/esp32/build.ps1 build
./tools/esp32/build.ps1 package
```

`build` compiles and packages; `package` only repackages the existing successful build. The toolchain is ESP-IDF 6.0.1, matching the reviewed Muse revision. The image reference is recorded in `tools/esp32/toolchain.json`; use its digest pin when updating the toolchain, not `latest`. Docker supplies CMake, Ninja, the S3 compiler and IDF Python dependencies. See [Espressif's container documentation](https://docs.espressif.com/projects/esp-idf/en/v6.0.1/esp32s3/api-guides/tools/idf-docker-image.html).

Source is mounted read-only. Only the P0 project and its build output enter the container, excluding repository credentials and factory backups. There is no device access during a build.

After editing `sdkconfig.defaults`, run `./tools/esp32/build.ps1 build -FreshConfig` to regenerate configuration from defaults. Ordinary builds preserve the generated configuration for incremental work.

Outputs:

- `scratch/esp-build/p0`: incremental CMake/Ninja build, generated configuration and ELF.
- `scratch/esp-build/packages/p0`: flash binaries with the directory layout/offsets from IDF's `flasher_args.json`, ELF, generated sdkconfig, provenance and SHA-256 manifest.
- `provenance.json`: IDF/image reference, repo revision, hashes of the actual project inputs (including uncommitted edits), and UTC build time.
- `sha256.json`: hashes of the packaged files. The checksum file is not a cryptographic signature.

Both directories are ignored by Git. Run the same script from Ubuntu PowerShell in CI. Reproducibility here means pinned toolchain and recorded inputs; byte-identical binaries across builds are not yet asserted. Build timestamp and repository state can affect outputs.

## USB backup, flash and logs on Windows

Keep serial operations native on Windows: Docker Desktop does not directly expose COM3 to the Linux build container. The current unit was detected on COM3 with MAC `00:00:5E:00:53:f4`; recheck ports after reconnecting.

The session's working Python/serial tools are `scratch/monicard-venv/Scripts/python.exe` with dependencies under `scratch/esp-bringup/python-deps` (esptool 5.6.0). For a new seat, install esptool 5.6.0 in a local Python virtual environment first. These existing scratch paths are machine-local conveniences, not build dependencies.

```powershell
$env:PYTHONPATH = (Resolve-Path scratch/esp-bringup/python-deps).Path
$espPython = (Resolve-Path scratch/monicard-venv/Scripts/python.exe).Path
& $espPython -m esptool --port COM3 flash-id
```

Before any write, preserve this unit's complete 16 MB factory image. The existing backup is `scratch/esp-bringup/factory-<device-mac>-16mb.bin`, SHA-256 `96a6dd2449b7c84727fed6d1b57a780124eb80f8a172433a7761e6d1ff4111c2`, with a sibling `.sha256` file. Read completed successfully; restoration has not been tested. It stays outside Git and is not part of the distributable package.

Build/package never flashes. When deliberately testing a built image, inspect `provenance.json`, verify packaged checksums, confirm the target unit and backup, then use IDF's generated arguments from **inside the package directory**:

```powershell
Push-Location scratch/esp-build/packages/p0
try {
    $checksums = Get-Content sha256.json -Raw | ConvertFrom-Json
    foreach ($entry in $checksums.PSObject.Properties) {
        if ((Get-FileHash -LiteralPath $entry.Name -Algorithm SHA256).Hash.ToLowerInvariant() -ne $entry.Value) {
            throw "Artifact checksum mismatch: $($entry.Name)"
        }
    }
    & $espPython -m esptool --chip esp32s3 --port COM3 --baud 460800 write-flash '@flash_args'
    if ($LASTEXITCODE -ne 0) { throw 'Flash failed' }
} finally { Pop-Location }
& $espPython -m serial.tools.miniterm COM3 115200
```

The literal quoted `'@flash_args'` is passed to esptool, not expanded by PowerShell. Leave miniterm with Ctrl+]. Close serial monitors before flash/backup operations. A basic terminal provides logs without ELF backtrace decoding; use native ESP-IDF monitor when that is needed. P0 defaults route the console through native USB Serial/JTAG.

## Muse B validation and physical flash

Validation on 2026-11-01: a clean pinned-container build of the dedicated B overlay completed all 2,202 steps. Generated configuration selected the B board, ESP32-S3, 16 MB flash, octal PSRAM, native USB console and an empty service token. The dependency lock remained byte-identical. esptool validated the signed 2,166,784-byte app, and every generated flash artifact was written and hash-verified on the physical unit.

The reset-from-start monitor capture identifies the exact 1.85B board, initializes 8 MB PSRAM, creates the ST77916 panel, starts the 360×360 LVGL UI, detects the CST816S touch controller, opens ES8311/ES7210 audio with both mic inputs at 16 kHz, scans Wi-Fi and advertises over BLE. Stable heartbeats continue after initialization. These logs validate electrical/driver initialization, not correct visible pixels, touch coordinates or audible acoustic output.

ESP-IDF 6.0 does not accept the former `idf.py -j` placement. `build-muse.ps1` passes its `-Jobs` value through `CMAKE_BUILD_PARALLEL_LEVEL` and invokes `idf.py` without `-j`.

Keep Muse in its separate repository. The tracked B overlay implements the initial reset, amplifier, gauge and panel differences from the [parity review](../notes/2026-10-31-meta-muse-gadget-sdk.md). The staged source and dependency lock belong to this target only. The build is intentionally token-free at the operator's request. Pairing with Meta's service is outside the bring-up flow. The smoke project's simple partitions/configuration are not the final OTA, audio-model or storage layout.

## Flash and monitor from a laptop (Mote)

Builds stay on the build host. To flash or watch the Mote from the operator's laptop (or any machine with Python and esptool 5.x), copy the build directory, the one with `flash_args` (e.g. the build host `/root/esp-build/muse-185b/voice-ptt`), to the laptop and run `tools/esp32/mote_flash.py --port COMx --package <dir>`. It refuses a package with missing files or a bad `muse-gadget.bin`, and it refuses any chip whose MAC isn't the Mote's (00:00:5E:00:53:f4). It writes exactly what `flash_args` lists, so NVS and its Wi-Fi credentials are untouched, and esptool hash-verifies the write. Use `--dry-run` to stop after the checks.

`tools/esp32/mote_monitor.py --port COMx` shows and logs the serial output. It opens the port without resetting the board (DTR and RTS held low) and sends only `>`-prefixed commands, with shortcuts `:gauge`, `:gauge.reset`, `:sd`, `:status` and `:mode auto|live|capture`. SSEED images ignore bare keys, so a plain terminal can no longer trigger the built-in voice test by accident. For a bounded physical handoff, `--wait-port absent`, `--wait-port present`, or `--wait-port cycle --wait-timeout 120` polls Windows' serial enumeration directly, normalizes case and CRLF, reports each transition, and exits nonzero on timeout.
