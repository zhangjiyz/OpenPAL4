# Windows Vulkan integration (in progress)

This directory contains the Windows build entry and Windows-specific checks. The player requires Vulkan 1.2 but does not require hardware ray tracing. The separate RT capability probe is not a launch check.

`tools/ci/windows-vk.ps1 -OutputDir <dir>` packages x64 by default; pass
`-Architecture arm64` for a native Windows ARM64 executable and DLL set. ARM64
uses the VS 2022 ARM64 C++ cross tools on a Windows 2022 x64 host, pinned SDL2
2.32.10 source, SDL_mixer 2.8.1 with its pinned codec submodules, and the
official libmpv 0.42.0 aarch64 LGPL build. The script verifies every packaged
EXE/DLL's PE machine before writing its checksum manifest. ARM64 builds need
`Microsoft.VisualStudio.Component.VC.Tools.ARM64` installed in the runner's
Visual Studio instance; the Vulkan SDK compiler remains a host x64 tool.

See the [shared launcher](../../../launcher/README.md) for state, packages, and verification.
The normal no-argument player entry opens the [Windows launcher](../../../launcher/ports/windows/launcher.cpp). It remembers the
selected original `gamedata` directory per user and starts the existing player
with that directory; it can export `.pal4data` directly without importing it. Any command-line
arguments bypass the launcher unchanged, including automated and hidden runs.

**数据与存档 → 导出游戏数据包（.pal4data）** uses the selected local Steam or
CubeGame installation. Pick the original `gamedata` folder if prompted, then
choose a new output filename. No standalone DataMaker, Python, Steam login
or game download is required. Saves and paired previews from the neighboring
`save` directory are opt-in. The exporter checks the 85 original CPKs, packages
loose audio without transcoding and includes the pinned HD UI, not custom mods.
If no matching UI is installed, only that UI is downloaded and verified.
Allow about 4 GB at the destination plus 866 MiB of temporary space for loose
audio. **取消导出** discards the partial package; existing files are not replaced.
Use a receiving launcher that supports `Music.cpk`.

The settings button opens the existing title settings screen directly.
Use **渲染缩放** there to set the 3D scene to 50%, 67%, 75%, 85% or 100%
of each output dimension. The default is 100%; UI resolution is unchanged.
The player stores this in `pal4-render.cfg` alongside the selected `gamedata`
directory. Applying a title-screen change does not require a restart. For one launch,
`--render-scale-percent 75` overrides `PAL4_RENDER_SCALE_PERCENT`, which in
turn overrides the saved setting. The separate `render-scale` case in
`run_title_suite.ps1` checks the effective startup value in `runtime.log`;
it does not measure scene resolution or frame rate.

The independent `单独导入存档` action accepts `.pal4save` without requiring installed
game resources. Its displayed destination is the selected `gamedata` directory's
parent `save` directory, matching the normal player launch. Existing slots are
skipped by default. The import confirmation shows the destination and offers
an explicit overwrite option that first backs up conflicts.
The game cannot be started while an import is in progress.
For LAN transfers open **数据与存档 → 局域网共享与存档同步**. The left panel
controls sharing and automatic save sync. Discover peers in the right panel,
or enter an IPv4 address. Check all six digits on both devices before confirming;
Esc rejects a pairing request. A paired peer must enable game data sharing
before you can download from it. The transfer strip shows progress and lets
you cancel. Keep both launchers open for automatic save synchronization.
The launcher uses the shared home layout without loading game assets.
The appearance button cycles through system (default), light and dark. The
launcher stores that choice independently as the per-user DWORD
`Software\OpenPAL4\Launcher\Theme` (0/1/2), without modifying Windows settings.
System mode follows changes to `AppsUseLightTheme` on every launcher page. A missing
value means the Windows default light appearance; unreadable or invalid values
fall back to dark.
It checks for `PALActor.cpk`, `script.cpk`, `ui.cpk`, `database.cpk` and `2d.cpk`
and lists missing files alongside the selected path. This is a startup check,
not a full validation of the game installation.

