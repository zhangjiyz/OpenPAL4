# Combat Player model

`CombatPlayerModel` owns a Player-local model cache and a copy of the Scene
`PlayerSlot`'s role ID, equipment
instance slots and currently represented `PlayerProgress`. Referenced inventory
instances are validated and copied with their original equipment records. The
Scene source also owns four Role texts, eight scalar words and five wounded
sounds. `GameDataRoleRecord::Initialize/NormalizeAndValidate` supplies defaults
and the normalized role index. The shared `0x538660` Role-copy section transfers
these values to Combat, which validates and uses the copied model name. The
source must be a prepared Scene player; the event receiver must outlive its use.
The shared model pool owns the resource source and must outlive its caches.

Resolve `RA_MODEL` **after** preparing each Scene player on every battle entry.
Do not retain a costume in a long-lived platform binding or treat a legitimate
costume change as evidence of a modified save. Replaying the pre-0.1.40
binding with the original assets reproduces both stale 101 → 102 and
102 → 101 mismatches for role 1001. The costume section of
`combat_actor_start_tests.cpp` exercises normal and quick battles, including
the partial return from Qionghua, without reloading the session.

`CombatPlayerModelCache` checks out real resources from the same `CombatModelPool` as
Monster bindings, uses `ActorManagerPlayerAnimationCache::Activate/FindOrLoad`,
and retains checked-out children in the Player-local cache after current model
deactivation. `Close` returns each child to the shared pool. A required injected
equipment service performs the Player activation's `0x539EA0` step; tests use a
controlled receiver and do not establish real equipment binding. Activation errors
retain the published current model and association for explicit retirement, and
the partially initialized model cannot be viewed. Model switching remains
unbound. Player stage events and world child ownership are connected in wave12;
see [world integration](COMBAT_WORLD_SCENE.md). Roster binds the cache after actor
registration and requires the equipment activation service. Model and playback
access reject before activation; no eager duplicate resource is loaded.

At the held Q01 Player 1001 checkpoint, all eight Role words match the original.
The nine Role texts also match after decoding: original game strings use CP936,
whereas `OriginalPlayerData` and the portable Role catalog use UTF-8. In
particular, the original `RA_NAME` bytes `d4 c6 cc ec ba d3` and portable bytes
`e4 ba 91 e5 a4 a9 e6 b2 b3` both decode to the same name; they are not byte
identical. This encoding boundary is separate from the field-copy semantics.

`ScenePlayerCombatSource` owns two 84-word records and timed/permanent context
lists. `ScriptSkillCollection::Initialize` and `GameDataStructureState` establish
their original constructor defaults; Role and existing Scene progress populate
the available fields. `PlayerRoster::Prepare` creates the source and
`PlayerEquipment` refresh updates its numeric data. Health state is maintained
using the shared health rule. Nonzero Scene element bonuses explicitly reject
until their source path is bound. Scene health-change event routing remains
unimplemented; the data update itself is not a notification implementation.
`PlayerProgress` remains the Scene numeric projection; Combat rejects a transfer
if its supported values disagree with the source records, so an untracked direct
projection write is not silently copied. Scene party priority is record word 82
in both copies. Player initialization, explicit party order and leader swaps
update it through the shared `0x4404D0` setter; Combat checks both copies against
the Scene priority before transfer. Original `0x4404D0` is game-side ownership
review required; its two writes are shown in the original export.

Combat copies the records and context lists through the actor-state subset of
`ActorManagerPlayerDataTransfer::CopyFromSource`. The copied health state seeds
`CombatLiveStats` without emitting an event. All ten extended integer writes use
the shared validator and event path; HP/SP/MP alone are clamped. Combat properties and equipment are independent
copies; changes do not silently mutate the Scene owner. The Combat model now
owns the copied timed/permanent skill contexts plus contexts adopted by the
bounded Combat Skill execution path. `CombatSkillExecution::CleanupActorSkills`
removes them through the model lifecycle and releases leases for contexts that
name registered actors. Copied external context identities remain borrowed and
their original owners must outlive use.

### Extended integer writes during 搜囊探宝 and 凌空摘星

The Player setter (vtable +0x44, `0x56D560`) accepts slots 0–9 and returns
the index without dispatch for out-of-range writes. `0x440350` writes word
`51 + slot` of the current property image. The model delegates both assignment
and addition to [CombatLiveStats](COMBAT_LIVE_STATS.md) instead of maintaining
a narrower second list of allowed fields.

