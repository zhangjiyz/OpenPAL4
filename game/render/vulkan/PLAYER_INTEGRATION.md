# SDL player integration status

### Scene resolution and native UI

The launcher and live display menu share a per-device percentage (50/67/75/85/100).
Use the projection viewport for layout and input, and the active extent for
raster offsets, frame copies and scene effects. At less than 100%, only the
main scene viewport and render area shrink. The scene resolves into the top
left of the presentation image. Before the first Rml draw (or the final overlay
for a frame without Rml), copy that rectangle to a non-overlapping scratch image,
linearly expand it back to the display, and load the result for a native UI pass.
Offscreen targets keep their requested size. Changes take effect at a frame
boundary. If transfer destination usage, linear blitting or scratch allocation
is unavailable, the actual scale reported with scene/output sizes is 100%.

Run pal4-vulkan-composition-draw-test with the usual game data, shaders,
UI root and log, followed by 0 or 4 for MSAA. It compares Q01 and actor
pixels, native HUD edges, resize, video, depth, captures and fades. A no-UI
terminal capture is compared pixel-for-pixel with the centered 320x240 crop
of a 400x240 presented frame: after endFrame, use the projection viewport,
not the smaller pre-upscale scene viewport. Append --tablet after the MSAA
argument to request a 1366x1024 scene with a 2732x2048 HUD. The test checks
the reported effective dimensions and logs native fallback separately; a
fallback run does not exercise upscaling. This tests rendering dimensions,
not performance on an iPad.

### Switch: synchronous BSP submission

The private BSP batch records the bounds of its own successfully prepared
vertex slice (including all draws of a merged slice). On the main color pass
only, a default single-material atomic with identity LTM and unchanged identity
UVs can use the exact projected identity product and six homogeneous support
planes. Uncertain bounds fail open. Material tint, lightmap, winding, cutout
threshold, texture revision checks and GPU page ownership stay live. Animated
UV restoration, custom callbacks, observers, deferred draws, nested skin runs,
the sky and auxiliary targets retain their normal submission paths.

Run `pal4_vk_static_scene_run` for the packet math and scope contract. For a
device comparison use the same M19/1 gate save, binary settings and shadow
mode, including both staircase directions. Check BSP CPU time separately
from present timing; compare the masked edges, lightmaps and sky at both
landings. Do not infer a speedup from the culling test alone.

For a bounded, prewarmed scene cache with no outstanding staging transfers,
spread stale-owner checks over successive passes. The resume key is a copy,
not a map iterator. Revision and sampler checks at lookup remain immediate.
Pending uploads, pressure and low-memory mode retain full scans. Never
advance eviction past the frame-slot lifetime guard.

### Switch: fragmented actors and UI image reuse

The normal distance shortcut groups eligible actors beyond 450 world units.
At 128 or more Atomic bindings, retain the per-part alpha order instead.
When the first such part enters a sorted skin run, switch the rest of that
run to streamed vertices: alternating transforms otherwise flush the range
cache repeatedly. The next independent run starts in normal mode. Compare
Q04/CN11 and CN11Y at the same duration, including both turns and idle time.

A UI raster can retain one retired single-level RGBA8 image (up to 512 KiB)
with its view and linear clamp sampler. Reuse requires the same extent, no
pending upload and normal memory mode. The new draw still uploads every
pixel and writes its descriptor. This is not a texture atlas or permission
to reuse an active frame's image.

### Earlier player checks

2026-12-01: At 1280×720 with original shadows, the Windows VK hidden
M01/1 replay ran both scripted battles with tenfold combat speed enabled,
returned to the scene twice and finished the story sequence at 11100. The
replay restored living party members' health in the second battle to reach
its scripted result. The reported invalid render target dimensions did not
recur. The renderer now records the dimensions and Vulkan frame counters if
the same exception occurs again.

The M01/1 right-drag replay turned the camera 360 degrees in five-degree
increments. It recorded zero camera-distance reversals during those holds
after matching the native camera-relative collision bounds. The Windows
SDL dialogue replay also verified that Ctrl+F10 advances normal dialogue and
that the current page waits for input after turning tenfold speed off.
The in-game menu replays used SDL mouse and keyboard input to switch away
from Queue, verify the inventory return and right-click paths, open Options,
cancel the exit dialog, then reopen the menu and confirm return to the title.
The M01/1 arena-cache test read `item001` from the original CPK, confirmed
its explicit persistence flag and rebuilt the arena's object and map owners.
The consumed herb stayed unavailable and the explored map mask survived the
restore. This is a state test using the original config, without a rendered
walk through the cave boundary.

