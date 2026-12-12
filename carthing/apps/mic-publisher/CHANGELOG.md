# mic-publisher

## 0.2.3

revert v0.2.2 URL change: kiosk chromium cannot reach the laptop USB-NCM address; client.net.wsOpen tunnels through the phone, so 198.51.100.49 (private network-reachable from phone) is the only working shape. CDP-tested: native WebSocket and fetch to non-loopback addresses both fail from the kiosk browser context. The tap_bridge_proxy laptop-side machinery + EchoTapProxy scheduled task are retired.

## 0.2.2

point DEFAULT_FEED_URL to laptop USB-NCM proxy (203.0.113.150:8788) so Car Thing over USB-tether can reach the tap-bridge; the device has no route to the server private network

## 0.2.1

center the VAD indicator (the operator): replace Unicode glyph with a styled inner disc so it's grid-centered regardless of kiosk font metrics

## 0.2.0

Pivot: capture path deleted, display-only. The CrKey chromium build on the
Car Thing kiosk stubs `getUserMedia` to unconditionally throw
`NotSupportedError`, so the v0.1.0 in-webapp capture path can't work on
this device family. The mic-publisher name is kept to preserve app
identity (`id` in manifest), but the app is now a real-time Echo VAD +
partial transcript display: connects to `ws://198.51.100.49:8788`
(the server-side `echo-tap-bridge` systemd service which subscribes to
`echo/+/tap/{vad,stt_partial,stt}` on mosquitto and re-emits each event
as a JSON frame), shows a pulsing VAD ring scaled to voice probability
and a live partial transcript, and locks in the most recent finalized
utterance. Configurable via `feed_url` in the app settings.

Removes: `extension/` (Deno-side MQTT publisher), `src/audio/`
(AudioWorklet + PCM helpers), `broker_host` / `broker_port` config
fields.

## 0.1.0

First release. Captures the Car Thing's mic (Web Audio, browser-native
echo cancellation), resamples to 16 kHz mono, and publishes 20ms i16-LE
frames to Echo's `echo/input/raw_pcm/carthing` MQTT topic (ADR-207) via the
desktop-side extension. Mic-only: no TTS routed back to the Car Thing
speaker yet. Set the broker host/port in this app's settings.
