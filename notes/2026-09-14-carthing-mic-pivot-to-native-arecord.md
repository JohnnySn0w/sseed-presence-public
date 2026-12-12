# Car Thing mic pivot — 2026-09-14

## Why the pivot

T-3712 landed a BridgeThing webapp (`carthing/apps/mic-publisher/`) that captures the
Car Thing mic in the chromium kiosk via `navigator.mediaDevices.getUserMedia`,
resamples to 16 kHz mono, and forwards 20 ms i16-LE frames to a Deno-side
extension that MQTT-publishes them to Echo. The operator went to activate it and
`getUserMedia` threw `NotSupportedError: Not supported`.

CDP-eval against the live kiosk (`ssh laptop → curl http://bridgething.local:9222/json`
for the page URL, then `Runtime.evaluate` over the page's CDP WebSocket) confirmed
what was going on:

- **Page URL:** `http://127.0.0.1:8891/` — localhost, secure context ✓
- **Chromium build:** `147.0.0.0 CrKey/1.56.500000`
- **API surface:** `navigator.mediaDevices` is an object; `getUserMedia`,
  `getDisplayMedia`, `RTCPeerConnection` are all `typeof function`; `AudioContext`
  and `AudioWorklet` too.
- **But every call throws:** `NotSupportedError: Not supported`.
  Verified against `{audio:true}` (plainest constraints), the full
  `{echoCancellation, noiseSuppression, autoGainControl}` bag, and
  `getDisplayMedia({audio,video})`. `enumerateDevices` DOES list an
  `audioinput` — hardware is present, permission isn't the block.

The CrKey suffix is the Chromecast build family. That build stubs media-capture
APIs to unconditionally throw `NotSupportedError`, independent of secure context,
constraints, or permission grant. It is not fixable in webapp code. There is no
BridgeThing SDK surface for raw mic frames either (`voice` exposes only the
push-to-talk control verbs `pushToTalk / cancel / muteMic / stateGet` — no
audio-stream access). Upstream BridgeThing or upstream chromium is the only
webapp-level path.

The operator's call: pivot to **path A — native on-device capture, MQTT
publish direct**.

## The working pipeline

```
Car Thing device (Linux, aarch64, Bridgething 0.2.5 wrynose)
 └─ arecord -D hw:0,1 -f S16_LE -r 16000 -c 1 -t raw
     └─ bash /dev/tcp/203.0.113.150/9999  (outbound TCP over the USB-net)
        └─ the operator's Windows laptop  (203.0.113.150 on USB-net, private network-connected)
            └─ listen_and_publish.py  (paho-mqtt)
                └─ 198.51.100.49:1883  (server mosquitto private network listener)
                    └─ topic echo/input/raw_pcm/carthing
                        └─ Echo daemon
```

### Notes on choices

- **`hw:0,1` not `hw:0,0`.** The BridgeThing daemon (PID 870 on device) holds
  `/dev/snd/*` for card 0 device 0 ("Superbird device 0"); `arecord -D hw:0,0`
  fails with `audio open error: Device or resource busy`. Card 0 device 1 is
  free and captures cleanly at S16_LE 16 kHz mono.

- **Outbound `/dev/tcp` from device instead of `ssh laptop 'arecord' | pipe`.**
  Windows OpenSSH's binary-stdout path is corrupt — over a `ssh device 'arecord'
  > laptop.raw` transfer, 96000 bytes of raw PCM at the device end reproducibly
  arrived as 12000 bytes at the laptop end (87.5% loss, always exactly 12000
  bytes regardless of `-T` for no-tty or `2>/dev/null` on the remote). The
  bytes lost look consistent with cmd.exe / OpenSSH treating the stream as
  text and stopping at the first `0x1A` (Ctrl-Z EOF) byte in the PCM. There
  is no way to force binary mode across the stack from the Bash side of the
  bridge. Device-side outbound `/dev/tcp` bypasses the whole `ssh | pipe` leg;
  device and laptop are directly reachable over the USB-net.

- **Client on device: pure bash `/dev/tcp`, no external deps.** Bridgething is
  a stripped OpenEmbedded image with `/` mounted read-only, no package manager
  (no opkg / apk), no Python, no netcat / socat, no mosquitto-clients. Bash 5.3
  and busybox are present, and Bash's `/dev/tcp` builtin works. That's the whole
  device-side transport — one line, no binaries to ship.

- **MQTT publisher on laptop, not device.** Same reason (no MQTT client on
  device), plus the laptop is the only leg with a route to the server private network.
  paho-mqtt is a permissive layer over the raw MQTT bytes; 640-byte QoS 0
  publishes at ~50 fps sustained.

## Layout

**Device — `/var/echo-mic-publish/`** (the only writable directory tree on device
that survives reboot; `/etc/systemd/system` is read-only, `/run/systemd/system`
is writable but tmpfs):

- `dev_stream.sh` — one-shot: opens `/dev/tcp/$MIC_LISTEN_HOST/$MIC_LISTEN_PORT`,
  runs `arecord` with the configured device, streams raw PCM out. Exits when
  arecord exits.
- `start_stream.sh` — starts `dev_stream.sh` in a restart-loop wrapper detached,
  writes `stream.pid`, logs to `stream.log`. Idempotent (refuses to double-start).
- `stop_stream.sh` — reads `stream.pid`, kills the process group + any surviving
  arecord, removes the pidfile.
- Legacy: `echo-mic-publish.sh` + `connect.bin` + `pub_header.bin` — first
  device-side attempt (bash-native MQTT publisher). Superseded by the outbound
  path above; kept for reference. Delete once the arc closes.

**Laptop — `C:\Users\<user>\`** (present but not yet auto-started):

- `listen_and_publish.py` — TCP listener on `0.0.0.0:9999`, publishes each
  640-byte chunk to `198.51.100.49:1883` on `echo/input/raw_pcm/carthing`.
  Long-running, one MQTT client per session, reconnects the TCP listener on
  device disconnect.
- `start_listener.ps1` — Start-Process detached Python, records
  `listener.pid`, logs stderr to `listener.err.log`.

## Operating

Fire the full pipeline (assumes laptop listener is running):

```bash
# On device (over ssh):
bash /var/echo-mic-publish/start_stream.sh

# To stop:
bash /var/echo-mic-publish/stop_stream.sh
```

Fire the listener (laptop, PowerShell):

```powershell
powershell -File start_listener.ps1
# check: Test-Path listener.pid
# stop: Stop-Process -Id (Get-Content listener.pid)
```

Verify from server:

```bash
mosquitto_sub -h 127.0.0.1 -t 'echo/input/raw_pcm/#' -F '%t bytes=%l'
```

## Followups

- **Echo-side topic flip.** The operator's `echo.toml` `[mqtt_audio_source].topic`
  needs to be `echo/input/raw_pcm/#` (wildcard) to pick up the `/carthing`
  suffix. No Echo daemon on server or laptop currently — this happens when he
  brings Echo up.
- **Persistence.** Device rootfs is read-only, so a systemd unit at
  `/etc/systemd/system/` won't land. Options if he wants boot-persistent:
  (a) unit at `/run/systemd/system/` bootstrapped by a snippet in whatever
  file bridgething-boot considers user-editable; (b) leave it as an ad-hoc
  `start_stream.sh` he runs after boot. Path (b) matches current UX.
- **T-3713 (source-tagging follow-up).** Now that publish topic has a
  `/carthing` suffix and Echo will need the wildcard subscription, the
  daemon adapter should thread the topic-derived source through the segment
  metadata. Ticket already filed.
- **Deprecate the webapp mic path.** `carthing/apps/mic-publisher/` is now
  dead code for this device family — the webapp getUserMedia path can't
  be revived without a chromium build change. Decide whether to remove the
  webapp entirely or keep it as a reference implementation for future
  non-CrKey targets. Not urgent; no runtime cost either way.

## Robust setup (2026-09-14)

### Laptop-side (Windows Task Scheduler + supervised launcher)

- `~/echo-mic-relay/` (`C:\Users\<user>\echo-mic-relay\`) holds
  `listen_and_publish.py`, `run_listener.ps1`, `start_listener.ps1`,
  `check_listener.ps1`.
- Scheduled task **`EchoMicListener`** (registered by
  `install_scheduled_listener.ps1`, `-AtLogOn` trigger, `-RunLevel Highest`,
  `RestartInterval 1min RestartCount 999`).
- The task launches `run_listener.ps1`, which:
  1. `ssh root@bridgething.local 'bash /var/echo-mic-publish/start_stream.sh'` —
     kicks the device-side streamer on. `start_stream.sh` is idempotent (checks
     `stream.pid` and refuses to double-start), so re-nudges on reboot are safe.
  2. Enters a supervised `while` loop that keeps `python listen_and_publish.py`
     alive — if the process exits for any reason, restart after 5 s.
- Logs to `~/echo-mic-relay/listener.log` (launcher timeline) and
  `listener.err.log` / `listener.out.log` (stdout/stderr of listener).

Manual admin:
```powershell
Start-ScheduledTask -TaskName EchoMicListener
Stop-ScheduledTask -TaskName EchoMicListener
Get-Content ~\echo-mic-relay\listener.log -Tail 20
```

### Device-side (supervised restart loop)

Bridgething's rootfs is mounted read-only, so `/etc/systemd/system/` can't hold a
persistent unit (`/run/systemd/system/` is writable but tmpfs → wiped on reboot).
Persistence relies on the laptop-side task nudging the device on each the operator
logon.

- `/var/echo-mic-publish/start_stream.sh` — writes `stream.pid`, backgrounds a
  restart loop that runs `dev_stream.sh` and reawaits with 2 s sleep on any exit.
- `/var/echo-mic-publish/stop_stream.sh` — reads pidfile, kills the loop's
  process group + any surviving `arecord`, removes pidfile.
- `stream.log` collects the restart-loop trace.

### End-to-end verification

server-side (broker + Echo host):
```bash
mosquitto_sub -h 127.0.0.1 -t 'echo/input/raw_pcm/#' -F 'bytes=%l' -C 100 -W 5
# expect: 100 lines "bytes=640" over ~2s (200 fps burst-buffered by arecord's
# period cadence; sustained data rate ~128 KB/s, ~4x realtime)
```

### Echo-side integration (pending Echo bringup)

Echo daemon isn't running on server or laptop today. Whenever it comes up:

1. `echo.toml` `[mqtt_audio_source]` needs `broker_host = "198.51.100.49"`,
   `broker_port = 1883`, and `topic = "echo/input/raw_pcm/#"` (wildcard, matches
   the `/carthing` suffix the publisher lands on).
2. Verify VAD ingest by running the Echo daemon + speaking into the Car Thing;
   segment records should arrive in the transcript.
3. Source tagging (`carthing` vs. future `demo` etc.) tracked in sseed-config
   T-3713 — extends `MqttAudioSourceAdapter` to thread the topic-derived source
   through the segment metadata. Not urgent until concurrent multi-mic scenarios.
