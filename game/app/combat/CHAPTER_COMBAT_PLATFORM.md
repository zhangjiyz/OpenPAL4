# Chapter Combat platform

`ChapterCombatPlatform` assembles the existing Start, Ready, SystemManager AoE,
prepare-event and scene-frame owners around caller-supplied live SDL services.
It does not create fallback UI, audio, input, actor, or system services. The
constructor rejects absent readiness providers and binds the application state
only after the manager and prepare subscribers are installed.

The prepare payload uses a strict late binding to break the real dependency
cycle: Ready is constructed before Start, while the AoE and prepare event
owners require Start's actual registry and manager. The proxy has no event of
its own and rejects publication until the real owner is installed.
The same pattern lets the application create the real input callback after
Start exists. Its factory must retain all hover and target dependencies for
the callback's lifetime.

The frame binding follows shared `CombatSceneFrame`: when waiting or inactive,
it prepares the current Scene camera and device frame, binds the original
frame token, allows `ChapterWorldFrameRuntime` to process the actual arena,
then renders Combat UI/console in the same frame. Active Combat instead uses
the existing Combat frame owner. Render dimensions, matrix and readback are
borrowed only during `ChapterApplicationStates::RenderScene` dispatch.
After the active frame owner ends the device frame, `PhaseFrame` consumes it
with `RenderDevice::present`; the borrowed-context device does not swap the SDL
window. The later SDL blit/swap remains outside this adapter. The waiting Scene
branch already presents through its Scene renderer and must not present twice.
The SDL UI routes Enter to the Combat UIFrameManager only when Combat is the
current state and neither the original CommonDialog Choice nor the tutorial
modal is visible. Tutorial confirmation uses its actual CEGUI BtnOk rectangle
and pointer events, so its registered callback closes the page and later
retires the script waiter. The Scene
platform must verify that its enabled UIFrameManager and the input manager are
the same owner. `ChapterCombatUiFrameManager` provides this bridge against the
actual `ChapterUiFrameManager`, including the original +545 enable operation.

The platform must outlive `ChapterApplicationStates` dispatch and all borrowed
services. After the actual Combat Leave and world release, unbind the script and
Scene result consumers, shut down the application state, and call `Close`
while the application and platform dependencies still exist. Close unbinds the
scene and renderer, prepare completion, and manager subscribers. Destroy the
platform before its renderer, effects, event router, and system owners.

The platform constructs the production `CombatActorStartFactory` and its
`CombatActorEffectOwner` against Start's registry, the live PlayerRoster and
the caller's SkillSystem and Combat EffectPlayback. It checks that the cold
owner uses the same SkillSystem, that its RNG is the factory RNG, that prepare,
render and actor attachments use the same Combat effect group, and that the
group is not the Scene effect group. `ActorStart()` and `ActorEffects()` expose
these exact owners to the gameplay and retirement composition. The render
adapter synchronizes actor attachments before its existing physical-attachment
hook and the group's timed update. The actual End owner must clear effects and
retire attachment entries after 52DE40 cleanup and before actor unregister;
platform Close only verifies and retires remaining empty entries.

The platform owns the shared animation queue in the cold owner's actual
console image. `ChapterCombatStartConsoleServices` executes the original reset
order with that queue, CombatCamera and console subscriptions. The reset event
has a synchronous four-byte payload in the System's logical memory. The host
Start adapter invokes the shared Combat UI Show path and checks the real loaded
world lease. Roster/game-manager operations still require their actual owners;
animation activities must also be supplied by their real owner.

`ChapterCombatFactory` now creates and retains this owner in the ordinary SDL
application with live manager, Combat UI/input, audio, frame-update and cleanup
services. The required render hook must
synchronize all active Physical command attachments before every Combat effect
advance. The 2026-11-12 original-save0 route reached a real M01 encounter,
rendered successive active Combat frames and entered phase 4. The first real
SDL confirmation was handled, but the original combat tutorial remained modal;
attack, ending and return to the maze are not yet accepted. Current evidence and
the remaining first failure are tracked in [CHAPTER_MAINLINE](../../../docs/runtime/CHAPTER_MAINLINE.md).

`ChapterCombatEffects` provides a reusable owner for the Combat effect group,
its manager identity, prepare playback and librw camera factory. It uses the
same `EffectObjectCounts::cylinders` counter as playback and requires the real
resource loader, audio, random and prepare settings from the application.
Consumers must retire subscriptions and drain effects before `Close`.
`ChapterCombatAudio` owns a real OpenAL spatial service and listener; the
application explicitly chooses its distance model and calls `Pump` each frame.
Both owners are constructed by the ordinary Linux application's factory.
HOST runs use dummy audio, which does not verify physical sound output.