The original `ui.cpk` supplies game assets but does **not** include the converted
RmlUi catalog. Start and Settings look for the seven UI markers under
`mods/openpal4/gamedatas/ui`, `ui/rmlui` and `OpenPAL4-HD-UI-<version>`, first
beside `gamedata` and then beside the executable. An incomplete directory is
skipped. If necessary, the launcher offers to fetch the pinned standalone
[HD UI](https://github.com/betesla/OpenPAL4/releases/download/hd-ui-v1.0.0/OpenPAL4-HD-UI-1.0.0.zip)
into `%LOCALAPPDATA%/OpenPAL4/windows-vk/ui/hd-ui-<version>`. It resumes the
requested action only after verification. Declining or failing stays in the
launcher. For **0.2.0** offline installations, extract the archive so that
`ui/rmlui/sprites.txt` is relative to the **parent of gamedata**, not inside
`gamedata`. Use an ASCII executable path with that older version.

The About view shows the build date and short Git revision,
links to GitHub and CNB and copies the support group number; Help explains
Windows-specific setup.

Press F10 or use the side arrow in game for FPS, frame history, auto-advance,
fast-forward, optional party debug tools and screenshot feedback. Esc closes
the panel. Only explicitly submitted feedback leaves the machine.

Only interactive game launches enable the Windows VK crash recorder. An
unhandled Windows exception or a fatal SDL player exception (exit 1 or 4) writes
a small pending record under `%LOCALAPPDATA%/OpenPAL4/windows-vk/reports`.
The record contains the version, time, opaque random ID (filename) and a
failure description (exception code, module basename and offset where
available). For caught errors it records the exit code, whether a title/scene
frame has been presented and a fixed error category. The original exception
text is shown locally only. It excludes memory dumps, screenshot, saves and gameplay logs.
The next launcher shows a gently pulsing orange upload action. Only a click
starts an HTTPS POST; failure keeps the same ID and content for retry.
Only HTTP 200 and a matching report ID clear that record. Additional reports
are offered on subsequent launches; no report is automatically submitted.
The [Windows contract test](../../../launcher/ports/windows/tests/windows_launcher_tests.cpp) uses a private temporary directory and simulated
receipts without network access.

The homepage, crash reports and update checks use the Windows port version from
`launcher/versions/windows.txt`. About also shows the independent core version
from `launcher/versions/core.txt`. Existing build directories can clear the
previous cached default with `-U PAL4_LAUNCHER_VERSION` on reconfiguration.

The Windows updater uses `PAL4_LAUNCHER_VERSION` to compare the installed port version with
[the CNB manifest](https://cnb.cool/OpenPAL4/OpenPAL4/-/git/raw/updates/windows.json).
Both manifest and package requests fall back to GitHub. See [publishing](../../../docs/release/CNB_RELEASE.md).
An available update is indicated on the launcher by an icon next to the version. Click the version to recheck, or
click the icon for notes. **下载并安装** authorizes download, installation and
launcher restart in one click. Percentage changes repaint only the buffered
progress strip, not the notes or the rest of the window. Closing during the
download cancels it. The staged ZIP is checked against the declared size and
SHA-256 before the launcher hands off to its embedded Windows PowerShell helper.
The helper waits for exit, verifies the same ZIP again under a read lock and
extracts only the flat Windows release file set to a private staging directory
beside the executable. It backs up replaced files, starts the updated launcher
without arguments and rolls back on replacement or process creation failure.
Unlisted files, saves, game data and preferences are not installed or removed.
Keep the standard executable name and use a writable install directory. No
elevation is requested. Failure messages identify the retained ZIP and, if
rollback was incomplete, the backup directory. Launchers through 0.1.1 still
require one manual installation to acquire this behavior.
HTTPS redirects are limited to the matching CNB or GitHub
release-attachment endpoints; untrusted destinations are rejected.
The [shared Vulkan backend](../../render/vulkan/) contains the SDL Vulkan
integration, librw submission bridge, portable scene adapter and RmlUi host.
The backend borrows the SDL window and Vulkan
host. Destroy UI and scene/actor resources before the backend, and destroy the
backend before the host. Shader files are built by `pal4-vulkan-atomic-shaders`.

The optional [landscape environment](../../render/vulkan/landscape/README.md)
uses the same player and world renderer. Its shaders are embedded in
`pal4_vulkan_scene`. Pass `--landscape <file.p4land>` to inspect the asset
without starting a chapter; omit it for normal BSP/DFF gameplay.

The indexed Atomic path uses RGBA8 CPU textures, a depth attachment, and CPU
Skin/HAnim deformation. GPU textures from librw rasters persist across frames.
Raster lifetime, content revision, and sampler state determine cache reuse.
The scene benchmark reports uploads and cache hits after warm-up.
On Windows, desktop Linux and Android the current texture path requires linear-tiled RGBA8
sampled-image support. Switch additionally has an optimal-tiled upload path
when the required format capabilities are available. MatFX, lightmaps, texture
mipmaps, transparent ordering/depth behavior and native render-state fidelity
remain incomplete. RmlUi uses premultiplied blending, scissor and linear/clamp
sampling. Real UI and actor output require separate GPU validation.

The dynamic effect renderer still has gaps in particle depth and filtering
fidelity. Unimplemented factories and operations fail explicitly. Verify
rendering changes in actual gameplay as well as standalone scene contracts.

For the Windows player, configure this directory with `PAL4_VULKAN_PLAYER`,
`PAL4_VULKAN_SCENE`, `PAL4_VULKAN_SDL`, `PAL4_VULKAN_RMLUI` and
`PAL4_VULKAN_LIBRW`; provide SDL2, SDL2_mixer, libmpv, Vulkan SDK/glslc,
RmlUi/FreeType and OpenAL as required by the configured targets. The player
target is `pal4-windows-vulkan`. Android and Switch use their own platform
build entries linked below. Coordinate builds and limit the workspace total to
ten concurrent jobs.

For automated Windows `--play` tests, enumerate the current monitors first,
select an actual 3840×2160 mode, set `PAL4_TEST_DISPLAY=1`, and clear any
inherited monitor choice in the private test profile. This variable enables
the policy; it is not a display index. Normal play uses the player's choice.

### Transient geometry uploads

Windows uses the Vulkan backend's mapped upload pages for vertex, index and
skin palette data. Reuse is bounded by the completed submission slot. The
previous pool keyed each allocation by draw ordinal and usage. A change in
draw order could cause thousands of allocation replacements even with a
stationary camera. Do not treat a fixed character position as fixed draw order.

For regression, use an isolated copy of a Q02 save and compare two cases:
hold the camera at yaw 43°, pitch −3.25° while the party idles, then run a
separate hidden `--test-scene-camera-sweep --profile-frames --test-seconds 90`
with the same save. Check frame intervals in `test-scene-camera-sweep.jsonl`,
not just average FPS. The local measurements（内部资料）
include the allocation counts and test conditions. The atomic draw test checks
page sharing, offsets and reuse with GPU readback.

The Windows, desktop Linux, Switch, and Android VK players compile the same SDL game loop via
`game/app/sdl/vulkan_player.cmake`. The `PlayerHost` interface provides storage and
shader paths and session lifecycle. `pal4_vulkan_player_platform`
combines Vulkan, librw and RmlUi for all four targets. The frame service exposes
the render and readback boundaries. Retire chapter consumers before destroying
the player platform. See the [shared UI architecture](../../../docs/runtime/UI_ARCHITECTURE.md#vulkan-播放器的跨平台边界)
and [Android regression instructions](../android/README.md#同机位回归).

The SDL/Vulkan chapter player binds `giShowPoetry` (service 314) through
`RmlChapterPoetry`. The portable poetry service drives the original 28 glyph
sprites, timed line pauses and fade in the converted `PoetryWindow0/1` pages.
Scene updates advance the poem and complete the same script wait when its page
closes. Rendering uses the retained scene frame and shared Rml context. The
chapter owner retires the timer and document before StopGame or a save reload.
`pal4_poetry_services_contract` exercises the shared timing and wait logic.
For the chapter integration, replay the Q01/N03 departure and observe
PoetryWindow1 through the four line pauses, fade and transition to PAL4B.

Combat action icons and their rail share the centered source layer in
`CombatMainWindow.rml`. The animation applies the original rail offsets and
0–64 progress in that layer's coordinates. `pal4-vulkan-combat-pages-contract`
checks the rendered player and monster icon positions at 800×600 and 1280×720.
The monster information panel starts hidden, as in the native game. The
weapon resource package and the role slot used for grip rotation are passed
separately to the shared actor binding.

The battle wheel uses the original command indices and direction links.
Number keys 1–6 map to Attack, Item, Magic, Stunt, Defend and Flee. Enter
activates the focused command. Target selection uses each original record's
target mode to choose the party or enemy roster. For the selection marker,
`pal4-vulkan-effect-om03-original` tests the original DFF and ANM from
`effect.cpk` and verifies that its animation updates and releases its handles.
Use `pal4-vulkan-combat-command-contract` to check typed dispatch and original
keyboard navigation with the game's actor data.

For the [original vs VK review workflow](../../../docs/runtime/effect-comparison.md), build the optional `pal4-vulkan-effect-capture`
target and run `pal4-vulkan-effect-capture GAME_DATA VERT_SPV FRAG_SPV LIST_UTF8 OUT`.
Pass the original gamedata directory containing `effect.cpk`, the same atomic
vertex and fragment SPIR-V as the player, and one effect stem per line (e.g.
`H_466_X01`, `H_TM05.2`). Use a fresh output directory. The hidden SDL window
requires a working Vulkan presentation device. Each stem gets 800×600 BMPs at
100, 300, 600, 1000, 1500, 2500 and 4000 ms (~10 MB total) and rows in
`capture.tsv`. Exit 2 means at least one stem failed; later stems still run.

This is a deterministic 60 Hz preview, not a combat replay. It applies effect
camera overrides, mutes audio, counts messages and speed requests without
driving combat, and supplies no caster, target or world. A black frame may
indicate a delay, an expired effect, an off-camera object or missing context.
Verify those cases in the actual encounter before classifying defects.

For a hidden normal battle replay, use `--test-combat-inputs --test-combat-normal`
with a private save directory and an encounter route. Optionally set
`--test-combat-first-command 2..6` to exercise that numeric shortcut on the
first player turn. The diagnostics record active clips, resources, targets,
the EndSequence result, and field state after return. Check the resource
change, target effect, and return to control for the selected action.

The hidden cave story replay starts with the pre-memory save and uses
`--test-combat-policy m01-first --test-chapter-story`. It checks the live
2579 and 2602 encounter requests, both scripted battle results, the party's
learned 5000 spell and the return to player control. Use
`--test-story-speed-10x` to accelerate field dialogue and cutscenes during
this replay while maintaining normal input timing in battle. The story trace
records transitions without reading back every
combat frame. A defeat route still fails the story check and additionally
records `game_over_logo_presented` after Vulkan draws the title menu again.
`--test-combat-restore-health` can isolate the second encounter's scripted
ending and field handoff. It logs each HP restoration and still requires the
boss to reach turn seven. For an input-only battle replay with healing
supplies, use `--test-m01-dragon-grass` with a private save whose healing
category is empty. It stocks Dragon Grass before battle, then selects it
through the item window as needed. The combat log records the inventory
before and after the two battles.

Original actor shadows sample the downsample and blur passes with the D3D9
pixel-center convention. Vulkan offsets each compute pass by half a
destination pixel to reproduce those samples, so the blur does not shift
the shadow mask. The texture process test exercises this behavior at
power-of-two and odd extents.

The Scene HUD draws the original minimap frame with the current map layer and
player marker from `SceneMinimap`. The map uses the original frame insets,
updates its GPU image when the visible viewport revision changes, and clips the
player marker to that viewport. The map toggle uses the original visibility
handler and WA22 sound. Scenes without a minimap layer leave the page hidden.

The Windows Vulkan 3D camera follows the original RenderWare horizontal
projection convention. The 3D culling and CPU screen-coordinate projection
follow that convention. The sky pass draws the inside of the original sky
shell with culling disabled and depth writes disabled. Use
`pal4-vulkan-atomic-draw-test`, `pal4-vulkan-scene-lightmap-contract`, and
`pal4-vulkan-q01-sky-contract` to verify those paths on a Vulkan device.

Pass `--uncapped` to the Windows Vulkan player to request Immediate or Mailbox
presentation where supported. The default remains synchronized FIFO. The
uncapped mode removes the loop's fixed sleep and writes per-second frame rates,
the effective Vulkan present mode, and scene identity to the runtime log.
Frame rates measure engine presentation, while display refresh is unchanged.
Swapchain attachments and the pre-UI scene capture buffers are reused across
frames and rebuilt on size or format changes.
For performance comparisons, `--profile-frames` logs CPU stage timings.
Use `--no-shadows` to disable generated scene shadows while retaining the
original lightmaps. The original lighting path is used unless enhanced
lighting is explicitly requested.
