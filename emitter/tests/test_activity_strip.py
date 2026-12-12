"""Unit tests for Stage 3's activity strip: extraction (assistant "text"
blocks only, thinking/tool_use structurally excluded), the privacy filter
(each enumerated pattern gets its own test), the opt-in redaction toggle
(T-3670: default OFF, fail closed on a corrupt config), capping, and the
write/CLI path (atomic write, fail-safe main()).

conftest.py points SSEED_PRESENCE_CONFIG at a missing per-test path, so
the default here is redaction OFF; pipeline tests that assert redaction
take the `redaction_on` fixture.
"""

import json
import os
import threading
from pathlib import Path

import pytest

from emitter import activity_strip


def _write_jsonl(path: Path, entries: list[dict]) -> None:
    path.write_text("\n".join(json.dumps(e) for e in entries) + "\n")


def _assistant_text(*texts: str, ts: str | None = "2026-09-14T22:30:00.000Z") -> dict:
    # Default `ts` is 22:30 UTC = 22:30 local (default zone UTC), so extract tests
    # can pin the "HH:MM: " prefix deterministically. Pass ts=None to exercise
    # the fail-open "--:--" branch of `_operator_local_hhmm`.
    entry: dict = {
        "type": "assistant",
        "message": {
            "role": "assistant",
            "content": [{"type": "text", "text": t} for t in texts],
        },
    }
    if ts is not None:
        entry["timestamp"] = ts
    return entry


def _assistant_thinking(thinking: str) -> dict:
    return {
        "type": "assistant",
        "message": {"role": "assistant", "content": [{"type": "thinking", "thinking": thinking}]},
    }


def _assistant_tool_use(command: str) -> dict:
    return {
        "type": "assistant",
        "message": {
            "role": "assistant",
            "content": [{"type": "tool_use", "name": "Bash", "input": {"command": command}}],
        },
    }


def _user_tool_result(payload_text: str) -> dict:
    return {
        "type": "user",
        "message": {"role": "user", "content": [{"type": "tool_result", "content": payload_text}]},
    }


# --------------------------------------------------------------- extraction


def test_newest_transcript_path_no_directory_returns_none(tmp_path):
    assert activity_strip.newest_transcript_path(tmp_path / "missing") is None


def test_newest_transcript_path_picks_newest_jsonl(tmp_path):
    older = tmp_path / "aaaaaaaa-1111-1111-1111-111111111111.jsonl"
    newer = tmp_path / "bbbbbbbb-2222-2222-2222-222222222222.jsonl"
    _write_jsonl(older, [_assistant_text("old")])
    _write_jsonl(newer, [_assistant_text("new")])
    import os

    os.utime(older, (1_000_000.0, 1_000_000.0))
    os.utime(newer, (1_000_500.0, 1_000_500.0))
    assert activity_strip.newest_transcript_path(tmp_path) == newer


def test_extract_recent_assistant_lines_empty_dir_returns_empty_list(tmp_path):
    assert activity_strip.extract_recent_assistant_lines(tmp_path) == []


def test_extract_recent_assistant_lines_picks_up_text_blocks(tmp_path):
    f = tmp_path / "session.jsonl"
    _write_jsonl(f, [_assistant_text("line one"), _assistant_text("line two")])
    assert activity_strip.extract_recent_assistant_lines(tmp_path) == [
        "22:30: line one",
        "22:30: line two",
    ]


def test_extract_recent_assistant_lines_prefix_missing_timestamp_falls_open(tmp_path):
    # Fail-open path: an entry without a `timestamp` field still emits a line,
    # with the "--:--" filler prefix rather than blanking or raising. Per
    # (display consumer is the operator's device).
    f = tmp_path / "session.jsonl"
    _write_jsonl(f, [_assistant_text("no-ts line", ts=None)])
    assert activity_strip.extract_recent_assistant_lines(tmp_path) == ["--:--: no-ts line"]


def test_extract_recent_assistant_lines_prefix_converts_utc_to_local(tmp_path):
    # 15:00 UTC with the default zone (UTC) is 15:00. Pins the
    # timezone conversion path through SSEED_LOCAL_TZ.
    f = tmp_path / "session.jsonl"
    _write_jsonl(f, [_assistant_text("local check", ts="2026-09-14T15:00:00.000Z")])
    assert activity_strip.extract_recent_assistant_lines(tmp_path) == ["15:00: local check"]


