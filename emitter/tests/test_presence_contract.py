"""Contract test: this is the load-bearing invariant per the dispatch brief.

A break here means carthing/apps/presence's parsePresence() would silently
drop the frame (see src/presence.ts: unknown state -> None, and no error
surfaced to the emitter side either), so the emitter would look "up" while
actually publishing nothing the app can render.
"""

import pytest

from emitter import contract


def test_build_frame_known_state_round_trips():
    frame = contract.build_frame("working", label="agent_a", detail=None, source="agent_a")
    assert frame == {
        "state": "working",
        "label": "agent_a",
        "detail": None,
        "source": "agent_a",
        "recent_text": None,
    }


def test_build_frame_accepts_recent_text():
    frame = contract.build_frame("working", source="agent_a", recent_text="line one\nline two")
    assert frame["recent_text"] == "line one\nline two"
    contract.validate_frame(frame)


def test_validate_frame_accepts_recent_text_none():
    contract.validate_frame({"state": "idle", "recent_text": None})


@pytest.mark.parametrize("state", list(contract.STATES))
def test_build_frame_accepts_every_contract_state(state):
    frame = contract.build_frame(state)
    contract.validate_frame(frame)


def test_build_frame_rejects_unknown_state():
    with pytest.raises(contract.ContractError):
        contract.build_frame("bogus")


def test_validate_frame_rejects_missing_state():
    with pytest.raises(contract.ContractError):
        contract.validate_frame({"label": "agent_a"})


def test_validate_frame_rejects_unknown_state_value():
    with pytest.raises(contract.ContractError):
        contract.validate_frame({"state": "bogus"})


def test_validate_frame_rejects_unknown_top_level_key():
    with pytest.raises(contract.ContractError):
        contract.validate_frame({"state": "idle", "extra": "nope"})


@pytest.mark.parametrize("field", ["label", "detail", "source", "recent_text"])
def test_validate_frame_rejects_non_string_optional_field(field):
    frame = {"state": "idle", field: 123}
    with pytest.raises(contract.ContractError):
        contract.validate_frame(frame)


def test_validate_frame_accepts_all_optional_fields_absent():
    contract.validate_frame({"state": "idle"})


def test_validate_frame_accepts_none_for_optional_fields():
    contract.validate_frame(
        {"state": "idle", "label": None, "detail": None, "source": None, "recent_text": None}
    )