2026-12-01: The Windows Vulkan title About action now uses the shared
`IntroductionPage` model and Rml Introduction view, populated from the
original Introduction database. The Windows hidden `--test-about-input` replay
verified SDL keyboard entry from the title, scrolling and record navigation,
two-stage Escape, and reopening from the title. Mouse and controller routing
are wired and still need interactive verification.

`--hidden --test-about-input` drives the actual title menu with SDL key events,
then follows the existing About input-driver checks for initial record,
scrolling, record and group navigation, and two-stage Escape. It reopens About
through the returned title menu, closes it again, and reports
`test About SDL title/input/reopen passed` only after the menu owner is live.
The test exits nonzero on a mismatch or 30-second timeout and cannot be mixed
with direct New Game or a loaded save.

Windows VK title regression cases use ordinary SDL keyboard input.
`--test-title-load M01/1` opens the saved-game list, confirms the first valid
slot and waits for its actual scene to load. `--test-title-exit` dispatches
the real Exit action. Both cases passed in `vk-title-suite-032210`, along
with the About and Cast open/close replays.

`--test-movie-title-input` uses a private copy of settings with only the
first film unlocked by the opening script. The replay opened Movie, played
the original Pal4A through the Vulkan video output, skipped via Escape,
returned to the same preview and closed the directory separately. The
original movie directory uses the logical imageset `biaoti30`, stored as
`biaoti3_0.imageset`. Movie completion and Escape both restore the directory.

`--test-picture-title-input` uses a copy of unlocked original settings.
On Windows VK, holding Shift switches the Settings slot to Picture just as
on the native RmlUI menu. The replay opened the gallery with Shift, viewed
original picture 01 and returned through the preview to the title. Both
gallery replays passed in `vk-gallery-and-departure-032708`.

`run_title_suite.ps1` reran all eight original title actions with one
executable hash in `vk-title-suite-055427`. The Windows Settings action
also passed its SDL Audio/VoiceEnabled change, Apply and return to title.
A separate process reopened the same private profile and read the persisted
voice value. Display settings were unchanged. This suite establishes the
title actions and settings persistence. It does not compare their pixels
against Inject.

The same-save cave combat wheel comparison in
`vk-m01-pointer-camera-062752/m01-command-camera-paired.png` uses actual
phase-4 source observations. Inject and VK both report camera target
`[13,20,-2]`, angles `[178,14,0]` and distance 452. Eye coordinates agree
to the recorded precision. The original 800×594 client reports view
window `[0.5,0.37125]`; the VK 800×600 frame reports `[0.5,0.375]`.
The Inject snapshot repeats memory reads for consistency. It is not a
held or atomic sample with the screenshot, and the two encounters use
different natural monster counts and pose times.

The Inject original comparison in `inject-vk-pixel-035941` captures actual
pixels from the original executable with CSB mode. It records the live title
tree, opens the real saved-game list using its Load button, and captures both
original states on the secondary 3840×2160 display. The test restored the
prior 1920×1080 desktop mode. The title pair uses the original 800×594
client and a Vulkan 800×600 render, with independent animation timing.
The isolated GPU test submitted six original ZJM_trans faces. Clockwise
culling discarded all cloud pixels. The opposite setting rendered the
original textured cloud faces, and now applies only to that transparent
layer. The retained 120-frame GPU regression passes, and
`title-cloud-comparison.png` includes original, before and after captures.
`vk-load-paired-081901848/load-inject-vk.png` compares the live list with
identical slot-zero bytes. The SDL load test captures the list and
confirmation through the player renderer before sending the confirm key.
The SDL list originally used single page numbers. Both Save and Load now
obtain the slot-range labels from GameString 205–214, following
`LoadWindowElements::SetPageLabel` and `SaveWindowElements`. The fixed VK
capture shows 1–10 through 91–100. The original list was opened by mouse
and the VK list by keyboard.

`vk-load-paired-083850064/load-confirmation-inject-vk.png` compares both
actual confirmation states on that save. The native load flow uses
`CommonDialog` with Yes and No visible. SDL now uses that same layout and
its 273-design-pixel message frame, with the text and buttons laid out by
the existing message-height adjustment. The previous SDL `CommonDialog2`
frame was 285 design pixels wide with different text and button offsets.
Both captures show the selected row border. VK confirmed and entered M01/1.

