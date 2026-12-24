#!/bin/bash
# Package one Ninja build. No Apple account, provisioning profile or game data.
set -euo pipefail
build=${1:?Usage: package.sh BUILD_DIR OUTPUT_DIR}
out=${2:?Missing output directory}
src="$build/OpenPAL4.app/Contents"
bin="$src/MacOS/OpenPAL4"
arch=$(lipo -archs "$bin")
case "$arch" in
    arm64) chip=AppleSilicon ;;
    x86_64) chip=Intel ;;
    *) echo "Expected a single architecture, got $arch" >&2; exit 1 ;;
esac
minimum=$(xcrun vtool -show-build "$bin" | awk '$1 == "minos" {print $2}')
[[ "$minimum" == 12.0 ]] || { echo "Unexpected deployment target: $minimum" >&2; exit 1; }
otool -L "$bin" | awk 'NR > 1 && $1 !~ /^\/(System\/Library|usr\/lib)\// {print "Unexpected dependency:", $1; exit 1}'
name="OpenPAL4-macOS-$chip"
mkdir -p "$out"
if [[ -e "$out/$name" || -e "$out/$name.zip" ]]; then
    echo "$name already exists. Choose a new output directory or move the previous package." >&2
    exit 1
fi
stage=$(mktemp -d "$out/.$name.XXXXXX")
app="$stage/OpenPAL4.app"
dst="$app/Contents"
mkdir -p "$dst/MacOS" "$dst/Resources"
cp "$bin" "$dst/MacOS/"
cp "$src/Info.plist" "$dst/"
plutil -replace LSMinimumSystemVersion -string "$minimum" "$dst/Info.plist"
cp "$src/Resources/OpenPAL4.icns" "$src"/Resources/*.spv "$dst/Resources/"
cp -R "$build/Licenses" "$dst/Resources/"
cp "$build/pal4_macos_ffmpeg_build-prefix/src/pal4_macos_ffmpeg_build/COPYING.LGPLv2.1" "$dst/Resources/Licenses/FFmpeg.txt"
codesign --force --sign - --timestamp=none "$app"
codesign --verify --strict --deep "$app"
ditto -c -k --norsrc --keepParent "$app" "$stage/$name.zip"
mv "$stage/$name.zip" "$out/"
mv "$stage" "$out/$name"
python3 "$(dirname "$0")/../../../launcher/ports/apple/make_update.py" "macos-$arch" "$out/$name.zip"
echo "$out/$name.zip"
