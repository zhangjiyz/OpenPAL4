# Video playback boundary

`MoviePlayer` is the narrow playback interface used by the SDL ChapterHost
media coordinator. It owns decoding, frame production and pause/speed state;
the coordinator owns archive selection, script completion and graphics handoff.
The SDL Vulkan build selects one factory. Windows and Linux use libmpv;
Android, iOS, macOS and Switch use the FFmpeg Bink adapter. The latter reads
the package member directly and mixes the movie into SDL_mixer. It can own
the output for standalone playback, but must reuse an existing game mixer.
Destruction removes the movie callback before freeing its audio stream and
before the coordinator restores scene audio.

## Single-output movie regression

Android 0.1.13 reports included `Audio device already open` before the first
video frame. The prior Android player opened a second SDL audio device while
the game mixer was active. Commit `c696fac58` switched it to the shared mixer;
`277906b75` moved that implementation into this common FFmpeg boundary. This
source history does not by itself verify the original devices.

`game/ports/android/tests/movie_mixer_contract.cpp` is an offline host contract
using the original `VideoB.cpk` and SDL's dummy audio driver. Build it with
the FFmpeg movie player/decoder, package reader, SDL2, SDL2_mixer and FFmpeg,
then pass the package path as its only argument. It pre-opens and mutes the
game mixer, plays `1L.bik` and `2L.bik`, validates decoded frames, audible
PCM, pause/speed and post-movie game-mixer playback. It never opens a window.

For a red/green comparison, use isolated source/build directories: copy the
current contract into the same relative location in an isolated checkout of
the parent of `c696fac58` (the contract did not exist there). Only in that
isolated copy, point the include and namespace at the old Android movie
player and link its decoder;
the legacy direct-device open should fail on a single-output SDL backend.
Compile the unmodified contract against the current FFmpeg movie player
for the green case. SDL dummy backend behavior differs by build, so a red
result is valid only when the backend actually rejects a second output; use an
Android single-output device if it permits multiple outputs. Both runs must
use the same original package, decoder libraries and audio backend. The host
contract alone does not establish Android device playback or visual parity.
