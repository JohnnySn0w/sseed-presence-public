"""Activity signals for the presence emitter.

agent_a's signal (real, v0, unchanged since Stage 1): newest-mtime .jsonl
transcript under agent_a's own Claude Code projects dir, mapped to a coarse
presence state. Deliberately scans only the top-level *.jsonl files
directly under the projects dir -- NOT the nested
<session-id>/subagents/agent-*.jsonl transcripts a dispatched worker writes
-- so a delegated-but-quiet agent_a reads idle/thinking, not working. This
mirrors the depth-bounded scan in sseed-config/tools/context_fill_monitor.py
(cited for the pattern only; this module does not import sseed-config or
depend on it being present).

Fails open to 'idle' whenever the signal can't be read at all (missing
directory, permission error, empty directory) -- an emitter that can't see
agent_a's activity should say the least alarming thing, not the most.

Peer personas' STATE signal (Stage 4, T-3719 / ORG-098 shape F): agent_b/
agent_c/agent_d/agent_e/agent_f/codex's coarse working/idle state is read from
Agent_c's canonical sseed-metrics/1 JSON, teed to a local path on this server
(default /var/lib/sseed/metrics/data.json, overridable via
SSEED_LOCAL_METRICS_PATH) by Agent_c's own collector (the metrics collector)
-- see state_for_local_metrics_persona below. This retires the earlier
Stage 2 shape, which derived STATE from each peer's own <persona>.mtime
file in the shared state dir (see DEFAULT_SHARED_STATE_DIR below); that
duplicate collection is what ORG-098 converges away. A persona whose
signal can't be read right now for any reason -- Agent_c's feed missing,
unreadable, malformed, stale, or the persona simply absent from Agent_c's
roster (see the codex/agent_g note on state_for_local_metrics_persona) --
reads 'idle' with a SIGNAL_DOWN_DETAIL caveat, deliberately
indistinguishable from Agent_c's own reported 'down' state.

Peer personas' RICH-CONTENT signal (Stage 3, unchanged by ORG-098): the
per-persona <persona>.recent_text file in the same shared, group-writable
directory (see DEFAULT_SHARED_STATE_DIR) is still read exactly as before
-- rich content stays on its own narrow, small-audience path per ORG-098
shape F; Agent_c touches nothing here. See recent_text_for_shared_persona
below.

Stage 3 (T-3670) activity-strip text: a persona's last-N-lines of
assistant-message text. Privacy redaction is an opt-in fleet toggle,
default OFF (see activity_strip's module docstring); when it is on, the
text is filtered before it ever reaches this module. Peer personas' text
is read verbatim from a `<persona>.recent_text` file their own Stop hook
wrote (via activity_strip.py, deployed alongside presence-stop-hook.sh)
-- this module trusts that file's content and does NOT re-filter it;
any redaction already happened at write time (the load-bearing "filter
before the shared write, not at display time" invariant). Agent_a's text is computed
in-process, live, on every read (agent_a's own account has direct read
access to its own transcripts, same split as current_state() above vs
recent_text_for_shared_persona() for the peer path) -- but the SAME
activity_strip.compute_recent_text pipeline runs either way, so the
filter can never drift between the two paths.
"""

from __future__ import annotations

import json
import logging
import os
import time
from datetime import datetime, timezone
from pathlib import Path

from . import activity_strip

logger = logging.getLogger(__name__)

DEFAULT_PROJECTS_DIR = (
    Path(os.environ["SSEED_PROJECTS_DIR"])
    if os.environ.get("SSEED_PROJECTS_DIR")
    else Path.home() / ".claude" / "projects" / str(Path.home()).replace("/", "-")
)

WORKING_THRESHOLD_SECONDS = 60
THINKING_THRESHOLD_SECONDS = 300

# the shared cross-account signal directory Stage 2/3's Stop hooks write
# into -- .recent_text (Stage 3, unchanged) is still read from here; STATE
# (Stage 4, T-3719 / ORG-098) no longer reads the sibling <persona>.mtime
# file from this directory -- see DEFAULT_LOCAL_METRICS_PATH below.
# Resolved once at import time (same shape as DEFAULT_PROJECTS_DIR above);
# override via the shared_dir parameter on recent_text_for_shared_persona
# for tests rather than relying on env-var monkeypatching after import.
DEFAULT_SHARED_STATE_DIR = Path(os.environ.get("SSEED_SHARED_STATE_DIR", "/var/lib/sseed/shared/presence"))

# peer personas registered for display -- .recent_text comes from
# DEFAULT_SHARED_STATE_DIR above; STATE comes from Agent_c's canonical JSON at
# DEFAULT_LOCAL_METRICS_PATH below. See build_registered_personas() in
# emitter.py, which pairs each of these with both reads.
PEER_PERSONAS: tuple[str, ...] = ("agent_b", "agent_c", "agent_d", "agent_e", "agent_f", "codex")

