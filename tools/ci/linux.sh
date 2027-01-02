#!/usr/bin/env bash
set -euo pipefail
[[ $# == 1 ]] || { echo "usage: bash tools/ci/linux.sh OUTPUT_DIR" >&2; exit 2; }
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
case "$(uname -m)" in
  x86_64) package_arch=x86_64 ;;
  aarch64|arm64) package_arch=arm64 ;;
  *) echo "unsupported native Linux package architecture: $(uname -m)" >&2; exit 2 ;;
esac
work=$(mktemp -d "${RUNNER_TEMP:-/tmp}/openpal4-linux.XXXXXXXX")
build="$work/build"
cmake -S "$repo/game/ports/linux" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build "$build" -j2 --target pal4_rw_collision_triangle_contract pal4_rw_collision_compat_contract pal4-desktop-panel-contract pal4-async-player-log-contract pal4-player-diagnostics-contract
"$build/vulkan/runtime/pal4_rw_collision_triangle_contract"
"$build/vulkan/runtime/pal4_rw_collision_compat_contract"
# Run the live theme-change test against a private display, not the user's desktop.
test_display=(env -u DISPLAY)
if command -v xvfb-run >/dev/null && command -v xauth >/dev/null; then
  test_display=(xvfb-run -a -s "-screen 0 3840x2160x24")
fi
"${test_display[@]}" ctest --test-dir "$build" -R '^pal4-(linux-launcher|desktop-panel-contract|async-player-log-contract|player-diagnostics-contract)$' --no-tests=error --output-on-failure
cmake --build "$build" -j2 --target pal4-linux-vulkan
cmake --install "$build" --prefix "$work/OpenPAL4" --strip
test -x "$work/OpenPAL4/OpenPAL4"
test -x "$work/OpenPAL4/pal4-linux-vulkan"
python3 - "$work/OpenPAL4/pal4-linux-vulkan" "$package_arch" <<'PY'
from pathlib import Path
import sys

header = Path(sys.argv[1]).read_bytes()[:20]
expected = {"x86_64": 62, "arm64": 183}[sys.argv[2]]
if (len(header) < 20 or header[:4] != b"\x7fELF" or header[4] != 2 or header[5] not in (1, 2) or
        int.from_bytes(header[18:20], "little" if header[5] == 1 else "big") != expected):
    raise SystemExit("native package architecture does not match the Linux runner")
PY
cmp "$repo/assets/branding/openpal4.png" "$work/OpenPAL4/openpal4.png"
cmp "$repo/launcher/versions/hd-ui.json" "$work/OpenPAL4/hd-ui.json"
(cd "$work/OpenPAL4" && python3 -B -c 'import desktop, hd_ui, lan_service, lan_dialog; hd_ui.pin()')
mkdir -p "$1"
package="OpenPAL4-Linux-${package_arch}.tar.gz"
tar -C "$work" -czf "$1/$package" OpenPAL4
(cd "$1" && sha256sum "$package" > SHA256SUMS.txt)
