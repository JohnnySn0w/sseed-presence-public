"""Integration tests for PresenceServer: real websockets.serve on an
ephemeral port, real websockets.connect client, mocked state_source (no
filesystem / no real agent_a transcript involved).

The single-persona tests below are the regression guard for "don't break
the existing single-source path" on the emitter side (dispatch brief,
Stage 1). The multi-persona tests below them are the new Stage 1 coverage:
connect-burst sends the whole roster, poll_loop broadcasts only the changed
persona, heartbeat_loop resends the whole roster.
"""

import asyncio
import json
from datetime import datetime, timezone

import pytest
import websockets

from emitter import contract, state_source
from emitter.emitter import PersonaSource, PresenceServer, build_registered_personas
from emitter.state_source import PEER_PERSONAS


def _write_metrics(path, agents: dict, generated_at: str | None = None) -> None:
    """Write a minimal valid sseed-metrics/1 JSON fixture at `path`.
    `agents` is {label: agent_c_state}. `generated_at` defaults to "now" in
    Agent_c's exact wire format -- see emitter/tests/test_state_source.py's
    identical helper (kept duplicated rather than shared, since each test
    module's fixtures are meant to be self-contained and this is a few
    lines of plain dict-building, not shared logic worth a conftest)."""
    if generated_at is None:
        generated_at = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    doc = {
        "schema": "sseed-metrics/1",
        "generated_at": generated_at,
        "cluster": {"load_pct": 0.0, "agents_up": len(agents), "agents_total": len(agents)},
        "agents": [
            {"label": label, "cpu_pct": 0.0, "mem_pct": 0.0, "state": state}
            for label, state in agents.items()
        ],
    }
    path.write_text(json.dumps(doc))


class FakeState:
    """Injectable state_fn: returns whatever `.value` currently holds."""

    def __init__(self, value: str):
        self.value = value

    def __call__(self) -> str:
        return self.value


def _agent_a_only(state: FakeState) -> list[PersonaSource]:
    """A single-persona roster, matching v0's shape exactly (label/detail/
    source all default to agent_a's original hardcoded values)."""
    return [PersonaSource(source="agent_a", label="agent_a", detail=None, state_fn=state)]


async def _serve_and_connect(server: PresenceServer):
    """Start `server` on an ephemeral localhost port, return (ws_server,
    connected client). Caller is responsible for closing both.
    """
    ws_server = await websockets.serve(server.handler, "127.0.0.1", 0)
    port = ws_server.sockets[0].getsockname()[1]
    client = await websockets.connect(f"ws://127.0.0.1:{port}")
    return ws_server, client


@pytest.mark.asyncio
async def test_connect_receives_current_frame_immediately():
    state = FakeState("working")
    server = PresenceServer(_agent_a_only(state), poll_interval=100, heartbeat_interval=100)
    ws_server, client = await _serve_and_connect(server)
    try:
        raw = await asyncio.wait_for(client.recv(), timeout=2)
        frame = json.loads(raw)
        assert frame == {
            "state": "working",
            "label": "agent_a",
            "detail": None,
            "source": "agent_a",
            "recent_text": None,
        }
    finally:
        await client.close()
        ws_server.close()
        await ws_server.wait_closed()


@pytest.mark.asyncio
async def test_broadcast_on_state_change():
    state = FakeState("idle")
    server = PresenceServer(_agent_a_only(state), poll_interval=0.05, heartbeat_interval=100)
    ws_server, client = await _serve_and_connect(server)
    poll_task = asyncio.ensure_future(server.poll_loop())
    try:
        first = json.loads(await asyncio.wait_for(client.recv(), timeout=2))
        assert first["state"] == "idle"

        state.value = "working"
        second = json.loads(await asyncio.wait_for(client.recv(), timeout=2))
        assert second["state"] == "working"
    finally:
        poll_task.cancel()
        await client.close()
        ws_server.close()
        await ws_server.wait_closed()


@pytest.mark.asyncio
async def test_heartbeat_resends_unchanged_state():
    state = FakeState("idle")
    server = PresenceServer(_agent_a_only(state), poll_interval=100, heartbeat_interval=0.05)
    ws_server, client = await _serve_and_connect(server)
    heartbeat_task = asyncio.ensure_future(server.heartbeat_loop())
    try:
        first = json.loads(await asyncio.wait_for(client.recv(), timeout=2))
        second = json.loads(await asyncio.wait_for(client.recv(), timeout=2))
        assert first == second == {
            "state": "idle",
            "label": "agent_a",
            "detail": None,
            "source": "agent_a",
            "recent_text": None,
        }
    finally:
        heartbeat_task.cancel()
        await client.close()
        ws_server.close()
        await ws_server.wait_closed()