# Agent_c's canonical sseed-metrics/1 JSON, teed to a local path per
# ORG-098 shape F / transport (d) (T-3739, Agent_c-owned; this module only
# reads it). Same module-import-time constant + env-override pattern as
# DEFAULT_SHARED_STATE_DIR above.
DEFAULT_LOCAL_METRICS_PATH = Path(
    os.environ.get("SSEED_LOCAL_METRICS_PATH", "/var/lib/sseed/metrics/data.json")
)

# a Agent_c feed whose generated_at is older than this is treated as no-signal,
# same as a missing file -- see state_for_local_metrics_persona. Threshold
# per the T-3719 build spec ("stale (>2min)").
METRICS_STALE_THRESHOLD_SECONDS = 120

# detail caveat for a peer persona whose STATE can't be read from Agent_c's
# feed right now, for any reason (file missing, unreadable, malformed,
# stale, or the persona absent from Agent_c's agents[] roster) -- OR whose
# Agent_c-reported state is itself 'down'. All of these collapse to the same
# caveat by design: a broken/stale feed must be indistinguishable from a
# genuinely-down persona at the display layer (T-3719 build spec). See
# state_for_local_metrics_persona and project_agent_c_state. Replaces the
# pre-T-3719 SIGNAL_PENDING_DETAIL ("hook not installed"), which no longer
# describes anything now that STATE isn't derived from hook-written
# .mtime files.
SIGNAL_DOWN_DETAIL = "signal unavailable -- state source down or unreachable"


def _load_local_metrics(path: Path) -> dict | None:
    """Read + JSON-parse Agent_c's canonical metrics file at `path`.

    Fails open to None on any failure -- missing file, permission error,
    malformed JSON, or a top-level JSON value that isn't an object -- the
    same fail-open shape the old shared-mtime-dir scan used, so a broken or
    absent Agent_c feed reads as "no signal," never a crash. See
    state_for_local_metrics_persona, the only caller.
    """
    try:
        raw = path.read_text(encoding="utf-8")
    except OSError:
        return None
    try:
        parsed = json.loads(raw)
    except json.JSONDecodeError:
        return None
    return parsed if isinstance(parsed, dict) else None


def _parse_generated_at(value: object) -> float | None:
    """Parse Agent_c's `generated_at` field into a Unix-epoch float.

    Agent_c's sseed-metrics/1 schema writes this as "%Y-%m-%dT%H:%M:%SZ"
    (UTC) -- see the metrics collector's collect(). Returns None for
    anything that doesn't parse (field missing, wrong type, unexpected
    format): the caller treats "no timestamp" and "unparseable timestamp"
    the same way (fails toward stale/missing, never raises).
    """
    if not isinstance(value, str):
        return None
    try:
        return datetime.strptime(value, "%Y-%m-%dT%H:%M:%SZ").replace(tzinfo=timezone.utc).timestamp()
    except ValueError:
        return None


def project_agent_c_state(agent_c_state: str | None) -> tuple[str, str | None]:
    """Map Agent_c's coarse per-persona state (active/idle/down) into the
    presence app's expected shape (working/thinking/idle).

    The 'thinking' middle tier is deliberately dropped for peer personas --
    Agent_c's coarse ~60s freshness threshold already lines up closely enough
    with presence's own 'working' boundary (T-3719 build spec); revisit if
    a persona-specific 'thinking' tier is ever needed.

    'down' maps to idle-with-caveat, using the SAME SIGNAL_DOWN_DETAIL
    caveat state_for_local_metrics_persona's graceful-fallback path uses,
    so a persona Agent_c itself reports as down reads identically to a
    broken/stale feed at the display layer -- by design, not an oversight.
    Any other value (including None, or a value outside Agent_c's validated
    {active, idle, down} set) fails open the same way -- Agent_c's own
    leak_scan already guarantees this in production, but this stays
    defensive rather than trusting the input.
    """
    if agent_c_state == "active":
        return "working", None
    if agent_c_state == "idle":
        return "idle", None
    return "idle", SIGNAL_DOWN_DETAIL