def test_extract_recent_assistant_lines_excludes_thinking_blocks(tmp_path):
    f = tmp_path / "session.jsonl"
    _write_jsonl(
        f,
        [
            _assistant_thinking("secret internal reasoning nobody should see"),
            _assistant_text("the visible answer"),
        ],
    )
    lines = activity_strip.extract_recent_assistant_lines(tmp_path)
    assert lines == ["22:30: the visible answer"]
    assert not any("secret internal reasoning" in line for line in lines)


def test_extract_recent_assistant_lines_excludes_tool_use_blocks(tmp_path):
    f = tmp_path / "session.jsonl"
    _write_jsonl(
        f,
        [
            _assistant_tool_use("echo hunter2 | sudo -S apt update"),
            _assistant_text("ran the update"),
        ],
    )
    lines = activity_strip.extract_recent_assistant_lines(tmp_path)
    assert lines == ["22:30: ran the update"]
    assert not any("hunter2" in line for line in lines)


def test_extract_recent_assistant_lines_excludes_user_tool_result_blocks(tmp_path):
    f = tmp_path / "session.jsonl"
    _write_jsonl(
        f,
        [
            _user_tool_result('{"sender": "agent_b", "payload": "top secret cross-persona content"}'),
            _assistant_text("read the mailbox message"),
        ],
    )
    lines = activity_strip.extract_recent_assistant_lines(tmp_path)
    assert lines == ["22:30: read the mailbox message"]


def test_extract_recent_assistant_lines_splits_multiline_text_block(tmp_path):
    f = tmp_path / "session.jsonl"
    _write_jsonl(f, [_assistant_text("first\nsecond\n\nthird")])
    # All three lines share the entry's single timestamp — one turn = one
    # wall-clock moment, per the activity_strip docstring.
    assert activity_strip.extract_recent_assistant_lines(tmp_path) == [
        "22:30: first",
        "22:30: second",
        "22:30: third",
    ]


def test_extract_recent_assistant_lines_keeps_only_trailing_max_lines(tmp_path):
    f = tmp_path / "session.jsonl"
    texts = [f"line {i}" for i in range(20)]
    _write_jsonl(f, [_assistant_text(t) for t in texts])
    result = activity_strip.extract_recent_assistant_lines(tmp_path, max_lines=5)
    assert result == [f"22:30: line {i}" for i in range(15, 20)]


def test_extract_recent_assistant_lines_ignores_malformed_json_lines(tmp_path):
    f = tmp_path / "session.jsonl"
    f.write_text("not json at all\n" + json.dumps(_assistant_text("good line")) + "\n")
    assert activity_strip.extract_recent_assistant_lines(tmp_path) == ["22:30: good line"]


def test_extract_recent_assistant_lines_reads_bounded_tail_on_large_file(tmp_path):
    # a large file where the interesting content is only at the very end --
    # proves the bounded tail-read still finds it without needing to
    # parse from byte 0 (would be prohibitively slow on an 18MB transcript
    # if this test used a full-file scan instead)
    f = tmp_path / "session.jsonl"
    padding = _assistant_text("x" * 500)
    entries = [padding for _ in range(2000)] + [_assistant_text("the real recent line")]
    _write_jsonl(f, entries)
    assert f.stat().st_size > activity_strip.TAIL_READ_BYTES
    result = activity_strip.extract_recent_assistant_lines(tmp_path, max_lines=1)
    assert result == ["22:30: the real recent line"]


# ------------------------------------------------------------- privacy filter


def test_redact_line_sshpass_inline():
    assert activity_strip.redact_line("run sshpass -p hunter2 ssh host") == "run sshpass -p [redacted] ssh host"


def test_redact_line_echo_piped_to_sudo_s():
    line = "echo hunter2 | sudo -S apt update"
    assert activity_strip.redact_line(line) == "echo [redacted] | sudo -S apt update"


def test_redact_line_key_value_secret_stem():
    # T-3672 widened this from span-redact ("ANTHROPIC_API_KEY=[redacted]")
    # to full-line: the T-3672 keyword-anywhere pattern fires on "api_key"
    # anywhere on the line and wins over the INLINE key[=:]value pattern
    # (FULL_LINE patterns run first in redact_line). The operator's ratified
    # tradeoff: full-line blank is asymmetrically safer than any span match
    # that leaves the surrounding line readable.
    assert activity_strip.redact_line("ANTHROPIC_API_KEY=sk-ant-abc123def456") == "[redacted]"