@pytest.mark.asyncio
async def test_multiple_clients_all_receive_broadcast():
    state = FakeState("idle")
    server = PresenceServer(_agent_a_only(state), poll_interval=0.05, heartbeat_interval=100)
    ws_server = await websockets.serve(server.handler, "127.0.0.1", 0)
    port = ws_server.sockets[0].getsockname()[1]
    client_a = await websockets.connect(f"ws://127.0.0.1:{port}")
    client_b = await websockets.connect(f"ws://127.0.0.1:{port}")
    poll_task = asyncio.ensure_future(server.poll_loop())
    try:
        await asyncio.wait_for(client_a.recv(), timeout=2)
        await asyncio.wait_for(client_b.recv(), timeout=2)

        state.value = "thinking"
        frame_a = json.loads(await asyncio.wait_for(client_a.recv(), timeout=2))
        frame_b = json.loads(await asyncio.wait_for(client_b.recv(), timeout=2))
        assert frame_a["state"] == frame_b["state"] == "thinking"
    finally:
        poll_task.cancel()
        await client_a.close()
        await client_b.close()
        ws_server.close()
        await ws_server.wait_closed()


@pytest.mark.asyncio
async def test_client_disconnect_does_not_break_subsequent_broadcasts():
    state = FakeState("idle")
    server = PresenceServer(_agent_a_only(state), poll_interval=0.05, heartbeat_interval=100)
    ws_server = await websockets.serve(server.handler, "127.0.0.1", 0)
    port = ws_server.sockets[0].getsockname()[1]
    client_a = await websockets.connect(f"ws://127.0.0.1:{port}")
    client_b = await websockets.connect(f"ws://127.0.0.1:{port}")
    poll_task = asyncio.ensure_future(server.poll_loop())
    try:
        await asyncio.wait_for(client_a.recv(), timeout=2)
        await asyncio.wait_for(client_b.recv(), timeout=2)

        await client_a.close()
        await asyncio.sleep(0.2)  # let the server notice the close

        state.value = "working"
        frame_b = json.loads(await asyncio.wait_for(client_b.recv(), timeout=2))
        assert frame_b["state"] == "working"
    finally:
        poll_task.cancel()
        await client_b.close()
        ws_server.close()
        await ws_server.wait_closed()


@pytest.mark.asyncio
async def test_connect_sends_one_frame_per_registered_persona():
    personas = [
        PersonaSource(source="agent_a", label="agent_a", detail=None, state_fn=FakeState("working")),
        PersonaSource(source="agent_b", label="agent_b", detail="signal pending", state_fn=FakeState("idle")),
        PersonaSource(source="agent_c", label="agent_c", detail="signal pending", state_fn=FakeState("idle")),
    ]
    server = PresenceServer(personas, poll_interval=100, heartbeat_interval=100)
    ws_server, client = await _serve_and_connect(server)
    try:
        received = [json.loads(await asyncio.wait_for(client.recv(), timeout=2)) for _ in personas]
        assert {frame["source"] for frame in received} == {"agent_a", "agent_b", "agent_c"}
        by_source = {frame["source"]: frame for frame in received}
        assert by_source["agent_a"]["state"] == "working"
        assert by_source["agent_b"]["state"] == by_source["agent_c"]["state"] == "idle"
    finally:
        await client.close()
        ws_server.close()
        await ws_server.wait_closed()


@pytest.mark.asyncio
async def test_poll_loop_broadcasts_only_the_changed_persona():
    agent_a_state = FakeState("idle")
    agent_b_state = FakeState("idle")
    personas = [
        PersonaSource(source="agent_a", label="agent_a", detail=None, state_fn=agent_a_state),
        PersonaSource(source="agent_b", label="agent_b", detail="signal pending", state_fn=agent_b_state),
    ]
    server = PresenceServer(personas, poll_interval=0.05, heartbeat_interval=100)
    ws_server, client = await _serve_and_connect(server)
    poll_task = asyncio.ensure_future(server.poll_loop())
    try:
        # drain the two-frame connect burst
        await asyncio.wait_for(client.recv(), timeout=2)
        await asyncio.wait_for(client.recv(), timeout=2)

        agent_a_state.value = "working"
        changed = json.loads(await asyncio.wait_for(client.recv(), timeout=2))
        assert changed == {
            "state": "working",
            "label": "agent_a",
            "detail": None,
            "source": "agent_a",
            "recent_text": None,
        }

        # agent_b never changed -- no second frame should show up for it
        with pytest.raises(asyncio.TimeoutError):
            await asyncio.wait_for(client.recv(), timeout=0.3)
    finally:
        poll_task.cancel()
        await client.close()
        ws_server.close()
        await ws_server.wait_closed()


@pytest.mark.asyncio
async def test_heartbeat_resends_every_registered_persona():
    personas = [
        PersonaSource(source="agent_a", label="agent_a", detail=None, state_fn=FakeState("idle")),
        PersonaSource(source="agent_b", label="agent_b", detail="signal pending", state_fn=FakeState("idle")),
        PersonaSource(source="agent_c", label="agent_c", detail="signal pending", state_fn=FakeState("idle")),
    ]
    server = PresenceServer(personas, poll_interval=100, heartbeat_interval=0.05)
    ws_server, client = await _serve_and_connect(server)
    heartbeat_task = asyncio.ensure_future(server.heartbeat_loop())
    try:
        # drain the three-frame connect burst
        for _ in personas:
            await asyncio.wait_for(client.recv(), timeout=2)

        # one heartbeat tick should resend all three, regardless of change
        received = [json.loads(await asyncio.wait_for(client.recv(), timeout=2)) for _ in personas]
        assert {frame["source"] for frame in received} == {"agent_a", "agent_b", "agent_c"}
    finally:
        heartbeat_task.cancel()
        await client.close()
        ws_server.close()
        await ws_server.wait_closed()


