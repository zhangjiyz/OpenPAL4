# Building the source preview

Use a fresh build directory for platform projects previously configured under `src/`. CMake caches the source directory's absolute path.

The host contract-test build uses the shared portable C++20 runtime, vendored
open-source components and the validated RenderWare SDK collision headers at
`refcode/renderwareGraphics/Graphics/rwsdk/include/null`. The source preview
export omits those SDK headers. Supply the local header directory with `-DPAL4_RW_COLLISION_SDK_INCLUDE=<directory>` when configuring a snapshot.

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
| iOS 15+ | [Device build](../game/ports/ios/README.md) | Xcode with iPhoneOS SDK, CMake 3.28+, Ninja, glslangValidator, collision headers |
| macOS 12+ | [Apple Silicon and Intel builds](../game/ports/macos/README.md) | Apple Clang and macOS SDK, CMake 3.26+, Ninja, glslangValidator, collision headers |
| Switch VK | [Switch instructions](../game/ports/switch/README.md) | devkitPro/libnx, portlibs, SDL, Vulkan headers/NVK archive and host glslangValidator; see platform notes for audio/media dependencies |
| Desktop Linux VK | [Linux player](../game/ports/linux/README.md), target `pal4-linux-vulkan` | Vulkan 1.1, glslangValidator, SDL2/SDL2_mixer, libmpv, shared RmlUi/FreeType, OpenAL Soft and the validated collision SDK headers |
| R36S / ArkOS ARM64 | Vulkan build pending. [Previous port](history/linux/README_中文.md) | Separate from desktop Linux |
| Windows original-comparison research | `game/ports/windows_rw/renderware` | external proprietary RenderWare/D3DX inputs and original DLLs; outside the self-contained public build |

## Apple build artifacts

The [Apple builds workflow](../.github/workflows/apple.yml) runs on pushes
to `dev-apple` that change `game/**` or the workflow itself. Once the workflow
is on the default branch, maintainers can also select **Actions → Apple builds
→ Run workflow** and choose a branch. No signing credentials, release
tokens or game files are required.

Each job runs on a GitHub-hosted Intel Mac. Xcode cross-compiles both ARM64
targets. The [CI setup script](../game/ports/apple/ci-headers.sh) retrieves
seven external collision SDK inputs from a pinned revision, checks each
SHA-256 and keeps the headers in the runner's temporary directory. They are
not part of the checkout or artifacts. Local builds can use the SDK path above.

The run's **Artifacts** section retains the unsigned device IPA, both ad-hoc
signed macOS ZIPs and their three [Gitee manifests](../game/ports/apple/README.md#发布更新)
for seven days. Each job summary includes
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
