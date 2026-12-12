"""Unit tests for the v0 activity signal: mtime -> state mapping, and the
fail-open-to-idle behavior when there's no signal to read at all.
"""

import json
import os
import subprocess
import sys
import time
from datetime import datetime, timedelta, timezone
from pathlib import Path

import pytest

from emitter import state_source


def test_state_for_mtime_working_within_60s():
    now = 1_000_000.0
    assert state_source.state_for_mtime(now - 1, now) == "working"
    assert state_source.state_for_mtime(now - 60, now) == "working"


def test_state_for_mtime_thinking_between_60s_and_300s():
    now = 1_000_000.0
    assert state_source.state_for_mtime(now - 61, now) == "thinking"
    assert state_source.state_for_mtime(now - 300, now) == "thinking"


def test_state_for_mtime_idle_beyond_300s():
    now = 1_000_000.0
    assert state_source.state_for_mtime(now - 301, now) == "idle"
    assert state_source.state_for_mtime(now - 100_000, now) == "idle"


def test_state_for_mtime_none_fails_open_to_idle():
    assert state_source.state_for_mtime(None, 1_000_000.0) == "idle"


def test_state_for_mtime_respects_custom_thresholds():
    now = 1_000_000.0
    assert (
        state_source.state_for_mtime(now - 10, now, working_threshold=5, thinking_threshold=20)
        == "thinking"
    )
    assert (
        state_source.state_for_mtime(now - 30, now, working_threshold=5, thinking_threshold=20)
        == "idle"
    )


def test_newest_transcript_mtime_no_directory_returns_none(tmp_path):
    missing = tmp_path / "does-not-exist"
    assert state_source.newest_transcript_mtime(missing) is None


def test_newest_transcript_mtime_empty_directory_returns_none(tmp_path):
    assert state_source.newest_transcript_mtime(tmp_path) is None


def test_newest_transcript_mtime_ignores_non_jsonl_files(tmp_path):
    (tmp_path / "notes.txt").write_text("not a transcript")
    assert state_source.newest_transcript_mtime(tmp_path) is None


def test_newest_transcript_mtime_picks_newest_top_level_jsonl(tmp_path):
    older = tmp_path / "11111111-1111-1111-1111-111111111111.jsonl"
    newer = tmp_path / "22222222-2222-2222-2222-222222222222.jsonl"
    older.write_text("{}\n")
    newer.write_text("{}\n")
    older_time = 1_000_000.0
    newer_time = 1_000_500.0
    import os

    os.utime(older, (older_time, older_time))
    os.utime(newer, (newer_time, newer_time))
    assert state_source.newest_transcript_mtime(tmp_path) == pytest.approx(newer_time)


def test_newest_transcript_mtime_ignores_nested_subagent_transcripts(tmp_path):
    # verified-at-source correction (brief assumed a nested path; the real
    # layout is flat top-level *.jsonl, with subagent transcripts nested
    # under <session-id>/subagents/ -- single-source-agent_a deliberately
    # excludes those, see module docstring.
    session_dir = tmp_path / "33333333-3333-3333-3333-333333333333"
    subagents_dir = session_dir / "subagents"
    subagents_dir.mkdir(parents=True)
    nested = subagents_dir / "agent-deadbeef.jsonl"
    nested.write_text("{}\n")
    import os

    future = 9_999_999_999.0
    os.utime(nested, (future, future))
    assert state_source.newest_transcript_mtime(tmp_path) is None


def test_current_state_uses_real_clock_and_overridden_projects_dir(tmp_path):
    fresh = tmp_path / "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa.jsonl"
    fresh.write_text("{}\n")
    assert state_source.current_state(projects_dir=tmp_path) == "working"


def test_current_state_fails_open_to_idle_when_dir_missing(tmp_path):
    missing = tmp_path / "does-not-exist"
    assert state_source.current_state(projects_dir=missing) == "idle"


def test_peer_personas_is_the_expected_six():
    assert state_source.PEER_PERSONAS == (
        "agent_b",
        "agent_c",
        "agent_d",
        "agent_e",
        "agent_f",
        "codex",
    )


# ---------------------------------------------- Stage 3: recent_text (T-3670)


def test_recent_text_for_shared_persona_missing_file_is_none(tmp_path):
    assert state_source.recent_text_for_shared_persona("agent_b", tmp_path) is None


def test_recent_text_for_shared_persona_reads_file_content(tmp_path):
    (tmp_path / "agent_b.recent_text").write_text("line one\nline two")
    assert state_source.recent_text_for_shared_persona("agent_b", tmp_path) == "line one\nline two"


