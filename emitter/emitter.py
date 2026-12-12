"""SSEED presence emitter (Stage 1 + Stage 2): asyncio WebSocket server
publishing a registered set of personas' current activity as
presence-contract JSON frames, one persona per frame -- see contract.py's
docstring for why the wire shape is unchanged from v0 even though more
than one persona now publishes over the same socket.

Run as `python3 -m emitter` (see __main__.py). Publishing cadence per
notes/2026-09-13-carthing-presence-intent.md and the dispatch brief:
on connect, one frame per registered persona (a connect burst, so a fresh
client learns the whole roster immediately); a single frame broadcast when
one persona's state changes; and, on a heartbeat cadence, a fresh frame for
every registered persona (so a connected client's own freshness display --
carthing/apps/presence's "updated Xs ago" footer -- doesn't grow stale for
personas that never change).

`emitter/contract.py` is the single source of truth for frame shape;
`emitter/state_source.py` is the single source of truth for state signals
(agent_a's real transcript-mtime one, and the peer personas' STATE read from
Agent_c's canonical sseed-metrics/1 JSON as of Stage 4 / T-3719 / ORG-098;
peer personas' recent_text still comes from the shared-state-dir path
wired in Stage 3 -- rich content stays on its own narrow path per ORG-098
shape F). This module wires a registry of
(source, label, detail, state_fn, detail_fn) tuples to that pair over a
WebSocket; it has no opinion about where a given persona's signal comes
from. `detail_fn`, when set, is re-read on every frame emission (not just
once at registration) -- Stage 2's peer personas need this: HO installs
Stop hooks across seats sequentially, so a given persona's "signal
pending" caveat must clear the moment its hook first fires, without an
emitter restart.

Stage 3 (T-3670) widens PersonaSource with an optional recent_text_fn,
re-read the same way as detail_fn (every frame emission), and widens
PresenceServer's poll_loop to broadcast when EITHER a persona's state or
its recent_text changes -- reusing the existing 5s poll cadence rather
than building a separate event-triggered push channel from the Stop hook
to this long-running process (a non-realtime ambient display doesn't
need it, and cross-account push infra for it would be scope-creep the
existing poll loop already covers, per the ticket's own "periodic 5-10s
poll" alternative).
"""

from __future__ import annotations

import asyncio
import json
import logging
import os
from dataclasses import dataclass
from pathlib import Path
from typing import Callable, Sequence

import websockets

from . import contract, state_source

DEFAULT_HOST = "0.0.0.0"
DEFAULT_PORT = 8787

# internal state-check cadence -- cheap (P7), keeps state transitions visible
# within ~this many seconds of the real 60s/300s threshold crossing.
POLL_INTERVAL_SECONDS = 5.0

# re-send every registered persona's current frame at this cadence even when
# unchanged, so a live client's own freshness indicator has something to
# reset against.
HEARTBEAT_INTERVAL_SECONDS = 30.0

StateFn = Callable[[], str]
DetailFn = Callable[[], str | None]
RecentTextFn = Callable[[], str | None]

logger = logging.getLogger(__name__)


@dataclass(frozen=True)
class PersonaSource:
    """One registered persona: the contract-frame fields that don't change
    (source/label/detail) paired with the state_fn that supplies the one
    field that does, and an optional detail_fn for personas whose detail
    caveat also needs to be re-derived per tick (Stage 2 peer personas --
    see module docstring). When detail_fn is set it takes priority over
    the static `detail` field; agent_a's registration leaves it unset and
    keeps the original static-detail behavior unchanged.

    recent_text_fn (Stage 3, T-3670): optional, re-read on every frame
    emission the same way detail_fn is -- a persona's activity-strip text
    changes far more often than its coarse state, so it can't be fixed at
    registration time either. None (the default) means "no activity text
    for this persona" and the built frame's recent_text is None.
    """

    source: str
    label: str
    detail: str | None
    state_fn: StateFn
    detail_fn: DetailFn | None = None
    recent_text_fn: RecentTextFn | None = None


