# R09 native raw-PPG via the QRing app protocol (RE index) — 2026-09-26

**Ticket:** T-3973 (raw PPG over BLE) · index/replicability task T-4030.
**Goal:** get raw PPG/waveform samples off the Colmi R09 ring (MAC `00:00:5E:00:53:02`, name `R09_XXXX`).
**Key pivot (this session):** the raw waveform is a **native stock capability** of the app's "ECG"/single-measurement mode — we do **not** need the a1-06 CFW gate. This note is the durable record so the arc survives reboots (the decompile was in ephemeral the GPU box `/tmp`).

## Where everything lives (durable)

- **APK + decompiled sources (the GPU box, persistent home):** `~/qring_re/` = `com.app.cq.ring.xapk` (101M), `com.app.cq.ring.apk` (88M base), `jadx_out/` (151M decompiled). Originally decompiled in `/tmp/qring_apk` (ephemeral — copied out).
  - Re-download if lost: `~/tools/apkeep` → `apkeep -a com.app.cq.ring -d apk-pure <dir>` (yields an xapk; unzip base with python `zipfile`).
  - Re-decompile: `JAVA_HOME=~/tools/jdk-21.0.12.1+1 PATH=$JAVA_HOME/bin:$PATH ~/tools/jadx/bin/jadx -d <out> --no-res --threads-count 8 <base.apk>`.
- **Tools (the lab VM `agent_b@203.0.113.198`, reach via `ssh -J root@198.51.100.24`):** `~/r09_ecg_measure.py` (native single-measure trigger), `~/r09_bond_test.py` (bond/HR test), `~/nrf-sniffer/` (nRF sniffer + `r09_sniff_capture.py`/`r09_pcap_parse.py`), `~/qring.pcap` (the QRing↔ring connect sniff, 742 pkts). Python venv: `~/colmi/bin/python` (bleak 0.22.3). tshark installed (parses DLT_NORDIC_BLE=272; scapy cannot).
- **Repo copies of the tools:** `tools/colmi/` in this repo (r09_ecg_measure.py + r09_bond_test.py committed alongside this note).
- **App / SDK:** app UI `com.qcwireless.smart`; BLE SDK `com.oudmon.ble.base.communication`.

## BLE channels (from `com/oudmon/ble/base/communication/Constants.java`)

| role | service | write | notify |
|---|---|---|---|
| UART command (16-byte cmds) | `6e40fff0-…` | `6e400002-…` | `6e400003-…` |
| Serial-port / big-data | `de5bf728-…` | `de5bf72a-…` | `de5bf729-…` |
| Device info | `0000180a` | — | firmware rev `00002a26/27/28` |

- **UART command frame:** 16 bytes, `byte0`=command id, `byte15` = `sum(bytes[0..14]) & 0xFF`. Realtime-HR reply is cmd `0x69`(105); `0x9e` = `0x1e`(30)|0x80 async.
- **Big-data frame (`LargeDataHandler.addHeader` / `BleConsumer`):** `BC | opcode | len(LE16) | CRC16(payload)(LE16) | payload`, then sliced RAW into ≤`mPackageLength`(=20) byte writes to `de5bf72a` (NO per-chunk header). Empty payload → bytes[4:6]=`FF FF`.
- **CRC16 = CRC-16/MODBUS** (`com/oudmon/ble/base/communication/utils/CRC16.java`): init `0xFFFF`, reflected poly `0xA001`, no final xor.

## Oudmon command map (subset, `Constants.java`)

`CMD_SET_DEVICE_TIME=1`, `CMD_GET_DEVICE_ELECTRICITY_VALUE=3`, `CMD_SET_PHONE_OS=4`, `CMD_HR_TIMING_MONITOR_DATA=13`, `CMD_HR_TIMING_MONITOR_CONFIRM=14`, `CMD_GET_HEART_RATE=21`, `CMD_HR_TIMING_MONITOR_SWITCH=22`, `CMD_REAL_TIME_HEART_RATE=30`, `CMD_PACKAGE_LENGTH=47`, `CMD_HRV_ENABLE=56`, `CMD_HRV=57`, `CMD_START_HEART_RATE=105`, `CMD_STOP_HEART_RATE=106`, `CMD_HEALTH_ECG_START=108`, `CMD_HEALTH_ECG_DATA=109`, `CMD_HEALTH_PPG_DATA=110`, `CMD_MSG_GET_HW_AND_FW_VERSION=-109`. Big-data action `ACTION_Single_Measure_ECG=120`.

## Native single-measure ECG/PPG (cmd 120) — the raw-waveform path

From `LargeDataHandler.startSingleMeasureEcg(int i, cb)` / `stopSingleMeasureEcg` and `parseSingleMeasureEcgEntity`; app calls it with **i=32** (`ui/home/ecg/a.java:236`, `EcgActivity.java:676`).

- **START** = `addHeader(120, buildSingleMeasureEcgPayload(false, 32))` written to `de5bf72a`:
  - payload = `[1, 0, i_lo, i_hi]` = `01 00 20 00` → frame `BC 78 04 00 <crc_lo> <crc_hi> 01 00 20 00` (crc16 of `01002000` = `0x1818`).
- **STOP** = payload `[1, 1, 20 00]` = `01 01 20 00`.
- **RESPONSE** frame body (offsets into the full BC frame): `[6]`=measureType `[7]`=status `[8]`=heartRate `[9]`=dataWidth `[10:12]`=dataLen(LE16) `[12:12+dataLen]`=samples. Sample = LE **signed**, **2 bytes if dataWidth==1, 4 bytes if dataWidth==2** (`getSingleMeasureEcgValueByteLength`). Status flags: NOT_WORN / NOT_CALIBRATED / CHARGING (integer values TBD in `EcgActivity`).
- **`PpgDataRspCmd` (cmd 110):** `mRate=bArr[0]`, `mPpgValue=bytesToInt(bArr,1)` — a single native PPG value per frame (separate from the 120 array path).

