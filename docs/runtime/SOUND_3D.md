# Portable 3D sound command owner

`Sound3dServices` owns voice identities and a generation-tagged command queue.
It reads and validates original `gamedata\\PALSound\\*.wav` resources and
forwards the original emitter position, loop count, maximum distance and minimum
distance to the platform. Position changes and suspend/resume retain the same
handle. Completion or failure retires that handle; stale generation events are
ignored. `IsPlaying` reflects the requested state while commands are in flight.

The platform must drain commands in order, spatialize voices using its own
backend, and report completion or failure. The host must stop active voices
before destroying the owner. This module does not choose an attenuation curve,
provide a listener, connect a platform backend, or implement the GOB tick.
`SceneObjects` binds the sound owner, shared gameplay CRT stream, real camera, clock,
distance, movement and clump services through `BindSceneSounds`. Once bound,
its `Advance` uses
`GobSound::TickAndMaybePlay3D`, and `SetSceneSoundActivity` invokes the shared
GOB suspend/resume lifecycle. `UnbindSceneSounds` and `SceneObjects` destruction
stop each GOB voice without consulting the backend callback. The sound owner
must outlive `SceneObjects`. A backend readiness callback is required
and checked before these operations. These hooks are not yet connected by
ChapterHost or a platform audio backend. Before binding, the existing portable
scene frame path continues without GOB sound; explicit scene sound activation
fails until services are bound.
The delay uses the existing 0x6683C0 reconstruction and reseeds/draws from the
shared gameplay CRT stream, including one draw for equal bounds. Ownership
classification for 0x6683C0 remains open.

`OpenAlSound3d` is a native platform backend for the command queue. It requires
an explicit OpenAL distance model, consumes mono PCM8/PCM16 WAV, and keeps the
same OpenAL source across pause/resume. The caller supplies listener and source
coordinates already transformed into OpenAL space and must deliver commands on
the backend's owning thread. `AL_SOFT_callback_buffer` streams finite repeats
from one immutable PCM allocation without mixer-thread allocation or
poll-triggered restarts. Polling retires completed sources and reports the
generation and handle.
The distance model and output have not been established as Miles-equivalent.

## Source pressure in the shared backend

`ChapterCombatAudio::Pump` drains queued commands before polling. A burst can
therefore find the source pool full even if some sounds already finished.
OpenAL Soft reports this as `alGenSources AL_OUT_OF_MEMORY` (0xA005; 256
voices in the incident). The capacity is not a gameplay constant.

The reconstructed Miles path `Audio3DSample::PlayWithDistances` (0x65C320)
returns 2 for a null sample handle. It does not abort the session. In the
asynchronous backend, only a source allocation reporting that error triggers
an early poll. Retry once if any completed sources were reclaimed. Otherwise,
or if the retry also runs out of sources, report `failed` for the new
generation/handle and continue draining the queue. Do not evict active or
paused voices. No PCM buffer is allocated for the rejected voice. Invalid
WAV data and unrelated OpenAL errors still raise exceptions.

`pal4_openal_sound_3d_contract` exercises this with a real loopback pool:
fill the advertised mono + stereo capacity, keep one source paused, reject
the excess play, advance the mixer without polling, and verify that the next
play reuses the finished sample's slot. After stopping all loops the entire
pool must be available again. The separate default-device portion can run
headlessly with `ALSOFT_DRIVERS=null`.

## Historical backend bring-up (wave16)

OpenAL Soft 1.24.3 commit `dc7d7054a5b4f3bec1dc23a42fd616a0847af948`
provides CMake target `OpenAL::OpenAL`. Android arm64 Release builds with NDK
27.2.12479018 and OpenSL using `ALSOFT_UTILS=OFF`, `ALSOFT_EXAMPLES=OFF`,
`ALSOFT_TESTS=OFF`, and `ALSOFT_BACKEND_OBOE=OFF`. Integration, listener
updates and actual device playback remain pending.

The standalone pal4_portable_sound library contains shared sound_asset.cpp
(original filesystem reader and WAV inspector) and sound_3d.cpp. Both Scene
and script link it, so Scene does not depend on the script VM for sound.
Linux/Android command and SceneObjects lifecycle contracts pass, including
backend loss followed by destructor-generated stop. The scene test uses a
controlled WAV/camera/math/movement/backend; it is not audible original-game
spatialization acceptance. Result commands/hashes are in
H:/PAL4/artifacts/android-mainline-wave16/final-results.json.

## Native backend build (wave17)

The optional CMake flag PAL4_PORTABLE_OPENAL builds pal4_portable_openal_sound
and the explicitly requested pal4_openal_sound_3d_contract target. It requires
CMake3.26+ because pinned upstream uses BUILD_LOCAL_INTERFACE; default core
builds keep the option off and require no network/dependency change.
OpenAL Soft1.24.3 is pinned to commit dc7d7054a5b4f3bec1dc23a42fd616a0847af948;
the source archive SHA256 is
dd733d74c33b106b90f83a0e0e9917b39aa401162ff8da23d7948615dcb92ef7.
PAL4_OPENAL_ARCHIVE accepts a local copy under the same hash check. Upstream
LGPL license and source remain in the fetched dependency; no modified upstream
algorithm is introduced here. A future distribution must preserve that license.

Android x86_64 O2g builds and the emulator null backend contract pass: exact
PCM finite repeat/cursor bytes, same-source suspend/resume/position/stop,
completion, and unsupported stereo rejection. Finite repetitions use the
allocation-free AL_SOFT_callback_buffer mixer callback, not polling restarts.
The platform must select an explicit OpenAL distance model and supply listener
and source coordinates in the same system. Miles attenuation equivalence,
actual device waveform and game listener/SceneObjects activation remain open.
The production Android/SDL apps do not enable this optional backend yet; the
independent contract is not evidence that GOB environmental sounds are audible.
Results: H:/PAL4/artifacts/android-mainline-wave17/android-openal-results.json.
