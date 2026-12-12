"""Stage 3: per-persona activity strip -- last-N-lines of a seat's own
assistant-message text, with privacy redaction available as an opt-in,
fleet-wide toggle (default OFF: transparency by default, T-3670 / the operator
).

Standalone by construction (stdlib only, zero relative imports) so this
exact file can be deployed byte-identical to
/var/lib/sseed/shared/presence-hooks/activity_strip.py (see
emitter/hooks/README.md) and invoked as a subprocess by
presence-stop-hook.sh under a peer persona's own unix account -- the same
constraint emitter/__init__.py already states for the whole package
(never depends on sseed-config being importable), narrowed further
here to "never depends on the emitter package being importable either",
since the deployed copy runs outside any package context.

Pipeline (compute_recent_text): extract the trailing assistant "text"
content blocks from the persona's own newest transcript (NOT
"thinking" -- internal reasoning not customarily shown -- and NOT
tool_use/tool_result, which is where sudo-password echoes, pasted
tokens, and mailbox JSON dumps actually live; excluding those
structurally applies whether or not redaction is on) -> redact the
enumerated secret/leak shapes below, ONLY when the redaction toggle is
on -> cap total length (always; a payload bound, not a privacy control)
-> return a single newline-joined string, or None if nothing to show.

Redaction toggle: one switch for the whole fleet, read fresh on every
call (the Stop hook is a per-turn process, so flipping it takes effect on
the next turn with no redeploy). Source is a group-readable JSON file,
default /var/lib/sseed/shared/presence/config.json, path overridable via
the SSEED_PRESENCE_CONFIG env var. Key "redact_recent_text":
  - file missing                         -> OFF (the default)
  - true                                 -> ON (full filter below)
  - false, or key absent                 -> OFF
  - unreadable / not JSON / not an object
    / non-boolean value                  -> ON (fail closed: a present
    file signals operator intent), plus one warning line on stderr.
Never raises.

Privacy filter: adapted from, and cites as precedent,
sseed-config/tools/chronicle.py's `_CRED_PATTERNS` /
`scrub_credentials` (T-1683 -- same problem shape: a persistence sink
must never carry plaintext credentials forward). Deliberately NOT
imported (this package stays sseed-config-independent); the pattern
shapes are re-derived here instead.

Load-bearing invariant (T-3670): when the toggle is on, this filter runs
BEFORE the shared-state-dir write, never at display time. The emitter's
read path (state_source.py) trusts whatever is already in a persona's
`.recent_text` file -- it does not re-filter on read. So with the toggle
off, the file (and the display) carries the unredacted text.
"""

from __future__ import annotations

import argparse
import json
import logging
import os
import re
import stat
import sys
from pathlib import Path

logger = logging.getLogger(__name__)

# how far back (bytes) to read from the end of a transcript file before
# giving up -- bounded so a Stop hook never pays the cost of parsing a
# multi-megabyte session transcript (observed up to ~18MB on this seat)
# on every single turn. Generous enough that the last few turns' visible
# text almost always falls within this window even with large interleaved
# thinking/tool_use content pushing the recent text blocks further back
# in raw bytes.
TAIL_READ_BYTES = 200_000

# how many trailing non-blank lines of assistant "text" content to keep.
# Upper end of the ticket's "5-8 lines" ask -- the client clips its own
# rendering budget down from here (see carthing/apps/presence/src/App.tsx).
DEFAULT_MAX_LINES = 8

# total-character cap on the final joined string, applied after
# (optional) redaction and regardless of the redaction toggle -- a bound
# on wire-payload size independent of line count (a single very long
# "line" -- one long unwrapped paragraph -- must not blow the payload past
# what's reasonable for an ambient status strip).
#
# the operator's on-device measurement iterated 2026-09-14 across three
# tuning rounds ( -> 660 -> 600 -> 540). The
# Car Thing renders ~60 monospace chars per line at the ~20px text-title
# size; 540 = 60 * 9 = the count that shows the whole message inside the
# DetailView visible area with no bottom truncation. Cheaper to trim at
# the write side (where we know it's happening + append "…") than to
# hide it at render.
MAX_TOTAL_CHARS = 540

_TRUNCATION_MARKER = "…"  # "..." -- appended when MAX_TOTAL_CHARS cuts the text

