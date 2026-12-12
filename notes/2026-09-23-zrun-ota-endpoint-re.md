# ZRun app OTA reverse-engineering — firmware-pull path for the JieLi e-badges

Date: 2026-09-23. Owner: Agent_b. Arc: badge CFW (T-3955). Trigger: The operator's idea to
steal the stock firmware image via the companion app's FOTA instead of a teardown/wired dump.

## TL;DR
The ZRun app does **not** bundle firmware; it pulls it OTA from the OEM cloud and pushes it
over BLE (JieLi RCSP). The version-check endpoint appears **unauthenticated**, so sending an
*old* version should return the newest firmware `downloadUrl`, which we then curl directly —
no teardown, no BLE push, no MITM, no emulator. Last unknowns are two device-supplied params
(`deviceType`, `model`), readable off the H01 over BLE.

## The app
- **Package:** `com.zijun.zrun` (ZRun), covers the whole white-label e-badge family
  (Beambox / Mooden / ZRun are the same JieLi AC707N/BR35 reference badge, rebranded).
- **OTA stack:** `com.jieli.jl_bt_ota` + `com.jieli.jl_rcsp` + `com.jieli.otasdk` +
  a `com.qix.library.ota.OTAManager` wrapper (same "qix" family as our laptop BLE tooling).
  Flow: version-check API -> `HasNewVersion{downloadUrl, versionInfo, forceUpgrade}` ->
  `UpgradeViewModel.downloadBin` downloads the file -> MD5-verify -> RCSP OTA over BLE.
- No firmware in the APK (only `DebugProbesKt.bin`, a Kotlin-coroutines artifact).

## The OTA endpoint (from decompiled `com/zijun/zrun/ui/upgrade/a.java`, UpgradeViewModel.fetchOTAInfo)
```
POST https://www.zgntec.com/hy-cloud/app/{deviceType}/upgrade
Content-Type: application/json
{ "model": "<device_serial_num>", "type": "OTA", "version": "<x.y.z>" }
```
- `{deviceType}` = the `str` arg to `UpgradeViewModel.s(String)` (a.java:997) -> `new d(str,...)`;
  its value comes from the connected device (not yet pinned statically).
- `model` = pref `device_serial_num` (int), set from the connected badge.
- `version` = pref `device_firmware_version` split on "." using parts [1].[2].[3].
- **No token/signature** set in the request builder (`d.i()`), only Content-Type + the JSON body
  -> looks unauthenticated. Response is `HasNewVersion{downloadUrl, versionInfo, forceUpgrade}`.
- Precedent: this is the same shape as the R09 ring pull ([[../notes/2026-09-22-r09-stock-firmware-pull.md]]).

## Backends map (from the dex/decompile)
- **`www.zgntec.com/hy-cloud/app/`** — OEM device cloud (ZGN Tec). Known paths: `/clockdial/*`,
  `/weather/forecast`, and `/{deviceType}/upgrade` (the OTA one). `admin.zgntec.com/api/v1/...` = file preview.
- **`watch-static.cdn.bcebos.com`** — Baidu BOS CDN (hosts AIGC samples; likely also firmware).
- **`swapi.yueqizhixiang.com`** — LLM/AIGC backend (`/llm/*`, `/dmp/*`), not firmware.
- `api.lizheng.design` — SDK config + error reporting. xfyun/baidu = voice/TTS.

## Remaining step to the firmware
1. Read the H01's `model` + firmware `version` over BLE (same GATT already mapped; H01 must be awake/advertising).
2. Determine `{deviceType}` (from the BLE device info, the app device catalog, or enumeration).
3. `POST` the endpoint with an **old** `version` to force an upgrade response -> get `downloadUrl`.
4. `curl` the firmware (JieLi `.ufw`/`.bin`); verify MD5 against the response `fileMd5`.
Whether `{deviceType}`/`model` are per-model (shared across all H01s) or per-unit is TBD; reading one H01 resolves it.
Note: we may not strictly need this image — the e87-family stock (`ecats/firmware/dump_E87.bin`,
`oem-e87-restore.ufw`) is already the BLE-recoverable net for the E92 canary, and the H01 shares the e87 profile.

