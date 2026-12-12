#!/usr/bin/env bash
HERE="$(dirname "$(readlink -f "$0")")"
PIDF="$HERE/stream.pid"
if [ ! -f "$PIDF" ]; then echo "no pidfile"; exit 0; fi
PID=$(cat "$PIDF")
if kill -0 "$PID" 2>/dev/null; then
  # kill the parent restart-loop AND any child dev_stream / arecord
  pgid=$(ps -o pgid= "$PID" 2>/dev/null | tr -d ' ')
  if [ -n "$pgid" ]; then kill -TERM -"$pgid" 2>/dev/null || true; fi
  kill -TERM "$PID" 2>/dev/null || true
  sleep 1
  kill -KILL "$PID" 2>/dev/null || true
fi
# arecord may still be alive; sweep
for pid in $(pidof arecord 2>/dev/null); do
  kill -TERM "$pid" 2>/dev/null || true
done
rm -f "$PIDF"
echo "stopped"