## What we tried (this session) + results

1. **nRF sniff of QRing↔ring connect** (`~/qring.pcap`, 742 pkts): link is ENCRYPTED (ENC_REQ/RSP/START_ENC), **0 SMP frames** (bonded reconnect, LESC), only 1 cleartext ATT (service discovery). → no wake command readable on the wire; passive sniff is a dead end.
2. **Bonding test** (`r09_bond_test.py`): LESC pair via `bluetoothctl` (agent NoInputNoOutput) succeeds (`Bonded: yes, LegacyPairing: no`). Over the bond, **a1-06 stays 0** even worn with HR locked (<HR>bpm, ~26s to lock) → CFW gate is NOT bonding/encryption. (0x69 bytes6-7 ≈ 60000/HR = RR-interval/HRV, not raw PPG.)
3. **Native single-measure ECG** (`r09_ecg_measure.py`, cmd 120): ring **ACCEPTS** the command and replies on `de5bf729` with `bc780100bf4000` (opcode 120, payload `0x00`) — **protocol confirmed correct** — but streams **NO sample arrays**, even worn 25 min. → a precondition / correct force-read invocation is missing.

## BlueZ / connection gotchas (the lab VM)

- After `bluetoothctl` pair, the ring is Trusted → BlueZ AUTO-reconnects+holds it → it stops advertising → bleak `BleakDeviceNotFoundError`. Fix: `bluetoothctl untrust <MAC>; disconnect <MAC>; sleep 8` before a bleak connect.
- Repeated reconnect cycling makes BlueZ flaky (TimeoutError / "failed to discover services"). Consider an adapter reset (`bluetoothctl power off; power on`) between runs; keep a retry loop.
- Ring only re-advertises after a disconnect gap; realtime HR needs ~26s to lock (short runs read HR=0 even when worn — NOT a wear issue).

## RE FINDINGS (full jadx read, 2026-09-26)

**Connect handshake (exact order):** SDK layer (`bluetooth/BleOperateManager.bleServiceDiscovered:248-259`): (1) CCCD-enable notify on `6e400003`; (2) +0.5/1/1.5s GATT-READ HW-rev `0x2A27` then FW-rev `0x2A26` (Device-Info `0x180A`) — that read (not cmd -109) is how the app gets FW version; (3) read returns → `setReady(true)` → +2.5s broadcast `BLE_SERVICE_DISCOVERED`. App layer (`ui/base/receiver/MyBluetoothReceiver.onServiceDiscovered:288-314`): (4) `LargeDataHandler.initEnable()` → CCCD-enable notify on `de5bf729`; (5) read HW `0x2A27`; (6) UART **cmd 3** battery (`03 00×13 03`); (7) read FW `0x2A26`; (8) `DeviceCmdInit`: **cmd 1** set-time → **cmd 60** device-function-support → TimeFormatReq (+user profile) + big-data setDeviceNickName (op 74). **No auth/token/challenge anywhere** — "binding" is just system BLE bond + MAC persistence. Package-length default 20, no cmd-47 negotiation sent.

**★ There is NO app-side wake command.** The T-3973 conn-state-0x02 gate is **firmware-side / BLE-stack**, not something the app sends. So the only thing special about the app's link vs our poller is that it is ENCRYPTED/BONDED. → the encryption hypothesis is NOT yet cleanly tested (my bond run never confirmed encryption actually engaged).

**cmd 120 single-measure ECG:** start = exactly `BC 78 04 00 <crc> 01 00 20 00` (what we sent; `i=32`=duration s). **No precondition, no realtime-mode-first, no calibration command** (`EcgActivity` onCreate/onResume/click send nothing else). The `0x00` reply is a bare "received" ACK (7B<12 → `parseSingleMeasureEcgEntity` returns null → app ignores). Real data frames are ≥12B with status `[7]` = **NOT_WORN=1/NOT_CALIBRATED=2/CHARGING=3**, else normal. **Most likely: this PPG-only ring firmware does not implement ECG (op 120)** — device-gated by cmd-60 support; it acks a well-formed frame but has no ECG engine (and would have returned a ≥12B status frame, not `00`, if it were a state issue).

