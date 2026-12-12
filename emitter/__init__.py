"""SSEED presence emitter (Stage 1 + Stage 2).

A small standalone Python WebSocket server that publishes presence-contract
JSON frames for a registered set of personas -- agent_a's real transcript-mtime
signal, plus the peer personas' real cross-account signal (a shared,
group-writable mtime-file directory each persona's Stop hook touches; see
emitter/hooks/README.md) -- so device-side surfaces (starting with the
Car Thing app under carthing/apps/presence) can render real state instead
of demo mode.

Contract this serves: notes/2026-09-13-carthing-presence-intent.md, section
"The presence contract (v0)". This package does not import anything from
sseed-config -- it is sseed-presence-standalone by design, so the emitter
never depends on sseed-config being checked out or importable at runtime.

Run it with:

    python3 -m venv emitter/.venv
    emitter/.venv/bin/pip install -r emitter/requirements.txt
    emitter/.venv/bin/python3 -m emitter

Configure the listen port with the SSEED_EMITTER_PORT environment variable
(default 8787, matching the carthing dev-feed default).
"""
