# Colmi R09 tools

This directory contains Bluetooth LE discovery and diagnostics for the Colmi
R09 smart ring. Start with [read-only discovery](#read-only-discovery) below
or the [BLE capture playbook](../../notes/2026-09-22-r09-ble-capture-playbook.md).
The private database ingest, scheduled sync, and laptop poller are outside
this snapshot.

## Included diagnostics

- [probe.py](probe.py) scans for the ring and reads standard device information.
- [gatt_enum.py](gatt_enum.py) lists services and characteristics.
- [gatt_dump.py](gatt_dump.py) also reads characteristic values.
- [read_info.py](read_info.py) reads the ring identity and readable vendor characteristics.
- [rssi.py](rssi.py) measures advertisement signal strength.

Keep the ring close and close other apps that might hold its BLE connection.
Live heart rate and oxygen measurements require skin contact. The
[test_ble_bounded.py](test_ble_bounded.py) checks cover time limits for BLE scans.

## Raw-PPG reverse-engineering (T-3973)

Goal: expose a raw optical/PPG waveform over BLE. Full RE index (protocol, QRing/Oudmon
command map, everything tried, artifact locations, replication steps):
[`notes/2026-09-26-r09-native-ppg-re.md`](../../notes/2026-09-26-r09-native-ppg-re.md).

Key results (see the note's dated sections for the full chain):
1. **No native raw-waveform command.** This PPG-only R09 has `supportEcg=false`; the ECG/
   single-measure path is unsupported and every stock command route was exhausted.
2. **The `conn-state 0x02` "gate" was a red herring** (= GAP-connected, always open). The real
   reason the a1-06 CFW never egressed: `SEND_FN` (`FUN_0082c8ac`) enqueues to a ring that is
   **drained by ROM** (event 0xd000e; the consumer is not in the overlay and we have no ROM dump),
   and a1 frames never reach BLE via it. **CFW options 1 & 2 (emit a1-06 via SEND_FN) are dead.**
3. **EGRESS RESOLVED → option 4.** `FUN_0082c4e0 → FUN_0083a3c6` is an overlay-resident, UNGATED
   GATT-notify to **de5bf729** (the big-data channel), egress PROVEN by the working `r09_full_sync`.
   The path forward is a CFW that hooks the live optical sample (SRAM `0x209ccc`) and emits it as a
   `BC` frame via `FUN_0082c4e0`.

The experimental option-2 image is unsuitable for flashing. Device-specific
verification, a recovery method, and operator approval are prerequisites
for any flash.

RE tools (all bounded scans + `os._exit` one-shot watchdog per T-4028):
- `r09_ecg_measure.py` — triggers the Oudmon single-measure-ECG big-data command (opcode 120) on
  `de5bf728` (write `de5bf72a`, notify `de5bf729`); confirmed the protocol but no ECG samples.
- `r09_bond_test.py` — LESC bond/pair then connect and count a1-06; ruled out encryption/bonding.
- `r09_raw_probe.py` — one-connection probe (forces+confirms encryption, cmd 60 support, cmd 105
  HR/ECG, cmd 108); exhausted the native routes.
- `r09_spo2_rawppg.py` — fires SpO2 + one-key spot measurements and counts a1-06; showed the
  option-1 hook is on an ECG-spot path this ring lacks (a1-06=0 even worn).
- `r09_a1_egress_check.py` — subscribes ALL notify chars during realtime HR; the pre-flash gate
  that caught SEND_FN never egressing a1 (0 a1 frames on any char).
- `r09_build_rawppg_rt.py` — offline CFW builder for option 2 (produces the DUD above; kept for
  its SHA/body-sum/stub machinery, which the option-4 builder will reuse). NEVER flashes.
- `r09_rawppg_stream.py` — **receive side for the option-4 CFW**: subscribes de5bf729, starts
  realtime-HR to keep the optical loop running, decodes `BC`/opcode-`0xF0` frames carrying
  ch0/ch1 from `0x209ccc`. Contract documented in the file; parser unit-tested. Not yet useful
  until the option-4 CFW is flashed.

## Initial laptop investigation (2026-09-21; historical)

Target: the owned **Colmi R09, size 10, gold**, confirmed by its box label.
Inventory notes are not published.
Merged from `codex/colmi-r09-cfw` into main on 2026-10-02. The remaining-work list below records the initial investigation; newer results are documented above and in the dated RE notes.

## Hardware finding (2026-09-21)

The [manufacturer's R09 specifications](https://www.colmi.info/products/colmi-r09-smart-ring)
list **Realtek RTL8762 ESF**. This supersedes the earlier RF03 inference from
shared BLE client code. It is vendor evidence, not verification of our physical
unit; a shared app protocol does not establish the processor or flash layout.

[ATC_RF03_Ring](https://github.com/atc1441/ATC_RF03_Ring) provides research and
firmware for BlueX RF03 rings. Its [OTA writer](https://atc1441.github.io/ATC_RF03_Writer.html)
cannot validate firmware compatibility. Do not apply its R02 images to this R09
on the strength of the model name or shared protocol. No compatible R09 CFW image
has been established in this investigation yet.

## Read-only discovery

Python 3.10+ and [Bleak](https://bleak.readthedocs.io/) are required. From the repo root:

```powershell
py -3.13 -m pip install -r tools/colmi/requirements.txt
py -3.13 tools/colmi/probe.py --name R09
py -3.13 tools/colmi/probe.py --address "00:00:5E:00:53:FF" --output scratch/colmi-r09-gatt.json
```

Replace the example address with the ring's actual address. A scan without
`--name` lists all advertisements, useful when a device has an unexpected name.
The tool never automatically connects to a name match. With an explicit address
it enumerates GATT services and reads only standard Device Information fields
(model, firmware, hardware, software, manufacturer). It sends no vendor commands,
firmware writes, reset commands, pairing requests, or notification subscriptions.
Individual identity read failures are recorded in JSON; a failed scan/connection
exits nonzero. Captures can contain device identifiers: keep them in ignored `scratch/`.

Wake/charge the ring, keep it near the laptop, and close Q Ring to free its BLE
connection. No advertisement does not prove an absent or unsupported device.

## Laptop access and next steps

On 2026-09-21 the Windows host reported a healthy MediaTek Bluetooth Adapter and
running Bluetooth Support Service. Python 3.13 and Bleak were already installed.
A 12-second scan succeeded with 24 BLE devices; none had a name containing
`ring`, `colmi`, or `r09`. The restricted Codex shell could not enumerate PnP
devices; approved host execution could enumerate hardware and scan successfully.
A subsequent scan found `R09_XXXX`; connection, service enumeration, and standard
identity reads succeeded. Reported hardware: **`RT09_V3.1`**. Reported firmware:
**`RT09_3.10.22_260420`**.
This is an observed nearby R09; physical ownership has not been independently
confirmed. The identity strings do not by themselves prove the exact silicon.

Observed vendor services: `6e40fff0-b5a3-f393-e0a9-e50e24dcca9e`,
`de5bf728-d711-4e47-af26-65e3012a5dc7`, and `0000fee7-0000-1000-8000-00805f9b34fb`.
The `de5bf728` service matches the QRing DFU/big-data transport documented by
Realtek RT02 researchers. R09 update commands and recovery remain untested.

## Stock firmware inspection

See [current OTA findings](../../notes/2026-09-21-colmi-r09-realtek-ota.md) for
sources, verified container fields, and remaining recovery questions. The vendor
serves `RT09_3.10.21_251107` for this hardware; the installed `.22` image has not
been obtained. The older file is an analysis base, not a proven rollback.

```powershell
# Installed version: currently returns no upgrade.
py -3.13 tools/colmi/firmware.py lookup --hardware RT09_V3.1 --firmware RT09_3.10.22_260420
# Older query baseline exposes the available stock image; does not change the ring.
py -3.13 tools/colmi/firmware.py lookup --hardware RT09_V3.1 --firmware RT09_3.10.00 --output scratch/r09-ota.json
# Inspect locally obtained bytes and enforce the expected identity.
py -3.13 tools/colmi/firmware.py inspect scratch/RT09_3.10.21_251107.bin --hardware RT09_V3.1 --firmware RT09_3.10.21_251107
py -3.13 -m unittest discover -s tools/colmi -p test_firmware.py -v
```

`firmware.py` uses only the Python standard library. Lookup contacts the vendor
with model/version/platform, keeps its application token in memory, and saves no
credentials. It does not download binaries automatically. Inspection is offline,
returns nonzero for failed container/identity checks, and always reports
`flash_ready: false`: nested integrity policy and recovery are not yet validated.

## Remaining work

1. Capture the owned ring's advertisement, GATT map, and firmware identity.
2. Identify its OTA implementation and obtain the matching stock firmware plus
   a recovery method. Confirm processor, memory layout, image headers, and any
   signature requirements from this unit's evidence.
3. Determine whether a Realtek CFW port or a verified alternative hardware path
   applies. Preserve the R09 temperature sensor when choosing drivers.
4. Build and review an exact-unit firmware candidate and recovery procedure
   before attempting a flash. BLE discovery alone is not firmware compatibility.