def _build_peer_persona(name: str, shared_dir: Path, metrics_path: Path) -> PersonaSource:
    """One Stage 2-4 peer persona: state_fn and detail_fn close over
    state_source.state_for_local_metrics_persona (Stage 4, T-3719 /
    ORG-098) so they always read Agent_c's canonical JSON at `metrics_path`
    for `name`'s STATE; recent_text_fn (Stage 3, unchanged by ORG-098)
    still closes over state_source.recent_text_for_shared_persona against
    `shared_dir`, reading the sibling `<name>.recent_text` file the peer's
    own Stop hook wrote -- rich content stays on its own narrow path per
    ORG-098 shape F; Agent_c touches nothing on that side.
    """

    def state_fn() -> str:
        state, _detail, _generated_at = state_source.state_for_local_metrics_persona(name, metrics_path)
        return state

    def detail_fn() -> str | None:
        _state, detail, _generated_at = state_source.state_for_local_metrics_persona(name, metrics_path)
        return detail

    def recent_text_fn() -> str | None:
        return state_source.recent_text_for_shared_persona(name, shared_dir)

    return PersonaSource(
        source=name,
        label=name,
        detail=None,
        state_fn=state_fn,
        detail_fn=detail_fn,
        recent_text_fn=recent_text_fn,
    )


def build_registered_personas(
    shared_dir: Path | None = None, metrics_path: Path | None = None
) -> list[PersonaSource]:
    """The full persona roster: agent_a (real transcript-mtime signal) first,
    then the Stage 2-4 peer personas. Order matters -- it's also the
    client's default-focus and knob-rotation order (see
    carthing/apps/presence/src/App.tsx), so agent_a (the first-landed real
    signal) comes first deliberately.

    `shared_dir` defaults to state_source.DEFAULT_SHARED_STATE_DIR (peer
    recent_text reads, Stage 3, unchanged); `metrics_path` defaults to
    state_source.DEFAULT_LOCAL_METRICS_PATH (peer STATE reads, Stage 4,
    T-3719 / ORG-098). Override either for tests so they don't depend on
    the real /var/lib/sseed/shared/presence/ or
    /var/lib/sseed/metrics/data.json existing on the test seat.
    """
    resolved_shared_dir = shared_dir if shared_dir is not None else state_source.DEFAULT_SHARED_STATE_DIR
    resolved_metrics_path = metrics_path if metrics_path is not None else state_source.DEFAULT_LOCAL_METRICS_PATH
    personas = [
        PersonaSource(
            source="agent_a",
            label="agent_a",
            detail=None,
            state_fn=state_source.current_state,
            recent_text_fn=state_source.recent_text_for_agent_a,
        )
    ]
    for name in state_source.PEER_PERSONAS:
        personas.append(_build_peer_persona(name, resolved_shared_dir, resolved_metrics_path))
    return personas


