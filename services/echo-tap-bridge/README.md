# echo-tap-bridge

server-side systemd service that subscribes to Echo's MQTT tap topics
(`echo/+/tap/{vad,stt_partial,stt}` on the local mosquitto broker) and
re-emits each event as a JSON frame over a WebSocket at
`ws://0.0.0.0:8788`. Purpose: give browser webapps (specifically the
Car Thing kiosk running `carthing/apps/mic-publisher/` v0.2.0+) a simple
WS surface for real-time Echo insight without embedding an MQTT-over-WS
client.

Frame shape (identical for all topic types):

```json
{ "topic": "echo/<session>/tap/vad",
  "payload": <parsed JSON | raw string> }
```

`payload` is the JSON-decoded MQTT payload when it parses, or the raw
UTF-8-decoded string otherwise -- upstream publishers aren't required
to be strict JSON, and dropping non-JSON events would hide real signal.

## Deploy on the server

Idempotent installer at [`install.sh`](install.sh):

```bash
cd services/echo-tap-bridge
./install.sh
```

Creates the venv at `~/echo-tap-bridge/.venv/`, installs `paho-mqtt` +
`websockets`, drops `bridge.py` + the systemd user unit into place, and
enables + starts the service. Re-runnable to sync new `bridge.py` changes.

### Manual deploy (if the installer flow doesnt fit)

```bash
python3 -m venv ~/echo-tap-bridge/.venv
~/echo-tap-bridge/.venv/bin/pip install paho-mqtt websockets

cp bridge.py ~/echo-tap-bridge/

# systemd unit at ~/.config/systemd/user/echo-tap-bridge.service:
#   [Service]
#   ExecStart=~/echo-tap-bridge/.venv/bin/python ~/echo-tap-bridge/bridge.py
#   Restart=always
#   RestartSec=2

systemctl --user daemon-reload
systemctl --user enable --now echo-tap-bridge.service
journalctl --user -u echo-tap-bridge.service -f
```

## Tests

```bash
~/echo-tap-bridge/.venv/bin/python -m unittest test_bridge -v
```

Live tests against the running mosquitto (test port 8798, so they don't
collide with the systemd unit's 8788). Covers: JSON round-trip, non-JSON
passthrough, multi-client broadcast, disconnect resilience, topic
isolation (unsubscribed topics are dropped).

## Cross-references

- `carthing/apps/mic-publisher/` — display consumer for these events.
- `notes/2026-09-14-carthing-mic-pivot-to-native-arecord.md` — why the
  bridge exists (T-3712 pivot from webapp capture to server-side display).
