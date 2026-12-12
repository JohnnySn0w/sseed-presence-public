"""Shared test isolation for the emitter suite.

Every test runs with SSEED_PRESENCE_CONFIG pointed at a path inside its
own tmp_path that does not exist, so no test ever reads the live fleet
toggle at /var/lib/sseed/shared/presence/config.json (T-3670). The default
is therefore redaction OFF; tests that need it ON use the
`redaction_on` fixture or write their own config file.
"""

import json

import pytest

from emitter import activity_strip


@pytest.fixture(autouse=True)
def _isolated_presence_config(tmp_path, monkeypatch):
    path = tmp_path / "presence-config-isolated" / "config.json"
    monkeypatch.setenv(activity_strip.CONFIG_PATH_ENV, str(path))
    return path


@pytest.fixture(autouse=True)
def _reset_warning_rate_limit():
    activity_strip._reset_warned()
    yield
    activity_strip._reset_warned()


@pytest.fixture
def redaction_on(_isolated_presence_config):
    path = _isolated_presence_config
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps({activity_strip.REDACT_KEY: True}), encoding="utf-8")
    return path
