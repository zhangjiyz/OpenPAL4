#!/bin/bash
# Package the device build without a signing identity, profile or game data.
set -euo pipefail
build=${1:?Usage: package.sh BUILD_DIR OUTPUT_DIR}
out=${2:?Missing output directory}
src="$build/OpenPAL4.app"
bin="$src/OpenPAL4"
plist="$src/Info.plist"
plutil -lint "$plist"
version=$(plutil -extract CFBundleShortVersionString raw "$plist")
number=$(plutil -extract CFBundleVersion raw "$plist")
[[ "$version" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ && "$number" =~ ^[0-9]+$ ]]
[[ $(lipo -archs "$bin") == arm64 && -x "$bin" ]]
[[ $(plutil -extract MinimumOSVersion raw "$plist") == 15.0 ]]
xcrun vtool -show-build "$bin" | awk '
    $1 == "platform" && $2 == "IOS" { device=1 }
    $1 == "minos" && $2 == "15.0" { minimum=1 }
    END { exit !(device && minimum) }'
otool -L "$bin" | awk 'NR > 1 && $1 !~ /^\/(System\/Library|usr\/lib)\// {print "Unexpected dependency:", $1; exit 1}'
if otool -l "$bin" | grep 'LC_CODE_SIGNATURE'; then
    echo "Expected an unsigned device binary." >&2
    exit 1
fi

name="OpenPAL4-$version-$number-iOS-arm64-unsigned.ipa"
mkdir -p "$out"
[[ ! -e "$out/$name" ]] || { echo "$name already exists" >&2; exit 1; }
stage=$(mktemp -d "$out/.ios.XXXXXX")
trap 'rm -rf "$stage"' EXIT
app="$stage/Payload/OpenPAL4.app"
mkdir -p "$app"
cp -p "$bin" "$plist" "$src/Assets.car" "$src/AppIcon60x60@2x.png" \
    "$src/AppIcon76x76@2x~ipad.png" "$app/"
for shader in atomic_basic.vert atomic_basic.frag combat_oldtv.frag scene_invert.frag scene_blur.frag; do
    cp "$src/$shader.spv" "$app/"
done
(cd "$stage" && COPYFILE_DISABLE=1 zip -q -X -r "$name" Payload)
unzip -tq "$stage/$name"
mv "$stage/$name" "$out/"
python3 "$(dirname "$0")/../../../launcher/ports/apple/make_update.py" ios "$out/$name"
echo "$out/$name"
