#!/bin/bash
# Push firmware/muse-185b (the Mote overlay) from this checkout into the build host's
# build overlay, /root/esp-build/muse-185b/overlay-ptt, and verify the copy.
# Run from any seat with `ssh root@the hypervisor`; then build on the build host with
# /root/build-ptt.sh (see tools/esp32/build-host/build-ptt.sh).
#
#   tools/esp32/build-host/sync-overlay.sh            # sync + verify
#   tools/esp32/build-host/sync-overlay.sh --check    # verify only
#
# The build host git checkout is stale on purpose (no git credentials in the
# container); this overlay copy is what the build reads.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../../.." && pwd)
src=$repo/firmware/muse-185b
dst=/root/esp-build/muse-185b/overlay-ptt
check_only=0; [ "${1:-}" = --check ] && check_only=1

files=$(cd "$src" && git ls-files . | grep -v '/' )   # top-level tracked files only
if [ $check_only = 0 ]; then
  tmp=$(ssh -o BatchMode=yes root@the hypervisor mktemp -d)
  (cd "$src" && tar cf - $files) | ssh -o BatchMode=yes root@the hypervisor "tar xf - -C $tmp"
  ssh -o BatchMode=yes root@the hypervisor "cd $tmp && for f in $(echo $files); do pct push 208 \$f $dst/\$f; done; pct exec 208 -- bash -c 'chown 1002:1002 $dst/*'; rm -rf $tmp"
fi
local_sums=$(cd "$src" && sha256sum -b $files | sort -k2)
remote_sums=$(ssh -o BatchMode=yes root@the hypervisor "pct exec 208 -- bash -c 'cd $dst && sha256sum -b $(echo $files) | sort -k2'")
if [ "$local_sums" = "$remote_sums" ]; then
  echo "overlay-ptt matches $(cd "$repo" && git rev-parse --short HEAD) ($(echo $files | wc -w) files)"
else
  echo "MISMATCH between firmware/muse-185b and the build host overlay-ptt:" >&2
  diff <(echo "$local_sums") <(echo "$remote_sums") >&2 || true
  exit 1
fi