## Tooling stood up (durable, reusable for the badge-APK arc)
- **jadx 1.5.6 + Temurin JRE 21** on the GPU box at `~/tools/jadx`, `~/tools/jre` (no sudo; the GPU box lacks `unzip`,
  extract zips via `python3 -m zipfile`). Decompile: `JAVA_HOME=$HOME/tools/jre JADX_OPTS="-Xmx16g" ~/tools/jadx/bin/jadx --no-res --no-debug-info -d <out> <apk>` (16g heap avoids the T15/T16 OOM).
- Decompiled ZRun 2.4.0 source: `the GPU box:~/tools/zrun-src` (19.5k .java). Base APK: `~/tools/zrun-base-2.4.0.apk`.
- APKs (2.3.0 + 2.4.0 XAPKs) pulled to a session scratchpad (ephemeral) from the laptop; mirrors
  Cloudflare-wall headless curl, so the operator downloaded them in-browser. Analyzed **static only** (unzip + strings/grep + jadx), never installed/run.
- **DragonJAR `Android-Pentesting-Skill`** (Claude Code skill; jadx/apktool + Semgrep + 37 Frida incl. SSL-unpin)
  cloned at `~/jieli-badge/android-pentest-skill` — its SSL-unpin is the fallback (MITM the live app) if the direct endpoint is guarded.
- **Jieli Wiki** (ebadge-sdk docs): `http://47.108.71.123/en/ebadge-sdk/` (JS-rendered nav; architecture/build/flash pages) — the operator-supplied, worth mining for the flash/OTA process.

## Empirical results — endpoint probing (2026-09-23, live)
- **Confirmed endpoint:** `POST https://www.zgntec.com/hy-cloud/app/prod/upgrade`. The `{deviceType}` path
  segment is actually the **environment** — `UpgradeViewModel.q("prod")` (or `"dev"` under `test_mode`),
  a.java:437/439. `badge`/`baji`/`watch`/`179` all 404; `prod`/`dev` reach the handler.
- **Body (validated by server):** JSON `{"model": "<serial>", "type": "OTA", "version": "<x.y.z>"}`.
  Empty `{}` → `CD001003 请求参数不能为空` (params required); GET → "method not supported" (POST only).
  **Unauthenticated** — no sign/appsign headers on this call; the only global OkHttp interceptor
  (`ja.a`, added in `MyApp.java:212`) is a **logger**, not an auth signer.
- **H01 device values (read over BLE via qix):** `qix sysinfo` → fw_version 0x0d = **1.16.2.28**,
  `project_code=jl_sdk_ac697_publish`, `vid_pid=0002:008b`, `auth_key=<redacted>`, battery 100%.
  `qix bind` (state=0) → firmwa_version=**11.1.0.7**, **serial=<serial>** (~0x<serial-hex>),
  **platform=0x00380600**. App computes `version` = `device_firmware_version.split(".")[1..3]` = `1.0.7`.
- **WALL:** every model I tried (serial <serial> / <serial>, signed, platform 3671040, pid 139,
  info-code 4097) with versions {0.0.1, 1.0.7, 11.1.0.7} → `CD000003 处理失败` (processing failed).
  Params are accepted but processing fails. Leading hypotheses: (a) device must be **registered
  server-side** first (app may POST a bind/register before OTA works); (b) `model` must be a specific
  **product code** not equal to the BLE serial; (c) H01 already on newest fw so there is **no newer
  image**, and/or the OTA is a **delta** needing an exact from-version.
