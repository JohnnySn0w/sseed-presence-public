# R09 BLE capture + analysis playbook (RE the stock biosignal protocol) — 2026-09-22

**Purpose.** Pin the Colmi R09's exact stock-BLE commands (skin temperature, HR,
HRV, and crucially whether it streams **raw PPG**) by capturing a Q Ring app
session and decoding it, so a SSEED-side reader can replay the confirmed commands.
No custom firmware and no writes to the ring; this is read-only protocol RE.

Chosen because the operator's primary want is the biosignals, and the
R09 is Realtek RTL8762, so the atc1441 RF03/R02 tooling does not port directly and
we confirm the R09's own commands from its own app traffic. The stock protocol is
already largely documented (temp = cmd 115 / NotifyType 5, HRV = cmd 57, real-time
HR; clients `stansz/smart-ring`, `dm94/colmi-ha`, Gadgetbridge) — the capture
confirms it on the owned unit and answers the raw-PPG open question.

## Capture (pick one; the phone HCI snoop is the default)

### A. Phone HCI snoop log — easiest, always decrypted, no root
Best on a dedicated / old Android (needs Wi-Fi + BT, no SIM). An older Android
(<= 10) is a bonus: it also unlocks the firmware-cache pull (see below).
1. Install Q Ring, pair the R09, confirm live data shows.
2. Developer options > enable **Bluetooth HCI snoop log** (some Samsungs phrase it
   Disabled / Enabled / Filtered — pick Enabled).
3. Toggle Bluetooth off then on (starts a fresh log).
4. In Q Ring, exercise **one feature at a time**, pausing ~5 s between and noting
   the order + wall-clock time: app open / sync, battery, live heart-rate
   measurement, SpO2, temperature (live and historical), HRV / stress, steps, and
   any "real-time" / continuous-monitor mode.
5. Pull the log **without root** via a bug report: `adb bugreport bugreport.zip`,
   then extract the btsnoop from the zip (under `FS/data/misc/bluetooth/logs/` or
   `FS/data/log/bt/`; the exact path varies by OEM, but the bugreport always
   contains it). Send me the `.zip` or the `btsnoop_hci.log`.

### B. nRF52840 over-the-air sniffer — backup, and the OTA-capture tool
1. Flash a dongle with Nordic's **nRF Sniffer for Bluetooth LE** firmware; install
   the nRF Sniffer Wireshark plugin.
2. Start the capture **before** opening Q Ring, so the sniffer sees the
   `CONNECT_IND` and can follow the connection.
3. Same feature-by-feature exercise as A.
4. Caveat: if the ring link uses LE encryption, the over-the-air bytes are
   encrypted unless the sniffer also captured the pairing exchange. If that bites,
   fall back to A. (This dongle is also the right tool later for capturing an OTA
   **firmware** transfer if we pursue the CFW route.)

## Analysis (I do this from the capture)
1. Open in Wireshark; filter to the ring's connection and the Colmi service
   (`6e40fff0-...` NUS-like, and/or `de5bf728-...`).
2. Map each app action to the ATT Write it sent and the Notify it received; decode
   the 16-byte command packets (byte 0 = command id, ..., byte 15 = checksum)
   against the documented set.
3. Confirm temp / HR / HRV match the documented R02/R03 protocol (they should — R09
   clients subclass `colmi_r02_client`) and record any R09-specific deltas.
4. **Raw-PPG hunt (the load-bearing open question):** look for a raw-sensor / raw
   enable command and a high-rate notify stream. If present, measure the packet
   cadence to estimate the raw sample rate (HRV needs roughly >= 25-50 Hz; stock
   Colmi raw is often throttled — that is what the RF03 FasterRawValues mod raised).
5. Record confirmed command IDs + characteristic UUIDs into
   `inventory/colmi-r09-ring/` and design the SSEED reader from there.

## Bonus on the same device (Android <= 10, no root): grab the .22 firmware
The Q Ring app's OTA cache at `Android/data/com.app.cq.ring/files/dfu/` may hold
the exact installed `.22` firmware bytes (the CFW track's integrity work wants
these; the vendor API only serves the older `.21`). On Android 11+ this folder is
locked without root; on <= 10 a file manager or `adb pull` gets it.

## What this unblocks
- **Biosignals (primary):** the exact temp/HR/HRV commands + a definitive answer on
  raw-PPG availability and rate, feeding a stock-BLE SSEED reader (no CFW).
- **CFW track (secondary):** if the `.22` is in the cache, it resolves the
  integrity/boot question from `2026-09-21-colmi-r09-realtek-ota.md` §Integrity.