_REDACTED = "[redacted]"

# fleet-wide redaction toggle (see module docstring). The env var name
# follows presence-stop-hook.sh's SSEED_PRESENCE_* override naming.
DEFAULT_CONFIG_PATH = Path("/var/lib/sseed/shared/presence/config.json")
CONFIG_PATH_ENV = "SSEED_PRESENCE_CONFIG"
REDACT_KEY = "redact_recent_text"


def config_path() -> Path:
    """The toggle file's path: $SSEED_PRESENCE_CONFIG if set and
    non-empty, else DEFAULT_CONFIG_PATH."""
    override = os.environ.get(CONFIG_PATH_ENV)
    return Path(override) if override else DEFAULT_CONFIG_PATH


def _warn(msg: str) -> None:
    try:
        print(f"activity_strip: {msg}", file=sys.stderr)
    except Exception:
        pass


# Each distinct (path, reason, config mtime_ns) warning is emitted at most
# once per process: the toggle is re-read on every strip compute, so a
# persistently bad config would otherwise spam stderr every cycle. A
# changed mtime (operator touched/fixed the file) re-arms the warning.
_warned: set[tuple[str, str, int | None]] = set()


def _reset_warned() -> None:
    """Clear the warning rate-limit memory (test helper)."""
    _warned.clear()


def _warn_once(path: Path, reason: str, msg: str) -> None:
    try:
        mtime: int | None = os.stat(path).st_mtime_ns
    except OSError:
        mtime = None
    key = (str(path), reason, mtime)
    if key in _warned:
        return
    _warned.add(key)
    _warn(msg)


# Upper bound on the toggle file; the real file is a few dozen bytes.
MAX_CONFIG_BYTES = 64 * 1024


class _ConfigReadError(Exception):
    """Present-but-unusable config; carries a short reason tag."""

    def __init__(self, reason: str):
        super().__init__(reason)
        self.reason = reason


def _read_config_bounded(path: Path) -> str:
    """Return the config text. Raises FileNotFoundError only when the path
    does not exist at all (not even as a dangling symlink); _ConfigReadError
    for a non-regular file or an over-cap file; OSError/ValueError for
    other read/decode failures. O_NONBLOCK keeps a FIFO open from blocking;
    fstat on the opened fd (no stat/open race) rejects non-regular files
    before any read."""
    try:
        fd = os.open(path, os.O_RDONLY | os.O_NONBLOCK | os.O_CLOEXEC)
    except FileNotFoundError:
        if os.path.lexists(path):  # dangling symlink: present but unreadable
            raise _ConfigReadError("dangling-symlink") from None
        raise
    try:
        if not stat.S_ISREG(os.fstat(fd).st_mode):
            raise _ConfigReadError("not-a-regular-file")
        chunks: list[bytes] = []
        remaining = MAX_CONFIG_BYTES + 1
        while remaining > 0:
            chunk = os.read(fd, remaining)
            if not chunk:
                break
            chunks.append(chunk)
            remaining -= len(chunk)
        data = b"".join(chunks)
    finally:
        os.close(fd)
    if len(data) > MAX_CONFIG_BYTES:
        raise _ConfigReadError("too-large")
    return data.decode("utf-8")


def redaction_enabled(path: Path | None = None) -> bool:
    """Read the redaction toggle fresh. A path that does not exist at all
    -> False (default OFF, silent). `"redact_recent_text": true` -> True;
    false or key absent -> False. A present config that can't be used ->
    True (fail closed) with a warning, emitted at most once per distinct
    (path, reason, mtime) per process. "Present but unusable" covers: a
    dangling symlink (lexists but not exists), a non-regular file (FIFO,
    device, directory), a file over MAX_CONFIG_BYTES (64 KiB), a read or
    non-UTF-8 failure, invalid JSON, a non-object, or a non-boolean
    value. The read is bounded structurally: open with O_NONBLOCK, fstat
    the fd and require a regular file, read at most MAX_CONFIG_BYTES + 1.
    Never raises."""
    if path is None:
        path = config_path()
    try:
        raw = _read_config_bounded(path)
    except FileNotFoundError:
        return False
    except _ConfigReadError as exc:
        _warn_once(path, exc.reason, f"redaction config {path} unusable ({exc.reason}); redacting (fail closed)")
        return True
    except (OSError, ValueError) as exc:
        # ValueError covers UnicodeDecodeError on a non-UTF-8 file
        _warn_once(path, exc.__class__.__name__, f"redaction config {path} unreadable ({exc.__class__.__name__}); redacting (fail closed)")
        return True
    try:
        data = json.loads(raw)
    except (ValueError, RecursionError):  # RecursionError: pathologically nested JSON
        _warn_once(path, "bad-json", f"redaction config {path} is not valid JSON; redacting (fail closed)")
        return True
    if not isinstance(data, dict):
        _warn_once(path, "not-object", f"redaction config {path} is not a JSON object; redacting (fail closed)")
        return True
    if REDACT_KEY not in data:
        return False
    value = data[REDACT_KEY]
    if isinstance(value, bool):
        return value
    _warn_once(path, "not-bool", f"redaction config {path}: {REDACT_KEY!r} is not a boolean; redacting (fail closed)")
    return True