def test_build_registered_personas_includes_agent_a_and_all_peers(tmp_path):
    # tmp_path/metrics.json doesn't exist -- Agent_c's local-metrics file is
    # missing, so every peer reads through the graceful-fallback path
    # (detail_fn set, static detail None). Isolated from whatever
    # /var/lib/sseed/metrics/data.json actually looks like on the test
    # seat.
    metrics_path = tmp_path / "metrics.json"
    personas = build_registered_personas(shared_dir=tmp_path, metrics_path=metrics_path)
    sources = [p.source for p in personas]
    assert sources[0] == "agent_a"
    assert sources[1:] == list(PEER_PERSONAS)

    assert personas[0].detail is None
    assert personas[0].detail_fn is None

    for peer in personas[1:]:
        assert peer.detail is None
        assert peer.detail_fn is not None
        assert peer.detail_fn() == state_source.SIGNAL_DOWN_DETAIL
        assert peer.state_fn() == "idle"
        assert peer.label == peer.source


def test_build_registered_personas_peer_with_signal_file_has_real_state(tmp_path):
    metrics_path = tmp_path / "metrics.json"
    _write_metrics(metrics_path, {"agent_b": "active"})
    personas = build_registered_personas(shared_dir=tmp_path, metrics_path=metrics_path)
    agent_b = next(p for p in personas if p.source == "agent_b")
    assert agent_b.state_fn() == "working"  # Agent_c 'active' -> presence 'working'
    assert agent_b.detail_fn() is None  # real signal present -- no caveat


# --------------------------------------------------- Stage 3: recent_text (T-3670)


def test_build_registered_personas_wires_recent_text_fn_for_agent_a_and_peers(tmp_path):
    personas = build_registered_personas(shared_dir=tmp_path)
    for persona in personas:
        assert persona.recent_text_fn is not None
    # agent_a's fn works against agent_a's real (likely-empty-in-test-seat)
    # transcript dir -- just prove it's callable and returns str|None
    assert personas[0].recent_text_fn() is None or isinstance(personas[0].recent_text_fn(), str)


def test_build_registered_personas_peer_recent_text_fn_reads_shared_file(tmp_path):
    (tmp_path / "agent_b.recent_text").write_text("building the thing")
    personas = build_registered_personas(shared_dir=tmp_path)
    agent_b = next(p for p in personas if p.source == "agent_b")
    assert agent_b.recent_text_fn() == "building the thing"


def test_frame_for_includes_recent_text_from_recent_text_fn():
    persona = PersonaSource(
        source="agent_a",
        label="agent_a",
        detail=None,
        state_fn=FakeState("working"),
        recent_text_fn=lambda: "line one\nline two",
    )
    server = PresenceServer([persona], poll_interval=100, heartbeat_interval=100)
    frame = server.current_frames()[0]
    assert frame["recent_text"] == "line one\nline two"


def test_frame_for_recent_text_none_when_no_recent_text_fn():
    persona = PersonaSource(source="agent_a", label="agent_a", detail=None, state_fn=FakeState("working"))
    server = PresenceServer([persona], poll_interval=100, heartbeat_interval=100)
    frame = server.current_frames()[0]
    assert frame["recent_text"] is None


@pytest.mark.asyncio
async def test_poll_loop_broadcasts_on_recent_text_change_even_when_state_unchanged():
    state = FakeState("working")
    recent_text = {"value": "first line"}
    persona = PersonaSource(
        source="agent_a",
        label="agent_a",
        detail=None,
        state_fn=state,
        recent_text_fn=lambda: recent_text["value"],
    )
    server = PresenceServer([persona], poll_interval=0.05, heartbeat_interval=100)
    ws_server, client = await _serve_and_connect(server)
    poll_task = asyncio.ensure_future(server.poll_loop())
    try:
        first = json.loads(await asyncio.wait_for(client.recv(), timeout=2))
        assert first["recent_text"] == "first line"

        # state does NOT change, only recent_text -- must still broadcast
        recent_text["value"] = "second line"
        second = json.loads(await asyncio.wait_for(client.recv(), timeout=2))
        assert second["state"] == "working"
        assert second["recent_text"] == "second line"
    finally:
        poll_task.cancel()
        await client.close()
        ws_server.close()
        await ws_server.wait_closed()


def test_every_registered_persona_frame_validates_against_contract(tmp_path):
    personas = build_registered_personas(shared_dir=tmp_path)
    server = PresenceServer(personas, poll_interval=100, heartbeat_interval=100)
    for frame in server.current_frames():
        contract.validate_frame(frame)  # raises ContractError if this ever drifts