def test_recent_text_for_shared_persona_empty_file_is_none(tmp_path):
    (tmp_path / "agent_b.recent_text").write_text("")
    assert state_source.recent_text_for_shared_persona("agent_b", tmp_path) is None


def test_recent_text_for_shared_persona_whitespace_only_file_is_none(tmp_path):
    (tmp_path / "agent_b.recent_text").write_text("   \n  ")
    assert state_source.recent_text_for_shared_persona("agent_b", tmp_path) is None


def test_recent_text_for_shared_persona_does_not_reread_the_written_secret(tmp_path):
    # the reader trusts what's already on disk -- it does not re-filter.
    # this test documents that contract (redaction happens at WRITE time,
    # in activity_strip.py) rather than asserting anything about content
    # this function would strip -- it wouldn't strip anything.
    (tmp_path / "agent_b.recent_text").write_text("already redacted upstream: [redacted]")
    assert (
        state_source.recent_text_for_shared_persona("agent_b", tmp_path)
        == "already redacted upstream: [redacted]"
    )


def test_recent_text_for_agent_a_none_when_no_transcript(tmp_path):
    assert state_source.recent_text_for_agent_a(projects_dir=tmp_path) is None


def test_recent_text_for_agent_a_extracts_and_redacts(tmp_path, redaction_on):
    # T-3670: redaction is opt-in (default OFF); `redaction_on` (conftest)
    # writes a toggle-on config so the shared pipeline's filter runs.
    entry = {
        "type": "assistant",
        "timestamp": "2026-09-14T22:30:00.000Z",
        "message": {
            "role": "assistant",
            "content": [{"type": "text", "text": "building the feature\npw hunter2"}],
        },
    }
    import json as _json

    (tmp_path / "session.jsonl").write_text(_json.dumps(entry) + "\n")
    result = state_source.recent_text_for_agent_a(projects_dir=tmp_path)
    # 22:30 UTC = 22:30 (default zone UTC); HH:MM prefix baked in by
    # extract_recent_assistant_lines per.
    assert result == "22:30: building the feature\n22:30: pw [redacted]"
    assert "hunter2" not in result


def test_recent_text_for_agent_a_unredacted_by_default(tmp_path):
    # T-3670: agent_a's in-process path honours the same toggle; with no
    # config file (conftest isolates it), redaction is OFF.
    entry = {
        "type": "assistant",
        "timestamp": "2026-09-14T22:30:00.000Z",
        "message": {"role": "assistant", "content": [{"type": "text", "text": "pw hunter2"}]},
    }
    import json as _json

    (tmp_path / "session.jsonl").write_text(_json.dumps(entry) + "\n")
    assert state_source.recent_text_for_agent_a(projects_dir=tmp_path) == "22:30: pw hunter2"


# --------------------------------- Stage 4 (T-3719 / ORG-098): Agent_c JSON state


def _write_metrics(path: Path, agents: dict[str, str], generated_at: str | None = None) -> None:
    """Write a minimal valid sseed-metrics/1 JSON fixture at `path`.
    `agents` is {label: agent_c_state}. `generated_at` defaults to "now" in
    Agent_c's exact wire format ("%Y-%m-%dT%H:%M:%SZ", UTC) -- pass an
    explicit value to exercise staleness.
    """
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


def test_project_agent_c_state_active_maps_to_working():
    assert state_source.project_agent_c_state("active") == ("working", None)


def test_project_agent_c_state_idle_maps_to_idle_no_caveat():
    assert state_source.project_agent_c_state("idle") == ("idle", None)


def test_project_agent_c_state_down_maps_to_idle_with_caveat():
    assert state_source.project_agent_c_state("down") == ("idle", state_source.SIGNAL_DOWN_DETAIL)


def test_project_agent_c_state_unrecognized_value_fails_open_with_caveat():
    assert state_source.project_agent_c_state("something-new") == ("idle", state_source.SIGNAL_DOWN_DETAIL)
    assert state_source.project_agent_c_state(None) == ("idle", state_source.SIGNAL_DOWN_DETAIL)


def test_state_for_local_metrics_persona_missing_file_is_fallback(tmp_path):
    missing = tmp_path / "data.json"
    state, detail, generated_at = state_source.state_for_local_metrics_persona("agent_b", missing)
    assert (state, detail) == ("idle", state_source.SIGNAL_DOWN_DETAIL)
    assert generated_at is None


def test_state_for_local_metrics_persona_malformed_json_is_fallback(tmp_path):
    path = tmp_path / "data.json"
    path.write_text("not json")
    state, detail, generated_at = state_source.state_for_local_metrics_persona("agent_b", path)
    assert (state, detail) == ("idle", state_source.SIGNAL_DOWN_DETAIL)
    assert generated_at is None


