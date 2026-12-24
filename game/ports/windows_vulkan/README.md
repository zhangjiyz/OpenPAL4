# Windows Vulkan integration (in progress)

This directory contains the Windows build entry and Windows-specific checks. The player requires Vulkan 1.2 but does not require hardware ray tracing. The separate RT capability probe is not a launch check.

See the [shared launcher](../../../launcher/README.md) for state, packages, and verification.
The normal no-argument player entry opens the [Windows launcher](../../../launcher/ports/windows/launcher.cpp). It remembers the
selected original `gamedata` directory per user and starts the existing player
with that directory; it does not import a `pal4data` package. Any command-line
arguments bypass the launcher unchanged, including automated and hidden runs.
The settings button opens the existing title settings screen directly.
The independent `单独导入存档` action accepts `.pal4save` without requiring installed
game resources. Its displayed destination is the selected `gamedata` directory's
parent `save` directory, matching the normal player launch. Existing slots are
skipped by default. The import confirmation shows the destination and offers
an explicit overwrite option that first backs up conflicts.
The game cannot be started while an import is in progress.
The launcher uses the shared home layout without loading game assets.
The appearance button cycles through system (default), light and dark. The
launcher stores that choice independently as the per-user DWORD
`Software\OpenPAL4\Launcher\Theme` (0/1/2), without modifying Windows settings.
System mode follows changes to `AppsUseLightTheme` on every launcher page. A missing
value means the Windows default light appearance; unreadable or invalid values
fall back to dark.
It checks for `PALActor.cpk` and `script.cpk` and lists missing files alongside
the selected path. The About view shows the build date and short Git revision,
links to GitHub and Gitee and copies the support group number; Help explains
Windows-specific setup.

Only interactive game launches enable the Windows VK crash recorder. An
unhandled Windows exception or a fatal SDL player exception (exit 4) writes
a small pending record under `%LOCALAPPDATA%/OpenPAL4/windows-vk/reports`.
The record contains the version, time, opaque random ID (filename) and a
failure description (exception code, module basename and offset where
available). It excludes memory dumps, screenshot, saves and gameplay logs.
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

The optional Windows update channel is configured at build time with
`PAL4_WINDOWS_UPDATE_REPOSITORY` (Gitee `owner/repository`) and
`PAL4_LAUNCHER_VERSION` (three-component release version). Startup checks
`https://gitee.com/owner/repository/raw/updates/windows.json` silently.
The shared `updates` branch has one JSON file per channel; HTTP 404 means
no Windows release has been published and clears any stale update indicator.
A verified Release attachment is required before promoting the real manifest
with `python3 tools/ci/promote_update.py windows JSON_PATH`.
An available update is indicated on the launcher by an icon next to the version. Click the version to recheck, or
click the icon for notes. Explicit confirmation in the details view starts
a streaming download with progress. The staged file is read back and checked
against its declared size and SHA-256 before it is made available in the user's
temporary directory. Installation is manual and does not overwrite
the running executable. HTTPS redirects are limited to the Gitee raw and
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
