#include "core/combat/combat_normal_attack_effects.h"
#include "core/combat/system_owner.h"
#include "core/combat/combat_actor_event_dispatcher.h"
#include "core/combat/combat_actor_registry.h"
#include "core/combat/portable_combat_actor_state_queries.h"
#include "core/combat/combat_system_manager_events.h"
#include "core/combat/combat_monster_model.h"
#include "core/combat/combat_monster_state_events.h"
#include "core/combat/combat_normal_attack_probability.h"
#include "core/combat/combat_player_model.h"
#include "core/combat/combat_property_chain.h"
#include "core/combat/combat_skill_execution.h"
#include "core/combat/combat_skill_system_owner.h"
#include "core/characters/actor_damage_event_setters.h"
#include "core/characters/actor_manager_action_events.h"
#include "core/characters/actor_manager_attack_events.h"
#include "core/combat/combat_script_task_operations.h"
#include "core/combat/native_skill_numeric.h"
#include "core/combat/normal_attack_effects.h"
#include <array>
#include <bit>
#include <stdexcept>
#include <cstdlib>
#include <iostream>

namespace pal4::portable {
namespace { bool TraceNormalAttack(){static const bool enabled=std::getenv("PAL4_TRACE_NORMAL_ATTACK")!=nullptr;return enabled;} }
CombatPrimaryStateTransition::CombatPrimaryStateTransition(CombatActorRegistry& registry,CombatSkillExecution& skills,
    CombatSkillSystemOwner& system,CombatMonsterStateEvents& events)
    :registry_(registry),skills_(skills),system_(system),events_(events){}
std::uint32_t CombatPrimaryStateTransition::SetPrimaryMotionState(std::uint32_t actor,std::uint32_t value){
    if(value!=0u)throw std::invalid_argument("normal attack only resets primary state to zero");
    auto lease=registry_.Retain(actor);auto& chain=skills_.Property(actor);
    return chain.SetPrimaryStatus(value,
        [&](std::uint32_t group){skills_.CleanupConditionalSkillsFromEvent(actor,group);},
        [&](std::uint32_t previous,std::uint32_t current){
            events_.EmitPrimaryStateChange(actor,std::bit_cast<std::int32_t>(previous),std::bit_cast<std::int32_t>(current));
        });
}
CombatNormalAttackActorServices::CombatNormalAttackActorServices(CombatActorRegistry& r,CombatSkillExecution& s,
    CombatActorStateQueries& q,CombatSystemManagerEvents& m,ICombatPrimaryStateTransition& t)
    :registry_(r),skills_(s),states_(q),manager_(m),transition_(t){}
bool CombatNormalAttackActorServices::ReadyForAction(std::uint32_t actor){
    const auto state=manager_.ActionState(actor);
    return (state==1u || state==2u || state==5u) && states_.SecondaryState(actor)!=3u;
}
std::uint32_t CombatNormalAttackActorServices::PrimaryMotionState(std::uint32_t actor){return states_.PrimaryState(actor);}
std::uint32_t CombatNormalAttackActorServices::SetPrimaryMotionState(std::uint32_t actor,std::uint32_t value){return transition_.SetPrimaryMotionState(actor,value);}
std::uint32_t CombatNormalAttackActorServices::CombatMode(std::uint32_t actor){return states_.CombatMode(actor);}
bool CombatNormalAttackActorServices::BlocksReflectedDamage(std::uint32_t actor){
    if(registry_.Kind(actor)==CombatActorKind::player)return registry_.Player(actor).RoleData().words[7]!=0u;
    const auto* value=registry_.Monster(actor).BaseProperties().Find("PHYSICAL_ATK_RANGE");
    if(!value || !std::holds_alternative<std::uint32_t>(*value))throw std::logic_error("Combat monster attack range source is absent");
    return std::get<std::uint32_t>(*value)!=0u;
}
std::int32_t CombatNormalAttackActorServices::AttackMetric(std::uint32_t actor,std::uint32_t target,std::uint32_t slot){
    (void)registry_.Kind(target);
    if(slot==428u)return registry_.Kind(actor)==CombatActorKind::player?0:registry_.Monster(actor).AttackAddedRage();
    if(slot==432u){
        return std::bit_cast<std::int32_t>(skills_.Property(actor).QueryStat(1u));
    }
    throw std::invalid_argument("foreign Combat attack metric slot");
}
struct CombatNormalAttackEffects::Impl final : INormalAttackActorRuntime,
    INormalAttackEffectRuntime,IActorManagerAttackEventRuntime,IActorManagerActionEventRuntime {
    static constexpr std::uint32_t base=0x80000000u,stride=0x1000u;
    CombatActorRegistry& registry;ChapterCombatSystemOwner& system;CombatSkillExecution& skills;
    CombatNormalAttackProbability& probability;ICombatActorEventDispatcher& events;
    ICombatNormalAttackActorServices& actors;ICombatReactionTasks& reactions;
    bool busy{};
    Impl(CombatActorRegistry& r,ChapterCombatSystemOwner& s,CombatSkillExecution& k,
         CombatNormalAttackProbability& p,ICombatActorEventDispatcher& e,
         ICombatNormalAttackActorServices& a,ICombatReactionTasks& q)
        :registry(r),system(s),skills(k),probability(p),events(e),actors(a),reactions(q){}
    std::uint32_t Id(std::uint32_t address) const {
        if(address<=base || (address-base)%stride)throw std::invalid_argument("foreign normal attack actor");
        const auto id=(address-base)/stride;if(!registry.Contains(id))throw std::out_of_range("retired normal attack actor");return id;
    }
    std::uint32_t DataId(std::uint32_t address) const {
        if(address<340u)throw std::invalid_argument("foreign normal attack data");
        return Id(address-340u);
    }
    std::uint32_t ReadWord(std::uint32_t address) override {
        for(const auto offset:{800u,804u})if(address>base+offset && (address-base-offset)%stride==0u){
            const auto id=Id(address-offset);
            return offset==800u?skills.Property(id).PropertyRoot():(registry.Kind(id)==CombatActorKind::player?1u:2u);
        }
        return system.Memory().ReadDword(address);
    }
    std::uint8_t ReadByte(std::uint32_t address) override{return system.Memory().ReadByte(address);}
    float ReadFloat(std::uint32_t address) override{return std::bit_cast<float>(ReadWord(address));}
    bool HasProperty8(std::uint32_t actor) override{return skills.Property(Id(actor)).AllowsNormalAttack();}
    std::uint8_t NoPropertyTarget(std::uint32_t target,std::uint32_t) override{return static_cast<std::uint8_t>(skills.NotifyImmunityNormal(Id(target)));}
    bool CheckHit(std::uint32_t a,std::uint32_t t) override{const auto result=probability.CheckHit(DataId(a),DataId(t));if(TraceNormalAttack())std::clog<<"normal-attack check-hit source="<<DataId(a)<<" target="<<DataId(t)<<" result="<<result<<'\n';return result;}
    bool CheckFloatProperty(std::uint32_t a,std::uint32_t t) override{const auto result=probability.CheckFloatProperty(DataId(a),DataId(t));if(TraceNormalAttack())std::clog<<"normal-attack check-float source="<<DataId(a)<<" target="<<DataId(t)<<" result="<<result<<'\n';return result;}
    bool CheckDodge(std::uint32_t a,std::uint32_t t,float v) override{const auto result=probability.CheckDodge(DataId(a),DataId(t),v);if(TraceNormalAttack())std::clog<<"normal-attack check-dodge source="<<DataId(a)<<" target="<<DataId(t)<<" extra="<<v<<" result="<<result<<'\n';return result;}
    std::uint32_t TargetMode(std::uint32_t actor) override{return actors.PrimaryMotionState(Id(actor));}
    std::uint8_t DispatchActor(std::uint32_t task,std::uint32_t target,NormalAttackActorBranch branch) override {
        if(TraceNormalAttack())std::clog<<"normal-attack branch task="<<task<<" target="<<Id(target)<<" branch="<<static_cast<unsigned>(branch)<<'\n';
        switch(branch){
        case NormalAttackActorBranch::Attack:return NormalAttackEffects::Attack(task,target,*this);
        case NormalAttackActorBranch::Magic:return NormalAttackEffects::Magic(task,target,*this);
        case NormalAttackActorBranch::Item:return NormalAttackEffects::Item(task,target,*this);
        case NormalAttackActorBranch::Support:return NormalAttackEffects::Support(task,target,*this);
        }
        throw std::invalid_argument("unknown normal attack branch");
    }
    std::uint8_t ActorReady(std::uint32_t actor) override{return actors.ReadyForAction(Id(actor))?1u:0u;}
    NormalAttackDamage CalculateDamage(std::uint32_t a,std::uint32_t t,std::uint8_t mode,NormalAttackDamageKind kind) override {
        const auto value=kind==NormalAttackDamageKind::Physical?probability.Calculate(Id(a),Id(t),mode!=0):probability.CalculateExtended(Id(a),Id(t),mode!=0);
        if(TraceNormalAttack())std::clog<<"normal-attack damage source="<<Id(a)<<" target="<<Id(t)<<" kind="<<static_cast<unsigned>(kind)<<" mode="<<static_cast<unsigned>(mode)<<" main="<<value.main<<" secondary="<<value.secondary<<'\n';
        return {value.main,value.secondary};
    }
    void NotifyAttacker(std::uint32_t a,std::uint32_t t,NormalAttackDamageKind kind) override {
        if(kind==NormalAttackDamageKind::Physical)ActorManagerAttackEvents::PhysicalAttack(a,t,*this);
        else ActorManagerAttackEvents::CriticalAttack(a,t,*this);
    }
    void NotifyTarget(std::uint32_t t,std::uint32_t a) override{(void)ActorManagerActionEvents::ForwardSlot36(t,a,*this);}
    std::int32_t Current(std::uint32_t id,std::uint32_t index){return registry.Kind(id)==CombatActorKind::player?registry.Player(id).CurrentStat(index):registry.Monster(id).CurrentStat(index);}
    void Add(std::uint32_t id,std::uint32_t index,std::int32_t delta){
        const auto sum=std::bit_cast<std::uint32_t>(Current(id,index))+std::bit_cast<std::uint32_t>(delta);
        (void)skills.Property(id).SetCurrentStat(index,std::bit_cast<std::int32_t>(sum));
    }
    std::int32_t Value7(std::uint32_t actor) override{return Current(Id(actor),7u);}
    bool HasProperty12(std::uint32_t actor) override{return skills.Property(Id(actor)).AllowsDamage(0);}
    std::int32_t FloatToInt(float value) override{return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(TruncateSkillFloat(value)));}
    void AddAttackHealth(std::uint32_t attacker,std::uint32_t target,std::int32_t delta) override{
        (void)skills.Property(Id(target)).AddAttackHealth(Id(attacker),delta);
    }
    void AddValue7(std::uint32_t actor,std::int32_t value) override{Add(Id(actor),7u,value);}
    bool BlocksReflectedDamage(std::uint32_t actor) override{return actors.BlocksReflectedDamage(Id(actor));}
    void TransferScaledMetric(std::uint32_t a,std::uint32_t t,float factor) override{(void)ActorManagerActionEvents::TransferMetric8(a,t,factor,*this);}
    void NotifyCombatState(std::uint32_t actor,std::uint32_t code,std::uint32_t other) override{skills.ProcessActorSkillBatch(Id(actor),code,Id(other));}
    std::uint8_t CombatWounded(std::uint32_t t,std::uint32_t a) override{return reactions.RegisterWounded(Id(t),Id(a));}
    std::uint8_t UnchangedTarget(std::uint32_t t,std::uint32_t a) override{return NoPropertyTarget(t,a);}
    std::uint32_t TargetState(std::uint32_t actor) override{return actors.CombatMode(Id(actor));}
    std::uint8_t RegisterFendOff(std::uint32_t a,std::uint32_t t) override{return reactions.RegisterFendOff(Id(a),Id(t));}
    std::uint8_t RegisterMiss(std::uint32_t a,std::uint32_t t) override{return reactions.RegisterMiss(Id(a),Id(t));}
    void Dispatch(std::string_view name,std::span<const std::uint32_t> payload,std::uint32_t mode) override {
        if(mode!=1u || payload.size()!=2u || payload[0]<716u)throw std::invalid_argument("normal attack event payload");
        (void)events.DispatchActorEvent(name,Id(payload[0]-716u),Id(payload[1]));
    }
    void InvokeProperty(std::uint32_t property,std::uint32_t slot,std::uint32_t actor,std::uint32_t target,std::uint32_t second) override {
        if(second)throw std::invalid_argument("normal attack property argument");
        (void)InvokePropertySlot(property,slot,actor,target);
    }
    std::uint32_t InvokePropertySlot(std::uint32_t property,std::uint32_t slot,std::uint32_t actor,std::uint32_t target) override {
        const auto id=Id(actor);auto& chain=skills.Property(id);if(property!=chain.PropertyRoot())throw std::invalid_argument("foreign attack property");
        const std::array args{chain.ActorImage(),target};
        if(slot==36u)return chain.Forward36(id,args,[&]{skills.NotifyImmunityNormal(id);}).eax;
        if(slot==52u)return chain.Forward52(id,args).eax;
        if(slot==56u)return chain.Forward56(id,args).eax;
        throw std::logic_error("unbound normal attack property notification");
    }
    std::int32_t ReadMetric(std::uint32_t a,std::uint32_t t,std::uint32_t slot) override{return actors.AttackMetric(Id(a),Id(t),slot);}
    std::int64_t FloatToInteger(float value) override{return TruncateSkillFloat(value);}
    std::uint32_t AddMetric8(std::uint32_t actor,std::uint32_t bits) override{const auto id=Id(actor);Add(id,8u,std::bit_cast<std::int32_t>(bits));return std::bit_cast<std::uint32_t>(Current(id,8u));}
    std::uint32_t InvokeActorSlot144(std::uint32_t actor) override{return actors.PrimaryMotionState(Id(actor));}
    std::uint32_t InvokeActorSlot148(std::uint32_t actor,std::uint32_t value) override{return actors.SetPrimaryMotionState(Id(actor),value);}
    void HandleEvent14(std::uint32_t,std::uint32_t,std::uint32_t) override{throw std::logic_error("unexpected action lifecycle");}
    std::uint32_t Dispatch(std::string_view,std::uint32_t,std::uint32_t) override{throw std::logic_error("unexpected action lifecycle");}
    void InvokeActorSlot396(std::uint32_t,std::uint32_t) override{throw std::logic_error("unexpected action lifecycle");}
};
CombatNormalAttackEffects::CombatNormalAttackEffects(CombatActorRegistry& r,ChapterCombatSystemOwner& s,
    CombatSkillExecution& k,CombatNormalAttackProbability& p,ICombatActorEventDispatcher& e,
    ICombatNormalAttackActorServices& a,ICombatReactionTasks& q):impl_(std::make_unique<Impl>(r,s,k,p,e,a,q)){}
CombatNormalAttackEffects::~CombatNormalAttackEffects()=default;
std::uint8_t CombatNormalAttackEffects::Handle(std::uint32_t task,std::uint32_t target){
    auto& p=*impl_;if(p.busy || !task)throw std::logic_error("normal attack effects reentered or missing task");
    const auto source=p.ReadWord(task+60u),original_target=p.ReadWord(task+64u);
    auto source_lease=p.registry.Retain(p.Id(source));auto original_lease=p.registry.Retain(p.Id(original_target));
    auto target_lease=p.registry.Retain(p.Id(target));
    if(TraceNormalAttack())std::clog<<"normal-attack handle source="<<p.Id(source)<<" selected="<<p.Id(original_target)<<" target="<<p.Id(target)<<'\n';
    p.busy=true;struct Guard{bool& value;~Guard(){value=false;}} guard{p.busy};
    return NormalAttackTask::HandleActor(task,target,p);
}
}
