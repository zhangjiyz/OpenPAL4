# Portable Combat Skill execution

`CombatSkillExecution` binds the shared `SkillSystemDispatch` callbacks to
registered Player and Monster model owners. Construct the `CombatSkillSystemOwner`
first, then create the execution adapter; register each later actor after its
stats are bound. Destroy
the adapter before the SkillSystem, models, or `CombatActorRegistry`; it retains
each registered actor while its property-chain owner is live.

## 连击、解眠与冰蛤召唤

用原版数据运行 `pal4_combat_skill_execution_contract <gamedata>`，覆盖下列三条链路。

- **FUNCTION 9110 / 0x5803B0（5768112）**：原版对第四参数调用 +54h，
  将首参数截断为整数后加到接收者的当前计数 3；不是基本属性 3，也不是 HP。
  玩家与怪物均可写入，普通与快速攻击在各自的 transition 中扣除此计数。
  17103 加 1，7692 → 7693 加 3；复制体试算不得提前修改真人。
  实机可装备注灵「连击」（配方 8070）的剑反复普攻，命中后按 30% 判定
  7019 → 17142 → 17103。单凭地图或闪退截图不能确定触发的是哪条链。
- **FUNCTION 9001 / 0x57FDF0**：读第四参数 +154h 上的事件，匹配后由第三参数
  调用 +108h（0x5897F0）立即施放子技能。不能复用 9000 的 +10Ch 挂载流程。
  在战斗中由另一名角色给处于眠（7315）的队友使用天心葵（3052），
  7254 检查事件 40（EAST_B）等于 4 后执行 7344，清掉对应状态组；
  同组其他状态（如 7313）不应解除。测试隔离了独立的 17064 特效。
- **FUNCTION 9115 / 冰蛤（2701）**：AI 24 的指定技能分支（AiProperty 769–772
  的 APA_SKILL_RATE 为 0.2）可选 5842 → 17022，己方未死亡数量含自身
  不超过 2 时才发出 1 只蟾王（2709）的召唤请求。普通召唤 5840 → 17021
  的上限是 7，召出的仍是冰蛤。测试检查 1、2、3 只时的 summon 消息，
  不替换 AI 掷骰，也不覆盖动作播放和入场。实机在 M09/1 留 1–2 只、
  让冰蛤行动多轮；可用 PAL4_TRACE_COMBAT_STUNT=1 区分是否选中 5842
  与是否出现 combat summon monster=2709 staged=1。

## M01 chain

Original Skill 17006 is permanent (`EXIST_TIME=0xffffffff`, `MUTEX_ID=39`).
Its trigger-1 scalar callback now uses the shared float-584 setter against the
live actor and dispatches the corresponding float-extended change event. The
Player turn adapter accepts an unmodified permanent list with an empty timed
list; timed progression and status-chain turn broadcasts remain separate work.
The updated original-data reset and natural battle paths still require runtime
verification after this change.

The original Monster 2501 / Stunt 15001 path uses Skill 17057 (`FUNCTION=9136`).
It reads event 58 (`EASA_WATER_IMMUNITY`) from the actual target model. The
non-equal branch triggers Skill 17011 through the shared skill event flow. That
record uses callback 9118 to build event 2 (`CA_HP`) in mode 4, scale the target
maximum HP by `-0.15`, and apply the result through the live current-HP setter.
Its attached Skill 17001 uses callback 9000 and the shared RNG to select Skill
17006. Actor virtual 268 behavior is shared `ActorManagerSkillAction`: it
captures the real model property arrays, runs Skill 17006 callback 9105 against
the copied action state, and retains the selected skill context in the Player or
Monster model owner. Stunt rage consumption remains in the Stunt action layer.

Shared callers that already resolved a Skill record use
`CombatSkillSystemOwner::ProcessSkillRecord`. `SkillSystemDispatch` reads the
record's `FUNCTION` callback key at offset 16; that value (for example 9118) is
not a Skill database ID. Top-level requests continue to use
`ProcessSkillById`, which resolves the ID before entering the same shared chain.

Callback 9001 uses `CombatProbabilityOutcomeExtended` and reads the event value
from the registered actor state. Event read/write operations pass the original
1000/2000 schema tokens through `CombatPropertyChainOwner`; `CA_HP` writes use
the model's live HP setter. Slots 316/320 forward through the actor's actual
base/status property chain. Snapshot actor hooks 288/292 and target hooks
316/320 are empty only for the temporary `ActorSkillActionSnapshot` images,
matching the native snapshot adapter; unrecognized callbacks or property writes
remain errors.

`ReadEventPayload` resolves the logical token supplied to a synchronous
`NativeScriptEventRouter` callback. The token expires when that dispatch returns.
The adapter does not expose host pointers through the router.
Call `CleanupActorSkills` before retiring actors or destroying this adapter;
it uses the model-owned cleanup sequence, emits removal callbacks synchronously,
and releases leases held by selected action contexts.

`ProcessActorSkillBatch(actor, trigger, target)` supplies the actual actor's
permanent and timed skill collections to the shared 589780 algorithm. It
preserves permanent-before-timed order, checks the Skill record's `TRIGER`,
and dispatches the original 280/308 and 284/312 notifications around the
existing SkillSystem chain. Entries are read from the owned collections, not a
copied snapshot. Matching source contexts must resolve to live registered
actors; persistent Scene contexts without a Combat owner are rejected.
Mutation of the source collection during a batch is detected and rejected;
original behavior in that case is not yet established. The original-data
contract has been extended with controlled records for order, source context,
and rejection. The updated `pal4_combat_skill_execution_contract` passed
against original game data, including the shared RNG and the batch checks.

## Scope

Only the evidenced M01 callback path is enabled. Unsupported callback families,
extended property mutations, and skill context variants without a model owner
throw. The shared random generator is consumed in callback order and the adapter
reports only draws made through its own execution path. Native timing, action
animation, effects, and full battle equivalence are outside this adapter.

The original-data contract passes for Monster 2501 / Player 1001 using a
prepared PlayerRoster source. It exercises 17057 -> 17011 -> 17001 -> 17006,
the live `CA_HP` write, shared RNG, event payload order, and owned-context
cleanup. Its oracle checks each callback's original `FUNCTION` value. Temporary
snapshot Group4 writes map the 82 condition words present in the 167-word
`GameManagerPropertyState`; actor-only condition words 82 and 83 remain intact.
This validates the SkillSystem slice after a Stunt has dispatched it; it does
not validate Stunt motion, effects, cost, or complete combat.
# Dynamic actor lifetime

The SkillSystem must already be constructed, but `CombatSkillExecution` may
start with an empty registry. It adopts actors already present at construction;
later actors must call `RegisterActor` once after their live stats are bound.
`RetireActor` cleans that actor's skills, releases its property owner, and
rejects retirement while another actor's skill retains it as a context. For
cross-referenced skills, clean the participating actors' skills before retiring
them. Registry removal follows successful retirement. Unknown or unregistered
actor addresses are rejected and do not create property owners lazily.

The original-data contract now includes empty startup, two registrations,
incoming-context rejection, cleanup, retirement, and re-registration with a
new registry identity. The original-data Host contract passed with this
extension; it does not establish a complete Combat session.
