# echo-mic-relay

Laptop-side + Car Thing-side pipeline that carries raw PCM audio from the
Car Thing's 4-microphone array (ALSA `hw:0,0`, S32_LE 48 kHz 4-channel) to
the server mosquitto broker on `echo/input/raw_pcm/carthing`. Result feeds
Echo's `[mqtt_audio_source]` wildcard subscription (`echo/input/raw_pcm/#`).

The webapp capture path this replaced is dead on the CrKey/Chromecast
chromium build the Car Thing kiosk runs (getUserMedia stubbed to always
throw). Full architecture writeup:
[`notes/2026-09-14-carthing-mic-pivot-to-native-arecord.md`](../../notes/2026-09-14-carthing-mic-pivot-to-native-arecord.md).

## Data flow

```
Car Thing (Linux, aarch64)
  arecord -D hw:0,0 -c 4 -f S32_LE -r 48000 -t raw   (B5: real 4-mic array)
    |
    v
  bash /dev/tcp/203.0.113.150/9999           (dev_stream.sh)
    |                                       [outbound TCP, USB-net]
    v
The operator's laptop (Windows 11)
  socket.recv() to 60ms wire block          (listen_and_publish.py)
    |
    v
  downmix 4ch -> mono + decimate 48k -> 16k + S32 -> S16
    |                                       (numpy fast path, pure-py fallback)
    v
  paho.mqtt.publish(topic='echo/input/raw_pcm/carthing',
                    broker='198.51.100.49:1883')
    |                                       [private network]
    v
server mosquitto (198.51.100.49:1883)
    |
    v
Echo daemon [mqtt_audio_source].topic = 'echo/input/raw_pcm/#'
```

## B5 — bridgething coexistence

Verified 2026-09-14: our arecord holding `hw:0,0` first, then starting
bridgething, results in bridgething coming up + kiosk usable + our arecord
holding the array the whole time. Bridgething's mic subsystem silently
skips its init when the ALSA device is busy. Kiosk / gateway / webapps /
Bluetooth / iAP2 all work normally; the mic-driven wakeword pipeline is
inert. Correct order matters: **our arecord must be up before bridgething**,
otherwise bridgething grabs `hw:0,0` first.

Boot sequence to establish B5 on the device:
```bash
systemctl stop bridgething-stock.socket bridgething-modern.socket bridgething.service
bash /var/echo-mic-publish/stop_stream.sh   # kill any stale arecord
pidof arecord | xargs -r kill
sleep 2
bash /var/echo-mic-publish/start_stream.sh  # our arecord grabs hw:0,0 now
sleep 3
systemctl start bridgething.service         # bridgething comes up around our hold
```

## Layout

- `listen_and_publish.py` — the laptop-side TCP listener + paho-mqtt
  publisher. Configurable via env: `MIC_BROKER_HOST` (default the server
  private network IP), `MIC_BROKER_PORT`, `MIC_TOPIC`, `MIC_LISTEN_HOST`,
  `MIC_LISTEN_PORT` (default `0.0.0.0:9999`), and `MIC_GAIN` (default 30x
  — compensates for `hw:0,1`'s low-signal capture).
- `dev_stream.sh` — device-side one-shot: opens `/dev/tcp/<laptop>/9999`,
  runs `arecord` with the configured capture device, streams raw PCM out.
  Exits when arecord exits. Env: `MIC_LISTEN_HOST`, `MIC_LISTEN_PORT`,
  `MIC_CAPTURE_DEV` (default `hw:0,1`), `MIC_CAPTURE_SECS` (default empty
  = run until killed).
- `start_stream.sh` — device-side supervised launcher. Writes
  `stream.pid`, backgrounds a restart loop that reruns `dev_stream.sh` on
  any exit with a 2s sleep. Idempotent: refuses to double-start.
- `stop_stream.sh` — device-side stop: reads `stream.pid`, kills the
  restart-loop process group + any surviving `arecord`, removes the
  pidfile.

## Deploy

### Device (`root@bridgething.local`)

The bridgething image's `/` is read-only, so persistence via
`/etc/systemd/system/` isn't available. Persistence is
laptop-scheduled-task-driven (below), so the device just needs the
scripts sitting in `/var/echo-mic-publish/` waiting for a nudge:

```bash
scp dev_stream.sh start_stream.sh stop_stream.sh \
    root@bridgething.local:/var/echo-mic-publish/
ssh root@bridgething.local 'chmod +x /var/echo-mic-publish/*.sh'
```

### Laptop (`$env:USERPROFILE\echo-mic-relay\`)

Idempotent installer in [`laptop/install.ps1`](laptop/install.ps1):

```powershell
cd services\echo-mic-relay\laptop
powershell -File install.ps1
Start-ScheduledTask -TaskName EchoMicListener
```

The installer copies `listen_and_publish.py` + `run_listener.ps1` into
`~\echo-mic-relay\` and registers the `EchoMicListener` scheduled task
(AtLogOn, RunLevel Highest, RestartInterval 1min RestartCount 999).
Re-running overwrites in-place and re-registers.

Launcher shape (see [`laptop/run_listener.ps1`](laptop/run_listener.ps1)):

1. `ssh root@bridgething.local 'bash /var/echo-mic-publish/start_stream.sh'`
   nudges the device streamer on (best-effort; a failed nudge doesn't
   stop the laptop-side listener from coming up).
2. Enters a supervised loop keeping `python listen_and_publish.py` alive
   (any exit → 5 s sleep → relaunch).

Full setup captured in
[`notes/2026-09-14-carthing-mic-pivot-to-native-arecord.md`](../../notes/2026-09-14-carthing-mic-pivot-to-native-arecord.md)
§Robust setup.

## Verify

```bash
# on the server
mosquitto_sub -h 127.0.0.1 -t 'echo/input/raw_pcm/#' -F 'bytes=%l' -C 100 -W 5
# expect ~100 lines "bytes=640" over ~2s (200 fps burst-buffered by
# arecord's period cadence; sustained data rate ~128 KB/s, 4x realtime).
# Zero lines = broken transport somewhere in the chain.
```

## Layout addendum

- `dev_stream.sh` default is now `MIC_CAPTURE_DEV=hw:0,0` + 4-channel S32_LE
  48 kHz, per B5 (was `hw:0,1` mono S16 16 kHz in the pre-B5 path A landing).
- `listen_and_publish.py` grew a downmix + decimate + S32-to-S16 step that
  turns the 4-channel S32 48 kHz wire stream into the mono S16 16 kHz Echo
  expects. Uses numpy when available (fast), falls back to pure-Python (~3x
  slower but still comfortably realtime for one device).

## Known limitations

- **Naive decimation** (no low-pass before 48k→16k downsample). Audio above
  8 kHz Nyquist aliases into the output. Speech is mostly under 4 kHz so
  intelligibility survives, but VAD probability may be off vs. properly
  bandlimited input. Fix: add a scipy `firwin` low-pass ahead of the
  `[::DECIMATE]` step (~10 lines, needs scipy on the laptop).
- **Peer-loss burst behavior.** arecord delivers audio at realtime, but the
  laptop-side listener occasionally reports bursts of ~4x realtime — the
  buffering cadence is on the device arecord's period size, not exact 20ms
  ticks. Echo's adapter forwards each publish payload straight into the VAD
  mpsc without rate-checking, so bursts don't affect downstream correctness.