def test_redact_line_key_value_secret_stem_no_t3672_keyword_stays_inline():
    # Structured key=value form with a stem NOT in T-3672's narrow keyword
    # set (password/passwd/secret/token/api key/bearer) still span-redacts.
    # ACCESS_KEY hits the broader INLINE key[=:]value pattern but not the
    # T-3672 keyword-anywhere pattern, so the surrounding key name stays
    # visible.
    assert (
        activity_strip.redact_line("AWS_ACCESS_KEY=AKIA1234567890abcdef")
        == "AWS_ACCESS_KEY=[redacted]"
    )


def test_redact_line_bare_pw_stem():
    assert activity_strip.redact_line("pw hunter2") == "pw [redacted]"


def test_redact_line_authorization_bearer_header():
    # T-3672 widened this from span-redact ("Authorization: Bearer
    # [redacted]") to full-line: the keyword-anywhere pattern fires on
    # "bearer" (and "authorization" prefix now doesn't survive at all).
    # The Authorization: header context was already secret-adjacent enough
    # that a full-line blank is the safer default.
    line = "Authorization: Bearer abcdef1234567890"
    assert activity_strip.redact_line(line) == "[redacted]"


def test_redact_line_bare_bearer_without_header():
    # T-3670 REBOUND: "token is" now also satisfies the prose-linking-verb
    # full-line pattern (see redact_line's FULL_LINE patterns) -- strictly
    # safer than the prior span-only redaction, so the whole line blanks
    # rather than just the token.
    assert activity_strip.redact_line("the bearer token is Bearer abcdef1234567890") == "[redacted]"


def test_redact_line_github_pat_prefixes():
    assert "[redacted]" in activity_strip.redact_line("token: ghp_" + "a" * 36)
    assert "[redacted]" in activity_strip.redact_line("token: github_pat_" + "a" * 36)


def test_redact_line_VPN_key():
    assert "[redacted]" in activity_strip.redact_line("tskey-auth-k7Z9xQ-abcdefghijklmnop")


def test_redact_line_slack_bot_token():
    assert "[redacted]" in activity_strip.redact_line("xoxb-1234567890-abcdefghij")


def test_redact_line_anthropic_key():
    assert "[redacted]" in activity_strip.redact_line("the key is sk-ant-api03-abcdefghijklmnop")


def test_redact_line_private_key_marker_blanks_whole_line():
    assert activity_strip.redact_line("-----BEGIN OPENSSH PRIVATE KEY-----") == "[redacted]"
    assert activity_strip.redact_line("-----END RSA PRIVATE KEY-----") == "[redacted]"


def test_redact_line_root_env_mention_blanks_whole_line():
    assert activity_strip.redact_line("cat ~/root.env | tr -d '\\n'") == "[redacted]"
    assert activity_strip.redact_line("the password lives in ROOT.ENV") == "[redacted]"


def test_redact_line_mailbox_payload_dump_blanks_whole_line():
    line = '{"sender": "agent_b", "subject": "hi", "payload": "cross-persona secret content"}'
    assert activity_strip.redact_line(line) == "[redacted]"


def test_redact_line_mailbox_payload_dump_case_insensitive():
    line = '{"sender": "agent_b", "subject": "hi", "Payload": "cross-persona secret content"}'
    assert activity_strip.redact_line(line) == "[redacted]"


# T-3670 REBOUND: a secret-ish keyword narrated with a linking verb ("is",
# "was", "equals", the "'s" contraction) rather than `key=value`/`key:`
# punctuation -- ordinary phrasing for free-form assistant prose, and the
# ticket's #1 named leak vector (sudo passwords) in exactly this shape.


def test_redact_line_prose_password_is_blanks_whole_line():
    line = "the sudo password is hunter2, use it now"
    result = activity_strip.redact_line(line)
    assert result == "[redacted]"
    assert "hunter2" not in result


def test_redact_line_prose_password_is_colon_blanks_whole_line():
    line = "the password is: hunter2"
    result = activity_strip.redact_line(line)
    assert result == "[redacted]"
    assert "hunter2" not in result


def test_redact_line_prose_token_was_blanks_whole_line():
    line = "the token was hunter2, so I used it"
    result = activity_strip.redact_line(line)
    assert result == "[redacted]"
    assert "hunter2" not in result


