# Vulkan player options adapter

`VulkanPlayerOptions` maps the existing player-settings rows to the SDL
ChapterHost's live settings owners. Music and sound use the original global
audio levels and a caller-supplied callback that updates the active mixer.
Dialogue voice updates the portable settings file read by DialogServices and
the original settings byte. Scene distance updates the original settings word
and the active distance owner when a scene exists; later scene loads apply the
same saved word.

On Windows, Android and Switch, open **设置 → 游戏 → 增强功能：野外遇怪后续播场景音乐**
and choose **应用设置**. The default is off. The shared `FieldBattleMusicResume`
row updates `ChapterHost::settings.field_battle_music_resume` only after
`pal4-port.set` is written. No Android launcher preference or original global
settings byte mirrors it. The enabled form uses bit 2 of the options word
at byte 12 in the 64-byte P4ST v6 or v7 file; v1–v5 load with this flag clear.
Without a quality override, disabling the music option writes v5 again.

**设置 → 显示 → 帧率上限 / 各向异性过滤** are shared by the SDL/Vulkan
player on Windows VK, Linux, macOS, iOS, Android and Switch. Apply and
restart the game to use them. Android uses the launcher's display preferences;
other hosts use `pal4-render.cfg` in the local settings directory, not P4ST
or individual saves. Missing or invalid values use the defaults.

- **不限制** (default), **30**, **60**, **90**, **120 FPS**: limit presentation
  only. The software cap does not override VSync or the display refresh rate.
- **关闭** (default), **2×**, **4×**, **8×**, **16×**: apply anisotropy to
  linear-filtered scene materials only. Unsupported devices retain normal
  filtering; smaller limits clamp the active value, not the saved preference.
  The runtime log reports requested and active values at startup.

**设置 → 显示 → 画质档** is shared by the VK platforms, including
devices whose display mode is managed by the system. With no explicit choice
(P4ST v1–v6), Android uses **流畅远景** and other platforms use **完整远景**.
Applying a changed GraphicsQuality row writes v7: bit 3 of the options word
selects reduced detail. Unrelated changes preserve an unset override.
This option limits distant small masked objects in dense scenery layers;
it does not change the scene clip distance, actor simulation or MSAA.

For an enabled field encounter, the monster handoff captures the current
scene track and position. At victory (`combat_over` result 1), the VK sound
adapter runs the scene initializer instead of starting `wa15.mp3`. It seeks
only when the selected loop matches the bookmark. Missing positions or a
different scene track use the normal scene start. Leaving rewards does not
initialize the track again. Preparation and reward sound effects are untouched.
Scripted battles and disabled encounters keep their original result cues;
escape (2) still uses `wa15.mp3` and defeat (0) uses `wa16.mp3`. Their scene
restore, if the game returns to the field, stays at the original return point.
Run `pal4_chapter_scene_music_original_contract <path-to-script.cpk>` for the
M01 result/return queue and bookmark regression cases.

Action-bar selection, automatic saving, tutorial toggling and controller
customization remain disabled because their live SDL consumers are not wired.
Disabled or malformed updates are rejected before changing settings. The
caller must pass the full draft returned by `Read`, apply display changes via
the separate display adapter, and report any persistence or mixer error.

The Switch title opens the same settings view and uses its private
`pal4-port.set` for dialogue voice and the field battle music preference. Directional buttons and the left stick
select or adjust settings, L/R switch tabs, and confirm/back activate or
close. The Display tab reports that Nintendo Switch manages screen output.
Switch does not submit display changes or create a separate display profile.
Hold L on the title to access the separately unlocked Picture entry.

The shared title flow uses `VulkanTitleSettingsPlatform` for display
capabilities, startup restoration, mode enumeration and display changes.
Windows delegates these to its SDL window and Vulkan presentation adapter.
Switch implements system-owned display and keeps its launch presentation mode.

`game/tests/vulkan/player_options_tests.cpp` covers settings updates, portable voice
and field battle music roundtrips, the original distance word, unsupported values and incomplete
drafts with an injected mixer callback. It is a host contract; actual SDL
mixer output and the displayed settings screen require integration tests.
## Private live relocation

Launch Windows Vulkan with `--test-live-teleport --save-root <isolated-test-root>`.
To inspect a moving obstacle without changing its behaviour, also pass
`--hidden --test-obstacle-trace <original-object-name>`. The test logs
`obstacle-live.jsonl` about every 40 ms in the live field: leader position and
HP, the obstacle's registered collision transform, and immediate/timed status
call counts. A timed-status start is not evidence of subsequent HP loss.
Repeat the option for several distinct names to trace them without reloading
the scene. One name emits an `obstacle` value; multiple names emit an
`obstacles` map keyed by name. An absent object is represented by `null`.

`--test-store-trade-only` may accompany a hidden `--test-store` route when the
store also offers a quest. It tests the real buy/sell UI without activating
the quest; the default store tests retain their existing quest checks.
The normal save root cannot be used.

Run one app instance per test root. In its `commands` folder, stage a text
file containing `ID WORLD/AREA STORY X Y Z` and atomically rename it to
`teleport.request`. Use a new nonzero numeric ID per command and wait for
`teleport.ID.ack.json` before submitting the next. The response contains the
status, reason and grounded position. Retry a rejected request with a new ID
after the scene is ready. If the app exits with `teleport.processing` still
present, keep that file with the test evidence and use a fresh test root.

The command accepts only the exact current scene and story during free
control and snaps the leader to nearby primary collision ground. Requests
during a held jump or an active jump return `jump_in_progress`; retry after
landing and resuming normal movement. Continue with ordinary input and the
normal save UI to test the resulting encounter.
With normal combat diagnostics, the live relocation run continues after
successful battles without a stop-story value. Use an explicit story target
only when the run should exit at that checkpoint.

With `--test-story-speed-10x`, live waypoint sessions keep free-field timers
at normal speed even between waypoints. Scripted cutscenes remain accelerated.
Live waypoints still pass movement through the normal field controller while
background scripts run; locked controls and active dialogs still block movement.
