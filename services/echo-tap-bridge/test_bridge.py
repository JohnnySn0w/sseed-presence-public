"""Bridge behavior tests. Runs against the running mosquitto + a fresh
Bridge instance (the systemd unit is not touched). Verifies MQTT->WS
end-to-end, non-JSON payload passthrough, client isolation, and the
subscribe-once semantics."""
import asyncio
import json
import os
import subprocess
import sys
import unittest

sys.path.insert(0, os.path.dirname(__file__))
from bridge import Bridge, TOPICS


def _mqtt_pub(topic: str, message: str) -> None:
    subprocess.run(
        ["mosquitto_pub", "-h", "127.0.0.1", "-t", topic, "-m", message],
        check=True,
        timeout=5,
    )


class BridgeIntegrationTest(unittest.IsolatedAsyncioTestCase):
    """Full MQTT->WS round-trip. Uses port 8798 (bridge default 8788+10) to
    avoid clashing with the running systemd unit."""

    async def asyncSetUp(self):
        # nudge the bridge to listen on a test port
        import bridge as bridge_mod
        self._orig_port = bridge_mod.LISTEN_PORT
        bridge_mod.LISTEN_PORT = 8798
        self.b = Bridge()
        self.mqtt = self.b.start_mqtt()
        # let SUBACK land
        await asyncio.sleep(0.3)
        # start ws server as background task
        import websockets
        self.ws_server = await websockets.serve(self.b.handle_client, "127.0.0.1", 8798)
        self.b.loop = asyncio.get_running_loop()

    async def asyncTearDown(self):
        self.ws_server.close()
        await self.ws_server.wait_closed()
        self.mqtt.loop_stop()
        self.mqtt.disconnect()
        import bridge as bridge_mod
        bridge_mod.LISTEN_PORT = self._orig_port

    async def _connect_ws(self):
        from websockets.asyncio.client import connect as ws_connect
        return await ws_connect("ws://127.0.0.1:8798")

    async def test_forwards_a_parsed_json_payload_verbatim(self):
        ws = await self._connect_ws()
        try:
            await asyncio.sleep(0.1)  # let handle_client register the client
            _mqtt_pub("echo/tests1/tap/vad", json.dumps({"data": {"probability": 0.72, "active": True}}))
            frame_raw = await asyncio.wait_for(ws.recv(), timeout=2)
            frame = json.loads(frame_raw)
            self.assertEqual(frame["topic"], "echo/tests1/tap/vad")
            self.assertEqual(frame["payload"]["data"]["probability"], 0.72)
            self.assertEqual(frame["payload"]["data"]["active"], True)
        finally:
            await ws.close()

    async def test_forwards_a_non_json_payload_as_a_raw_string(self):
        # untrusted publisher: not everything hitting a tap topic is
        # necessarily valid JSON. Bridge should still forward, with
        # payload as the raw decoded string, rather than dropping.
        ws = await self._connect_ws()
        try:
            await asyncio.sleep(0.1)
            _mqtt_pub("echo/tests1/tap/stt_partial", "not json at all")
            frame_raw = await asyncio.wait_for(ws.recv(), timeout=2)
            frame = json.loads(frame_raw)
            self.assertEqual(frame["topic"], "echo/tests1/tap/stt_partial")
            self.assertEqual(frame["payload"], "not json at all")
        finally:
            await ws.close()

    async def test_broadcasts_to_multiple_clients(self):
        ws_a = await self._connect_ws()
        ws_b = await self._connect_ws()
        try:
            await asyncio.sleep(0.1)
            _mqtt_pub("echo/tests1/tap/stt", json.dumps({"data": {"text": "shared"}}))
            frame_a = json.loads(await asyncio.wait_for(ws_a.recv(), timeout=2))
            frame_b = json.loads(await asyncio.wait_for(ws_b.recv(), timeout=2))
            self.assertEqual(frame_a["payload"]["data"]["text"], "shared")
            self.assertEqual(frame_b["payload"]["data"]["text"], "shared")
        finally:
            await ws_a.close()
            await ws_b.close()

    async def test_client_disconnect_does_not_break_broadcast_to_survivors(self):
        ws_a = await self._connect_ws()
        ws_b = await self._connect_ws()
        try:
            await asyncio.sleep(0.1)
            await ws_a.close()
            await asyncio.sleep(0.15)  # let bridge notice the close
            _mqtt_pub("echo/tests1/tap/vad", json.dumps({"data": {"active": False}}))
            frame_b = json.loads(await asyncio.wait_for(ws_b.recv(), timeout=2))
            self.assertEqual(frame_b["topic"], "echo/tests1/tap/vad")
        finally:
            await ws_b.close()

    async def test_non_subscribed_topic_is_not_forwarded(self):
        # bridge subscribes only to /tap/vad, /tap/stt_partial, /tap/stt --
        # other Echo topics (e.g. /tap/tts) must never reach the WS client
        ws = await self._connect_ws()
        try:
            await asyncio.sleep(0.1)
            _mqtt_pub("echo/tests1/tap/tts", json.dumps({"data": {"text": "spoken"}}))
            with self.assertRaises(asyncio.TimeoutError):
                await asyncio.wait_for(ws.recv(), timeout=1)
        finally:
            await ws.close()


class TopicSubscribeTest(unittest.TestCase):
    """No-network sanity: the module-level TOPICS constant is exactly the
    three tap kinds the display consumes. If someone adds a topic here,
    they should also add a matching test or the display parser to keep
    the surface small and reviewable."""

    def test_topics_are_exactly_the_three_tap_kinds(self):
        self.assertEqual(
            set(TOPICS),
            {"echo/+/tap/vad", "echo/+/tap/stt_partial", "echo/+/tap/stt"},
        )


if __name__ == "__main__":
    unittest.main()