def test_redact_line_prose_api_key_equals_blanks_whole_line():
    line = "the api key equals hunter2"
    result = activity_strip.redact_line(line)
    assert result == "[redacted]"
    assert "hunter2" not in result


def test_redact_line_prose_passwd_contraction_blanks_whole_line():
    line = "the passwd's hunter2"
    result = activity_strip.redact_line(line)
    assert result == "[redacted]"
    assert "hunter2" not in result


def test_redact_line_prose_leak_regression_bare_pw_still_inline():
    # bare `pw <secret>` has no linking verb, and "pw" is NOT in T-3672's
    # narrow keyword-anywhere set (only password/passwd/secret/token/api
    # key/bearer are) -- so this stays span-redacted through the INLINE
    # short-stem pattern.
    assert activity_strip.redact_line("pw hunter2") == "pw [redacted]"


# ------------------------------------------------------- T-3672 filler-word residual
#
# The T-3670 REBOUND linking-verb pattern catches "the password IS X" but
# not "the password for the box, hunter2, worked fine" -- a secret and its
# keyword separated by filler prose words. T-3672's fix: keyword-anywhere
# on-line full-line-redaction, gated on a small enumerated keyword list
# (password/passwd/secret/token/api key/bearer) to bound false positives,
# with the operator's explicitly-ratified tradeoff that blanking a line about
# "password rotation policy" is asymmetrically better than a
# physical-display leak of a real credential.


def test_redact_line_filler_word_separated_secret_blanks_whole_line():
    # The ticket's canonical example -- keyword and value separated by
    # ordinary prose filler ("for the box, ..., worked fine"), no linking
    # verb, no key=value punctuation.
    line = "the password for the box, hunter2, worked fine"
    result = activity_strip.redact_line(line)
    assert result == "[redacted]"
    assert "hunter2" not in result


def test_redact_line_filler_word_token_separated_from_value():
    line = "used the token from Agent_c's vault, tskey-auth-abcdef, on the private network"
    result = activity_strip.redact_line(line)
    assert result == "[redacted]"
    assert "tskey-auth-abcdef" not in result


def test_redact_line_filler_word_bearer_at_line_end():
    # keyword at line-start with value elsewhere
    line = "bearer credentials landed in vault last night per the runbook"
    result = activity_strip.redact_line(line)
    assert result == "[redacted]"


def test_redact_line_architectural_prose_false_positive_is_accepted():
    # the operator's ratified tradeoff (T-3672 ticket Ask): architectural prose
    # mentioning a keyword (rotation policy, etc.) is fine to blank; the
    # asymmetric-safety framing prefers over-redact to under-redact.
    line = "the password rotation policy uses a 90-day window per the runbook"
    result = activity_strip.redact_line(line)
    assert result == "[redacted]"


def test_redact_line_narrow_keyword_set_excludes_pwd_and_access_key():
    # T-3672's keyword-anywhere pattern is narrower than the linking-verb
    # form's _PROSE_SECRET_KEYWORD -- ordinary usage of pwd/access_key
    # WITHOUT linking-verb context stays untouched (a design-doc mention
    # of "access key rotation" is unaffected).
    line = "the pwd tool is standard shell; access key derivation used SHA-1 historically"
    assert activity_strip.redact_line(line) == line


def test_redact_line_leaves_ordinary_prose_untouched():
    line = "building arc 12, commit deadbeef1234, ticket T-3670"
    assert activity_strip.redact_line(line) == line


def test_redact_lines_applies_per_line():
    lines = ["hunter2 stays here", "pw hunter2", "totally fine line"]
    assert activity_strip.redact_lines(lines) == ["hunter2 stays here", "pw [redacted]", "totally fine line"]


# ----------------------------------------------------------------------- cap


def test_cap_length_short_text_unchanged():
    assert activity_strip.cap_length("short") == "short"


def test_cap_length_truncates_overlong_text():
    text = "x" * 2000
    capped = activity_strip.cap_length(text, max_chars=100)
    assert len(capped) == 100
    assert capped.endswith("…")


# --------------------------------------------------------------- full pipeline


def test_compute_recent_text_none_when_no_lines(tmp_path):
    assert activity_strip.compute_recent_text(tmp_path) is None