def newest_transcript_path(projects_dir: Path) -> Path | None:
    """Return the newest-mtime top-level *.jsonl file directly under
    `projects_dir`, or None if the directory doesn't exist, isn't
    readable, or has no matching files. Mirrors
    state_source.newest_transcript_mtime's scan shape (top-level only,
    not <session>/subagents/) but returns the path itself since this
    module needs the file's CONTENT, not just its mtime.
    """
    try:
        candidates = list(projects_dir.glob("*.jsonl"))
    except OSError:
        return None
    if not candidates:
        return None
    return max(candidates, key=lambda p: p.stat().st_mtime)


def _read_tail(path: Path, tail_bytes: int = TAIL_READ_BYTES) -> str:
    """Read the trailing `tail_bytes` of `path`, dropping a possibly-partial
    first line unless the read covers the whole file. Never raises --
    returns "" on any OSError (fail-open, matches the rest of this
    codebase's philosophy: a signal that can't be read says nothing,
    not an error).
    """
    try:
        size = path.stat().st_size
        with path.open("rb") as fh:
            if size > tail_bytes:
                fh.seek(size - tail_bytes)
                chunk = fh.read()
                # drop the partial first line -- we started mid-file
                _partial, _sep, rest = chunk.partition(b"\n")
                chunk = rest
            else:
                chunk = fh.read()
    except OSError:
        return ""
    return chunk.decode("utf-8", errors="replace")


_LOCAL_TZ = None


def _operator_local_hhmm(iso_ts: str | None) -> str:
    """Convert a jsonl ISO8601 UTC timestamp to the operator's local HH:MM
    (24h). Falls back to "--:--" for any missing/malformed timestamp so a bad
    entry can't blank the whole line prefix. The zone comes from SSEED_LOCAL_TZ (default UTC;
    jsonl timestamps are UTC).
    """
    global _LOCAL_TZ
    if not isinstance(iso_ts, str) or not iso_ts:
        return "--:--"
    try:
        from datetime import datetime
        from zoneinfo import ZoneInfo
        if _LOCAL_TZ is None:
            _LOCAL_TZ = ZoneInfo(os.environ.get("SSEED_LOCAL_TZ", "UTC"))
        # Python 3.11+ fromisoformat handles trailing Z; earlier needs +00:00.
        s = iso_ts.replace("Z", "+00:00")
        dt = datetime.fromisoformat(s)
        return dt.astimezone(_LOCAL_TZ).strftime("%H:%M")
    except (ValueError, ImportError, KeyError, TypeError):
        return "--:--"


