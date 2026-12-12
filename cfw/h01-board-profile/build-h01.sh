#!/usr/bin/env bash
# Note: the sdk-h01-*.patch files this script applies are not included in the public snapshot.
# Existing Linux build seat: setup-badge-build.sh must have completed first.
set -euo pipefail
profile_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
harness_dir="$(cd "${1:?usage: build-h01.sh <ElectronicCats repo> <fresh output.ufw>}" && pwd)"
output_path="${2:?supply a fresh output.ufw path}"
sdk_dir="${harness_dir}/tools/community-re/jieli-sdks/e_badge_707_sdk_200"
jieli_root="${JIELI_ROOT:-/opt/jieli}"
[[ -x "${jieli_root}/pi32v2/bin/clang" ]] || { echo 'Missing Linux pi32v2 toolchain' >&2; exit 1; }
[[ -f "${sdk_dir}/SDK/Makefile" ]] || { echo 'Run upstream setup-badge-build.sh first' >&2; exit 1; }
[[ ! -e "${output_path}" && ! -e "${output_path%.*}.json" ]] || { echo 'Output already exists' >&2; exit 1; }
board_patches=(
    "${profile_dir}/sdk-h01-board-arm.patch"
    "${profile_dir}/sdk-h01-ui.patch"
    "${profile_dir}/sdk-h01-input.patch"
    "${profile_dir}/sdk-h01-home.patch"
    "${profile_dir}/sdk-h01-back.patch"
    "${profile_dir}/sdk-h01-sleep.patch"
    "${profile_dir}/sdk-h01-panel-sleep.patch"
    "${profile_dir}/sdk-h01-cpu-sleep.patch"
)
# Later revisions alter earlier patch context. Unwind in reverse order before
# applying the complete stack; never treat a failed reverse check as permission
# to overwrite an unknown SDK state.
for ((i=${#board_patches[@]}-1; i>=0; i--)); do
    board_patch="${board_patches[i]}"
    if git -C "${sdk_dir}" apply --ignore-space-change --reverse --check "${board_patch}" 2>/dev/null; then
        git -C "${sdk_dir}" apply --ignore-space-change --reverse "${board_patch}"
    elif ! git -C "${sdk_dir}" apply --ignore-space-change --check "${board_patch}" 2>/dev/null; then
        # An unapplied earlier patch may depend on a still-applied later one;
        # the forward pass below is the authoritative check after unwinding.
        :
    fi
done
for board_patch in "${board_patches[@]}"; do
    git -C "${sdk_dir}" apply --ignore-space-change --check "${board_patch}"
    git -C "${sdk_dir}" apply --ignore-space-change "${board_patch}"
done
# Always clean: SDK make does not track board/config defines as dependencies.
ulimit -n 65536
export PATH="${jieli_root}/pi32v2/bin:${PATH}"
export BADGE_CHIPKEY=9847 BADGE_BOARD=h01
make -C "${sdk_dir}/SDK" clean
rm -f "${sdk_dir}/SDK/cpu/br35/tools/app.bin"
make -C "${sdk_dir}/SDK" MENU=1 BOARD=h01 TOOL_DIR="${jieli_root}/pi32v2/bin"
python3 "${profile_dir}/prepare_h01.py" --harness "${harness_dir}" \
    --app "${sdk_dir}/SDK/cpu/br35/tools/app.bin" --output "${output_path}"