def test_compute_recent_text_joins_and_redacts(tmp_path, redaction_on):
    f = tmp_path / "session.jsonl"
    _write_jsonl(f, [_assistant_text("building the feature"), _assistant_text("pw hunter2")])
    result = activity_strip.compute_recent_text(tmp_path)
    # HH:MM: prefix is now baked in by extract_recent_assistant_lines (TG
    # 9860); redaction still applies to the underlying text.
    assert result == "22:30: building the feature\n22:30: pw [redacted]"


def test_compute_recent_text_none_when_only_full_line_redactions(tmp_path, redaction_on):
    f = tmp_path / "session.jsonl"
    _write_jsonl(f, [_assistant_text("-----BEGIN OPENSSH PRIVATE KEY-----")])
    # The private-key marker triggers a whole-line blank in redact_line, so
    # the HH:MM: prefix is dropped along with the content -- correct: a
    # marker match means "show nothing about this line except that it was
    # redacted", including its timestamp. Still non-blank content, so this
    # should NOT collapse to None (there IS something to show: the fact
    # that a line was redacted).
    assert activity_strip.compute_recent_text(tmp_path) == "[redacted]"


# ------------------------------------------------------------------- write path


def test_write_recent_text_writes_content(tmp_path):
    activity_strip.write_recent_text(tmp_path, "agent_b", "hello world")
    assert (tmp_path / "agent_b.recent_text").read_text(encoding="utf-8") == "hello world"


def test_write_recent_text_writes_empty_string_for_none(tmp_path):
    activity_strip.write_recent_text(tmp_path, "agent_b", None)
    assert (tmp_path / "agent_b.recent_text").read_text(encoding="utf-8") == ""


def test_write_recent_text_no_leftover_temp_file(tmp_path):
    activity_strip.write_recent_text(tmp_path, "agent_b", "hello")
    names = {p.name for p in tmp_path.iterdir()}
    assert names == {"agent_b.recent_text"}


def test_write_recent_text_overwrites_existing(tmp_path):
    activity_strip.write_recent_text(tmp_path, "agent_b", "first")
    activity_strip.write_recent_text(tmp_path, "agent_b", "second")
    assert (tmp_path / "agent_b.recent_text").read_text(encoding="utf-8") == "second"


# ------------------------------------------------------------------------- CLI


def test_run_end_to_end_writes_redacted_file(tmp_path, redaction_on):
    projects_dir = tmp_path / "projects"
    projects_dir.mkdir()
    shared_dir = tmp_path / "shared"
    shared_dir.mkdir()
    f = projects_dir / "session.jsonl"
    # First line: benign, untouched. Second line: T-3672 widened
    # ANTHROPIC_API_KEY=... from span-redact to full-line blank because it
    # contains "API_KEY" -- the surrounding key name is gone too. Third
    # line: a stem NOT in T-3672's narrow set exercises the INLINE
    # span-redact path end-to-end, so this test still covers both
    # code paths through the writer.
    _write_jsonl(
        f,
        [
            _assistant_text("working on it"),
            _assistant_text("ANTHROPIC_API_KEY=sk-ant-abc123"),
            _assistant_text("AWS_ACCESS_KEY=AKIA1234567890abcdef"),
        ],
    )

    args = activity_strip.build_arg_parser().parse_args(
        ["--persona", "agent_b", "--shared-dir", str(shared_dir), "--projects-dir", str(projects_dir)]
    )
    activity_strip.run(args)

    written = (shared_dir / "agent_b.recent_text").read_text(encoding="utf-8")
    # Note: when the full-line pattern fires, the HH:MM: prefix is dropped
    # along with the content (see the docstring on compute_recent_text) --
    # the middle line's whole "22:30: ANTHROPIC_API_KEY=..." collapses to
    # "[redacted]" with no timestamp.
    assert written == (
        "22:30: working on it\n"
        "[redacted]\n"
        "22:30: AWS_ACCESS_KEY=[redacted]"
    )
    assert "sk-ant-abc123" not in written
    assert "AKIA1234567890abcdef" not in written


def test_main_never_raises_on_missing_shared_dir(tmp_path):
    projects_dir = tmp_path / "projects"
    projects_dir.mkdir()
    missing_shared_dir = tmp_path / "does-not-exist"
    rc = activity_strip.main(
        ["--persona", "agent_b", "--shared-dir", str(missing_shared_dir), "--projects-dir", str(projects_dir)]
    )
    assert rc == 0
    assert not missing_shared_dir.exists()