韩菱纱's 103/104 T01 and T02 animation bindings identify `H_TH01.1` and
`H_TH02.1`. Original stunt 5507 runs 7407 → 17044; 5508 runs 7408 → 17045
→ 7401. On a successful roll, 9107 (`0x5801F0`) and 9108 (`0x5802D0`)
clear the **target's** item/count and money slots (0/1 and 2), even when
already empty, then separately clear the base words at +0xD0/+0xD4/+0xD8.
Rejecting the Player write before the unchanged-value check used to abort
the whole skill. Neither target selection nor loot transfer rules change here.

`pal4_combat_skill_execution_contract <gamedata>` uses both original records
with seed 3 and a Player target. It checks the two rolls, the cleared slots
and the 7401 damage dispatch, not an actual damage formula or the reason the
field reports reached a Player. `pal4_combat_player_model_tests <gamedata>`
checks direct slot updates, deltas, unchanged values and event payloads.

Original `ActorManagerPlayerDataTransfer::CopyFromSource` copies both 336-byte
actor records, timed/permanent skill collections, equipment and other Player
state. Scene now owns the initialized empty collection state for the five arrays
at `+0x938`, five property collections at `+0x988`, and the two arrays at
`+0x9D8/+0x9E8`. The shared `0x538660` collection-copy section copies them in
original order into Combat-owned values. Nonempty collection elements and their
portable producers are not implemented; the copy rejects nonempty values rather
than dropping them. Actor tail words remain unbound. The Player `+0x938`
collection has original skill producers including
`Script_PlayerAddSkill` (`0x5D5F00`) and `Script_PlayerForbidenSkill`
(`0x5D7F90`), but those producers are not connected to portable Scene state.
The latter uses the collection's `+0xB0` array at Player `+0x9E8` (its
begin/end/capacity words are at collection `+0xB4/+0xB8/+0xBC`); it is not one
of the five arrays beginning at Player `+0x938`. AddSkill inserts into the fixed
sorted array at Player `+0x9D8`. The original `script.cpk` Q01, M01 and script modules contain
no system-call instructions for AddSkill (145) or ForbidenSkill (204), so their
registration alone does not establish a first-chapter call path.
At the held Q01 checkpoint, a read-only identity-checked inspection of all twelve
original container descriptors found zero begin/end/capacity pointers. The first
ten marker words were 43; they are not interpreted as elements or copied as
host allocator state. `PlayerManagerSlot::Construct` constructs the first two
groups and initializes both tail descriptors, while its reset path clears the
indexed and learned values. This is evidence for this checkpoint and initial
empty state, not for nonempty collection behavior.
The Player-specific `0x538BC0` rebuild uses the shared original sequence and
the six owned equipment snapshots, preserving and clamping current values before
refreshing health. It accepts empty skill collections and equipment without
skill effects; other skill paths reject before mutation. `CombatSkillExecution`
supports the first M01 chain (`17057 -> 17011 -> 17001 -> 17006`), including
9136/9000/9001 callback dispatch and live CA_HP updates; it does not implement
general Player skill producers, result writeback to Scene, or arbitrary skill
effects. Stunt cost and action timing remain owned by their separate action
systems. Player stage entry has module-level integration; full ChapterHost battle
entry and production activation services remain pending.
Scene garb and favor mutation producers are not implemented. Until they are,
the Role copy represents initialized Scene data; an alternate model request or
out-of-sync Role record rejects rather than inventing a model transition.
Original `0x52E2E0` was classified `OWNERSHIP_REVIEW_REQUIRED`; the existing
game-specific transfer is the evidence for these boundaries.

At the held Q01 checkpoint, a read-only original Player actor comparison and
portable initialization plus the observed equipment calls `(0, 3586)` and
`(0, 3501)` matched all 84 base words and all 84 current words exactly. The
comparison uses `H:/PAL4/artifacts/android-mainline-wave6/original-player-source.json`,
`portable-equipped-player-sources.jsonl` and
`equipped-player-source-differences.json`. This is one Player at that checkpoint;
it does not establish skill/context equivalence, full Player transfer or Combat.

The original-CPK contract constructs level-one 1001/1002 sources, loads both
actual models and textures, compares both records and controlled skill contexts,
compares original 1001/1002 Role texts, scalars and sound slots, and tests
controlled death/revival, equipment refresh and independent lifetime.
Its event receiver, skill contexts and equipment assignment are controlled
fixtures using original records; it does not execute a fight or prove full entry.
