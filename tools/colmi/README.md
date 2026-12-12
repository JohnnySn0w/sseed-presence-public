# tools/colmi — Colmi R09 biosignal pipeline (the hypervisor)

> Note: the database ingest, dashboard and laptop-poller pipeline described below is not included in this public snapshot.

Reads the Colmi R09 smart-ring's biosignals over BLE into a Postgres store on
the hypervisor. See the full build + gotchas in
[`notes/2026-09-22-r09-biosignal-pipeline-poc.md`](../../notes/2026-09-22-r09-biosignal-pipeline-poc.md).
Arc ticket: T-3926 (resolved) under T-3924.

Topology: ring (BLE) -> the lab VM `ring-vm` (reader) -> Postgres in the database container
`ring-sensor` (store). Reach: `ssh -J root@198.51.100.24 agent_b@203.0.113.198`.

## Files

- `pg_bootstrap.sh` — bootstraps the store INSIDE the database container. Run once:
  `ssh root@198.51.100.24 'pct exec 206 -- bash -s' < pg_bootstrap.sh`.
  Idempotent; generates the writer password into `/root/ring_db.env` (never
  printed). Creates DB `biosignals`, role `ring_writer`, the `ring_biosignals`
  table, and the `uq_ring_sample` unique index. Uses TimescaleDB if available,
  else plain Postgres (trixie has no Timescale package yet).
- `ring_schema.sql` — the table definition on its own (reference / re-apply).
- `ring_ingest.py` — runs on the lab VM (venv `~/colmi`). Reads env from
  `~/ring_db.env`. Modes:
  - `--selftest` — prove the VM->store write path (no ring).
  - (default) — connect to the ring, read battery + device info + HR log +
    realtime HR/SpO2 + steps, insert `ON CONFLICT DO NOTHING`.
  - `--show N` — dump the N most recent rows + per-metric counts.
- `gatt_dump.py` — read-only GATT profile dump that also READS each readable
  characteristic's value; heavier, can drop on a marginal link. NO writes.
- `gatt_enum.py` — read-only GATT enumeration (services/chars/descriptors, no
  value reads); lighter than `gatt_dump.py`, survives a marginal link. Use this
  to map the OTA/DFU surface (custom service `de5bf728…`, Tencent `0xFEE7`).
- `read_info.py` — read-only pull of the ring's identity + readable vendor
  characteristics (HW/FW/serial/System ID, FEE7 chars) to fingerprint the chip.
- `rssi.py` — measure the ring's advertisement RSSI via a bleak scan (radio /
  placement diagnostics; ~-66 dBm at 2-3in with the current BCM dongle).
- `temp_probe2.py` — read-only probe of the temperature path: cmd 115 is the
  Device-Notify channel (returns a status byte, not temp); temp needs the
  on-ring measurement setting enabled (a WRITE) + worn. Captures all packets.

See the RE deep-dive notes for the DFU/OTA protocol and chip details:
`notes/2026-09-22-r09-chip-ota-re-findings.md` + `-r09-dfu-ota-nosh118-deepdive.md`.

## Notes

- Live HR/SpO2 need the ring WORN (optical sensor needs skin contact); they read
  empty while it is charging or off-body.
- Temperature is NOT in the tahnok client; it comes from big-data `0x25`, decoded in
  `r09_metrics.py` and pulled by `r09_full_sync.py` (wired, T-3977).
- The link is marginal (~-96 dBm by the dongle): `ring_ingest.py` retries whole
  connects, and its `RobustClient` settles + retries `start_notify` to get past
  BlueZ ATT `0x0e`. A reconnect right after a disconnect fails service discovery
  until the ring advertises again (see §Recurring sync). Keep the ring close.
- Every explicit BLE scan must be wall-clock bounded. An unbounded bleak/WinRT
  `discover()` hung ~8 h on the operator's laptop and leaked ~8 GB of Bluetooth-driver
  nonpaged pool (T-4028). Wrap `BleakScanner.discover` / `find_device_by_address`
  in `asyncio.wait_for`, prefer the disposed `async with BleakScanner()` pattern,
  and give one-shot scripts an `os._exit` watchdog. `test_ble_bounded.py` enforces
  the bound repo-wide (T-4574): run `python3 -m unittest test_ble_bounded` from
  this directory before committing BLE code.