**Duty-cycle / interval (the operator's theory — CONFIRMED for scalars):** set auto-HR via **UART cmd 22** `HeartRateSettingReq` sub `{02, en?1:2, interval_min, start, tooLow, tooHigh, tooSwitch}`; ring samples on schedule + stores; read back stored buckets on **big-data op 117** (interval HR, payload `{dayIndex, packetIndex}`, multi-packet), op 95 (SpO2), op 119 (temp). cmd 13/14 = device-push+confirm variant; cmd 56/57 = HRV. **All return per-interval SCALARS, never a raw sample array.**

**Live-reading path the app actually uses (UART `6e400002`/notify `6e400003`, 16B, cksum=sum[0..14]&0xFF):** send **cmd 105 START_HEART_RATE** (`StartHeartRateReq`, sub `{type, sub}`, rule sub=0 if type<3 else 0x25):
- HR type1: `69 01 00×13 6A` · SpO2 type3: `69 03 25 00×12 91` · BP type2: `69 02 00×13 6B` · body-temp type11: `69 0B 25 00×12 99` · one-key type5: `69 05 25 00×12 93`.
Results: ack on cmd 105 → `StartHeartRateRsp{type,err,value,sbp,dbp}`; live/final on **cmd 115 DEVICE_NOTIFY** notifications (per-type). ~30s window. (This is the source of the 0x69 frames we saw: HR + RR/HRV, NOT raw PPG.)

**Raw PPG — no stock route.** cmd 108 `HEALTH_ECG_START` / 109 `_ECG_DATA` / 110 `_PPG_DATA` / 111 / 112 exist only in `Constants.java`; parsers `PpgDataRspCmd` (`mRate=bArr[0]`, `mPpgValue=bytesToInt(bArr,1)` = a raw PPG sample) + `HealthEcgRsp` exist, but **nothing sends 108 and nothing registers a notify listener for 108-112** (CMD_REAL_TIME_HEART_RATE=30 also never wired). So a true raw waveform is a firmware-only capability the app never invokes — which is why the CFW (a1-06) route existed.

## NEXT EXPERIMENTS (both testable UNWORN for protocol validation; wear only matters once a path emits frames)

1. **CFW a1-06 over a CONFIRMED-encrypted link** — force encryption (read an encryption-required char, e.g. HID `0x1812`) + confirm (btmon / successful encrypted read), then start HR and watch for `a1 06`. Settles the still-open encryption hypothesis for the firmware gate.
2. **Experimental unused raw path** — send UART **cmd 108** (`6c …`, payload unknown/guessed since the app never builds it) and listen on `6e400003` for **cmd 110** (`6e` → PpgDataRspCmd = rate + ppgValue) / 109 / 111. If the firmware honors it, that's raw PPG with no CFW.
- Connection reliability: `bluetoothctl power off; power on` (adapter reset) + untrust/disconnect + retry loop; the ring's BlueZ connect gets flaky after repeated cycling.

## PROBE RESULTS (04:36Z, `tools/colmi/r09_raw_probe.py`) — native raw-PPG routes EXHAUSTED

One connection, adapter-reset+retry (reliable). Ring MAC 00:00:5E:00:53:02:
- **Encryption CONFIRMED, a1-06 still 0** → encryption/bonding is NOT the CFW gate. Forced+confirmed via a successful read of encryption-required HID char `00002a4d` (`ENCRYPTION probe: encrypted-read OK`). (Caveat: this run was UNWORN so HR stayed 0 → optical loop may not have run; but the earlier WORN run (HR locked <HR>) also gave a1-06=0. Neither the worn nor the encrypted run is a *perfect* single test, but combined they + the "no app trigger, gate is firmware-side" finding point to a firmware gate/path issue, not BLE-command.)
- **cmd 60 device-support** = `3c 00 ac 27 00…00` → mostly-zero bitmask; **supportEcg = FALSE** (ring has no ECG hardware). Explains all ECG/single-measure acks-with-no-data.
- **cmd 108 HEALTH_ECG_START → ERROR** (reply byte0 `0xec` = 108|0x80 FLAG_MASK_ERROR): recognized but unsupported.
- **cmd 105 ECG-start `[105,16,1]`** (getEcgReqStartAndStop) → ring echoes `6910…` but no data. **cmd 110 (PPG_DATA) never emitted. cmd 120 only acks.**
- 0x69 = cmd105 responses (HR=0 unworn), 0x9e = cmd30 keepalive async, 0xec = cmd108 error.

**CONCLUSION:** no native command route to a raw optical waveform on this PPG-only R09. Raw PPG requires the CFW (a1-06) path, whose emit is gated by firmware conn-state `*(0x209df8+0x11)==0x02` that is NOT set by any app command / encryption / bonding. **Next avenue = firmware RE (Ghidra):** find what sets conn-state 0x02, AND verify whether the hooked raw-read consumer (`FUN_00835bd6`, hook @0x835c06) even executes during the realtime-HR mode this ring supports (if the raw-read path only runs in an unsupported ECG mode, the a1-06 hook never fires regardless of the gate). Ghidra env: `JAVA_HOME=~/tools/jdk-21.0.12.1+1`, `PYTHONPATH=~/pyghidra_libs`, `~/.venvs/pyghidra/bin/python` on the GPU box. Best natively-available beat-level datum without firmware work: the RR-interval/HRV in the cmd-105 (0x69) realtime-HR stream (bytes 6-7 ≈ 60000/HR).

## ★★ FIRMWARE RE — ROOT CAUSE + FIX (Ghidra, 2026-09-26)

Definitive (evidence in the GPU box `/tmp/r09_out/`; VMA→offset = v−0x824cac; **pyghidra gotcha:** `mem.getBytes` silently returned zeros via jpype — verify raw bytes against `r09.bin` directly, Ghidra decompiler/xrefs are fine).

**The "gate" was a red herring.** `SEND_FN FUN_0082c8ac` drops the packet unless `FUN_0082bc66()!=0` (`0x82c8b0 bl 0x82bc66; cmp r0,#0; beq 0x82c8de`). `FUN_0082bc66` returns 1 iff `*(0x209df8+0x11)==2` (conn struct at fixed SRAM 0x209df8; the byte is 0x209e09). **0x02 = standard Realtek `GAP_CONN_STATE_CONNECTED`** (0 disc / 1 connecting / 2 connected / 3 disconnecting) — set by the un-analyzed GAP/link-layer on connection, NOT by encryption/bonding/any app cmd. It is **already open on a plain connection**: realtime-HR value reports (a1-01) egress through this SAME gated SEND_FN and succeed, so `[0x11]==2` was already true. Gate is not the blocker.

**Real blocker = the a1-06 hook is on the wrong code path (mode mismatch).** Call chain (each single-caller, xref-confirmed): raw optical read `FUN_008362aa` (sensor regs 5/6 via `FUN_00833942`) ← ONLY `FUN_00835bd6` (the hooked PPG-algo tick: raw→VC30F `FUN_00835ad0`) ← ONLY `FUN_00833de0` (runtime-registered, **no static caller** = a mode-specific tick). This tick belongs to the **SpO2 / SPOT-measurement** state machine (`FUN_0083381c` → a1-27 report `FUN_00833744`), **NOT realtime HR**. Realtime HR is a separate path: handler `FUN_00826aaa` pulls optical samples from a DIFFERENT SRAM buffer **0x209ccc** (`DAT_00826fe4`, 3 ch @ +0/+4/+8, count @0x209cca), accumulates into HR-struct `0x2089a0+0x48/+0x4c/+0x50`, emits a1-01 — never touches regs 5/6. So during realtime HR the hooked raw-read code never runs → a1-06 never fires. (VC30F-class: on-chip HR for the realtime stream, MCU raw-PPG algo only for a spot/SpO2 measurement.)

**FIX:**
- **(1) NO NEW PATCH (test first):** the existing CFW hook is correct, just fires in SpO2/spot mode. Start a **SpO2 spot measurement** (UART `[105, 3, 0x25]`) — or one-key health `[105,5,0x25]` — while staying connected; the hook fires and a1-06 emits true raw PPG (regs 5/6). The earlier "gated shut" was a MODE MISDIAGNOSIS (we only ever ran realtime-HR cmd 105 type 1).
- **(2) continuous during realtime HR (needs a new patch):** add a hook in `FUN_00826aaa`, build a1-06 from the live sample at `0x209ccc`, call the existing `SEND_FN 0x82c8ac` + checksum `FUN_00828b94` (same primitives the current stub uses); displacement candidates 0x826c3c/0x826d2e/0x826e0c/0x826e46, a1-01 egress at 0x826f92. Verify 0x209ccc is raw counts (not pre-scaled) on-target.
  - **VIABILITY CONFIRMED (static, 2026-09-26):** `FUN_00826aaa` reads `*DAT_00826fe4` (→ buffer 0x209ccc) as the per-tick optical sample and accumulates it into the HR algorithm (HR-struct +0x48; also +0x3e via `DAT_00826fe4-2`) — so that value IS the PPG waveform feeding HR; emitting it as a1-06 yields a real PPG stream (still confirm raw-vs-filtered on-target when built). This is the better end-state for continuous streaming at a controllable poll cadence (the operator's goal). **Full RE decompiler dumps preserved durably at the GPU box `~/qring_re/r09_out/`** (a1senders.c=FUN_00826aaa, hookfn_835bd6.c, hookcaller_833de0.c, gate_reader_{bc66,df0e,b704}.c, health.c/mode.c, full_disasm.txt) — plus the Ghidra project `~/tools/r09proj.*` re-derives everything.
- Gate NOP (NOT needed, gate is already open): `0x82c8b6 12 d0→00 bf`, or force `FUN_0082bc66` `0x82bc66 → 01 20 70 47` (movs r0,#1; bx lr).

Test tool for fix (1): `tools/colmi/r09_spo2_rawppg.py` — fires SpO2 + health-check spot measurements and counts a1-06.

**Fix-(1) test — UNWORN (05:29Z):** sent SpO2 `[105,3,0x25]` + health-check `[105,5,0x25]` → **a1-06 = 0, and NO a1-27 spot-result either** (only 16× 0x69 cmd echoes). Interpretation: a spot measurement wear-detects and won't run without skin contact, so neither the normal result nor the raw tick fires. **→ decisive remaining test = WORN + SpO2 spot** (`~/r09_spo2_rawppg.py --seconds 60`). This is the code-grounded reason wear is finally required (asked the operator). If worn produces a1-27 but still no a1-06, the hook isn't on the SpO2 path after all → identify which spot mode runs `FUN_0083381c`/`FUN_00833de0`.

**Worn-test command VERIFIED correct (app RE):** `BloodOxygenActivity` is a genuine SPOT measurement (CountDownTimer + `SingleMeasurementCompletionGate` + `MeasurementFinishedDialogKt`) firing `StartHeartRateReq.getSimpleReq(3)` = `[105,3,0x25]`; its result egresses on cmd 115 device-notify (`addOutDeviceListener(3,…)`). `OneKeyCheckActivity` fires `getSimpleReq(5)` = `[105,5,0x25]` (`addNotifyListener(105,…)`). `r09_spo2_rawppg.py` sends both, so the worn run uses the right triggers; expect cmd-115 (0x73) SpO2 results + (if the hook is on this path) a1-06. If option (1) fails worn, option (2) — re-hook realtime handler `FUN_00826aaa` @0x209ccc — is the fallback and is also the better end state for CONTINUOUS raw streaming at a controllable cadence (the operator's stated goal); build via r09_build_rawppg.py's SHA/body-sum machinery, do NOT flash without the operator + recovery net.

**Fix-(1) test — WORN (05:51Z): FAILED → option (1) is DEAD.** SpO2 spot `[105,3,0x25]` + health-check `[105,5,0x25]` worn: the measurement RAN (112× 0x69 responses + 1× 0x73 cmd-115 SpO2 result), but **a1-06 = 0**. So the SpO2/health spot measurements this ring supports do NOT reach the hooked tick `FUN_00833de0`/`FUN_00835bd6` — that tick is tied to the ECG spot mode this ring lacks (`supportEcg=false`). **→ Option (2) is the only path: re-hook the realtime-HR handler `FUN_00826aaa` (which DOES run — the 112 0x69 frames prove it) to emit a1-06 from the 0x209ccc optical sample.** Building that CFW patch next (offline-verify, then coordinate a flash with the operator + recovery net).

## OPTION-2 PATCH BUILT (offline, NOT flashed) — 2026-09-26

Builder `tools/colmi/r09_build_rawppg_rt.py` (md5 2400c19452d5b803fa15705f6435d7a9; also the GPU box `~/tools/`). Output `~/tools/r09_rawppg_rt.bin` sha256 `d2103f48c2f28e09623678b1ee3ae457065e7d2a163e6acc311bb936fa977dc2` (stock `r09.bin` `ac833c69…`, untouched).
- **Hook: 0x826b04** (file off 0x1e58) = the **a1-01 send** `bl 0x82c8ac` inside `FUN_00826aaa` (runs every realtime-HR cycle). Rewritten `05 f0 d2 fe → 1f f0 5c fd` = `bl 0x8465c0` (68-byte stub at EOF). (NB: the RE-agent's 0x826f92/0x826e0c candidates were wrong — FUN_00826aaa is 0x826aaa–0x826d62; the real a1-01 egress is 0x826b04.)
- Stub: push{r4-r7,lr} → **displaced a1-01 send FIRST** (r0=&a1-01 pkt from entry, so a1-01 byte-identical to stock) → build `A1 06 <ch0 u16 LE><ch1 u16 LE> 00×9 <cksum>` from `*(0x826fe4)=0x209ccc` (ch0@+0, ch1@+4) → cksum `bl 0x828b94` → send `bl 0x82c8ac` → `pop{..,pc}`→0x826b08. Cortex-M0/Thumb-1 only.
- **Verified:** stock SHA reproduces; new SHA + body-sum + payload_len self-checks PASS; only 4 hook + 4 header bytes changed (a1-01 build block byte-identical, 0 unexpected); **unicorn emulation** seeded ch0/ch1 → stub sent a1-01 then `a1 06 34 12 78 56 …` (correct LE + cksum). a1-06 channels are LE u16 (parser must read LE).
- ⚠ **PRE-FLASH GATE (running now):** a1-06 rides a1-01's SEND_FN egress, so it only reaches BLE if **a1-01 (0xa1 01) actually egresses to a BLE notify char.** In ALL prior tests we saw ZERO 0xa1 frames (only 0x69/0x9e/0x73) on 6e400003+de5bf729 — but never subscribed to EVERY notify char. `r09_a1_egress_check.py` (subscribe ALL notify chars + realtime HR, unworn) settles it: **A1 seen → option 2 viable, prep flash; NO A1 anywhere → SEND_FN does not reach BLE and the whole CFW/SEND_FN→BLE premise is wrong → deeper RE for the real optical-BLE egress path before any flash.**
- Flash path = laptop/WinRT (`C:\Users\<user>\r09flash`), which also needs the pending T-4028 laptop reboot first; recovery net + explicit the operator go required.

## ★★★ PRE-FLASH GATE RESULT (06:10Z): SEND_FN does NOT reach BLE — option 2 (and the whole SEND_FN premise) is DEAD

`r09_a1_egress_check.py` (subscribed to ALL 8 notify chars, realtime HR, unworn): **0 `0xa1` frames on ANY characteristic.** Only `6e400003` emitted: `{0x69: 8, 0x9e: 3}` (cmd-105 HR responses + cmd-30 keepalive async). Cross-check: the WORN bond test (HR locked <HR>) and worn SpO2 test ALSO logged zero a1-XX. So the firmware's **A1 channel (`SEND_FN 0x82c8ac`, "A1 TX enqueue") does NOT egress to any BLE notify characteristic** — worn or unworn. The RE-agent's inference "a1-01 egresses via SEND_FN and succeeds" was WRONG: the HR value reaches BLE via the **cmd-105 RESPONSE path (0x69 on 6e400003)**, a different mechanism. SEND_FN is an internal queue (logging / another transport), not the app BLE notify.

**Consequence:** BOTH CFW hooks (original a1-06 @0x835c06, and option-2 a1-06 @0x826b04) emit via SEND_FN → never reach BLE. `r09_rawppg_rt.bin` must NOT be flashed (it would be a dud + brick risk). Running the pre-flash check instead of flashing on the RE assumption is what caught this.

## ★ OPTION 3 (the real path): inject the raw sample into the cmd-105 (0x69) BLE response

The 0x69 frame DOES reach BLE (6e400003) and has spare bytes: `69 <type> <status?> <HR> 00 00 <RR/IBI @6:7> 00 00 00 00 00 00 <cksum>` — bytes 8-14 are unused. Plan: RE the function that BUILDS + BLE-writes the cmd-105/0x69 response (find who writes 6e400003 with a 0x69 frame — trace the char handle / the GATT-notify send for the cmd-response path, distinct from SEND_FN), then hook it to inject the raw optical sample (0x209ccc ch0/ch1) into the spare bytes of the 0x69 frame (or emit a second cmd-response frame). That reaches BLE for sure (0x69 already does). Then poll realtime HR at our cadence to stream it. RE next: locate the 0x69-response builder + its BLE notify write (NOT 0x82c8ac). Dumps: the GPU box `~/qring_re/r09_out/` + Ghidra `~/tools/r09proj.*`.

## OPTION-3 RE RESULT (06:38Z) — hook candidate found, but ⚠ LIKELY INERT for our 0x69; contradiction to resolve next session

Subagent found: `r09.bin` is an **application OVERLAY** (VMA 0x824cac–0x8465c0); the BLE stack + GATT dispatch + (some) command handlers are in **ROM** (`func_0x0000xxxx`). Overlay CFW can only hook overlay code.
- **Overlay 0x69 builder = `FUN_0082b288` @0x82b288** (the ONLY 0x69 store in the overlay, @0x82b29c). Sets `buf[1]=mode byte *(0x209d33)`, **gated by `FUN_0082b272` to fire ONLY when that mode byte == 0x0d or 0x0e**. Sends via SEND_FN 0x82c8ac. Proposed option-3 hook: 0x82b2e4 (the `bl 0x828b94` checksum call) → stub injects 0x209ccc ch0/ch1 into buf[8-11] (or buf[11-14]) then does the displaced checksum → RET 0x82b2e8. Buildable via r09_build_rawppg.py stub style.
- **⚠ CRITICAL CAVEAT (already resolvable from our captures): FUN_0082b288 is NOT the builder of the 0x69 we observe.** Our realtime-HR 0x69 = StartHeartRateRsp format `69 <type> <errCode> <value> …` with **byte1 = 0x01** (e.g. `690100<hr>…` = type1/errOK/HR<n>), NOT 0x0d/0x0e. The subagent's own confirm-check (byte1 ∈ {0x0d,0x0e} ⟺ FUN_0082b288 is the source) therefore says **NO** → hooking FUN_0082b288 would be inert for our stream.
- **Contradiction with the egress finding:** subagent claims 0x69 AND a1 both egress via SEND_FN→ROM-drain→notify, but empirically 0x69 (byte1=0x01) reaches BLE while a1 never does. Most consistent read: the a1 frames + FUN_0082b288's mode-0x0d/0x0e 0x69 go via overlay SEND_FN (which, empirically, does NOT reach our BLE), while our **StartHeartRateRsp 0x69 (byte1=0x01) is built+sent by ROM** (no overlay 0x69 store matches it) via a different, working notify path. That ROM path is NOT overlay-hookable directly.

### NEXT-SESSION PLAN (T-3973)
1. Trace how `FUN_00826aaa` (overlay realtime-HR handler; computes HR@+0x48 + RR) hands the reading to the ROM 0x69-sender — find the ROM call it makes. If it fills a BUFFER that ROM then sends, that buffer's spare bytes (8-14) are an overlay-hookable injection point for the raw 0x209ccc sample. If it just passes scalar params (HR, RR) to ROM, the frame layout is ROM-controlled and we can only ride existing fields (dead end for extra raw bytes).
2. Alternatively: is there an overlay-reachable notify path that DOES egress (like the `FUN_0083a3c6→func_0x00003622` ungated direct-notify used for 0xbc health-sync packets the subagent noted)? Could emit a NEW frame-type carrying raw PPG over that, if it reaches BLE — verify empirically first (does 0xbc or that family appear on BLE?).
3. Cheap on-device confirm before any deeper work: capture realtime-HR 0x69 and re-confirm byte1 (=0x01, already seen) to lock in "FUN_0082b288 is not our builder."
Subagent scripts/dumps: the GPU box `/tmp/gh.py`, `/tmp/full_decomp2.c` (all 452 overlay funcs), `/tmp/fulldec.py`; full report in this session's task output `tasks/ad17127ca6456eae0.output`. **Do NOT build/flash an option-3 patch on FUN_0082b288 without first resolving the ROM-vs-overlay 0x69 question.**

## ★★★★ EGRESS RESOLVED (2026-09-27, agent_b) — SEND_FN ring is ROM-drained (unreadable); the viable path is the overlay-resident, ungated FUN_0082c4e0 direct-notify to de5bf729, egress already PROVEN by the working big-data sync

Static RE this session (dumps in the GPU box `~/qring_re/r09_out/`: send_fn.c, connwriters2.c, all_decomp.c drainer @2438, notify @10120):

1. **SEND_FN `FUN_0082c8ac` = enqueue only.** It copies the 16B frame into ring `DAT_0082ca88` (6+i*0x10, 0x7f slots), bumps the index, then `FUN_0082c85a` sets a busy flag and posts RTOS event `0xd000e` via `FUN_00825594`. **The consumer that reads the ring and writes BLE is NOT in the overlay** — `DAT_0082ca88` is touched only by enqueue / kick / reset (`FUN_0082c98c`) in r09.bin; the drain-and-notify runs in ROM (event 0xd000e). We have no ROM dump (r09.bin is the app overlay 0x824cac–0x8465c0 only), so the SEND_FN→BLE behavior is not statically readable. Consequence: whether a1 fails to egress because (b1) `FUN_00826aaa` never ticks in this ring's realtime-HR mode or (b2) the ROM drain drops 0xa1 frames is moot — **every SEND_FN-based a1 CFW (options 1 and 2) is dead either way**, consistent with the 06:10Z pre-flash gate. Do not revisit them.

2. **Second egress exists and is overlay-resident + UNGATED: `FUN_0082c4e0(data,len)`.** Disasm @0x82c4e0 has NO `FUN_0082bc66` conn-state gate — it just loads conn handle `*(DAT_0082c518+0x12)` + attr handle `*DAT_0082c51c` and calls `FUN_0083a3c6(conn, attr, 4, data, len, 1)` → `func_0x00003622(DAT_0083a508+7, …)` = the ROM GATT-notify multiplexer (same `func_0x00003622` used for adv-data set 0x3300, attr writes 0x102/0x103, etc.). `FUN_0082cad0` uses `FUN_0082c4e0` for small control `0xbc` frames; the chunked variant `FUN_0082c9b0` carries large `0xbc` payloads via a SECOND ring `DAT_0082ca8c` (0xb6*8). Target characteristic = **de5bf729** (big-data notify) per the Oudmon SDK + our sync tool.

3. **EGRESS PROVEN (no new hardware test needed to establish the mechanism):** `tools/colmi/r09_full_sync.py` sends big-data requests (`BC t 01 00 FF 00 FF` on de5bf72a) and receives multi-packet `BC` frames on **de5bf729** (`on_bd`), decoding temp 0x25 / sleep 0x27 / spo2 0x2A. That receive path IS the `FUN_0082c4e0`/`FUN_0082c9b0`→de5bf729 egress delivering to a subscribed central on a plain bonded connection. (Belt-and-suspenders: one `r09_full_sync.py --dry` on the lab VM to re-confirm in-harness post-restart before building — a read-only test, not a flash, not the laptop.)

4. **★ OPTION 4 (the path forward, supersedes options 1-3):** CFW hook at a point where the live optical sample `0x209ccc` (ch0@+0, ch1@+4, via `*DAT_00826fe4`) is fresh; build a small frame `BC <opcode> <len LE16> <crc LE16> <ch0 LE u16><ch1 LE u16>` (CRC via `FUN_0082cdf4` if the poller validates it; or a private opcode the poller parses raw) and emit via **`FUN_0082c4e0`** — bypassing the ROM-drained SEND_FN ring and riding the proven de5bf729 big-data egress. Poll realtime HR at our cadence to keep the optical loop running; subscribe de5bf729 to receive the stream.
   - **Remaining static task before build:** identify the function that ticks every optical sample in the realtime-HR mode THIS ring runs (where `0x209ccc` is refreshed) = the hook site. `FUN_00826aaa` reads `0x209ccc` but its mode-membership is unconfirmed (it is registered as a stored function pointer, not a static caller, so grep for the literal address in a table, or trace the sensor-read `FUN_008362aa`/`FUN_00833942` callers, to place it). If `FUN_00826aaa` is confirmed to run, hooking just after it refreshes the sample is ideal; the emit call is a plain `bl FUN_0082c4e0` with r0=&frame, r1=len.
   - Build via the `r09_build_rawppg_rt.py` stub/SHA/body-sum machinery; unicorn-verify the emit; **do NOT flash** without the T-4028 laptop reboot + recovery net + explicit the operator go.

### NEXT-SESSION PLAN (T-3973) — REVISED 2026-09-27
1. `r09_full_sync.py --dry` on the lab VM (bounded, `async with`, one-shot): confirm BC frames arrive on de5bf729 in-harness post-restart. Expected pass (pipeline was deployed + running). This is the option-4 egress gate.
2. Place the option-4 hook site: confirm what ticks the optical sample in realtime-HR mode (FUN_00826aaa registration or the FUN_008362aa/FUN_00833942 read-path caller). Ghidra `~/tools/r09proj.*`.
3. Build the option-4 CFW (hook → `bl FUN_0082c4e0` with a raw-PPG BC frame from 0x209ccc), unicorn-verify emit + SHA/body-sum self-checks.
4. Flash only after: T-4028 laptop reboot, recovery net staged, explicit the operator go.
Prior options 1/2/3 are retired (SEND_FN dead for a1; FUN_0082b288 0x69 gated to mode 0x0d/0x0e, not our byte1=0x01).

## ★★★★★ OPTION-4 CFW BUILT + OFFLINE-VERIFIED (2026-09-27, agent_b) — NOT FLASHED

Hook-site RE (durable report the GPU box `~/qring_re/r09_out/hooksite_re.md`; scripts `~/qring_re/hooksite_probe*.py`) resolved the design:
- **FUN_00826aaa is the realtime-HR/PPG a1-stream emitter** (gated by `FUN_008279f6` = realtime-optical-active flag, bit0 of 0x209ce4; the same flag it reports to the host in `FUN_0082b116(0x0c)` next to current HR). It is timer/queue-driven (no overlay pointer to 0x826aaa; armed from ROM via the `qc_timer` cluster FUN_00826fb6/FUN_00826834). It runs every tick during a realtime session and reads the latest **ROM/DMA-filled** `0x209ccc` (there is NO overlay writer of 0x209ccc — the AFE capture is in ROM).
- FUN_00835bd6 (HR-algo VC30F tick, fresh ROM register read via FUN_008362aa) and FUN_0083381c (SpO2 spot) are separate machines; neither touches 0x209ccc.
- Hook site = **0x826b04** (the a1-01 `bl 0x82c8ac` inside FUN_00826aaa) — the same relocatable bl-site option 2 used (no LR hazard; the entry 0x826aaa is unusable on M0 — no B.W, and a `bl` there clobbers the incoming LR). Egress operands: `DAT_0082c518=0x209df8`, `DAT_0082c51c=0x209e14`; `FUN_0082c4e0` entry bytes `1c b5 03 46 01 20 00 91`.

**Builder:** `tools/colmi/r09_build_rawppg_bc.py` (also the GPU box `~/tools/`), reuses the option-2 SHA/body-sum/stub machinery. **Output:** the GPU box `~/tools/r09_rawppg_bc.bin`, size 137562, **sha256 `4bd979b37d7bcf266519db7ace68556f3060f53c53df91c57d22e6f87a5d879e`** (stock `r09.bin` `ac833c69…` untouched). Stub @0x8465c0 (70 B); hook `05f0d2fe → 1ff05cfd` (`bl 0x8465c0`).
- Stub: `push{r4-r7,lr}` → displaced a1-01 send `bl 0x82c8ac` (a1-01 byte-identical) → read `*0x826fe4`=0x209ccc → build `BC F0 08 00 <crc=0> <ch0 u32 LE><ch1 u32 LE>` (14 B; strh at even offsets, M0-safe) → `bl FUN_0082c4e0(&frame,14)` → `pop{r4-r7,pc}`→0x826b08.
- **Offline checks ALL PASS:** stock SHA reproduces; hook-site + pool-literal (0x209ccc) confirmed; new SHA/payload_len/body-sum self-checks; only 4 hook + header bytes changed (a1-01 block 0x826aae..0x826b02 byte-identical, 0 unexpected); **unicorn** — displaced a1-01 send fired, then `FUN_0082c4e0` received the 14-B frame carrying the seeded ch0=0x3ABCD/ch1=0x12345 as LE u32.
- **Receiver:** `tools/colmi/r09_rawppg_stream.py` — subscribes de5bf729, starts realtime HR, decodes `BC`/0xF0 frames to (ch0,ch1) u32; parser unit-tested against the builder's exact emitted frame (round-trips). Bounded-BLE discipline + os._exit watchdog. Not deployed to the lab VM yet.

⚠ **KEY ON-TARGET RISK (validate at flash, w/ recovery net):** calling `FUN_0082c4e0 → func_0x00003622` (ROM GATT-notify) from the a1 **timer-tick context**. Stock calls FUN_0082c4e0 from the big-data command handlers (task context); the tick may differ. If it misbehaves, fallback = enqueue via the big-data ring `FUN_0082c9b0`. This is why no flash without a recovery net.

**FLASH GATE (unchanged):** T-4028 laptop reboot (WinRT flash path) + recovery net staged + explicit the operator go. First flash IS the on-target test; have the receiver + a re-flash-to-stock path ready.

### RECOVERY NET (consolidated, ready for go-time)
The option-4 change is additive + minimal (a1-01 byte-identical; only extra BC/0xF0 frames on de5bf729), and the R09 OTA is **dual-bank** (a rejected/bad image does NOT brick — see `2026-09-24-r09-cfw-session-decisions.md`). Re-flash-to-stock path:
1. **Stock image:** `r09.bin` sha256 **ac833c69852ccfeae7b4f4ae18b664d26a036f96ecc23e6111f78b88b11c23f2** (durable on the GPU box `~/tools/r09.bin`). Stage next to the flasher on the laptop.
2. **Flasher:** `r09_dfu_flash.py` on the laptop (WinRT bleak — avoids the lab VM BlueZ 0x0e CCCD blocker; `2026-09-25-r09-dfu-notify-0x0e-blocker.md`). DFU handles: write **0x0016**, notify **0x0018**, CCCD **0x0019**. Run `--probe` first with the ring by the laptop.
3. **Flash order on the operator's go:** reboot laptop (clears T-4028) → stage stock `r09.bin` + `r09_rawppg_bc.bin` + flasher → the operator wears ring, positioned by laptop → `--probe` → flash `r09_rawppg_bc.bin` → verify fw reads back + run `r09_rawppg_stream.py` on the lab VM → if any misbehavior, re-flash stock `r09.bin` (same flasher) and confirm fw/HR healthy.
4. **Verify stock restore:** device-info FW char via `read_info.py`; realtime HR works (`r09_bond_test.py`).

## ★★★★★★ OPTION-4 FLASHED + DIAGNOSED (2026-09-27) — egress works, HR works, but the hook doesn't fire in realtime HR (NEGATIVE)

- **FLASHED** `r09_rawppg_bc.bin` (sha 4bd979b3) via laptop/WinRT (`r09_dfu_flash.py`, 135/135 chunks + End, clean). The operator go. One WinRT service-discovery race on immediate reconnect-after-(probe)-disconnect → fixed by a 10s settle + retry. `--probe` (Start+Init only) passed first (battery OK, initType 0x04 honored).
- **DIAGNOSTIC** (`tools/colmi/r09_flashdiag.py`, ring worn, run on the laptop) — three findings:
  1. **de5bf729 egress WORKS (premise CONFIRMED in-harness):** stock big-data requests (temp 0x25, spo2 0x2A) returned BC frames on de5bf729 (`{0x25:4, 0x2a:1}`). So `FUN_0082c4e0`/big-data → de5bf729 DOES reach a plain central. The option-4 egress assumption (which I had NOT confirmed pre-flash — the gate was ring-availability-blocked) is valid.
  2. **HR runs / ring healthy:** 60× `0x69` StartHeartRateRsp on 6e400003, HR stable ~88. cmd-105-type-1 realtime HR runs the optical loop + computes HR; the CFW preserves a1-01 so HR == stock.
  3. **`0xF0` emit = 0 on BOTH de5bf729 AND 6e400003.** The CFW's BC/0xF0 emit never appeared anywhere.
- **CONCLUSION:** egress works + HR/optical runs, yet no emit → **`FUN_00826aaa` (hook @0x826b04) does NOT tick during cmd-105-type-1 realtime HR** (the 0x209cac mode-binding the hook-site RE could not trace — its setter is not in the overlay), OR (less likely, no crash) the `FUN_0082c4e0` call from that tick context silently fails. Same CLASS of miss as option-1 (FUN_00835bd6 also produced nothing in realtime HR). **The ~<HR>-bpm HR is computed by a DIFFERENT optical tick than the one I hooked.**
- **NEXT RE (Ghidra `~/tools/r09proj.*`):** trace the cmd-105-type-1 StartHeartRate handler → which optical tick it activates (the one computing the <HR> bpm) + where ch0/ch1 is fresh in THAT tick + whether that context can call `FUN_0082c4e0`. Prime candidate: **`FUN_00835bd6`** (HR-algo tick; fresh ROM read via `FUN_008362aa` @0x835c02 → ch0/ch1 in regs) — option-1 hooked it but emitted via the dead SEND_FN; **re-hooking it with a `FUN_0082c4e0` emit might work IF it runs in cmd-105-type-1 AND the context permits the ROM notify** (verify BOTH before building, per the verify-before-flash discipline — which this attempt half-skipped on the egress gate). Also find which 0x209cac mode value cmd-105-type-1 sets (ROM/handler setter).
- **Recovery:** CFW is HR-functional (stock-equivalent + dormant emit); stock `r09.bin` (ac833c69) + option-1 `r09_rawppg.bin` staged on the laptop for rollback. Rollback vs leave-on surfaced to the operator. New diagnostic tool committed: `tools/colmi/r09_flashdiag.py` (watches both notify chars + big-data egress + HR).
- **Lesson:** I flashed before empirically confirming de5bf729 egress in-harness (the pre-flash gate was ring-availability-blocked and I proceeded on the design inference). The egress turned out fine, but the discipline (verify the full path on-target before flashing) would also have caught the hook-doesn't-fire issue earlier via an emit-context test. Next attempt: verify the chosen tick FIRES in the target mode before flashing.
