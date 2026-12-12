"""Echo tap-bridge: MQTT subscribe -> WebSocket broadcast.

Subscribes to echo/+/tap/{vad,stt_partial,stt} on the local mosquitto broker
and broadcasts each event as a JSON frame to any connected WebSocket client.
Purpose: give browser webapps (Car Thing kiosk, headless preview) a simple
WS surface for real-time Echo insight without embedding an MQTT-over-WS
client.

Frame shape (identical for all topic types):
    {"topic": "echo/<session>/tap/vad", "payload": <parsed JSON | raw string>}

Bind: 0.0.0.0:8788 (:8787 is sseed-presence emitter; :8789 kept free).
"""
import asyncio
import json
import logging
from typing import Set

import paho.mqtt.client as mqtt
import websockets

BROKER_HOST = "127.0.0.1"
BROKER_PORT = 1883
LISTEN_HOST = "0.0.0.0"
LISTEN_PORT = 8788
TOPICS = ("echo/+/tap/vad", "echo/+/tap/stt_partial", "echo/+/tap/stt")

logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(message)s")
log = logging.getLogger("echo-tap-bridge")


class Bridge:
    def __init__(self):
        self.clients: Set[websockets.WebSocketServerProtocol] = set()
        self.loop: asyncio.AbstractEventLoop | None = None

    def on_mqtt_message(self, client, userdata, msg):
        try:
            payload = json.loads(msg.payload.decode("utf-8", errors="replace"))
        except (json.JSONDecodeError, UnicodeDecodeError):
            payload = msg.payload.decode("utf-8", errors="replace")
        frame = json.dumps({"topic": msg.topic, "payload": payload})
        if self.loop and self.clients:
            asyncio.run_coroutine_threadsafe(self.broadcast(frame), self.loop)

    async def broadcast(self, frame: str) -> None:
        if not self.clients:
            return
        # snapshot to avoid mutation during send
        for ws in list(self.clients):
            try:
                await ws.send(frame)
            except Exception:
                self.clients.discard(ws)

    async def handle_client(self, ws):
        self.clients.add(ws)
        log.info("client connected (total=%d)", len(self.clients))
        try:
            # keep-alive: block on recv (which never comes for our push-only shape)
            await ws.wait_closed()
        finally:
            self.clients.discard(ws)
            log.info("client disconnected (total=%d)", len(self.clients))

    def start_mqtt(self):
        try:
            c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id="echo-tap-bridge")
        except AttributeError:
            c = mqtt.Client(client_id="echo-tap-bridge")
        c.on_message = self.on_mqtt_message

        def on_connect(client, userdata, flags, reason, properties=None):
            log.info("mqtt connected, reason=%s", reason)
            for t in TOPICS:
                client.subscribe(t, qos=0)
                log.info("subscribed %s", t)

        c.on_connect = on_connect
        c.connect(BROKER_HOST, BROKER_PORT, keepalive=60)
        c.loop_start()
        return c

    async def run(self):
        self.loop = asyncio.get_running_loop()
        self.start_mqtt()
        log.info("listening ws://%s:%d", LISTEN_HOST, LISTEN_PORT)
        async with websockets.serve(self.handle_client, LISTEN_HOST, LISTEN_PORT):
            await asyncio.Future()  # run forever


if __name__ == "__main__":
    asyncio.run(Bridge().run())