def test_default_projects_dir_derives_from_home(monkeypatch, tmp_path):
    fake_home = tmp_path / "home" / "acct_research"
    fake_home.mkdir(parents=True)
    monkeypatch.setattr(Path, "home", lambda: fake_home)
    expected_slug = "-" + "-".join(fake_home.parts[1:])
    assert activity_strip.default_projects_dir() == fake_home / ".claude" / "projects" / expected_slug


# ---------------------------------------------------- redaction toggle (T-3670)
#
# the operator: transparency by default. Redaction is an opt-in
# fleet toggle read from a JSON file (SSEED_PRESENCE_CONFIG overrides
# the path). Missing file / false / key absent -> OFF; true -> ON; a
# present-but-corrupt file -> ON (fail closed) with a stderr warning.

_GHP = "ghp_" + "A1b2C3d4E5f6G7h8I9j0K1l2M3n4O5p6Q7r8"


def _session_with(tmp_path: Path, *texts: str) -> Path:
    projects = tmp_path / "projects"
    projects.mkdir(exist_ok=True)
    _write_jsonl(projects / "session.jsonl", [_assistant_text(t) for t in texts])
    return projects


def _config(tmp_path: Path, content: str, monkeypatch) -> Path:
    path = tmp_path / "cfg" / "config.json"
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(content, encoding="utf-8")
    monkeypatch.setenv(activity_strip.CONFIG_PATH_ENV, str(path))
    return path


def test_toggle_missing_file_passes_secrets_through(tmp_path, capsys):
    projects = _session_with(tmp_path, f"pushed with {_GHP}", "pw hunter2")
    result = activity_strip.compute_recent_text(projects)
    assert result == f"22:30: pushed with {_GHP}\n22:30: pw hunter2"
    assert "[redacted]" not in result
    assert capsys.readouterr().err == ""


def test_toggle_true_redacts(tmp_path, monkeypatch, capsys):
    _config(tmp_path, json.dumps({"redact_recent_text": True}), monkeypatch)
    projects = _session_with(tmp_path, f"pushed with {_GHP}")
    result = activity_strip.compute_recent_text(projects)
    assert _GHP not in result
    assert "[redacted]" in result
    assert capsys.readouterr().err == ""


def test_toggle_false_does_not_redact(tmp_path, monkeypatch, capsys):
    _config(tmp_path, json.dumps({"redact_recent_text": False}), monkeypatch)
    projects = _session_with(tmp_path, f"pushed with {_GHP}")
    assert activity_strip.compute_recent_text(projects) == f"22:30: pushed with {_GHP}"
    assert capsys.readouterr().err == ""


def test_toggle_key_absent_does_not_redact(tmp_path, monkeypatch, capsys):
    _config(tmp_path, json.dumps({"some_other_setting": 1}), monkeypatch)
    projects = _session_with(tmp_path, f"pushed with {_GHP}")
    assert activity_strip.compute_recent_text(projects) == f"22:30: pushed with {_GHP}"
    assert capsys.readouterr().err == ""


@pytest.mark.parametrize(
    "content",
    [
        pytest.param("{not json", id="malformed-json"),
        pytest.param("", id="empty-file"),
        pytest.param(json.dumps([True]), id="non-object-list"),
        pytest.param(json.dumps(True), id="non-object-bool"),
        pytest.param(json.dumps({"redact_recent_text": "false"}), id="value-string"),
        pytest.param(json.dumps({"redact_recent_text": 0}), id="value-int"),
        pytest.param(json.dumps({"redact_recent_text": None}), id="value-null"),
        pytest.param("[" * 100_000, id="pathologically-nested"),
    ],
)
def test_toggle_corrupt_config_fails_closed_with_warning(tmp_path, monkeypatch, capsys, content):
    _config(tmp_path, content, monkeypatch)
    projects = _session_with(tmp_path, f"pushed with {_GHP}")
    result = activity_strip.compute_recent_text(projects)
    assert _GHP not in result
    assert "[redacted]" in result
    err = capsys.readouterr().err
    assert len(err.strip().splitlines()) == 1
    assert "fail closed" in err


def test_toggle_non_utf8_config_fails_closed_with_warning(tmp_path, monkeypatch, capsys):
    path = tmp_path / "cfg" / "config.json"
    path.parent.mkdir(parents=True)
    path.write_bytes(b"\xff\xfe\x00garbage")
    monkeypatch.setenv(activity_strip.CONFIG_PATH_ENV, str(path))
    assert activity_strip.redaction_enabled() is True
    assert "fail closed" in capsys.readouterr().err


