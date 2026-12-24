#!/bin/bash
# Place beside pal4-vk/ in ArkOS ports. Reuse installed game data and runtime,
# but never write settings, logs or saves to the older port.
set -e
ports=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
cd "$ports/pal4-vk"
runtime="$ports/pal4-test/lib"
data="$ports/pal4-test/PAL4/gamedata"
driver=/usr/local/lib/aarch64-linux-gnu/libmali-bifrost-g31-rxp0-gbm.so
mkdir -p logs
exec >>logs/launcher.log 2>&1
date
if [[ ! -x "$runtime/ld-linux-aarch64.so.1" || ! -d "$data" || ! -d ui || ! -r "$driver" ]]; then
    echo "Missing PAL4 r8 runtime, gamedata, ui or ArkOS Mali Vulkan driver."
    exit 2
fi
# The distribution loader has no registered ICD. Use the firmware's Vulkan
# exports for this process only. The ports partition is exFAT (no symlinks).
vkdir=$(mktemp -d /tmp/pal4-vk.XXXXXXXX)
trap 'rm -f "$vkdir/libvulkan.so.1"; rmdir "$vkdir"' EXIT
ln -s "$driver" "$vkdir/libvulkan.so.1"
export SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=alsa
export PAL4_LOW_MEMORY="${PAL4_LOW_MEMORY:-1}" MALLOC_ARENA_MAX=2 MALLOC_TRIM_THRESHOLD_=131072
controls=/opt/system/Tools/PortMaster/gamecontrollerdb.txt
if [[ -r "$controls" ]]; then export SDL_GAMECONTROLLERCONFIG_FILE="$controls"; fi
export XDG_DATA_HOME="$PWD/user" XDG_STATE_HOME="$PWD/state"
"$runtime/ld-linux-aarch64.so.1" --library-path "$vkdir:$runtime" "$PWD/pal4-linux-vulkan" \
    --data "$data" --rmlui-data "$PWD/ui" --logs "$PWD/logs" \
    --width 640 --height 480 --scene-samples 0 "$@"