def extract_recent_assistant_lines(
    projects_dir: Path, max_lines: int = DEFAULT_MAX_LINES
) -> list[str]:
    """Trailing `max_lines` non-blank lines of assistant "text" content
    block text, in chronological order, from the newest transcript under
    `projects_dir`. Each returned line carries an "HH:MM: " prefix derived
    from the entry's `timestamp` field, converted to the operator's local
    time (the display consumer's timezone) — the display distinguishes new
    lines from wrapped continuation AND names when each line was written,
    per the operator. All lines from the same assistant turn share the
    same timestamp (correct: one turn = one entry = one wall-clock moment).

    Only `type: "assistant"` entries' `message.content[]` blocks with
    `type: "text"` are considered -- "thinking" and "tool_use" blocks (and
    tool_result content, which lives on `user`-typed entries) are
    structurally excluded, before any privacy filtering runs.

    Fails open to [] when there's no transcript, the file can't be read,
    or no text blocks are found in the read window -- never raises.
    """
    path = newest_transcript_path(projects_dir)
    if path is None:
        return []
    raw = _read_tail(path)
    if not raw:
        return []

    lines: list[str] = []
    for line in raw.splitlines():
        line = line.strip()
        if not line:
            continue
        try:
            entry = json.loads(line)
        except (json.JSONDecodeError, ValueError):
            # expected for the dropped/partial leading line, and for any
            # non-JSON noise -- skip, don't fail the whole extraction
            continue
        if not isinstance(entry, dict) or entry.get("type") != "assistant":
            continue
        hhmm = _operator_local_hhmm(entry.get("timestamp"))
        message = entry.get("message")
        if not isinstance(message, dict):
            continue
        content = message.get("content")
        if not isinstance(content, list):
            continue
        for block in content:
            if not isinstance(block, dict) or block.get("type") != "text":
                continue
            text = block.get("text")
            if not isinstance(text, str):
                continue
            for text_line in text.split("\n"):
                text_line = text_line.strip()
                if text_line:
                    lines.append(f"{hhmm}: {text_line}")

    return lines[-max_lines:] if max_lines > 0 else []


# ---------------------------------------------------------------- privacy filter
#
# Runs only when the redaction toggle is on (redaction_enabled above).
# Adapted from sseed-config/tools/chronicle.py's _CRED_PATTERNS (T-1683)
# -- same problem shape, re-derived here rather than imported so this
# package stays sseed-config-independent (see module docstring).
#
# Two categories: INLINE patterns redact only the matched span, keeping
# the rest of the line's prose readable. FULL_LINE patterns blank the
# entire line -- used where the mere presence of the pattern on a line
# makes the whole line unsuitable for a physical display (a PEM key
# marker, a mention of the bare-line sudo-password file, a raw JSON
# mailbox-payload dump), not just a substring within it.
#
# Deliberately NOT included: a blind high-entropy/long-opaque-string
# catch-all. This assistant's own prose is full of legitimate long
# opaque strings (commit SHAs, UUIDs, ticket IDs) -- a blind catch-all
# would redact the display into uselessness. Aggressive on enumerated
# shapes, not blind entropy scanning.

_SECRET = r"['\"]?([^'\"\s|]+)['\"]?"

_INLINE_PATTERNS: list[tuple[re.Pattern, str]] = [
    # sshpass -p SECRET  /  sshpass -p'SECRET'  /  sshpass --password=SECRET
    (re.compile(r"(sshpass\s+(?:-p\s*|--password[= ]))" + _SECRET), r"\1" + _REDACTED),
    # echo SECRET | sudo -S
    (re.compile(r"(echo\s+)(\S+)(\s*\|\s*sudo\s+-S)"), r"\1" + _REDACTED + r"\3"),
    # key=value / key: value for secret-ish keys (bare or quoted)
    (
        re.compile(
            r"(?i)(\b\w*(?:password|passwd|pwd|secret|token|api[_-]?key|"
            r"access[_-]?key|auth[_-]?token|client[_-]?secret|_pw|_pass)\w*|pw|pass)"
            r"(\s*[=:]\s*)" + _SECRET
        ),
        r"\1\2" + _REDACTED,
    ),
    # bare `pw <secret>` / `pass <secret>` (space-separated; short stems only)
    (re.compile(r"(?i)\b(pw|pass)(\s+)" + _SECRET), r"\1\2" + _REDACTED),
    # Authorization: Bearer/Basic <token>
    (re.compile(r"(?i)(authorization:\s*(?:bearer|basic)\s+)(\S+)"), r"\1" + _REDACTED),
    # bare `Bearer <token>` without the Authorization: header prefix --
    # broader than chronicle.py's header-anchored form, since assistant
    # prose is less structured than a pane log
    (re.compile(r"(?i)\bBearer\s+[A-Za-z0-9\-_.=]{8,}"), "Bearer " + _REDACTED),
    # known SaaS/provider token prefixes anywhere in the text
    (re.compile(r"\bghp_[A-Za-z0-9]{20,}"), _REDACTED),
    (re.compile(r"\bgithub_pat_[A-Za-z0-9_]{20,}"), _REDACTED),
    (re.compile(r"\btskey-[A-Za-z0-9-]{10,}"), _REDACTED),
    (re.compile(r"\bxoxb-[A-Za-z0-9-]{10,}"), _REDACTED),
    (re.compile(r"\bsk-(?:ant-)?[A-Za-z0-9_-]{12,}"), _REDACTED),
]

