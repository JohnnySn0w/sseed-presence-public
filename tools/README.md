# tools/ — SSEED-presence device tooling

Index of the scripts here. Two device families: the **Colmi R09 ring** (root
`r09_*.py` + the `colmi/` pipeline) and the **JieLi display badges** (`badge/`).

## Layout

- **root `r09_*.py`** — standalone R09 ring tools: BLE clients (bleak-only, no
  `colmi_r02_client` dep) + the firmware RE scripts + the CFW build/flash/verify
  toolchain (`r09_build_rawppg.py`, `r09_dfu_flash.py`, `r09_emulate_stub.py`).
- **`colmi/`** — the R09 → Postgres biosignal pipeline (T-3926, resolved): reads
  HR/SpO2/steps over the UART cmd channel into a store on the hypervisor. Has its own
  README. Runs on the lab VM (`ring-vm`, venv `~/colmi`). `colmi/r09_metrics.py`
  (T-3977) adds the temp/spo2/sleep/stress/hrv decoders, live-verified and tz-aware
  (operator local tz). Recurring: `r09-sync.timer` on the lab VM pulls everything whenever the
  ring is home and free (T-3977/T-3978), and `colmi/r09_laptop_poller.py` runs as a tray
  app on the operator's laptop, spooling locally and forwarding over LAN/private network (T-3979).
- **`mote/`** — the Mote's nightly capture receiver and 30-day retention (T-6396), deployed in the database container on the hypervisor. Has its own README.
- **`badge/`** — JieLi badge identify/drive scripts. Has its own README. Runs on
  the machine with a BT radio near the badges (the operator's Windows laptop, `py`).

## Root R09 tools

BLE clients (need `bleak`; run where a BT radio can reach the ring — the lab VM
`~/colmi/bin/python`, or the operator's laptop):

| script | ticket | what it does |
|---|---|---|
| `r09_raw_accel.py` | T-3975 | stream RAW 3-axis accel: `A10404` raw-on → `A103` notify (12-bit XYZ). **Writes** the benign raw-on/off toggles. Offline decoder self-test built in. |
| `r09_temp.py` | T-3974/T-3976 | read body TEMPERATURE (historical big-data `0x25` + passive live cmd-115/type-5 drain), plus `--enable-temp`/`--disable-temp` (T-3976): the one config write, `CMD_AUTO_TEMP_PREF 0x3a`. `--self-test` runs the decoders + the enable-cmd offline. See overlap note below. |

Firmware RE (run on the GPU box; env `GHIDRA_INSTALL_DIR` + `JAVA_HOME` +
`PYTHONPATH=~/pyghidra_libs`; reuse the saved `r09proj` read-only):

| script | what it does |
|---|---|
| `r09_ghidra_decompile.py` | PyGhidra: dump full C for all 452 functions → `r09_decomp.c` + `r09_funcs.txt`. The headless-decompile workaround (both GhidraScript routes are walled on the GPU box). |
| `r09_ghidra_xref.py` | query Ghidra's ref DB + findBytes for the biosignal-string pointers. |
| `r09_resolve_refs.py` | SymbolicPropogator ref-resolution attempt (BUGGY: read-only, no txn — kept for history). |
| `r09_resolve_refs2.py` | the corrected version (writable copy + transaction + getReferencesTo). Confirms the VC30F/HR string refs are NOT reachable by automated propagation → interactive Ghidra needed. |

## R09 CFW tools (raw-PPG + battery-mV patches, T-3973; the GPU box, `PYTHONPATH=~/kslib` = keystone+capstone+unicorn)

| script | what it does |
|---|---|
| `r09_build_rawppg.py` | build the raw-PPG CFW image: hook `bl 0x8339b2`@0x835c06 → a 58B `a1 06` emit stub @0x8465c0; regenerates the cracked payload-SHA/len/body-sum. `<stock.bin> <out.bin>`; self-verifies the stock SHA first, then the patched image. |
| `r09_dfu_flash.py` | BLE-DFU flasher (Nosh118 protocol: `0xBC` frame + CRC16-MODBUS + init metadata + 1024B chunks / 240B slices). `--dry-run` is the default; live transmit gated behind `--flash --confirm` (**RESERVED**: The operator present + go). `--self-test` offline. |
| `r09_emulate_stub.py` | Unicorn proof the hook is safe: runs the stub against real firmware bytes, verifies the correct `a1 06` emit + r4-r7 preservation + the displaced timestamp call + clean return. `<image.bin> [stub\|hook]`: `hook` starts at the patched `bl`, so it works for any stub placement. |
| `r09_build_battery.py` | battery-mV rider: hook @0x827678 in the voltage-to-% curve → `a1 07` emit of raw vbat, redoes the 2 displaced insns. `<stock.bin> <out.bin>`. Detail: `notes/2026-09-25-r09-rawbatt-mv-emit.md`. |
| `r09_emulate_battery.py` | Unicorn proof for the battery stub (one `a1 07` emit with the firmware checksum, r5/r2 effects intact, AAPCS-safe, returns to 0x82767c). `<image.bin> [stub\|hook]`. |
| `r09_build_combined.py` | both hooks + both stubs in one image, integrity regenerated once (PPG stub keeps 0x8465c0, battery stub 0x8465fc). The flash-#2 image; flash #1 is PPG-only. |
| `r09_ppg_capture.py` | battery-drain logger + raw-PPG capture, built for a long unattended run: periodic battery sampling (a drain CURVE), realtime-HR keepalive (`--trigger-hr`), auto-reconnect on link blips, timestamped log file. BASELINE on stock FW (0 a1 06 packets, real drain) and TREATMENT post-CFW use the SAME tool, apples-to-apples. Reads battery via CMD_BATTERY 0x03; decodes the `a1 06` stream (CMD_BATTERY/realtime-HR are vendor reads/toggles, no flashing). `--self-test` offline. |

Flash target = a sacrificial second R09 (the operator buying one). The send self-gates on BLE-connected
state, so the emit is a no-op when disconnected. Detail: `notes/2026-09-24-r09-ghidra-cfw-plan.md`.

## Notes

- **`r09_temp.py` vs `colmi/temp_probe2.py`:** both target R09 temperature.
  `temp_probe2.py` is a `colmi_r02_client`-based capture probe; `r09_temp.py` is
  the standalone-bleak reader with the full decoders + the historical big-data
  path. **Hardware-tested 2026-09-24:** the ring (MAC `00:00:5E:00:53:02`,
  `R09_XXXX`, reachable from the lab VM) connects, but the historical big-data notify
  (`de5bf729`) fails `ATT 0x0e` on this RT09_3.10.21 firmware, and temp needs the
  on-ring measurement setting enabled (a write) + worn. See ticket T-3974.
- Arc notes: `notes/2026-09-24-r09-ghidra-cfw-plan.md` (RE + CFW plan, emit path),
  `notes/2026-09-13-smart-rings-cfw-scope.md` (temp/HRV scope),
  `notes/2026-09-22-r09-biosignal-pipeline-poc.md` (the colmi pipeline).