@pytest.mark.skipif(
    hasattr(os, "geteuid") and os.geteuid() == 0, reason="root ignores file permissions"
)
def test_toggle_unreadable_config_fails_closed_with_warning(tmp_path, monkeypatch, capsys):
    path = _config(tmp_path, json.dumps({"redact_recent_text": False}), monkeypatch)
    path.chmod(0)
    try:
        projects = _session_with(tmp_path, f"pushed with {_GHP}")
        result = activity_strip.compute_recent_text(projects)
    finally:
        path.chmod(0o644)
    assert _GHP not in result
    assert "[redacted]" in result
    err = capsys.readouterr().err
    assert len(err.strip().splitlines()) == 1
    assert "unreadable" in err


def test_toggle_config_path_is_a_directory_fails_closed(tmp_path, monkeypatch, capsys):
    path = tmp_path / "cfg-dir"
    path.mkdir()
    monkeypatch.setenv(activity_strip.CONFIG_PATH_ENV, str(path))
    assert activity_strip.redaction_enabled() is True
    err = capsys.readouterr().err
    assert "fail closed" in err
    assert "not-a-regular-file" in err  # open(O_RDONLY) on a dir succeeds; fstat rejects it


def test_toggle_env_var_overrides_default_path(tmp_path, monkeypatch):
    path = tmp_path / "elsewhere" / "presence.json"
    path.parent.mkdir()
    path.write_text(json.dumps({"redact_recent_text": True}), encoding="utf-8")
    monkeypatch.setenv("SSEED_PRESENCE_CONFIG", str(path))
    assert activity_strip.config_path() == path
    assert activity_strip.redaction_enabled() is True


def test_toggle_default_path_when_env_unset_or_empty(monkeypatch):
    # Asserts the path only -- never reads the live fleet file.
    monkeypatch.delenv("SSEED_PRESENCE_CONFIG", raising=False)
    assert activity_strip.config_path() == Path("/var/lib/sseed/shared/presence/config.json")
    monkeypatch.setenv("SSEED_PRESENCE_CONFIG", "")
    assert activity_strip.config_path() == activity_strip.DEFAULT_CONFIG_PATH


def test_toggle_explicit_path_argument_missing_is_off(tmp_path):
    assert activity_strip.redaction_enabled(tmp_path / "nope.json") is False


def test_toggle_length_cap_still_applies_with_redaction_off(tmp_path, capsys):
    projects = _session_with(tmp_path, "y" * 2000, f"pushed with {_GHP}")
    result = activity_strip.compute_recent_text(projects)
    assert len(result) == activity_strip.MAX_TOTAL_CHARS
    assert result.endswith("…")
    assert "[redacted]" not in result
    assert capsys.readouterr().err == ""


def test_toggle_read_fresh_on_every_call(tmp_path, monkeypatch):
    projects = _session_with(tmp_path, f"pushed with {_GHP}")
    path = tmp_path / "cfg" / "config.json"
    path.parent.mkdir()
    monkeypatch.setenv(activity_strip.CONFIG_PATH_ENV, str(path))

    # missing -> OFF
    assert _GHP in activity_strip.compute_recent_text(projects)
    # flipped on -> ON on the very next call, no reload
    path.write_text(json.dumps({"redact_recent_text": True}), encoding="utf-8")
    assert _GHP not in activity_strip.compute_recent_text(projects)
    # flipped off -> OFF again
    path.write_text(json.dumps({"redact_recent_text": False}), encoding="utf-8")
    assert _GHP in activity_strip.compute_recent_text(projects)
    # removed -> back to the default OFF
    path.unlink()
    assert _GHP in activity_strip.compute_recent_text(projects)


def test_run_end_to_end_writes_unredacted_file_by_default(tmp_path):
    projects = _session_with(tmp_path, "working on it", f"pushed with {_GHP}")
    shared_dir = tmp_path / "shared"
    shared_dir.mkdir()
    args = activity_strip.build_arg_parser().parse_args(
        ["--persona", "agent_b", "--shared-dir", str(shared_dir), "--projects-dir", str(projects)]
    )
    activity_strip.run(args)
    written = (shared_dir / "agent_b.recent_text").read_text(encoding="utf-8")
    assert written == f"22:30: working on it\n22:30: pushed with {_GHP}"