`inject-m01-scene-042845/m01-same-save-comparison.png` pairs live Inject
and Vulkan captures after loading identical slot-zero bytes in M01/1.
The actor, cave geometry, minimap and save-point effect are visible in both
captures. Particle samples differ with elapsed time. The original
`portrait/BtnHelp`, `minimap/BtnSkill` and `minimap/BtnMarker` are visible
in its HUD snapshot and missing from that earlier Vulkan capture.
`vk-help-flow-050440` verifies the restored Help button, the original
Help layout and content, persistent read status, and return to Scene.
The Marker button and V now create and place the original M001 actor and
M_001 effect. In `vk-marker-input-060447`, each input increased the actual
Vulkan world membership count and started an instance of M_001 in M01/1.
The shared ArenaSkillState contract passes capacity, retirement and hide
and restore checks with a test backend. A Vulkan device-recreation test
and paired Marker visuals remain open. The first-array scene Skill button
and C input now reach Tianhe's original OM05 trap. In
`vk-trap-input-063936`, the original slot-zero cave save began at 60 rage.
Four SDL C inputs each spent 15, started WF032 and placed a live world
object. The fifth showed original GameString 0x6C for two seconds without
creating an object. Active trap records and world membership reached zero
after the original lifetime and fade. The SDL audio output was a dummy
device. The same save in Inject at `inject-m01-snare-064313` produced
60→45→30→15→0→0 after discrete C presses. Its last press shows the
original insufficient-rage hint above four placed traps. Continuous test
key holds could trigger additional original casts and were excluded from
the discrete comparison. Mouse activation, live monster contact and
other role actions remain open.

The Windows `pal4-windows-vulkan` target builds `../../app/sdl/main.cpp`
with `PAL4_SDL_VULKAN`. That shared loop owns chapter, combat, system,
save/load and normal SDL input. `SdlPlayerPlatform` supplies the Vulkan
window, frame presentation, RmlUi and resize handling through the
`GraphicsContext`, `FramePlatform` and `UiFrameService` interfaces. The
chapter drawing boundary can draw the UI before submitting a scene frame.
Player replays in this document exercise that Windows executable. The
composition smoke exercises the platform owner in isolation.

Before promoting the experimental Vulkan player, the following work remains:

1. Complete the remaining RmlUi System pages and their gameplay actions, and
   verify the combat UI through the shared player loop.
2. Replace remaining GLES-specific scene-lighting, screenshot and UI services.
   Vulkan uses the centered 800×600 source coordinates for RmlUi input,
   with responsive documents extending to the window edges. Menu frames can
   be captured directly; a chapter can request a
   deferred copy before its frame submits. Both paths still require ongoing
   real-game regression after changes to frame composition.
3. Extend movie, loading and screen transition regression to device failure
   and resize handling. The Vulkan software-decoder presentation and movie
   preview return are already exercised by hidden replays.
4. Complete scene lightmaps, fog, transparent ordering, filtering, shadow
   projection and auxiliary passes. Optimize geometry and texture lifetime.
5. Optional experiment only (never a player startup requirement): build acceleration structures from the live world/actors, dispatch hardware
   ray queries for water and composite the result in the real scene. The
   shader/probe alone do not constitute ray-traced water.
6. Verify main and side routes and normal
   interaction end to end. Verify desktop Linux and other platforms in their own
   regression runs.

`PAL4_VULKAN_PLAYER=ON` declares `pal4-windows-vulkan` from the shared
`sdl_game/main.cpp` control flow. It requires Windows x64 SDL2_mixer and
libmpv development packages. Hidden runs on original game data verified:

- Loading real saves into M01/1 and Q04/CN06, and moving in CN06 through the
  shared route-input driver. The original event loaded CN07 and advanced its
  introductory script to a wait; the entire cutscene remains unverified.
- Opening System with an SDL pointer click on the HUD, reading four Role
  records, 31 inventory rows with item details and 15 Mission rows, and
  closing the menu to return to CN06.
- Selecting an existing slot in System Load and confirming it through SDL
  input. The runtime replaced the session and restored the same CN06 save
  with its controller and HUD enabled.
- Writing an empty slot through System Save in CN06, then reloading the
  generated archive in a separate process. The 98×75 PNG and the restored
  scene, story, player position, leader, controller and HUD were checked.
  This run started from an existing save in a scene without monsters or pets.
- GPU readback for scene composition, pre-UI capture with preserved depth,
  effect rendering, 256-bone CPU skinning, and shadow texture processing
  and BOX projection. These component tests cover their stated contracts;
  full visual parity and the complete main and side routes remain pending.