class PresenceServer:
    """Holds the current presence state for every registered persona and
    broadcasts per-persona frames to connected WebSocket clients: the full
    roster on connect, a single frame on that persona's state change, and
    the full roster again on a heartbeat cadence.
    """

    def __init__(
        self,
        personas: Sequence[PersonaSource],
        *,
        poll_interval: float = POLL_INTERVAL_SECONDS,
        heartbeat_interval: float = HEARTBEAT_INTERVAL_SECONDS,
    ) -> None:
        self._personas = list(personas)
        self._poll_interval = poll_interval
        self._heartbeat_interval = heartbeat_interval
        self._states: dict[str, str] = {p.source: p.state_fn() for p in self._personas}
        self._recent_texts: dict[str, str | None] = {p.source: self._recent_text_for(p) for p in self._personas}
        self._clients: set = set()

    def _recent_text_for(self, persona: PersonaSource) -> str | None:
        return persona.recent_text_fn() if persona.recent_text_fn is not None else None

    def _frame_for(self, persona: PersonaSource) -> dict:
        """Build (and validate, via contract.build_frame) the frame for one
        persona's current cached state. `detail` is re-derived from
        detail_fn on every call when set (Stage 2 peer personas), rather
        than read from the static `detail` field -- see PersonaSource's
        docstring for why. `recent_text` (Stage 3) is likewise re-derived
        from recent_text_fn on every call, not cached -- the cache in
        self._recent_texts exists only for poll_loop's change detection,
        not to avoid recomputation here."""
        detail = persona.detail_fn() if persona.detail_fn is not None else persona.detail
        recent_text = self._recent_text_for(persona)
        return contract.build_frame(
            self._states[persona.source],
            label=persona.label,
            detail=detail,
            source=persona.source,
            recent_text=recent_text,
        )

    def current_frames(self) -> list[dict]:
        """One frame per registered persona, in registry order."""
        return [self._frame_for(p) for p in self._personas]

    async def handler(self, websocket) -> None:
        """Per-connection handler: register, send the full roster's current
        frames immediately (the connect burst), then block until the client
        disconnects."""
        self._clients.add(websocket)
        try:
            for frame in self.current_frames():
                await websocket.send(json.dumps(frame))
            async for _ in websocket:
                pass  # presence is push-only; any client message is ignored
        finally:
            self._clients.discard(websocket)

    async def poll_loop(self) -> None:
        """Recompute every persona's state AND recent_text every
        poll_interval; broadcast only the persona(s) where either one
        actually changed. Widened in Stage 3 (T-3670) to also track
        recent_text -- a persona's activity-strip text can change even
        when its coarse state doesn't (e.g. staying 'working' across
        several distinct things worked on), and reusing this existing
        poll cadence (rather than a separate push channel) is the
        deliberate cadence choice -- see module docstring."""
        while True:
            await asyncio.sleep(self._poll_interval)
            for persona in self._personas:
                state = persona.state_fn()
                recent_text = self._recent_text_for(persona)
                changed = state != self._states[persona.source] or recent_text != self._recent_texts[persona.source]
                if changed:
                    self._states[persona.source] = state
                    self._recent_texts[persona.source] = recent_text
                    self._broadcast_one(persona)

    async def heartbeat_loop(self) -> None:
        """Re-broadcast every registered persona's current frame every
        heartbeat_interval."""
        while True:
            await asyncio.sleep(self._heartbeat_interval)
            self._broadcast_all()

    def _broadcast_one(self, persona: PersonaSource) -> None:
        if not self._clients:
            return
        websockets.broadcast(self._clients, json.dumps(self._frame_for(persona)))

    def _broadcast_all(self) -> None:
        if not self._clients:
            return
        for frame in self.current_frames():
            websockets.broadcast(self._clients, json.dumps(frame))


async def run(host: str = DEFAULT_HOST, port: int = DEFAULT_PORT) -> None:
    """Serve forever: start the WebSocket server plus the poll and
    heartbeat loops, wired to the Stage 1 persona registry."""
    server = PresenceServer(build_registered_personas())
    async with websockets.serve(server.handler, host, port):
        logger.info("sseed presence emitter listening on ws://%s:%s", host, port)
        await asyncio.gather(server.poll_loop(), server.heartbeat_loop())


def main() -> None:
    """Entrypoint for `python3 -m emitter`. Reads SSEED_EMITTER_PORT (and
    SSEED_EMITTER_HOST, defaulting to 0.0.0.0) and runs the server forever.
    """
    logging.basicConfig(level=logging.INFO)
    host = os.environ.get("SSEED_EMITTER_HOST", DEFAULT_HOST)
    port = int(os.environ.get("SSEED_EMITTER_PORT", str(DEFAULT_PORT)))
    asyncio.run(run(host, port))