- **Clean finishes:** (1) **MITM the live app** (ZRun on a spare/rooted Android + H01 paired +
  pentest-skill SSL-unpin) to capture the exact working request + `downloadUrl`; (2) accept the
  **e87-family stock** (`ecats/firmware/dump_E87.bin`, `oem-e87-restore.ufw`) as the BLE-recovery net,
  same as the E92 canary. Surfaced to the operator for the call.
- **qix commands learned:** `scan info battery bootstrap push dump-health bind unbind sysinfo raw dump
  auth raw-rcsp fs flash rawflash ... rcsp-flash bond listen soft-reset reset`. `bind` needs bootstrap
  first (bare `bind` times out on 0x61); E87 bind can return a partial 30B/gated response.

## DEFINITIVE — the `model` field IS the serial (E92 confirms, 2026-09-24)
Resolves the "what is `model`?" question and kills hypothesis (b) above (`model` = some product
code != the BLE serial). It is NOT a product code and NOT the human name "E92"; the field NAMED
`model` is literally `device_serial_num`. The field name is a red herring. Confirmed on a **second
device** (the E92) via a fresh path: a **static decompile of the re-signed ZRun `base_dec`** plus a
**live MMKV scrape** off the running app, independent of the H01 endpoint probing above.

**Delivered mapping (E92 OTA check):**
```
POST https://www.zgntec.com/hy-cloud/app/prod/upgrade
{ "model": "1561", "type": "OTA", "version": "1.0.1" }   # NB: 1561/E92 is NOT provisioned server-side (CD000003); schema shown for the mapping. See the SOLVED section.
```
- `model` = `device_serial_num` (int) = **1561** for the E92. (1561 also shows up in the E92 adv
  manufacturer-data bytes `19 06` = little-endian 0x0619 = 1561 — same value, two sources.)
- `version` = processed `device_firmware_version`.
- `type` = `"OTA"` constant.

**Derivation chain (from the re-signed `base_dec` decompile):**
`com.zijun.zrun.ui.upgrade.a$d.invokeSuspend` reads MMKV store `wn.x`:
- `device_serial_num` (int) -> `model`
- `device_firmware_version` (string) -> `version`, via split on ".", trim trailing-empty segments,
  then take parts **[1].[2].[3]** — i.e. DROP the leading segment: `11.1.0.1` -> `1.0.1`,
  `11.1.0.7` -> `1.0.7` (confirmed against the live server, see the SOLVED section)
then builds the request through `gp.i(v10 = serial, v11 = version)` -> `a$d.i(int, String)`, which
puts `{model, type: "OTA", version}`.

**E92 params scraped from the ZRun MMKV** (`/data/data/com.zijun.zrun/files/mmkv/ZRunApp`, pulled to
`~/zrun-patch/capture/ZRunApp`, stored **unencrypted**):
`device_type=179`, `device_serial_num=1561`, `device_firmware_version=11.1.0.1`, `pact_version=2.7`,
`device_name=E92`, mac `00:00:5E:00:53:4A`.

**E92 GATT (host-side dump, dongle on the lab VM host):** JieLi service `0000ae00` (ae01 write /
ae02 notify), custom `c2e6fd00` (fd01-05), Battery `180f`, GAP name "E92". **No standard
Device-Information service** -> the serial and fw string are only reachable via the JieLi RCSP bind,
after which the app maps the serial into the `model` field. This is why the field is misleadingly named.

**Version transform (CORRECTED, confirmed against the live server 2026-09-24):** the app trims
trailing-empty segments then sends parts **[1].[2].[3]**, dropping the leading segment. So
`11.1.0.7` -> `1.0.7` and `11.1.0.1` -> `1.0.1`. The earlier `[1..3]` reading (line ~73) was RIGHT;
a prior draft of this section wrongly claimed the leading segment was kept (`11.1.0.1` full) -- that
is WRONG. Proof: with `model=1592`, `version=1.0.7` returns `CD000004` (already latest) and any lower
version returns the download. Full response-code map in the SOLVED section.

