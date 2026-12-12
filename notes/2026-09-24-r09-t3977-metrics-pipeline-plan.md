# T-3977 build-plan — extend the R09 -> Postgres pipeline with temp + 4 metrics

Date: 2026-09-24. Owner: Agent_b. Ticket: T-3977 (under T-3926 pipeline, appetite 4).
Status: SCOPED + grounded, ready to build. Build offline + self-test, then verify in a
LIVE-SYNC session (ring positioned at the hypervisor, phone BT off -- the T-3926 dependency).

> **Outcome (2026-09-25): DONE, T-3977 resolved.** Built and live-verified as planned. Two
> things the plan did not foresee: the ring keeps local (operator local tz) wall-clock, so all
> decoders are now tz-aware and the first stored rows were re-labelled; and the live-sync
> dependency was removed by a presence-gated timer (`r09-sync.timer` on the lab VM, T-3978), plus
> a laptop tray poller (T-3979). See `tools/colmi/README.md` §Recurring sync / §Laptop poller.

## What exists (T-3926, done)
- `tools/colmi/ring_ingest.py` (runs on the lab VM/the hypervisor): reads via tahnok `colmi_r02_client`,
  writes `ring_biosignals` rows to the database container Postgres. DB write path self-tested; live read of
  hw/fw/battery proven end to end (ring->the lab VM->the database container).
- `tools/colmi/ring_schema.sql`: **long/narrow format** (ts, device, metric, value, unit, raw)
  with `ON CONFLICT (device, metric, ts) DO NOTHING`. **NO schema migration needed** -- new
  metrics are just new `metric` values (temperature|sleep|spo2|stress|hrv).

## The 5 metrics + their protocol (grounded in Gadgetbridge YawellRing + our r09_temp.py)
All command framing = the 16-byte `build_cmd` (checksum = sum&0xff at [15]); big-data reads
= the unframed `bc <type> 01 00 ff 00 ff` request on the big-data V2 service.
1. **temperature** -- big-data V2 dataId **0x25**, 50-byte/day blocks, degC = raw/10 + 20.
   Decoder DONE + live-verified (T-3974): reuse `r09_temp.py::parse_temp_history`.
2. **spo2** -- big-data V2 dataId **0x2a**. Port Gadgetbridge `historicalSpo2` (ColmiSpo2SampleProvider).
3. **sleep** -- big-data V2 dataId **0x27** (sessions + stages). Port Gadgetbridge historical sleep
   (ColmiSleepSession/StageSampleProvider); store stage transitions as rows.
4. **stress** -- UART SYNC cmd **0x37** (CMD_SYNC_STRESS), multi-packet reply. Parser
   (Gadgetbridge YawellRingPacketHandler.historicalStress): packet 0 = header; packet 1 data
   starts at byte 3, later packets at byte 2; **13 values/packet, 30-min spacing**; value 0 = no sample.
5. **hrv** -- UART SYNC cmd **0x39** (CMD_SYNC_HRV), multi-packet. Port Gadgetbridge historical HRV
   (ColmiHrvValueSampleProvider).

## Enable-prefs to send first (so the ring accumulates history)
Same shape as T-3976's temp-enable: `build_cmd({CMD, [0x03 only for temp], PREF_WRITE=0x02, 0x01})`.
- temp: CMD_AUTO_TEMP_PREF 0x3a (DONE, r09_temp.py --enable-temp) -- note the extra 0x03 sub-byte.
- spo2: CMD_AUTO_SPO2_PREF 0x2c ; stress: CMD_AUTO_STRESS_PREF 0x36 ; hrv: CMD_AUTO_HRV_PREF 0x38.
  (These three are `{cmd, 0x02, 0x01}`, no 0x03 sub-byte -- confirm against YawellRingDeviceSupport.)

## Build shape
- ring_ingest.py currently uses colmi_r02_client (bleak under the hood). Add:
  (a) a big-data V2 reader (reuse r09_temp.py's read_history multi-packet reassembly: subscribe
      UART TX notify FIRST then big-data notify -- the ATT 0x0e connect-fix, 726e79c) for
      types 0x25/0x27/0x2a;
  (b) the UART SYNC cmd path for 0x37/0x39 (write framed cmd to UART_RX 6e400002, drain the
      multi-packet reply on UART TX 6e400003).
- Emit ring_biosignals rows per sample (metric, value, unit, ts, raw=original bytes).
- Self-test each decoder on synthetic packets (as r09_temp.py does) -- offline gate.
- Schedule: systemd .timer on the lab VM (hourly or daily; ring holds days of history, so periodic
  BLE sync suffices, no phone).

## LIVE-SYNC dependency (why this can't fully close offline)
The read only completes with the ring positioned AT the hypervisor and the phone's BT OFF (marginal BCM
link, ATT 0x0e / mid-discovery drops at ~-90..-96 dBm; T-3926 only succeeded once the operator
repositioned the ring). So: build + self-test offline, then a live-sync session (the operator or
ring-at-the hypervisor) verifies real ingestion. Same posture as every R09 live step this arc.
