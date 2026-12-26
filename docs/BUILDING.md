# Building the source preview

Use a fresh build directory for platform projects previously configured under `src/`. CMake caches the source directory's absolute path.

The shared C++20 runtime uses a standalone, one-sided segment/triangle test.
VK players and host contracts no longer require the RenderWare SDK. Only the
separate Windows RW reference host uses the original SDK.

## Dev full build

The [Dev full build workflow](../.github/workflows/dev-build.yml) is manual only.
It runs both reusable build workflows on the same commit. Its eight targets are
Android, Android DS, Windows, Linux, Switch, iOS arm64, macOS arm64 and macOS
x86_64. Download each platform from the run's **Artifacts** section within
seven days. The jobs build test artifacts only. They do not publish releases,
push Gitee updates or include commercial game data.

## VK continuous builds

Six port workflows run on source pushes to `main`. Publishing an update
manifest on `updates` does not trigger a game build.
Each README badge links to that platform's runs on GitHub. The badges
track `main` independently, not the result of the combined matrix.
Use the individual workflow to retry a platform, or Actions → [VK builds](../.github/workflows/vk-build.yml)
→ Run workflow for the five-target matrix including Android DS. Its jobs use two compile workers each. Runtime files
are staged outside the checkout and uploaded with SHA-256 sums for seven
days. Build jobs have read-only repository access, no signing credentials
and no write access to updater manifests. Only the separate Switch publisher
below can promote a successful build to a player update.

The [runtime and port versions](../launcher/versions/) are independent.
For a port fix, change that port's version and, on Android, its integer
build number. Do not change `core.txt` or another port's channel. For a new
core, bump each port that actually ships it. The core number is metadata,
not an update trigger. A port-only source push selects its own VK workflow;
shared changes can rebuild all four for verification without publishing them.

| Job | Entry under `tools/ci` | Output |
| --- | --- | --- |
| android | `bash android.sh OUT` on Ubuntu 24.04 with JDK 17 and Android SDK command-line tools | Unsigned arm64-v8a publicRelease APK, separate `org.pal4.port.ci` ID. Sign locally for testing; not an OTA upgrade. |
| android-ds | `bash android.sh OUT android-ds` with the same SDK and JDK | Unsigned arm64-v8a publicRelease APK, ID `org.pal4.port.dual.ci`. Both Android jobs check the DEX and native library for the expected platform. |
| windows | `./windows-vk.ps1 -OutputDir OUT` on a Windows 2022 runner with Visual Studio 2022 | Extract the artifact ZIP and keep the EXE, DLLs and SPIR-V files together. |
| linux | `bash linux.sh OUT` on Ubuntu 24.04 after installing the packages below | Extract the x86_64 tarball to preserve executable permissions. |
| switch | `bash switch.sh OUT` inside the pinned devkitA64 container in the workflow | Main NRO, update manifest, checksums and NVK notice. The launcher creates the data directories when importing a .pal4data package. No legacy HOME repair ZIP is published. |

Use an empty output directory, a writable temporary directory (`RUNNER_TEMP`)
and the toolchains specified in the workflow. All jobs require network
access for public dependencies. For Switch include both
`tools/portable/switch_capture.cmake` and `switch_capture_metadata.py`
in source exports. No job includes original game data or starts the game.
Device performance, graphics and signed upgrades require separate testing.

### Update channels

Only `main` (source) and `updates` (manifests) are long-lived branches.
Release assets stay attached to version tags. Each launcher fetches one file
from `https://gitee.com/betesla/OpenPAL4/raw/updates/<channel>.json`.
Channels are `android`, `switch`, `windows`, `ios`, `macos-arm64` and
`macos-x86_64`. Do not publish placeholders for ports without a release.
Desktop Linux remains a manual download.

For manual publication, upload the same verified package to the corresponding
Release on GitHub and Gitee. In the public checkout, set `GITEE_TOKEN` and
authenticate GitHub CLI (or set `GH_TOKEN`). Run
`python3 tools/ci/promote_update.py CHANNEL JSON_PATH`. Supply
`--package PATH` if the package is not beside the manifest or in the parent
of its `updates/` folder. This verifies the local file and both public downloads,
then fast-forwards both hosts with the same commit, preserving the other files.
If another publication races, retry with the same input once the other channel
has finished. Never replace a published build or force-push the branch.

The lightweight compatibility tags `android-update` and `switch-update` serve
`latest.json` to pre-migration clients. They start at Android 0.1.28/c29 and
Switch 0.1.4. After both hosts verify each Android release, the publisher also
updates `android-update/latest.json` to the same APK as `updates/android.json`.
Check both URLs on both hosts before retiring older APKs: legacy installations
upgrade directly, without a bridge APK. Switch moves once to its first migration
release; keep that package available. Versioned release tags never move.