**Cross-check (H01):** its `model` = serial **1592** (adv-derived; the earlier `<serial>` from qix
was a different field and is WRONG for `model`), version sent `1.0.7`. The live server accepts 1592
and serves its firmware, proving the mapping end-to-end (SOLVED section).

**What this does / does not resolve:** it closes the "last unknowns" from the TL;DR (`deviceType`
path = environment `prod`/`dev`, done in the empirical section; `model` = serial, done here). It does
**not** by itself defeat `CD000003` on the H01 — the leading read there remains "device already on the
newest firmware, so nothing is served" (see the CD000003 refinement section). The E92 finding is about
the **request schema**, now nailed down on two devices, not about whether an image gets returned.

## H01 host-side scrape (2026-09-24) — same method as the E92
The operator enabled the H01's BLE; scraped host-side from the lab VM (dongle on `hci0`, 00:00:5E:00:53:3A) with
the same tooling as the E92 (`~/blevenv/bin/python ~/badge_gatt_recon.py scan|dump`). No emulator/MMKV
this pass (v16 guest BT still wedged), so the serial is read from the **adv**, and the fw string is
carried from the prior qix bind.

- **Adv:** mac `00:00:5E:00:53:8C`, name `H01`, service `0000fd00`, mfr-data (company 0x6DB3) =
  `46 8a 00 01 b4 8c 38 06` = `[6-byte MAC][38 06]`. Trailing `38 06` little-endian = **0x0638 = 1592** —
  the same `[MAC][serial-LE]` adv layout that on the E92 gave `19 06` = 0x0619 = 1561 = the MMKV
  `device_serial_num`.
- **Derived `model` = 1592.** By the E92-proven pattern (its adv-trailing value == its MMKV
  `device_serial_num` == the value placed in `model`), the H01's `model` field = **1592**. This
  **corrects the earlier assumption** that H01 `model` = `<serial>`: that number is qix's raw bind
  serial (a different field, ~0x<serial-hex>), NOT the app's `device_serial_num`. Definitive confirmation
  still wants the ZRun MMKV (blocked: v16 BT wedged) or a mapped RCSP bind read.
- **version:** from `firmwa_version = 11.1.0.7`, the transform (trim trailing-empties, take parts
  [1].[2].[3]) -> `version = "1.0.7"`.
- **H01 OTA check (CONFIRMED live):** `POST .../app/prod/upgrade` with
  `{"model":"1592","type":"OTA","version":"1.0.7"}` -> `CD000004` (already latest); any lower
  `version` -> the firmware download. See the SOLVED section.
- **GATT (host-side dump):** JieLi `0000ae00` (ae01 write / ae02 notify), custom `c2e6fd00`
  (fd01-05; fd03 read = all-zero), Battery `180f`, GAP name `H01`. **No standard Device-Information
  service** — structurally identical to the E92, so serial/fw only come via the JieLi RCSP bind.
- **Result (CONFIRMED live):** `model=1592` IS provisioned. At its current version the check returns
  `CD000004` (already latest); sending any lower `version` returns the real firmware download, which
  was pulled and verified. See the SOLVED section below.

## CD000003 root-cause refinement (2026-09-23) — MITM likely futile too
- **No server-side device-registration.** The decompile shows the app only stores the serial LOCALLY from
  the BLE bind (`qn/j.java:1256 device_serial_num <- bindResponse.getSerialNumber()`) and POSTs the same
  `{model, type:OTA, version}` shape I do — there is NO device-register/bind POST to zgntec (only zgntec
  endpoints in code: `hy-cloud/app/{clockdial,weather,prod/upgrade}`, `admin.zgntec.com/api/v1/common/file/preview`).
  So `CD000003` is NOT a missing-registration issue.
