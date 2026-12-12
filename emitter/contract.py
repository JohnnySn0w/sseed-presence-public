"""Presence-contract v0 frame builder and validator.

Single canonical definition of what a valid presence frame looks like,
shared by the emitter's own frame-emitting code (emitter.py) and by the
contract test (tests/test_presence_contract.py), so the two cannot silently
drift apart. Authoritative field semantics:
notes/2026-09-13-carthing-presence-intent.md, "The presence contract (v0)".

The six states are deliberately few (see the intent doc); v0 only ever
builds three of them (idle, working, thinking) -- see state_source.py -- but
this module validates against the full six-state contract so it stays
correct if a later phase starts emitting the rest.

Stage 3 (T-3670) widens the optional fields with `recent_text` -- a
persona's last-N-lines activity strip, redacted before it ever reaches
this module only when the opt-in redaction toggle is on (default OFF; see
activity_strip.py). This is a pure additive
widening per the intent doc's own versioning policy ("unknown fields are
ignored, so fields can be added freely"): older clients ignore the new
key, older emitters simply never send it, and `parsePresence` on the
client side already treats an absent optional field as None/null.
"""

from __future__ import annotations

STATES: tuple[str, ...] = ("idle", "working", "thinking", "attention", "away", "error")

ALLOWED_KEYS: frozenset[str] = frozenset({"state", "label", "detail", "source", "recent_text"})


class ContractError(ValueError):
    """Raised when a presence frame does not satisfy the v0 contract."""


def build_frame(
    state: str,
    label: str | None = None,
    detail: str | None = None,
    source: str | None = None,
    recent_text: str | None = None,
) -> dict[str, str | None]:
    """Build a presence frame dict and validate it before returning.

    Raises ContractError if `state` is not one of the six contract states.
    """
    frame = {
        "state": state,
        "label": label,
        "detail": detail,
        "source": source,
        "recent_text": recent_text,
    }
    validate_frame(frame)
    return frame


def validate_frame(frame: dict) -> None:
    """Raise ContractError if `frame` does not satisfy the v0 contract.

    Checks: `state` is present and one of STATES; every other present key is
    one of the optional string fields (label, detail, source) and, if
    present, is a str; no keys outside ALLOWED_KEYS are present.
    """
    unknown_keys = set(frame) - ALLOWED_KEYS
    if unknown_keys:
        raise ContractError(f"unknown top-level key(s): {sorted(unknown_keys)}")

    if "state" not in frame:
        raise ContractError("missing required key 'state'")
    if frame["state"] not in STATES:
        raise ContractError(f"'{frame['state']}' is not a contract state: {STATES}")

    for field in ("label", "detail", "source", "recent_text"):
        if field in frame and frame[field] is not None and not isinstance(frame[field], str):
            raise ContractError(f"'{field}' must be a str or None, got {type(frame[field])!r}")