### Switch releases

1. Bump `launcher/versions/switch.txt` and
   edit `game/ports/switch/release-notes.txt` together. Push the reviewed
   **public** source export to GitHub `betesla/OpenPAL4:main`.
2. [Gitee source mirror](../.github/workflows/gitee-sync.yml) fast-forwards
   only Gitee `main` on each main push. It never force-pushes, deletes refs,
   or mirrors a private development checkout. Resolve divergence before retry.
3. After a successful [Switch VK](../.github/workflows/vk-switch.yml) run,
   [Switch release](../.github/workflows/switch-release.yml) checks the origin,
   commit, version, NRO metadata, shaders, CA roots and generated checksums.
   It publishes the same NRO, manifest, checksums and NVK notice on both
   hosts under `switch-vX.Y.Z`, never the legacy HOME repair archive.
   Same-version builds do not replace releases. Other platforms remain
   build-only; in particular the Android CI APK is not an upgrade.
4. Both public downloads must match before the common `updates` commit
   is pushed to GitHub, then Gitee. The launcher uses the latter. Check
   [the live manifest](https://gitee.com/betesla/OpenPAL4/raw/updates/switch.json).
   On a partial failure, re-run the failed publish job or dispatch it with
   the **original Switch VK run ID** while its artifact is retained. Do not
   retag another build or move a channel backwards.

Both jobs use the GitHub environment `gitee-production`, restricted to the
`main` branch, with an encrypted `GITEE_TOKEN` for pushing and managing
releases. Never put it in source, URLs, build jobs or player packages.
GitHub writes use the job-scoped token. Run offline tests with
`python3 -B -m unittest discover -s tools/ci -p 'test_*.py'`.

Optional live smoke test on Linux (C++20 and libcurl development headers):
from the repository root, set `version` to the released version and run
the following. This uses the actual updater and Gitee downloads; the SD
directory, previous program and loader handoff are simulated. It neither
connects to a console nor executes the downloaded NRO.

```sh
version=$(tr -d '\r\n' < launcher/versions/switch.txt)
port=game/ports/switch
work=$(mktemp -d)
g++ -std=c++20 -I. -Igame -Ilauncher/ports/switch -I"$port" -I"$port/tests/recovery_host" \
    tools/ci/switch_update_smoke.cpp launcher/ports/switch/switch_update.cpp \
    launcher/core/update/update_manifest.cpp -pthread -lcurl -o "$work/smoke"
ca=$(realpath "$port/certs")
mkdir "$work/test" && (cd "$work/test" && ../smoke "$ca" "$version")
```

On Windows install Python 3, CMake 3.22+ and Visual Studio 2022 Build Tools
with the C++ desktop workload. In PowerShell, from the source directory:

```powershell
$Pal4Build = Join-Path $env:TEMP 'pal4-portable-build'
cmake -S game/core -B $Pal4Build -G 'Visual Studio 17 2022' -A x64 -DBUILD_TESTING=ON -DPAL4_MODERN_GAMEPAD=OFF
cmake --build $Pal4Build --config Debug --parallel 2
ctest --test-dir $Pal4Build -C Debug --output-on-failure
```

Use Debug for contract tests: fixtures use C/C++ assertions. Build outputs
must stay outside the source tree. The development machine uses
`H:/PAL4/objs/` instead of the temporary directory above.
The public `Portable host contracts` workflow runs the standalone save archive,
layer, route-helper and release-audit tests on Windows. Run the full Debug
suite above in a checkout with the validated collision headers.

The Vulkan-led development line includes the Windows, Switch, Android and Linux
ports. The Vulkan players share the SDL game loop and RmlUi composition through
`game/app/sdl/vulkan_player.cmake`; their platform hosts, audio/media,
surface lifetimes and packaging remain platform-specific. See
[architecture](ARCHITECTURE.md) and the platform instructions below. A
successful build does not establish gameplay or device coverage.

The Windows RenderWare build is used for comparison with the original game and
to diagnose VK discrepancies. It also needs the public SDL2 development
headers for the modern gamepad adapter. Set `-DPAL4_SDL2_ROOT=<SDL2-devel-folder>`
when configuring `game/ports/windows_rw/renderware`; SDL2 2.32.10 has been tested.
It resolves SDL2 dynamically and falls back to system XInput, so the optional
`SDL2.dll` beside the executable must be **x86**, matching the game. No SDL
window, video, audio or renderer is initialized by this adapter. Preserve the
upstream SDL2 license when packaging its DLL. The portable host test build
above does not acquire this Windows dependency.

| Target | Entry | Additional requirements |
| --- | --- | --- |
| Windows VK | `game/ports/windows_vulkan/CMakeLists.txt` and [VK notes](../game/ports/windows_vulkan/README.md) | Vulkan SDK and glslc, SDL2/SDL2_mixer, libmpv, RmlUi/FreeType and OpenAL dependencies |
| Android VK | [Android instructions](../game/ports/android/README.md) | Android SDK/NDK, Gradle/JDK, SDL2/SDL2_mixer sources and ABI-matched Bink FFmpeg libraries |
| iOS 15+ | [Device build](../game/ports/ios/README.md) | Xcode with iPhoneOS SDK, CMake 3.28+, Ninja, glslangValidator |
| macOS 12+ | [Apple Silicon and Intel builds](../game/ports/macos/README.md) | Apple Clang and macOS SDK, CMake 3.26+, Ninja, glslangValidator |
| Switch VK | [Switch instructions](../game/ports/switch/README.md) | devkitPro/libnx, portlibs, SDL, Vulkan headers/NVK archive and host glslangValidator; see platform notes for audio/media dependencies |
| Desktop Linux VK | [Linux player](../game/ports/linux/README.md), target `pal4-linux-vulkan` | Vulkan 1.1, glslangValidator, SDL2/SDL2_mixer, libmpv, shared RmlUi/FreeType and OpenAL Soft |
| R36S / ArkOS ARM64 | [Experimental Vulkan port](../game/ports/linux/r36s/README.md) | Separate from desktop Linux; not part of the release matrix |
| Windows original-comparison research | `game/ports/windows_rw/renderware` | external proprietary RenderWare/D3DX inputs and original DLLs; outside the self-contained public build |

## Apple build artifacts

On pushes to `main`, [iOS VK](../.github/workflows/vk-ios.yml) builds the device IPA
and [macOS VK](../.github/workflows/vk-macos.yml) builds both Mac architectures.
Port-specific source and version files select just their own workflow. Shared
runtime or Apple changes select both. Neither workflow runs on `updates`.
Use the individual Run workflow buttons to retry a port, or run
[Apple builds](../.github/workflows/apple.yml) manually for all three targets.
Official main builds check their own Gitee channel. Forks and manual Apple builds stay offline unless configured. No signing credentials,
release tokens or game files are required.

Each job runs on a GitHub-hosted Intel Mac. Xcode cross-compiles both ARM64
targets. Both use the shared standalone collision code.

The run's **Artifacts** section retains the unsigned device IPA, both ad-hoc
signed macOS ZIPs and their three [Gitee manifests](../game/ports/apple/README.md#发布更新)
for seven days. An iOS run with an update repository also exports an AltStore Classic / SideStore source (altstore.json). It is not a live feed until the corresponding IPA is released and the source is hosted. Each job summary includes
the package SHA-256. These builds do not create releases or change update
channels. The IPA requires signing before installation. To package locally
after configuring with Ninja, run the following commands.

```sh
cmake --build build/ios-check --target OpenPAL4 --parallel 4
bash game/ports/ios/package.sh build/ios-check output/ios
```

## Local test runs

Coordinate builds across platforms and use at most ten concurrent jobs in
total. For automated `--play` runs, enumerate the current display configuration
and select an actual 3840×2160 test display; set `PAL4_TEST_DISPLAY=1` and
clear a private test profile's inherited monitor selection. The environment
variable enables the test policy and is not a display number. Normal player
runs use the player's selected display and do not set this variable.

Windows Vulkan uses SDL's current display modes for this selection and logs the
selected and actual display indices in `runtime.log`. Test windows use the
selected display's existing desktop mode, including for borderless fullscreen.

Game execution requires the user's original game data. Do not distribute game
CPKs, extracted scripts, textures, music, fonts, videos, original DLLs or SDK
archives. Platform dependency versions and binary redistribution obligations
are still being audited; a successful build is not release clearance.

### Pack locally owned sound assets

The shared Vulkan player can read an optional `PALSound.cpk` in the active
`gamedata` directory. It opens the archive once and reads individual samples by
name. Loose game patches have priority, and loose base files still work for
installations without the archive or for members absent from it.
The Windows RW comparison build also accepts `gamedata/PALSound.cpk`
through its original Miles audio backend.

```powershell
python tools/portable/package_sound.py --cpk-tool D:/tools/pal4_cpk_tool.exe --source-dir D:/PAL4/gamedata/PALSound --output-cpk D:/staging/PALSound.cpk
```

Copy the archive into the `gamedata` selected by Windows VK or use the
[Switch deployment instructions](../game/ports/switch/README.md#复制本机游戏资源).
The [Android offline packer](../game/ports/android/README.md#完整离线安装包) creates
the same archive as part of its build.

See [release status](release/STATUS.md) and
[third-party inventory](THIRD_PARTY_NOTICES.md). Project-owned code is licensed
under [GPL-3.0-or-later](LICENSING.md); the audit candidate still requires the
remaining source/dependency publication checks.