- **Most likely = no update available.** With real serial (<serial>) + real version (1.0.7, from fw 11.1.0.7)
  the server still returns `CD000003 处理失败`. Since the app sends exactly what I send and CD000003 is the
  generic failure, the leading read is: the H01 is already on the newest firmware, so nothing is served —
  and a delta-OTA can't build from a non-real from-version like 0.0.1 either.
- **Consequence: MITM would ALSO yield nothing** if the device is current (the live app would see "no update"
  too). So the practical options narrow to (a) **accept the e87-family stock** (`ecats/firmware/dump_E87.bin`,
  `oem-e87-restore.ufw`) as the BLE-recovery net (recommended), or (b) a **wired UBOOT dump** (Pico 0x16EF)
  if we truly need this unit's exact image. MITM is only worth it if a pending update actually exists.
  → fold this into the operator's reply on (do not stack another message on the unanswered thread).

## OTA lifecycle SOLVED end-to-end — H01 firmware pulled (2026-09-24)
The full pull works with zero teardown / BLE / MITM. Live-confirmed against the OEM cloud.

**1. Version check (HTTP, unauthenticated).**
`POST https://www.zgntec.com/hy-cloud/app/{env}/upgrade` (`env` = `prod` or `dev`),
Content-Type application/json, body
`{"model":"<device_serial_num>","type":"OTA","version":"<[1].[2].[3] of device_firmware_version>"}`.
No signature/token. Response-code map (empirically nailed):
- `CD000001` 处理成功 -> update available. `body` = `{upgrade_content, download_address, upgrade_title,
  upgrade_version, upgrade_size}`. Returned whenever the sent `version` is *below* the server's current.
- `CD000004` 已是最新版本 -> valid model, already on the latest (sent `version` >= current).
- `CD000003` 处理失败 -> `model` not recognized / not provisioned server-side.
- `CD001003` 请求参数不能为空 -> empty body.
App parses to `HasNewVersion(downloadUrl, versionInfo)`; a non-empty `downloadUrl` -> "发现新版本固件".

**2. Download (HTTP, unauthenticated).** `UpgradeViewModel.downloadBin` (drake-net `Get`) fetches the
`download_address` straight off a public Tencent COS bucket into a `File`. The response carries **no
md5 field** (schema above), so integrity rests on the JieLi image's own header/CRC, not a server md5.
The bucket denies `list` (per-object read only), so the version-check endpoint is itself the
enumeration oracle: any provisioned serial + a low version yields that unit's URL.

**3. BLE push (JieLi RCSP OTA).** `UpgradeViewModel.z(File)` reads the bytes (`FileUtils.readFile`);
`BluetoothHelper` drives the JieLi RCSP OTA over the badge's `0000ae00` service (ae01 write / ae02
notify). `SendBleDataThread` chunks the image by BLE MTU (`len/mtu` full chunks + remainder) and
writes each via `writeDataByBle`. State machine (`com.jieli.otasdk.model.ota`):
OTAStart -> OTAWorking -> OTAReconnect (device reboots into the loader) -> OTAEnd.

**H01 firmware pulled + verified** (committed at `firmware/update_QX7409_BADGE01_H01_V11.1.0.7_20260514.bin`):
- URL: `https://share-1329296078.cos.ap-guangzhou.myqcloud.com/OTA/prod/1592/update_QX7409_BADGE01_H01_V11.1.0.7_20260514.bin`
- size 1,131,067 bytes (1.08M, matches `upgrade_size`); md5 `cc1c3f9eef7554f3d5ddfdbe52121cb9`;
  sha256 `c5c05d654d524364ddb8dcd2fd591f19a0eee8a7e911c648145ed68df8e4c506`.
- Header magic `bc af 01` + ASCII version `11.1.0.7`; strings include `hAC707N` (JieLi AC707N SoC),
  `lcflash_ota.bin` (loader/flash stage), `OTA_TOUT`. Genuine stock OTA image, built 20260514.