## Recurring sync (T-3977)

`r09_sync_if_present.py` runs from `r09-sync.timer` on the lab VM (system unit, `User=agent_b`,
every 20 min plus up to 2 min jitter, syncing at most every 3h via a success stamp, so the ring is pulled within ~20 min of coming into range (T-3978); unit files in `systemd/`). It passive-scans first and
syncs only if the ring is advertising, which it does only while nothing else holds a connection.
So it skips cleanly when the ring is away or connected to the operator's phone or laptop, and the
unattended run never requests realtime HR/SpO2 (those fire the optical sensor). When seen it
pulls `r09_full_sync` (temperature, sleep, spo2, stress, hrv) and then `ring_ingest` (battery,
HR log for today and yesterday, steps), waiting for the ring to re-advertise between the two
because an immediate reconnect fails service discovery. Inserts dedupe on (device, metric, ts).
Exit 0 means synced or skipped; exit 1 means the ring was seen but a phase failed (the marginal
link does this now and then; the next run catches up).

Timestamps are tz-aware in `R09_TZ` (default operator local tz): the ring keeps local wall-clock.

Stop: `sudo systemctl disable --now r09-sync.timer`. Logs: `journalctl -u r09-sync.service`.

## Laptop poller (T-3979)

`r09_laptop_poller.py` (plus `laptop/start-tray.cmd`, `laptop/install-autostart.cmd`) is
staged on the operator's laptop in `C:\Users\<user>\r09poller\` next to copies of `r09_full_sync.py`,
`r09_metrics.py` and `ring_ingest.py`. It runs on the non-Store Python 3.10 with its deps in the
isolated `C:\Users\<user>\r09lib` (`pip install --target`; colmi-r02-client with
`--no-deps --ignore-requires-python`, it imports fine on 3.10), never the global site. Every 5 min
it passive-scans, pulls the same set as the hypervisor timer when the ring is free, and appends to
`%LOCALAPPDATA%\r09\spool.sqlite` (UNIQUE device/metric/ts, a `forwarded` flag, and a `polls`
log). `--once` / `--status` for testing over SSH; `--tray` for the desktop icon (grey absent,
green ok, amber partial, red failed; menu: Sync now, Open spool folder, Quit).

Forwarding (the operator OK): each tick, unsent spool rows are copied to the database container as the
insert-only `ring_laptop` role (`pg_laptop_role.sh`, run inside the database container), over the home LAN or, from
anywhere on the private network, via the hypervisor's `ring-pg-private network` socket proxy (`systemd/ring-pg-private network.*`,
bound to 198.51.100.24:5432 only; `pg_private network_proxy_hba.sh` makes the database container admit only ring_laptop
from the proxy's origin 203.0.113.216). Disable: `systemctl disable --now ring-pg-private network.socket` on the hypervisor. using a bare `ON CONFLICT DO NOTHING` because a named conflict target
would need SELECT. The credential is `ring_db_laptop.env` next to the poller on the laptop
(not in git). The spool keeps every row as the offline/failover copy. Revoke:
`DROP ROLE ring_laptop` plus its pg_hba line, and delete the env file.

Still to do: first live run with the ring present, then `install-autostart.cmd`.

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
   `BC` frame via `FUN_0082c4e0`. Decompiled app + Ghidra assets: the GPU box `~/qring_re` +
   `~/tools/r09proj.*`; egress RE dumps in `~/qring_re/r09_out/`.

⚠ **`r09_rawppg_rt.bin` (option-2 build) is a DUD — do NOT flash it** (it emits via SEND_FN, which
does not reach BLE). Any flash stays reserved: needs the T-4028 laptop reboot + a recovery net +
explicit the operator go.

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
**`RT09_3.10.22_260420`**. Full capture is local at `scratch/colmi-r09-gatt.json`.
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

