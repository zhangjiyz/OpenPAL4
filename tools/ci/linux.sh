#!/usr/bin/env bash
set -euo pipefail
[[ $# == 1 ]] || { echo "usage: bash tools/ci/linux.sh OUTPUT_DIR" >&2; exit 2; }
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
work=$(mktemp -d "${RUNNER_TEMP:-/tmp}/openpal4-linux.XXXXXXXX")
build="$work/build"
cmake -S "$repo/game/ports/linux" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build "$build" -j2 --target pal4_rw_collision_triangle_contract pal4_rw_collision_compat_contract
"$build/vulkan/runtime/pal4_rw_collision_triangle_contract"
"$build/vulkan/runtime/pal4_rw_collision_compat_contract"
# Run the live theme-change test against a private display, not the user's desktop.
test_display=(env -u DISPLAY)
if command -v xvfb-run >/dev/null && command -v xauth >/dev/null; then
  test_display=(xvfb-run -a)
fi
"${test_display[@]}" ctest --test-dir "$build" -R '^pal4-linux-launcher$' --no-tests=error --output-on-failure
cmake --build "$build" -j2 --target pal4-linux-vulkan
cmake --install "$build" --prefix "$work/OpenPAL4" --strip
test -x "$work/OpenPAL4/OpenPAL4"
test -x "$work/OpenPAL4/pal4-linux-vulkan"
mkdir -p "$1"
tar -C "$work" -czf "$1/OpenPAL4-Linux-x86_64.tar.gz" OpenPAL4
(cd "$1" && sha256sum OpenPAL4-Linux-x86_64.tar.gz > SHA256SUMS.txt)