**Device provisioning:**
- **H01** serial `1592` -> provisioned; firmware `V11.1.0.7` served. Pulled.
- **E92** serial `1561` -> `CD000003` for every version tried -> **not provisioned** on the cloud; no
  OEM OTA image for the E92. It stays on the e87-family stock net (`ecats/firmware/dump_E87.bin`,
  `oem-e87-restore.ufw`), as already planned for the canary.
- The old H01 `model=<serial>` (qix raw bind serial) -> `CD000003`, confirming it was the wrong
  field; `1592` (adv / MMKV `device_serial_num`) is the correct `model`.

This closes the arc's original goal — steal the stock firmware via the companion-app FOTA instead of a
teardown/wired dump — for the H01. The `CD000003` wall in the earlier sections was two compounding
errors: the wrong `model` (qix serial instead of `device_serial_num`) AND, for the E92, a genuinely
unprovisioned device.

## Firmware image format + RE gating (2026-09-24)
All pulled images share the JieLi OTA container for the AC707N SoC (internal string `hAC707N`).
- **Header:** magic `BC AF 01`, then ASCII version (`11.1.0.7` etc.), then a length/CRC field.
- **Body:** the packaged firmware. **Encrypted/packed** — entropy is a flat ~7.99/8.0 from 0x0 to EOF,
  so no plaintext code or strings are visible yet.
- **Trailer:** a small table naming the packed sub-images: `lcflash_ota.bin` (the OTA flash-loader stub)
  and `cfg_tool.bin` (config), near the tail (~0x10E9AB / ~0x1102EC on the H01).

**RE gating (to get code logic):**
1. **Decryption is the first gate, not the ISA.** The flat ~8.0 body must be decrypted before any
   disassembly. Routes: the JieLi ebadge-SDK + flash tools (`isd_download` / `JL_Isd`; the
   The operator-supplied wiki `http://47.108.71.123/en/ebadge-sdk/`) which carry the key/decrypt; known
   community keys/tools for the AC70x family; or a wired/UBOOT raw flash dump off the live chip (it
   decrypts on load, so a raw dump can be plaintext).
2. **Then the ISA.** The AC707N core is JieLi-proprietary (their `pi32` custom 32-bit family, NOT ARM;
   some newer JieLi parts are RISC-V). No stock Ghidra/IDA processor module; the RE community has built
   a `pi32` SLEIGH module. Fingerprint the exact core from decrypted bytes before committing to a module.

Catalog of pulled firmwares: `firmware/README.md` (extensible table; the version-check endpoint is a
serial-oracle, so new devices get appended as they are found).

## Crack analysis — JLUFW container, static cipher (2026-09-24)
- **Container = JieLi `JLUFW`.** Footer magic `4A 4C 55 46 57` ("JLUFW") at the tail, plus a plaintext
  file-table naming the sub-files (`lcflash_ota.bin`, `cfg_tool.bin`). The header (`BC AF 01` + ASCII
  version + a 4-byte len/CRC) and the footer table are plaintext; only the inner sub-file payload is
  encrypted. This is a known, widely-reversed format (JieLi `.ufw`) -> community unpackers + the SDK's
  `ufw_maker`/`fw_add` apply.
- **Cipher is weak/static (not brute-force territory).** XOR of two same-size builds
  (`Y22_128_LONG2` V10.3.0.8 vs V12.4.2.4, both 2,171,387 B): `H(a^b)=7.725`, **6.69% identical bytes**,
  first-64k `H(a^b)=6.51`. That is a deterministic, position-static keystream (fixed XOR pad or ECB),
  NOT a per-build-randomized cipher -> the attack is keystream/key recovery, not 2^128 brute force.
- **No standard compression container** (no lzma/xz/gzip magic in-body) -> XOR/scramble, not zlib.
- **Attack order:** (1) community JieLi `ufw` unpacker on the image; (2) lift algorithm+key from the
  JieLi ebadge-SDK pack tool (`http://47.108.71.123/en/ebadge-sdk/`); (3) known-plaintext vs the
  constant JieLi loader stub / boot header to recover the static pad; (4) fallback: dump decrypted
  flash off the live chip via JieLi UART test mode.