def test_state_for_local_metrics_persona_stale_generated_at_is_fallback(tmp_path):
    path = tmp_path / "data.json"
    stale = datetime.now(timezone.utc) - timedelta(seconds=state_source.METRICS_STALE_THRESHOLD_SECONDS + 1)
    _write_metrics(path, {"agent_b": "active"}, generated_at=stale.strftime("%Y-%m-%dT%H:%M:%SZ"))
    state, detail, generated_at = state_source.state_for_local_metrics_persona("agent_b", path)
    assert (state, detail) == ("idle", state_source.SIGNAL_DOWN_DETAIL)
    assert generated_at is None


def test_state_for_local_metrics_persona_explicit_now_controls_staleness(tmp_path):
    # deterministic boundary control via the `now` param, rather than
    # relying on wall-clock timing around the 120s threshold.
    path = tmp_path / "data.json"
    generated = datetime(2026, 1, 1, tzinfo=timezone.utc)
    _write_metrics(path, {"agent_b": "active"}, generated_at=generated.strftime("%Y-%m-%dT%H:%M:%SZ"))
    fresh_now = generated.timestamp() + 30
    stale_now = generated.timestamp() + state_source.METRICS_STALE_THRESHOLD_SECONDS + 1
    assert state_source.state_for_local_metrics_persona("agent_b", path, now=fresh_now)[:2] == ("working", None)
    assert state_source.state_for_local_metrics_persona("agent_b", path, now=stale_now)[:2] == (
        "idle",
        state_source.SIGNAL_DOWN_DETAIL,
    )


def test_state_for_local_metrics_persona_active_is_working(tmp_path):
    path = tmp_path / "data.json"
    _write_metrics(path, {"agent_b": "active"})
    state, detail, generated_at = state_source.state_for_local_metrics_persona("agent_b", path)
    assert (state, detail) == ("working", None)
    assert generated_at is not None


def test_state_for_local_metrics_persona_idle_is_idle_no_caveat(tmp_path):
    path = tmp_path / "data.json"
    _write_metrics(path, {"agent_b": "idle"})
    state, detail, generated_at = state_source.state_for_local_metrics_persona("agent_b", path)
    assert (state, detail) == ("idle", None)
    assert generated_at is not None


def test_state_for_local_metrics_persona_down_is_idle_with_caveat(tmp_path):
    path = tmp_path / "data.json"
    _write_metrics(path, {"agent_b": "down"})
    state, detail, generated_at = state_source.state_for_local_metrics_persona("agent_b", path)
    assert (state, detail) == ("idle", state_source.SIGNAL_DOWN_DETAIL)
    # the feed itself is fresh and valid -- this is Agent_c's own report, not
    # a fallback, so the timestamp is still meaningful and still returned.
    assert generated_at is not None


def test_state_for_local_metrics_persona_not_in_roster_is_fallback(tmp_path):
    # the live codex/agent_g label gap (T-2960 rename pending) exercises
    # exactly this path today -- see DECISIONS in the dispatch report.
    path = tmp_path / "data.json"
    _write_metrics(path, {"agent_b": "active"})  # "codex" absent from agents[]
    state, detail, generated_at = state_source.state_for_local_metrics_persona("codex", path)
    assert (state, detail) == ("idle", state_source.SIGNAL_DOWN_DETAIL)
    assert generated_at is None


def _run_state_source_import(env: dict) -> str:
    """Import emitter.state_source in a fresh subprocess with `env` and
    print DEFAULT_LOCAL_METRICS_PATH -- required to observe the
    module-import-time env-var read, since this test process's own
    emitter.state_source is already imported (with whatever default was in
    effect at collection time) by the time any test runs.
    """
    repo_root = Path(__file__).resolve().parents[2]
    result = subprocess.run(
        [sys.executable, "-c", "from emitter import state_source; print(state_source.DEFAULT_LOCAL_METRICS_PATH)"],
        cwd=repo_root,
        env=env,
        capture_output=True,
        text=True,
        check=True,
    )
    return result.stdout.strip()


def test_default_local_metrics_path_env_override(tmp_path):
    override = str(tmp_path / "custom-metrics.json")
    env = dict(os.environ, SSEED_LOCAL_METRICS_PATH=override)
    assert _run_state_source_import(env) == override


def test_default_local_metrics_path_default_when_env_unset():
    env = {k: v for k, v in os.environ.items() if k != "SSEED_LOCAL_METRICS_PATH"}
    assert _run_state_source_import(env) == "/var/lib/sseed/metrics/data.json"