def test_main_never_raises_with_corrupt_config(tmp_path, monkeypatch):
    _config(tmp_path, "{broken", monkeypatch)
    projects = _session_with(tmp_path, "pw hunter2")
    shared_dir = tmp_path / "shared"
    shared_dir.mkdir()
    rc = activity_strip.main(
        ["--persona", "agent_b", "--shared-dir", str(shared_dir), "--projects-dir", str(projects)]
    )
    assert rc == 0
    assert (shared_dir / "agent_b.recent_text").read_text(encoding="utf-8") == "22:30: pw [redacted]"


# --- T-5816: bounded regular-file-only config read + warning rate limit ---


def _run_bounded(path, timeout=5.0):
    """Run redaction_enabled(path) in a thread so a hang fails the test
    instead of wedging the suite."""
    box = {}
    t = threading.Thread(target=lambda: box.setdefault("r", activity_strip.redaction_enabled(path)), daemon=True)
    t.start()
    t.join(timeout)
    assert not t.is_alive(), "redaction_enabled hung"
    return box["r"]


@pytest.mark.skipif(not hasattr(os, "mkfifo"), reason="no mkfifo")
def test_toggle_fifo_fails_closed_without_hanging(tmp_path, capsys):
    fifo = tmp_path / "fifo.json"
    os.mkfifo(fifo)
    assert _run_bounded(fifo) is True
    err = capsys.readouterr().err
    assert "fail closed" in err
    assert "not-a-regular-file" in err


@pytest.mark.skipif(not os.path.exists("/dev/zero"), reason="no /dev/zero")
def test_toggle_char_device_fails_closed(capsys):
    assert _run_bounded(Path("/dev/zero")) is True
    err = capsys.readouterr().err
    assert "fail closed" in err
    assert "not-a-regular-file" in err


def test_toggle_oversize_config_fails_closed(tmp_path, capsys):
    path = tmp_path / "big.json"
    body = json.dumps({"redact_recent_text": False})
    path.write_text(body + " " * (activity_strip.MAX_CONFIG_BYTES + 1 - len(body)), encoding="utf-8")
    assert path.stat().st_size == activity_strip.MAX_CONFIG_BYTES + 1
    assert activity_strip.redaction_enabled(path) is True
    assert "fail closed" in capsys.readouterr().err


def test_toggle_exactly_max_bytes_is_accepted(tmp_path, capsys):
    path = tmp_path / "exact.json"
    body = json.dumps({"redact_recent_text": True})
    path.write_text(body + " " * (activity_strip.MAX_CONFIG_BYTES - len(body)), encoding="utf-8")
    assert path.stat().st_size == activity_strip.MAX_CONFIG_BYTES
    assert activity_strip.redaction_enabled(path) is True
    assert capsys.readouterr().err == ""
    off = tmp_path / "exact-off.json"
    body = json.dumps({"redact_recent_text": False})
    off.write_text(body + " " * (activity_strip.MAX_CONFIG_BYTES - len(body)), encoding="utf-8")
    assert activity_strip.redaction_enabled(off) is False


def test_toggle_warning_rate_limited_per_path_reason_mtime(tmp_path, capsys):
    path = tmp_path / "bad.json"
    path.write_text("{not json", encoding="utf-8")
    for _ in range(3):
        assert activity_strip.redaction_enabled(path) is True
    assert len(capsys.readouterr().err.strip().splitlines()) == 1
    st = path.stat()
    os.utime(path, ns=(st.st_atime_ns, st.st_mtime_ns + 5_000_000_000))
    assert activity_strip.redaction_enabled(path) is True
    assert len(capsys.readouterr().err.strip().splitlines()) == 1
    assert activity_strip.redaction_enabled(path) is True
    assert capsys.readouterr().err == ""


def test_toggle_dangling_symlink_fails_closed_with_one_warning(tmp_path, capsys):
    link = tmp_path / "dangling.json"
    os.symlink(tmp_path / "nowhere.json", link)
    assert os.path.lexists(link) and not os.path.exists(link)
    assert activity_strip.redaction_enabled(link) is True
    assert activity_strip.redaction_enabled(link) is True
    err = capsys.readouterr().err
    assert len(err.strip().splitlines()) == 1
    assert "fail closed" in err


def test_toggle_truly_missing_path_is_off_and_silent(tmp_path, capsys):
    assert activity_strip.redaction_enabled(tmp_path / "absent.json") is False
    assert capsys.readouterr().err == ""
