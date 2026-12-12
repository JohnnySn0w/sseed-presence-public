# tools/mote: Mote nightly capture receiver

The Mote records to SD (`S#####.RAW`, 16 kHz stereo s16le, no header).
At night, on USB power, it uploads closed files to `mote_receiver.py` and
deletes each one from SD only after the receiver confirms a sha256-verified
copy. The protocol and landing layout are in the receiver's docstring.

**Deployment.** `mote_receiver.py` is a stdlib-only resumable file drop for a
trusted private network. Run it as an unprivileged service user with a storage
root of your choosing (`--root`), a device token file (`--tokens`, one
`<device> <token>` pair per line, readable only by the service user) and a
port (`--port`). The example units in `systemd/` use placeholder paths; adapt
them to your host.

**Retention** (`mote_retention.py`, `mote-retention.timer`): raw nights older
than a configurable age are deleted only once a downstream consumer has written
an acknowledgement listing every manifest sha256; an unacknowledged night is
held and reported, never deleted. The report is written to
`_status/retention.json`, and the unit exits 1 on any warn, hold or unsealed
night.

Tests: `python3 tools/mote/test_mote_receiver.py` (stdlib, real localhost server).
