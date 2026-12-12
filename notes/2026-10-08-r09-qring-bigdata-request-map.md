# R09 on 3.10.21: how QRing requests sleep, SpO2 and temperature (2026-10-08)

**Why this exists.** After the 09-26/27 flashes to 3.10.21 (our CFW, then stock), our pipeline stopped getting sleep, SpO2 and temperature, while heart rate, stress and HRV kept flowing. The ring was recording all along: on 2026-10-08 the QRing app, re-added after "forget R09" in the phone's Bluetooth settings, synced last night's sleep, SpO2 and body temperature (the operator). Our reader is the gap. Our big-data requests return fixed 50-byte empty blocks. Tracked on T-3927.

**Source.** The QRing APK decompile on the GPU box, `~/qring_re/jadx_out` (`com.oudmon.ble.base.communication.LargeDataHandler`). Mapped from the code before touching the ring.

## Frame format (all big-data requests)

`addHeader(type, payload)`: `BC <type> <len u16 LE> <crc16 u16 LE> <payload>`. The CRC is CRC16-MODBUS over the payload only (init 0xFFFF, poly 0xA001; `communication/utils/CRC16.java`). An empty payload sends `BC <type> 00 00 FF FF`. Written to `de5bf72a`, with replies on `de5bf729`.

Our old request `BC <type> 01 00 FF 00 FF` is a valid frame for payload `[0xFF]`, since CRC16-MODBUS of `[0xFF]` is 0x00FF. But that is the wrong payload for these commands on this firmware.

## Commands the app uses

| Data | type (dec / hex) | payload | app call site |
|---|---|---|---|
| Sleep (new protocol) | 39 / 0x27 | `[0x00 (today) or 0xFF (all), 0x01]` | `syncSleepList(255 or 0)`, `SleepDetailRepository` |
| Interval (all-day) temperature | 119 / 0x77 | `[dayIndex, startIndex]` (paged) | `syncIntervalTemperatureReal`, `TemperatureRepository` |
| Interval (all-day) SpO2 | 95 / 0x5F | `[dayIndex, startIndex]` (paged) | `syncIntervalBloodOxygenReal` |
| Interval heart rate | 117 / 0x75 | `[dayIndex, startIndex]` (paged) | `syncIntervalHeartRateReal` |
| SpO2 (older daily) | 42 / 0x2A | `[dayIndex]` | `syncBloodOxygen(i)` |
| Manual SpO2 list | 73 / 0x49 | see `syncManualBloodOxygenList` | |

The temperature we were reading (0x25) is not what the app uses for all-day temperature. It reads the interval store 0x77, which explains why 0x25 only ever held the old 09-30 spot readings.

## Response layouts (all multi-byte fields little-endian, `ByteUtil.bytesToInt`)

- **Sleep 0x27** (`syncSleepList` handler, `parseDaySleep`): byte 6 = day count (0 means no data). Day blocks start at byte 7: `[daysAgo, dayBytes, u16 (read, unused), endMin u16 (minutes after local midnight of that day), then (stage, minutes) pairs]`. A block spans `dayBytes + 2` bytes and blocks chain until the frame length. The app derives `end = midnight(daysAgo) + endMin` and `start = end - sum(minutes)`. This matches our existing `decode_sleep` layout, so for sleep only the request payload changed.
- **Interval temperature 0x77**: `[6] dayIndex, [7] interval (min), [8] packetCount, [9] packetIndex`, then from byte 10 u16 values in hundredths of a degree C. Paging: when `packetCount > packetIndex + 1`, re-request `[dayIndex, packetIndex + 1]` and concatenate. `packetCount == 0` means a single or empty page. Sample k sits at midnight(dayIndex) + k × interval (the app concatenates pages in order).
- **Interval SpO2 0x5F / interval HR 0x75**: same header and paging, then one unsigned byte per sample from byte 10 (`getIntervalOxygen`; HR reuses it).

## What the ring actually does (live probe, 2026-10-08 14:40Z, `tools/colmi/r09_bigdata_v2_probe.py`)

- **Sleep 0x27 `[0xFF, 0x01]`** returns all stored days (3 on the first run). Each request also emits an extra **0x3E** frame (the app's "lunch-break sleep" reply), which must be skipped rather than read as the next answer.
- **Temperature 0x25 `[0xFF]`** answers with **one frame per day** (56 B each, oldest first: daysAgo 7, then 6 … 0). Our old reader consumed only the first frame, so it kept re-reading the 09-30 block. That was the real temperature bug.
- **SpO2 0x2A `[0xFF]`** works with the old request (153 B, about 3 days) once SpO2 monitoring is on.
- **Interval commands 0x77 / 0x75 / 0x5F** answer `bc <cmd> 01 00 bf 40 00` (status 0x00, no data) or time out. This ring doesn't use them.

**Fix (sseed-presence `r09_full_sync.py`):** proper CRC frames, sleep payload `[0xFF, 0x01]`, every frame of the requested type collected until 1.5 s of quiet, strays ignored, and duplicate or future-dated rows dropped. Deployed to the laptop poller and the lab VM. The first poll got sleep 62 / SpO2 45 / temperature 139 rows (T-3927 resolved).
