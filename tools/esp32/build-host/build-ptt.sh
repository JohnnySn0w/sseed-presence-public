#!/bin/bash
# Muse 1.85B (Mote) build on the hypervisor/the build host. Stages the pinned SDK with the overlay in
# /root/esp-build/muse-185b/overlay-ptt and builds the gated image (and, with
# TAP=1, the debug-tap image) incrementally in the sseed-presence-muse-185b
# docker volume. Outputs only the flashable package (what flash_args names, plus
# the ELF and sdkconfig) to $B/voice-ptt[-tap], not the whole build tree:
# copying full 380 MB build dirs on every run was most of the build host's SSD writes
# (T-6059, the hypervisor sda write budget).
set -euo pipefail
cd /root/sseed-presence
image=$(python3 -c 'import json; print(json.load(open("tools/esp32/toolchain.json"))["image"])')
B=/root/esp-build/muse-185b
VOL=/var/lib/docker/volumes/sseed-presence-muse-185b/_data
run() { docker run --rm --env CMAKE_BUILD_PARALLEL_LEVEL=4 --mount type=volume,source=sseed-presence-muse-185b,target=/work --mount type=bind,source=$B,target=/export --mount type=bind,source=$B/overlay-ptt,target=/port,readonly "$image" "$@"; }
package() {   # $1 = build dir in the volume, $2 = output dir
  local src=$VOL/$1 out=$2
  rm -rf "$out"; mkdir -p "$out"
  cp "$src/flash_args" "$src/muse-gadget.bin" "$src/muse-gadget.elf" "$src/sdkconfig" "$out/"
  (cd "$src" && for f in $(grep -v '^-' flash_args | awk '{print $2}'); do mkdir -p "$out/$(dirname "$f")"; cp "$f" "$out/$f"; done)
}
run python3 /port/prepare.py /export/sdk.zip /port /work/source
DEF='/work/source/esp32/sdkconfig.defaults;/work/source/esp32/devices/sdkconfig.muse;/work/source/esp32/devices/sdkconfig.muse-waveshare-s3-185b'
variants="gated"; [ "${TAP:-0}" = 1 ] && variants="gated tap"
for v in $variants; do
  if [ $v = gated ]; then bd=build-taint; d="$DEF"; out=voice-ptt; else bd=build-tap; d="$DEF;/port/sdkconfig.debug-tap"; out=voice-ptt-tap; fi
  run idf.py -C /work/source/esp32 -B /work/$bd -DIDF_TARGET=esp32s3 -DSDKCONFIG=/work/$bd/sdkconfig "-DSDKCONFIG_DEFAULTS=$d" build > $B/$out.log 2>&1 || { echo "$v FAILED"; grep -n "error" $B/$out.log | head -30; exit 1; }
  package $bd $B/$out
  grep -E "^CONFIG_MUSE_SSEED_DEBUG_TAP|^CONFIG_MUSE_SSEED_VOICE=" $B/$out/sdkconfig
  echo "$v OK $(sha256sum $B/$out/muse-gadget.bin)"
done
