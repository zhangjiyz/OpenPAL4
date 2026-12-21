#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <functional>
#include <string_view>
namespace pal4 {class NativeScriptEventRouter;class ICombatActionDispatchRuntime;class INativeCombatTaskDomain;enum class CombatActionKind : std::uint32_t;}
namespace pal4::portable {
class CombatActorRegistry;class CombatSkillSystemOwner;class CombatActorActionEvents;
class CombatSystemManagerEvents;class ChapterCombatSystemOwner;class CombatTaskQueue;
class ActorPlayback;class CombatNormalAttackProcessor;class CombatSkillExecution;
class CombatStageEntry;class CombatFormulaCatalog;
class CombatActorStateQueries;
class CombatMessageActionOwner;
struct CombatPhysicalActionServices {
    std::function<ActorPlayback&(std::uint32_t)> playback;
    std::function<void(std::uint32_t)> begin_effects;
    std::function<void(std::uint32_t,std::string_view)> command;
    std::function<bool(std::uint32_t)> slot_active;
    std::function<void(std::uint32_t)> release_effects;
    std::function<bool(std::uint32_t)> owns_effect_event;
    CombatNormalAttackProcessor* normal_attack{};
    CombatSkillExecution* skill_execution{};
    CombatStageEntry* stage{};
    const CombatFormulaCatalog* formulas{};
    std::function<std::uint32_t()> random;
    std::function<std::uint32_t(std::uint32_t)> secondary_state;
    std::function<std::uint32_t(std::uint32_t)> primary_state;
    std::function<std::uint32_t(std::uint32_t)> combat_mode;
    std::function<bool(std::uint32_t)> actor_ready;
    std::function<float(std::uint32_t,std::uint32_t)> attack_factor;
    std::function<void(std::uint32_t,std::uint32_t)> react_attack;
    std::function<void(std::uint32_t,std::uint32_t)> refresh_motion;
    std::function<std::array<float,3>(std::uint32_t)> formation_position;
    std::function<void(std::uint32_t,std::uint32_t)> set_turn_property;
    std::function<bool()> all_ready;
    std::function<std::uint32_t(std::uint32_t,std::uint32_t)> wounded;
    std::function<void(std::uint32_t,std::uint32_t)> joint_respond;
};
// The borrowed stage, formulas, queries, manager and RNG callback must outlive
// the bound attack services.
void BindCombatPhysicalStateServices(CombatPhysicalActionServices&,CombatStageEntry&,
    const CombatFormulaCatalog&,CombatActorStateQueries&,CombatSystemManagerEvents&,
    std::function<std::uint32_t()> random);
// Real action owner; target/actor records and System share its memory domain.
// PhysicalAttack AMF and skill execution are an explicit unfinished boundary.
class CombatAttackActions final {
public:
    CombatAttackActions(CombatActorRegistry&,CombatSkillSystemOwner&,CombatActorActionEvents&,
        CombatSystemManagerEvents&,ChapterCombatSystemOwner&,NativeScriptEventRouter&,
        std::uint32_t extended_event_owner);
    // The borrowed queue and its registry/SkillSystem outlive this owner. Clear
    // all queued and actor-owned tasks before destroying this action domain.
    CombatAttackActions(CombatActorRegistry&,CombatSkillSystemOwner&,CombatActorActionEvents&,
        CombatSystemManagerEvents&,ChapterCombatSystemOwner&,NativeScriptEventRouter&,
        std::uint32_t extended_event_owner,CombatTaskQueue&);
    ~CombatAttackActions();
    CombatAttackActions(const CombatAttackActions&)=delete;
    CombatAttackActions& operator=(const CombatAttackActions&)=delete;
    [[nodiscard]] ICombatActionDispatchRuntime& CommandRuntime() noexcept;
    [[nodiscard]] bool OwnsProtectionPayload(std::uint32_t token) const noexcept;
    [[nodiscard]] std::uint32_t ProtectionActor(std::uint32_t token) const;
    void BindMagicCommand(std::function<bool(std::uint32_t)> exists,
        std::function<std::uint32_t(std::uint32_t,std::uint32_t,std::uint32_t)> create,
        std::function<bool(std::uint32_t)> owns,
        std::function<void(std::uint32_t)> discard);
    void UnbindMagicCommand();
    void BindPlayerFled(std::function<void(std::uint32_t)> fled);
    void UnbindPlayerFled();
    void EscapeWithSkill(std::uint32_t actor);
    void BindResourceAction(pal4::CombatActionKind,std::function<bool(std::uint32_t)> exists,
        std::function<std::uint32_t(std::uint32_t,std::uint32_t,std::uint32_t)> create,
        std::function<bool(std::uint32_t)> owns,std::function<void(std::uint32_t)> discard);
    void UnbindResourceAction(pal4::CombatActionKind);
    void BindStuntRepeat(std::function<bool(std::uint32_t,std::uint32_t)> can_use);
    void BindPropertyRepeat(std::function<bool(std::uint32_t,std::uint32_t)> can_use);
    [[nodiscard]] CombatTaskQueue& TaskQueue() noexcept;
    // Other task domains borrow this same router-domain owner and must retire
    // their message bindings before CombatAttackActions is destroyed.
    [[nodiscard]] CombatMessageActionOwner& MessageActions() noexcept;
    [[nodiscard]] bool Uses(const CombatActorRegistry&,const ChapterCombatSystemOwner&,
                            const NativeScriptEventRouter&) const noexcept;
    // 54CCB0 creates first, then transfers ownership to the queue.
    std::uint32_t CreateJointAttack(std::uint32_t source,std::uint32_t target);
    std::uint32_t RegisterJointAttackTask(std::uint32_t task);
    void DiscardJointAttackTask(std::uint32_t task);
    void BindPhysicalServices(CombatPhysicalActionServices services);
    void BindQuickDeathServices(std::function<std::uint32_t(std::uint32_t,std::uint32_t)> create,
        std::function<void(std::uint32_t,std::uint32_t,INativeCombatTaskDomain&)> attach,
        std::function<void(std::uint32_t)> cancel);
    void Update(float delta);
    void Clear();
    [[nodiscard]] std::size_t Queued() const noexcept;
    [[nodiscard]] std::uint32_t OwnedChild(std::uint32_t actor) const;
    // 563C10 clones the Player's owned CheckProtect template; a zero result
    // means the actor or a suitable target is not ready.
    std::uint32_t CreateRepeatFollowup(std::uint32_t actor);
    std::uint32_t RegisterRepeatFollowup(std::uint32_t task);
    void DiscardRepeatFollowup(std::uint32_t task);
    // Both Player and Monster AI can publish Flee without a Player replay child.
    std::uint32_t CreateAiFlee(std::uint32_t source);
    bool IsAiFlee(std::uint32_t task) const;
    // AI publishes a single normal attack; it does not assign a Player replay child.
    std::uint32_t CreateAiAttack(std::uint32_t source,std::uint32_t target);
    std::uint32_t RegisterAiAttack(std::uint32_t task);
    void DiscardAiAttack(std::uint32_t task);
private:
    struct Impl;std::unique_ptr<Impl> impl_;
};
}
