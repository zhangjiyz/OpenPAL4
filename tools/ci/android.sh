#!/usr/bin/env bash
set -euo pipefail
usage() { echo "usage: bash tools/ci/android.sh OUTPUT_DIR [android|android-ds]" >&2; exit 2; }
[[ $# == 1 || $# == 2 ]] || usage
port=${2-android}
case "$port" in
  android)    app_id=org.pal4.port.ci;      name=OpenPAL4-Android-arm64-unsigned.apk;    subdir= ;;
  android-ds) app_id=org.pal4.port.dual.ci; name=OpenPAL4-Android-DS-arm64-unsigned.apk; subdir=/android-ds ;;
  *) usage ;;
esac
: "${ANDROID_HOME:?Use an Android SDK with cmdline-tools and accepted licenses}"
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
work=$(mktemp -d "${RUNNER_TEMP:-/tmp}/openpal4-android.XXXXXXXX")
mkdir -p "$work/assets" "$1"
export JAVA_HOME="${JAVA_HOME_17_X64:-${JAVA_HOME:-}}"
export PATH="$JAVA_HOME/bin:$PATH"
"$JAVA_HOME/bin/java" -version 2>&1 | grep -Eq 'version "17[.]' || { echo 'JDK 17 is required' >&2; exit 1; }
"$ANDROID_HOME/cmdline-tools/latest/bin/sdkmanager" 'platforms;android-35' 'build-tools;35.0.0' 'ndk;27.2.12479018' 'cmake;3.31.6'
fetch() {
  curl --fail --location --retry 3 "$1" -o "$work/$2"
  printf '%s  %s\n' "$3" "$work/$2" | sha256sum --check -
}
fetch https://services.gradle.org/distributions/gradle-8.9-bin.zip gradle.zip d725d707bfabd4dfdc958c624003b3c80accc03f7037b5122c4b1d0ef15cecab
fetch https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-2.32.10.tar.gz sdl.tar.gz 5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165
fetch https://github.com/libsdl-org/SDL_mixer/releases/download/release-2.8.1/SDL2_mixer-2.8.1.tar.gz mixer.tar.gz cb760211b056bfe44f4a1e180cc7cb201137e4d1572f2002cc1be728efd22660
fetch https://ffmpeg.org/releases/ffmpeg-7.1.1.tar.xz ffmpeg.tar.xz 733984395e0dbbe5c046abda2dc49a5544e7e0e1e2366bba849222ae9e3a03b1
unzip -q "$work/gradle.zip" -d "$work"
for archive in sdl.tar.gz mixer.tar.gz ffmpeg.tar.xz; do tar -xf "$work/$archive" -C "$work"; done
bash "$repo/game/ports/android/build-bink-ffmpeg.sh" "$work/ffmpeg-7.1.1" "$ANDROID_HOME/ndk/27.2.12479018" "$work/ffmpeg" arm64-v8a
# Shared runner IPs can exhaust Central's request quota while resolving AGP.
# Prefer Google's Central mirror here only; retain the project's normal
# repositories for Google Maven, plugin markers and artifacts not yet mirrored.
cat > "$work/ci.init.gradle" <<'GRADLE'
beforeSettings { settings ->
    def mirrorUrl = 'https://maven-central.storage-download.googleapis.com/maven2/'
    settings.pluginManagement.repositories.maven { url = mirrorUrl }
    settings.dependencyResolutionManagement.repositories.maven { url = mirrorUrl }
}
GRADLE
# Development artifacts are not the Gitee OTA channel and never use its signing key.
"$work/gradle-8.9/bin/gradle" --no-daemon --max-workers=2 -I "$work/ci.init.gradle" -p "$repo/game/ports/$port" :app:assemblePublicRelease \
  -Ppal4OutputRoot="$work/build" -Ppal4Assets="$work/assets" -Ppal4Abis=arm64-v8a \
  -Ppal4NativeWorkers=2 -Ppal4Sdl2Root="$work/SDL2-2.32.10" \
  -Ppal4SdlMixerRoot="$work/SDL2_mixer-2.8.1" -Ppal4FfmpegRoot="$work/ffmpeg" \
  -Ppal4GiteeReleaseRepo= -Ppal4DsGiteeReleaseRepo= \
  -Ppal4ApplicationId="$app_id" -Ppal4VersionName="0.0.0-ci.${GITHUB_RUN_NUMBER:-1}" -Ppal4VersionCode="${GITHUB_RUN_NUMBER:-1}"
config="$work/build$subdir/app/generated/source/buildConfig/publicRelease/org/pal4/port/BuildConfig.java"
grep -Fq 'String GITEE_RELEASE_REPO = "";' "$config"
apk="$work/build$subdir/app/outputs/apk/publicRelease/app-publicRelease-unsigned.apk"
unzip -tq "$apk"
for lib in pal4_launcher pal4_android; do unzip -Z1 "$apk" "lib/arm64-v8a/lib$lib.so"; done
python3 "$repo/tools/ci/verify_apks.py" --ci --aapt "$ANDROID_HOME/build-tools/35.0.0/aapt" --only "$port" "$apk"
cp "$apk" "$1/$name"
(cd "$1" && sha256sum "$name" > SHA256SUMS.txt)