`ChapterCombatApplication` owns both services, the production SDL input and
`ChapterCombatPlatform` together. Its factory must provide the actual render,
scene, UI, task and manager dependencies; it validates that the returned System,
effect group, listener and prepare service are the same owned instances. The
application configuration binding is shared with prepare settings and bound
transactionally by the platform. The SDL loop must forward events, dispatch the
pointer while the Combat camera is active, and pump audio. This composition has
been built and used by the ordinary Linux main route described above.

The Platform owns the CombatTaskQueue, created after Start has created its
actual actor registry and using the same SkillSystem. Gameplay borrows that
queue and must retire its task domains before Platform closes. Start resets and
cleans queued tasks through the queue's original ScriptTaskQueue implementation
without deleting actor-owned children.
The queue may exist before the actor action domains; it rejects unowned task
identities until their real domains are bound. `CombatAttackActions` can borrow
that same queue and binds its action domain for its lifetime. Clear the queue
and release actor-owned children before destroying a borrowed domain.

`ChapterCombatBattleSession` assembles the real staged-actor stats, target,
physical attack, reaction, death and actor-frame owners around this shared
queue. `ChapterCombatBattleFlow` adds the AI, Stunt, turn and ActionEnd owners.
The `PAL4_TEST_PRODUCTION_BATTLE` HOST branch exercises those production owners
with controlled Player commands and the original M01 encounter, then uses the
existing Combat UI EndSequence and End owner. This branch requires a rebuilt
HOST target and has not yet been verified as ordinary application gameplay.

`ChapterCombatLiveEnding` borrows the staged battle, End owner and render hooks.
Victory input and the defeat timer both request an end; its owner calls `Tick`
after the entire Combat frame returns to retire borrowers and execute the real
EndSequence. The hooks must be bound before constructing this companion and
remain live through its teardown. The defeat path still needs an end-to-end run.

`EffectSystemRegistry` owns the active group index and stores the native
enabled, scale and camera fields in the real System image. Enabling requires a
started process registry, a real camera and an atomic-array cleanup service;
disabling clears the actual playback and unregisters the group. The SDL
registry keys each group by its `ObjectMemory` shared address-space identity and
system token, so equal logical addresses in independent domains do not collide.
`ChapterCombatGameObject` routes shared 53E1A0 initialization and its matching
deinitialization to that registry and the actual screen catalog. The process
must register its other live groups in the same registry and supply its actual
game identity, current camera slot and atomic cleanup. The factory supplies
these bindings; original-data lifecycle evidence and its scope are listed in
[CHAPTER_MAINLINE](../../../docs/runtime/CHAPTER_MAINLINE.md).

The production inventory overload borrows the live `EquipmentInventory` owner
and resolves its current collection at `CreatePlayers`; the older span overload
is retained for fixtures and requires stable backing storage. The actor-start
contract forces the inventory to reallocate after Start construction before
using the live owner. This contract is separate from ordinary encounter acceptance.

`host_services_tests.cpp` covers the real shared queue, activity
advance/deletion, camera setup, console subscription reset and event payload.
This focused service contract is separate from ordinary encounter acceptance.

### Skill-owned attachments

Original 0x52C5C0 calls 0x52E740 before dispatching `ae_add_skill`. The live
Combat route replaces the actor's handle keyed by Skill ID, using the resource
and hook at Skill +68/+84. This is independent of both the stunt's casting
task and callback 9132's +100/+116 target effect. 0x52C610 calls 0x52E8E0
before `ae_remove_skill`; the actor releases the matching handle, not other
actors' copies. No new timer or forced replay is needed.

For 五灵归宗, Stunt 5522 invokes Skill 7421 and installs permanent Skill 7445
(`H_TM05.3`, `hook_ef_pos`). The headless
`pal4_combat_skill_execution_contract <gamedata>` uses the original database,
model and effect package to check creation, 600 playback ticks at 60 Hz and
removal through 17093 (9135). This checks lifetime, not screen composition.

### Debug one-hit kills

The optional third argument to `ApplyPartyDebug` sets a transient flag on
each live Combat player, off by default. Physical hits and numeric skill/magic
damage (including splash) carry the attacker into `AddAttackHealth`. After
damage shields and conversions, only a living monster losing HP to a flagged
player receives a zero-HP write through the existing health/event path.
Misses, fend-off bookkeeping, recoil, healing, resource costs, scripted HP
writes and encounter results are not overridden. The original-data
`pal4_combat_property_chain_contract <gamedata>` covers the toggle, party and
monster direction, scripted writes, blocking, conversion and death state.

### AI Flee ownership

Original 0x5607E0 checks command capability 5 and forwards the acting character
to 0x5675B0. This includes AI-controlled players. Classify the resulting task
by its creation path, not actor kind, so AI naming, publication and cancellation
all use the Flee domain. Manual Flee remains separate. The existing sequence
selects the player/monster branch and resolves success or failure normally.
`pal4_combat_actor_start_contract <gamedata>` exercises both sides and both
normal/quick tasks, including release of unpublished actor leases.
