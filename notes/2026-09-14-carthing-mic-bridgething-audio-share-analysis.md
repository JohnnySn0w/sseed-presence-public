# BridgeThing audio-share dig — 2026-09-14

Written after native-arecord path A landed (`2026-09-14-carthing-mic-pivot-to-native-arecord.md`) revealed that the only user-space capture path (`hw:0,1`) is a silent reference channel, and the real mic on `hw:0,0` is held exclusively by the bridgething daemon (PID 870).

The operator picked B ("reverse into bridgething's daemon to find whatever shared audio path chromium's original `getUserMedia` would have used"). This note captures what the source dig turned up + the trade-offs.

## Source

MIT-licensed at [JoeyEamigh/bridgething](https://github.com/JoeyEamigh/bridgething). Cloned shallow to the session scratchpad for the dig.

## What the daemon does with the mic

`crates/core/src/mic/alsa_capture.rs`

- Opens `MicConfig.device` — default `"hw:0,0"` — with `alsa::PCM::new(device, Direction::Capture, false)`. Blocking, exclusive open.
- Reads S32 multi-channel PCM (per `CHANNELS` constant in `bridgething_dsp::geometry`).
- Pipes each period through `Beamformer` + `to_pcm16` — output is S16 mono at the CaptureFormat sample rate (16 kHz default).
- Frames land on `mpsc::Sender<CapturedFrame>`.

The capture path is deliberately behind exclusive ALSA; there is no dmix / dsnoop / snoop-friendly aloopback set up alongside it. Third-party bash / arecord processes can't observe the mic without displacing the daemon.

## How the audio leaves the daemon

`crates/lib/src/gateway/to/voice.rs`

- Audio is emitted as `BridgeToGatewayVoiceMsg::Frame(VoiceFrame)` messages over the daemon's gateway WebSocket (`ws://bridgething.local:8892/`, msgpack-framed — same channel `bun run push` calls `switchTo` on).
- Each `VoiceFrame` carries `{stream_id: Uuid, seq: u32, packet: bytes::Bytes}` where `packet` is **Opus-encoded** (`VoiceCodec::Opus` default, no PCM raw path).
- A stream is bookended by `VoiceStreamOpen(VoiceStreamOpen)` and `VoiceStreamClose(VoiceStreamClose)`. Close carries a `VoiceCloseReason` — `EndOfSpeech`, `Cancelled`, `Muted`, or `Error`.

## When capture runs

`crates/core/src/mic/mod.rs`

Capture is **event-triggered**, not continuous. `MicManager::open(reason)` starts a stream on either:

- `VoiceCaptureReason::PushToTalk` — external caller (webapp via `client.voice.pushToTalk`).
- `VoiceCaptureReason::WakeWord` — internal wakeword pipeline (ONNX model at `wakeword_models`, threshold `0.35`).

A stream closes on the Endpointer (silence-detection VAD) or explicit `MicManager::stop`. No "always-on continuous capture" mode is exposed by the daemon API.

## Implication for the Echo integration

Bridgething CAN give us the real mic audio — but only in short push-to-talk / wake-word sessions, and only as Opus packets we'd need to decode before publishing to Echo. Three shapes:

### B1. Fork bridgething, add a continuous-capture mode

- Fork the daemon, add a `MicManager::open(Continuous)` reason that skips the Endpointer close path.
- Rebuild the aarch64 binary. Replace `/opt/bridgething/daemon/bridgething.current` on device. Break the OTA update path (device's `bridgething-adopt-daemon` shell tries to preserve the newer of factory/user binary — a mismatched stamp would either roll us back on next boot or block factory updates).
- High commitment. Right shape for "voice is always on and Echo hears everything."

### B2. Push-to-talk via the existing SDK — preferred

- mic-publisher webapp calls `client.voice.pushToTalk()` on interaction (tap the ring, or hold one of the three side buttons on-device).
- A small laptop-side sidecar (Python or Rust) speaks the daemon's gateway WebSocket protocol (msgpack), subscribes to `BridgeToGatewayVoiceMsg::Frame`, Opus-decodes each packet with `opuslib` / `audiopus` → raw i16 PCM 16 kHz mono, publishes to `echo/input/raw_pcm/carthing` at the same 640-byte / 20 ms cadence Echo already expects.
- Voice line becomes "tap-and-hold to talk" instead of always-on. Composes with the mic-publisher v0.2.0 display already shipped: taps land at the ring, held ring pulses during capture, released ring hands audio to Echo, Echo VAD + partial → tap-bridge → back to the display.

### B3. Wake-word

- Extend / retrain the ONNX wake-word model at `wakeword_models` to fire on a custom Echo trigger phrase.
- Downstream is the same as B2 but capture starts implicitly on the trigger.
- Model training / FP risk / calibration effort. Not the smallest thing that ships today.

## Deferred pending the operator pick

Whichever path lands, the mic-publisher webapp already shipped for the display side (v0.2.0, `sseed-presence a008e0b`) and the `echo-tap-bridge` systemd service (server-side, `~/.config/systemd/user/echo-tap-bridge.service`) render Echo's tap events on the Car Thing screen. The remaining work is the daemon-side audio path (B1/B2/B3), not the display.

## Cross-references

- `sseed-presence/notes/2026-09-14-carthing-mic-pivot-to-native-arecord.md` — path A dig + Windows OpenSSH binary-stdio pitfall.
- `sseed-presence/carthing/apps/mic-publisher/` — v0.2.0 display consumer for the tap-bridge output.
- `sseed-config/tickets/inbox/T-3713.md` — Echo mic-publisher source-tagging follow-up (unblocks concurrent multi-mic scenarios once a real capture path lands).