# secret-ish keyword set shared by the prose-linking-verb pattern below --
# looser than the INLINE key[=:]value keyword group (allows a bare space in
# the compound forms, e.g. "api key") since free-form prose doesn't glue
# words with `_`/`-` the way an env-var name does.
_PROSE_SECRET_KEYWORD = (
    r"(?:password|passwd|pwd|secret|token|api[ _-]?key|access[ _-]?key|"
    r"auth[ _-]?token|client[ _-]?secret|pw|pass)"
)

_FULL_LINE_PATTERNS: list[re.Pattern] = [
    # PEM private key markers (BEGIN/END lines, and any line naming them)
    re.compile(r"PRIVATE KEY"),
    # the sudo-password file is a BARE line with no keyword prefix (see
    # reference_sudo_password_location.md) -- there's no secret-adjacent
    # keyword to regex on, so the file's own name is the trigger
    re.compile(r"(?i)root\.env"),
    # heuristic for a pasted mailbox.py-shaped tool-result dump
    # ({sender, subject, payload, severity, ...}) -- not a "classic"
    # secret, but a real leak vector per the ticket; a false positive
    # here just redacts an operational message (cheap)
    re.compile(r'(?i)"payload"'),
    # T-3670 REBOUND: a secret-ish keyword narrated with a linking verb
    # ("is", "was", "equals", the "'s" contraction) instead of
    # `key=value`/`key:` punctuation -- ordinary phrasing for free-form
    # assistant prose, and untouched by the INLINE key[=:]value pattern
    # below, which requires the punctuation directly. Full-line (not
    # span) redaction: unlike `key=value`, prose has no clean bound on
    # "the value" -- a narrower span match risks leaving the secret
    # exposed later in the same line's trailing narration (e.g. "the
    # password is [redacted], I used hunter2 to unlock").
    re.compile(
        r"(?i)\b" + _PROSE_SECRET_KEYWORD + r"(?:'s|\s+(?:is|was|are|were|equals))\s*:?\s*\S"
    ),
    # T-3672: keyword-anywhere full-line redact -- the residual reviewer
    # flagged on T-3670: a secret-ish keyword and its value separated by
    # filler prose words ("the password for the box, hunter2, worked
    # fine"), where neither the linking-verb form above nor the INLINE
    # key[=:]value form below reaches. Enumerated keyword set narrower
    # than _PROSE_SECRET_KEYWORD to bound false positives on architectural
    # prose -- per the ticket's ratified tradeoff, blanking a line about
    # "password rotation policy" is asymmetrically better than a
    # physical-display leak of a real credential.
    #
    # Boundary uses non-letter lookarounds (not \b) on purpose: \b treats
    # "_" as a word character, so \bpassword\b would MISS "MY_PASSWORD=..."
    # -- the exact identifier-embedded shape that carries real credentials
    # in env-var lines. Non-letter lookarounds catch both prose-boundary
    # and identifier-boundary uses; the "not-letter" side keeps
    # "passwordless" / "prepassword" from matching.
    re.compile(
        r"(?i)(?<![A-Za-z])(?:password|passwd|secret|token|api[ _-]?key|bearer)(?![A-Za-z])"
    ),
]


def redact_line(line: str) -> str:
    """Apply the full-line patterns first (any match blanks the whole
    line), then the inline patterns (redact only the matched span)."""
    for pattern in _FULL_LINE_PATTERNS:
        if pattern.search(line):
            return _REDACTED
    for pattern, repl in _INLINE_PATTERNS:
        line = pattern.sub(repl, line)
    return line


def redact_lines(lines: list[str]) -> list[str]:
    return [redact_line(line) for line in lines]