def state_for_local_metrics_persona(
    persona: str, metrics_path: Path, now: float | None = None
) -> tuple[str, str | None, float | None]:
    """One persona's (state, detail, generated_at) triple, derived from
    Agent_c's canonical sseed-metrics/1 JSON at `metrics_path` (see
    DEFAULT_LOCAL_METRICS_PATH).

    Graceful fallback -- missing file, unreadable/malformed JSON, a missing
    or unparseable `generated_at`, a `generated_at` older than
    METRICS_STALE_THRESHOLD_SECONDS, or `persona` absent from the feed's
    `agents[]` roster -- all collapse to ('idle', SIGNAL_DOWN_DETAIL, None):
    indistinguishable from Agent_c's own 'down' state at the display layer,
    per the T-3719 build spec. This also covers the live codex/agent_g label
    gap (T-2960's PEER_PERSONAS rename is not yet landed): "codex" never
    matches Agent_c's "agent_g" roster label, so it reads through this same
    fallback path today -- not a crash, not a regression.

    `generated_at` (third tuple element) is Agent_c's `generated_at` field
    projected to a Unix-epoch float when the feed itself was read
    successfully -- exposed for a future consumer to plumb into display
    (age indication / staleness UI -- see ORG-098 BT1's timestamp-scope
    decision); it is plumbed here but not wired into any outgoing frame
    field yet. It is None on every fallback path above (file missing/
    unreadable/malformed, timestamp missing/stale, persona absent from the
    roster) -- but NOT None when Agent_c's feed itself is fresh and valid and
    the persona's own reported state happens to be 'down': that's a
    successful read of a real, current 'down' report, not a fallback, so
    the timestamp is still meaningful and still returned.
    """
    resolved_now = now if now is not None else time.time()
    doc = _load_local_metrics(metrics_path)
    if doc is None:
        return "idle", SIGNAL_DOWN_DETAIL, None
    generated_at = _parse_generated_at(doc.get("generated_at"))
    if generated_at is None or (resolved_now - generated_at) > METRICS_STALE_THRESHOLD_SECONDS:
        return "idle", SIGNAL_DOWN_DETAIL, None
    agents = doc.get("agents")
    if not isinstance(agents, list):
        return "idle", SIGNAL_DOWN_DETAIL, None
    agent = next((a for a in agents if isinstance(a, dict) and a.get("label") == persona), None)
    if agent is None:
        return "idle", SIGNAL_DOWN_DETAIL, None
    state, detail = project_agent_c_state(agent.get("state"))
    return state, detail, generated_at


def newest_transcript_mtime(projects_dir: Path) -> float | None:
    """Return the newest mtime among top-level *.jsonl files directly under
    `projects_dir`, or None if the directory doesn't exist, isn't readable,
    or has no matching files.
    """
    try:
        mtimes = [p.stat().st_mtime for p in projects_dir.glob("*.jsonl")]
    except OSError:
        return None
    return max(mtimes) if mtimes else None


def state_for_mtime(
    mtime: float | None,
    now: float,
    working_threshold: float = WORKING_THRESHOLD_SECONDS,
    thinking_threshold: float = THINKING_THRESHOLD_SECONDS,
) -> str:
    """Map a transcript mtime (or None) to one of 'working'/'thinking'/'idle'.

    None (no signal at all) fails open to 'idle'.
    """
    if mtime is None:
        return "idle"
    age = now - mtime
    if age <= working_threshold:
        return "working"
    if age <= thinking_threshold:
        return "thinking"
    return "idle"


def current_state(
    projects_dir: Path | None = None, now: float | None = None
) -> str:
    """Compose newest_transcript_mtime + state_for_mtime against real time
    and the real (or overridden) projects dir. This is the function the
    live emitter wires up as its state_fn; tests call the two halves above
    directly instead.
    """
    resolved_dir = projects_dir if projects_dir is not None else DEFAULT_PROJECTS_DIR
    resolved_now = now if now is not None else time.time()
    mtime = newest_transcript_mtime(resolved_dir)
    return state_for_mtime(mtime, resolved_now)


def recent_text_for_shared_persona(persona: str, shared_dir: Path) -> str | None:
    """A peer persona's activity-strip text (already redacted at write
    time if the redaction toggle was on), read
    verbatim from `<shared_dir>/<persona>.recent_text`. Returns None when
    the file is missing (hook not installed, or not yet updated to the
    Stage 3 script) or its content is empty/whitespace-only (a legitimate
    "nothing to show this turn" state, not an error) -- the caller
    (emitter.py's PersonaSource.recent_text_fn) treats None the same as
    "no recent_text field at all" on the outgoing frame.

    Does NOT re-filter the content -- see module docstring for why.
    """
    path = shared_dir / f"{persona}.recent_text"
    try:
        text = path.read_text(encoding="utf-8")
    except OSError:
        return None
    text = text.strip()
    return text if text else None


def recent_text_for_agent_a(projects_dir: Path | None = None) -> str | None:
    """Agent_a's own activity-strip text, computed live in-process against
    agent_a's own transcript dir -- the same activity_strip.compute_recent_text
    pipeline the deployed peer-persona script uses, so the privacy filter
    and its toggle never drift between the two paths (see module docstring). This is
    the function the live emitter wires up as agent_a's recent_text_fn.
    """
    resolved_dir = projects_dir if projects_dir is not None else DEFAULT_PROJECTS_DIR
    return activity_strip.compute_recent_text(resolved_dir)
