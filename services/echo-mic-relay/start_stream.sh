#!/usr/bin/env bash
# Start dev_stream.sh detached; log to /var/echo-mic-publish/stream.log.
# Restart loop: if the stream drops (arecord dies, tcp connect fails),
# re-fire after 2s. Runs until this script's PID is killed.
set -euo pipefail
HERE="$(dirname "$(readlink -f "$0")")"
LOG="$HERE/stream.log"
PIDF="$HERE/stream.pid"

if [ -f "$PIDF" ] && kill -0 "$(cat "$PIDF")" 2>/dev/null; then
  echo "already running at PID $(cat "$PIDF"), stop with: kill \$(cat $PIDF)" >&2
  exit 1
fi

{
  echo "[$(date -Iseconds)] start_stream: launching restart-loop for dev_stream.sh" >&2
  while true; do
    echo "[$(date -Iseconds)] firing dev_stream.sh" >&2
    bash "$HERE/dev_stream.sh" || echo "[$(date -Iseconds)] dev_stream exit=$?" >&2
    sleep 2
  done
} >>"$LOG" 2>&1 &
echo $! >"$PIDF"
echo "started, PID=$(cat "$PIDF"), log=$LOG"