## DECRYPTED — chipkey 0x9847, plaintext app.bin + code-logic breakdown (2026-09-24)
**Solved.** Toolkit: `ElectronicCats/jieli-ble-badge-research` (public RE of this exact AC707N/BR35 E87
badge), cloned at `~/jieli-badge/jieli-ble-badge-research`. Two pure-Python pieces: `tools/ufw-repack`
(`parse_ufw`) parses the JLUFW container; `tools/jl-flash-decrypt` (`jl_sfc_decrypt`) descrambles the app.

**Key:** chipkey `0x9847` for our H01 (BADGE01/E87, AC707N). Obtained WITHOUT hardware: it ships inside
the image's own `isd_config.ini` as a 32-byte `chipkey-bin` blob -> `chipkeybin_decode()` = 0x9847. (Alt
route, no image: brute-force -- the chipkey is only 16 bits and the SFC scramble is a 16-bit-keyed XOR
keystream, so all 65,536 values entropy-scored against a dump make the right key stand out; the repo's
DG01 = 0xB165 at H=6.94 vs ~7.95 baseline. A 2-fold alias exists; the `isd_config.ini` value is real.)
This also answers the earlier "can we brute-force?" -- the KEY is 2^16, trivially brute-forceable.

**Descramble:** JieLi SFC cipher = per-32B-block XOR of a CRC16(0x1021) LFSR keystream seeded
`chipkey ^ (((off - base) >> 2) & 0xFFFF)`. For the OTA `flash.bin` the app-area base = `appbase` =
the app_dir_head offset **0x2000** (NOT 0x1000, the raw-flash-dump base -- using 0x1000 barely moved
entropy). `jl_sfc_cipher(flash, 0x2000, .., base=0x2000, key=0x9847)` drops app.bin entropy
**7.99 -> 7.02** = plaintext. Repro: `parse_ufw(oem_bytes)` returns `chipkey` + `app_dir_appbase`;
app.bin sits at flash `0x2100` (1,020,320 B). Plaintext committed at `firmware/decrypted/`.

**Code-logic breakdown (from plaintext symbols; full instruction disasm still needs a pi32 Ghidra module):**
- **Platform:** JieLi AC707N / BR35, JieLi RTOS, dual-mode BT stack, 4MB NOR w/ FAT (SDFILE/VIRFAT),
  mounts as a USB disk (UDISK). Tasks: `BLE_TASK DEV_TASK DRW_TASK GUI_TASK RTC_TASK touch_task pmu_task
  avi_play_task badge_trans_task os_task`.
- **Display/UI:** ST77916 360x360 touchscreen, LVGL-style page UI. Pages = the feature set:
  `homebadge_page`, `camera_page`, `flashlight_page`, `games_menu_page` (+ `whack_a_mole_page`),
  `function_menu_page`, `file_sync_page`, `pair_mode_page`, `upgrade_page`,
  `charge/battery_low/power_on/power_off_page`, `engineering_mode/test_page`.
- **BT:** classic A2DP/HFP/SPP/FTP/REC (audio) + BLE; **RCSP** (JieLi remote-control protocol) is the
  companion-app channel (matches the ae00/FD00 GATT). `bt_audio_sync`, mic effects, VAD.
- **OTA:** JLOTA multi-transport (`ble/edr/spp/nand/nor/usb_hid/lcflash_ota.bin`), `tws_ota`,
  `upgrade_page` -- the on-device half of the cloud OTA mapped above.
- **Power:** `pmu_task`, battery/charge management, low-power tones.

Net: a JieLi BT badge with a touchscreen page-UI (home badge, camera, flashlight, games, file sync),
BT audio, USB-disk storage, and a full multi-transport OTA updater; it talks to the phone over BLE RCSP.