- `pal4-vulkan-combat-screen-contract` initialized the original 15 combat
  screen handlers, cleared and read back the Vulkan offscreen target, and
  verified resource teardown. In-game battle entry and command execution
  still need runtime coverage.
- `pal4-vulkan-combat-pages-contract` used the original Combat Action layout
  and SDL pointer input to dispatch target selection through the real command
  selector. It also checks the shared ending page after an interrupted card
  animation. The per-battle window restores the original panel positions and
  HP, MP and rage bar widths on retirement. Otherwise the next battle would
  treat the last animation frame and depleted bars as its layout defaults.
  The contract is not a full battle replay.

`--no-shadows` is an explicit temporary player option: it omits player/NPC
shadow resources and tree/character shadow rendering. The default uses the
original shadow policy and has been exercised in hidden M01 and Q04 runs.

## Windows keyboard and mouse

- Keyboard or mouse input shows the pointer. Gamepad input and right-button
  camera dragging hide it.
- WASD moves along the current camera's horizontal axes during free movement.
- Hold the right mouse button and drag to orbit. Drag down to look down and
  up to look up. Releasing the button, leaving the window or losing focus ends
  the drag.
- Scroll up to zoom in or down to zoom out through the four gamepad distance
  presets for the current camera mode.
- Ctrl+F10 toggles between 1× and 10× gameplay speed. The game advances in
  normal-size steps up to the next presentation boundary. Cutscene videos use
  the same multiplier. Dialogue choices and confirmations still take input.

## System Magic

The System toolbar, F4 and the chapter script's Magic request open the shared
RmlUi Magic layout. The page uses the current party, original Magic and Stunt
catalogs, and original permission entries. Keys 1–6 select the categories.
The arrows browse characters or rows, and Enter activates the selected
learning action. Learning spends the party member's actual points and updates
the same skill collection queried by the story. Escape returns to the System
toolbar, where a second Escape restores the scene. Field casting still needs
its own target selection and effect services.

## Combat command lists

The action wheel opens the original Magic, Stunt and Property layouts. Magic
and Stunt show the current combat actor's learned records, their descriptions,
and live MP, rage and other required resources. Property shows the current
usable inventory with the original category order and quantities. Keyboard
arrows, ordinary pointer input and the mouse wheel browse a selector. Escape
or the right mouse button returns to the action wheel.

Confirming an enabled record closes its selector and submits the actor and
original record ID to the shared Combat command owner. That owner selects the
target and executes the action. Browsing or cancelling a selector leaves the
actor's resources and the inventory untouched.

## Windows player settings

The title screen opens the shared RmlUi settings page from the lower-right
button. Keyboard and controller can navigate rows and change values. Page
Up/Down and the shoulder buttons change tabs. Enter or A activates the
selection, and Esc or B returns to the title screen.

Display changes apply at a frame boundary and save to
`player-display-settings.ini` under the selected save root. A saved display
choice is restored on interactive launch. Explicit startup dimensions, full
screen, and uncapped flags override the corresponding saved values without
rewriting the file. Audio, voice and scene view distance use the portable
game settings owners. Rows without a live binding are disabled.

Windows Vulkan defaults to the shared modern gamepad configuration. The left
stick steers movement relative to the camera and the right stick orbits it.

## Scene memory effect

All Vulkan players use the shared Scene CG lifecycle for script effect 11.
The renderer composites the bundled OldTV translation over the world before
the interface. The same frame can then be retained for scene snapshots.
Scene and combat check the installed `2d.cpk` OldTV fingerprint. A readable,
nonempty variant (even LF rather than CRLF) emits a warning and uses the
bundled shader instead of terminating the script. No external FX is executed.
Missing or unreadable resources, GPU errors and unsupported explicit profiles
are not covered by this fallback. Verify with the scene CG and combat screen
GPU contracts against both stock and modified OldTV data.

## Title credits

The Information button opens the original CastWindow with Introduction records
17 (credits) and 18 (related websites). Arrow keys navigate or scroll the active
text panel; Escape closes the panel and then the page. `--hidden --test-cast-input`
drives the title and both records through SDL input and checks close and reopen.
The Windows VK hidden run on 2026-12-01 passed these checks.

The title Quiz uses the original GameQuestion table and shared answer rules.
All-correct completion updates and saves the corresponding PalTest result;
the source result text, tutorial 11, and WA23 success sound are routed through
the title presentation services.
