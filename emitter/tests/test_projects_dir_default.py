"""The default projects dir is derived from the running user's home at import
time (same slug scheme as Claude Code: the home path with '/' -> '-'), and an
explicit SSEED_PROJECTS_DIR override wins."""
import importlib
from pathlib import Path

import pytest

from emitter import state_source


@pytest.fixture
def reload_state_source(monkeypatch):
    def _reload(home, override=None):
        monkeypatch.setenv("HOME", str(home))
        if override is None:
            monkeypatch.delenv("SSEED_PROJECTS_DIR", raising=False)
        else:
            monkeypatch.setenv("SSEED_PROJECTS_DIR", str(override))
        return importlib.reload(state_source)
    yield _reload
    monkeypatch.undo()
    importlib.reload(state_source)


def test_default_slug_is_derived_from_home(tmp_path, reload_state_source):
    home = tmp_path / "fake" / "home"
    home.mkdir(parents=True)
    mod = reload_state_source(home)
    slug = str(home).replace("/", "-")
    assert slug.startswith("-")
    assert mod.DEFAULT_PROJECTS_DIR == home / ".claude" / "projects" / slug


def test_explicit_override_wins(tmp_path, reload_state_source):
    home = tmp_path / "h"
    home.mkdir()
    override = tmp_path / "elsewhere"
    mod = reload_state_source(home, override)
    assert mod.DEFAULT_PROJECTS_DIR == Path(override)