def cap_length(text: str, max_chars: int = MAX_TOTAL_CHARS) -> str:
    """Truncate `text` to `max_chars`, appending a truncation marker when
    cut. Applied after (optional) redaction and joining, whether or not
    redaction is on -- bounds wire-payload size independent of line
    count."""
    if len(text) <= max_chars:
        return text
    return text[: max_chars - len(_TRUNCATION_MARKER)] + _TRUNCATION_MARKER


def compute_recent_text(
    projects_dir: Path, max_lines: int = DEFAULT_MAX_LINES
) -> str | None:
    """The full pipeline: extract -> redact (only if the toggle is on,
    read fresh per call) -> join -> cap. Returns None
    when there's nothing to show (no transcript, no text blocks found) so
    callers can distinguish "no activity text" from an empty string worth
    persisting. Used both by the CLI (peer personas, writes to a file) and
    by state_source.recent_text_for_agent_a (in-process, no file write) --
    single pipeline, two callers, so the filter can never drift between
    the two paths.
    """
    lines = extract_recent_assistant_lines(projects_dir, max_lines)
    if not lines:
        return None
    if redaction_enabled():
        lines = redact_lines(lines)
    # The per-line "HH:MM: " prefix (the operator's local time) is baked
    # in by extract_recent_assistant_lines at read time per the operator,
    # so the DetailView readout both distinguishes new lines from wrapped
    # continuation AND names when each line was written. Prior shape was a
    # constant "$: " prefix marker applied here (arrow → $: → colon+arrow →
    # $:); superseded by the timestamp form.
    # Marker stays in the DATA (not client-side CSS) so every
    # consumer sees the same shape.
    joined = "\n".join(lines)
    if not joined.strip():
        return None
    return cap_length(joined)


# --------------------------------------------------------------------- write path


def write_recent_text(shared_dir: Path, persona: str, text: str | None) -> None:
    """Write `text` to `<shared_dir>/<persona>.recent_text` atomically
    (write to a temp file in the same directory, then os.replace) so the
    emitter's poll loop -- which reads this file independently of the
    write cadence -- never observes a half-written value. Writes an empty
    file when `text` is None (a legitimate "no visible text this turn"
    state, not an error); state_source.py's read side treats an empty
    file the same as a missing field.
    """
    dest = shared_dir / f"{persona}.recent_text"
    tmp = shared_dir / f".{persona}.recent_text.tmp"
    tmp.write_text(text or "", encoding="utf-8")
    os.replace(tmp, dest)


# ------------------------------------------------------------------------- CLI


def default_projects_dir() -> Path:
    """The current process's own transcript directory -- derived from
    Path.home() rather than hardcoding a slug (that constant, in
    state_source.DEFAULT_PROJECTS_DIR, is agent_a-specific: agent_a's
    orchestrator sessions always run from the seat's home directory). This CLI
    runs under WHICHEVER persona's account invoked it (via the Stop hook,
    same $(whoami)-is-the-identity-signal shape as
    presence-stop-hook.sh's resolve_persona()), so the slug must be
    derived from that account's own home directory, not assumed."""
    home = Path.home()
    slug = "-" + "-".join(home.parts[1:])
    return home / ".claude" / "projects" / slug


def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description=(
            "Compute and write one persona's recent-activity text "
            "(redacted only when the fleet redaction toggle is on)."
        )
    )
    parser.add_argument("--persona", required=True)
    parser.add_argument(
        "--shared-dir",
        default=os.environ.get("SSEED_SHARED_STATE_DIR", "/var/lib/sseed/shared/presence"),
    )
    parser.add_argument("--projects-dir", default=None, help="override for testing")
    parser.add_argument("--max-lines", type=int, default=DEFAULT_MAX_LINES)
    return parser


def run(args: argparse.Namespace) -> None:
    projects_dir = Path(args.projects_dir) if args.projects_dir else default_projects_dir()
    shared_dir = Path(args.shared_dir)
    text = compute_recent_text(projects_dir, args.max_lines)
    write_recent_text(shared_dir, args.persona, text)


def main(argv: list[str] | None = None) -> int:
    """Entrypoint. Never raises -- a Stop-hook-invoked script must not
    break the hook chain, same fail-safe contract as
    presence-stop-hook.sh itself."""
    args = build_arg_parser().parse_args(argv)
    try:
        run(args)
    except Exception:
        logger.warning("activity_strip: failed for persona=%s", getattr(args, "persona", "?"), exc_info=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
