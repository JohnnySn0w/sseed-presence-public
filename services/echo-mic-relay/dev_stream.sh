#!/usr/bin/env bash
# Stream Car Thing 4-mic array (hw:0,0, S32_LE 48kHz 4-channel) to laptop
# TCP listener. Requires B5: our arecord holds hw:0,0 exclusively; bridgething
# silently skips its mic init if we already own the device (verified spike
# 2026-09-14).
set -euo pipefail
LAP="${MIC_LISTEN_HOST:-203.0.113.150}"
PORT="${MIC_LISTEN_PORT:-9999}"
DEV="${MIC_CAPTURE_DEV:-hw:0,0}"
CHANNELS="${MIC_CHANNELS:-4}"
FMT="${MIC_FORMAT:-S32_LE}"
RATE="${MIC_RATE:-48000}"
DUR="${MIC_CAPTURE_SECS:-}"
DUR_FLAG=()
[ -n "$DUR" ] && DUR_FLAG=(-d "$DUR")

echo "dev_stream(b5): laptop=${LAP}:${PORT} device=${DEV} ${CHANNELS}ch ${FMT} ${RATE}Hz dur=${DUR:-inf}" >&2
exec 3>/dev/tcp/"$LAP"/"$PORT"
arecord -q -D "$DEV" -c "$CHANNELS" -f "$FMT" -r "$RATE" -t raw "${DUR_FLAG[@]}" 2>/dev/null >&3
echo "dev_stream(b5): done" >&2
