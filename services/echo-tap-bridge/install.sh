#!/usr/bin/env bash
# Install echo-tap-bridge on a Linux host with a per-user systemd (user)
# session. Idempotent: re-runnable to sync changes to bridge.py.
#
# Prereqs (not installed here):
#   - Python 3.11+ with venv module.
#   - A local mosquitto broker reachable at 127.0.0.1:1883.
#   - The user session has a linger-enabled login user (or a normal
#     login session at run time); otherwise `systemctl --user enable`
#     wants sudo enable-linger.
set -euo pipefail

HERE="$(cd "$(dirname "$(readlink -f "$0")")" && pwd)"
TARGET_DIR="${ECHO_TAP_BRIDGE_DIR:-$HOME/echo-tap-bridge}"
UNIT_DIR="$HOME/.config/systemd/user"

mkdir -p "$TARGET_DIR" "$UNIT_DIR"

if [ ! -d "$TARGET_DIR/.venv" ]; then
  echo "creating venv at $TARGET_DIR/.venv"
  python3 -m venv "$TARGET_DIR/.venv"
fi

"$TARGET_DIR/.venv/bin/pip" install -q --upgrade pip
"$TARGET_DIR/.venv/bin/pip" install -q paho-mqtt websockets

cp "$HERE/bridge.py" "$TARGET_DIR/bridge.py"
cp "$HERE/echo-tap-bridge.service" "$UNIT_DIR/echo-tap-bridge.service"

systemctl --user daemon-reload
systemctl --user enable --now echo-tap-bridge.service
echo "installed and started."
systemctl --user status echo-tap-bridge.service --no-pager | head -12
