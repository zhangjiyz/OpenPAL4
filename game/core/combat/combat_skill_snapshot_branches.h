#pragma once

#include "core/characters/actor_manager_skill_action.h"
#include "core/combat/combat_float_comparison_event.h"
#include "core/combat/combat_conditional_event_dispatch.h"
#include "core/combat/combat_probability_calculator.h"
#include "core/combat/combat_probability_outcome.h"
#include "core/combat/native_skill_numeric.h"
#include <bit>
#include <stdexcept>

namespace pal4 {
// The temporary 8430E8 receivers have real +108h/+10Ch skill methods but
// empty notification slots. Nested checks must advance the combat RNG without
// publishing immunity events, attaching skills or damaging the live actors.
template<class Host>
class CombatSnapshotBranches final : public ICombatFloatComparisonEventRuntime,
    public ICombatConditionalEventDispatchRuntime,
    public ICombatProbabilityOutcomeRuntime, public IActorManagerSkillActionRuntime {
    Host& host;
    // Give the calculator a zero-based current-state view. In the native port
    // the borrowed snapshot pointer does not include an actor vtable.
    struct Conditions final : ICombatProbabilityRuntime {
        Host& host;
        const ActorSkillActionSnapshot& state;
        Conditions(Host& h,std::uint32_t actor):host(h),state(h.Resolve(actor)){}
        std::uint32_t ReadWord(std::uint32_t offset) override { return state.conditions.at(offset/4u); }
        std::uint32_t RandomNumber() override { return host.RandomNumber(); }
        std::uint32_t GameDatabase() override { throw std::logic_error("unexpected snapshot probability table"); }
        float FloatArrayElement(std::uint32_t,std::uint32_t) override { throw std::logic_error("unexpected snapshot factor"); }
        std::int32_t ActorStat(std::uint32_t,std::uint32_t) override { throw std::logic_error("unexpected snapshot stat"); }
    };
    std::uint32_t ReadWord(std::uint32_t a) override { return host.ReadWord(a); }
    std::uint32_t RandomNumber() override { return host.RandomNumber(); }
    std::int32_t FloatToInt(float v) override {
        return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(TruncateSkillFloat(v)));
    }
    std::uint32_t FindSkill(std::uint32_t id) override { return host.LookupSkill(id); }
    std::uint32_t LookupEvent(std::int32_t id) override { return host.LookupEvent(id); }
    bool ElementExists(std::uint32_t actor,std::int32_t id) override {
        return host.Resolve(actor).HasMutex(id);
    }
    double ReadEventValue(std::uint32_t event,std::uint32_t state) override {
        return host.SnapshotEventValue(event,state-340u);
    }
    void OnEqualZero(std::uint32_t,std::uint32_t) override {}
    void Dispatch(std::uint32_t source,std::int32_t id,std::uint32_t target) override {
        if(const auto skill=FindSkill(static_cast<std::uint32_t>(id)))
            host.ProcessCopiedChain(skill,source,target);
    }
    std::int32_t ApplyOutcome(std::uint32_t target,std::int32_t id,std::uint32_t source) override {
        return ActorManagerSkillAction::Process(target,static_cast<std::uint32_t>(id),source,*this);
    }
    bool CheckRandom(std::uint32_t actor,std::uint32_t index) override {
        Conditions state(host,actor);
        return CombatProbabilityCalculator::CheckPrimaryRandomCondition(0u,index,state);
    }
    bool CheckRandomExtended(std::uint32_t actor,std::uint32_t index) override {
        Conditions state(host,actor);
        return CombatProbabilityCalculator::CheckSecondaryRandomCondition(0u,index,state);
    }
    std::uint32_t CurrentState(std::uint32_t actor) override { return host.Resolve(actor).conditions[75]; }
    ActorSkillActionSnapshot CaptureState(std::uint32_t actor) override { return host.Resolve(actor); }
    void ProcessSkillChain(std::uint32_t skill,ActorSkillActionSnapshot& source,
                           ActorSkillActionSnapshot& target) override {
        host.ProcessNestedCopy(skill,source,target);
    }
    void InvokeSpecial(std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t) override {}
    void InvokeFollowup(std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t) override {}
    std::uint32_t ProcessComplexList(std::uint32_t actor,std::uint32_t skill,
                                     std::uint32_t source) override {
        // Trigger 1 is immediate on adoption, but only on the temporary copy.
        if(ReadWord(skill+8u)==1u)host.ProcessCopiedChain(skill,source,actor);
        return 1u;
    }
public:
    explicit CombatSnapshotBranches(Host& owner):host(owner){}
    void Process(std::uint32_t callback,std::uint32_t skill,std::uint32_t source,std::uint32_t target) {
        if(callback==0x581430u)CombatFloatComparisonEvent::Process(skill,source,target,*this);
        else if(callback==0x581380u)CombatConditionalEventDispatch::Process(skill,source,target,*this);
        else if(callback==0x57fd80u)(void)CombatProbabilityOutcome::Process(skill,0u,source,target,*this);
        else throw std::invalid_argument("unknown snapshot branch");
    }
};
} // namespace pal4
