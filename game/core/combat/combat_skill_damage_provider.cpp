#include "core/combat/combat_skill_damage_provider.h"
#include "core/combat/combat_actor_registry.h"
#include "core/combat/portable_combat_actor_state_queries.h"
#include "core/combat/combat_formula_catalog.h"
#include "core/combat/combat_monster_model.h"
#include "core/combat/combat_numeric_damage_action.h"
#include "core/combat/combat_player_model.h"
#include "core/combat/combat_property_chain.h"
#include "core/combat/combat_roster.h"
#include "core/combat/combat_skill_execution.h"
#include "core/combat/combat_skill_system_owner.h"
#include "core/characters/actor_damage_accessors.h"
#include <bit>
#include <limits>
#include <stdexcept>
#include <vector>
namespace pal4::portable {
struct CombatSkillDamageProvider::Impl final:ICombatNumericActorAccess,IActorDamageAccessorRuntime {
    CombatSkillExecution& skills;CombatSkillSystemOwner& system;CombatActorRegistry& actors;CombatRoster& roster;
    CombatActorStateQueries states;CombatNumericDamageAction damage;bool bound{};
    Impl(CombatSkillExecution& s,CombatSkillSystemOwner& y,CombatActorRegistry& a,CombatRoster& r,const CombatFormulaCatalog& f)
        :skills(s),system(y),actors(a),roster(r),states(s),damage(f,y.Random(),*this){
        if(!s.Uses(a,y))throw std::invalid_argument("Combat damage owner mismatch");
        skills.BindSkillDamage([this](auto callback,auto record,auto source,auto target){Apply(callback,record,source,target);});bound=true;
    }
    ~Impl(){if(bound)skills.UnbindSkillDamage();}
    std::uint32_t Id(CombatNumericActorHandle a)const{if(!a || a>std::numeric_limits<std::uint32_t>::max() || !actors.Contains(static_cast<std::uint32_t>(a)))throw std::invalid_argument("foreign Combat damage actor");return static_cast<std::uint32_t>(a);}
    std::uint32_t Address(CombatNumericActorHandle a)const{const auto id=Id(a);if(id>0xfffffu)throw std::overflow_error("Combat damage actor address");return id*4096u;}
    std::uint32_t Word(std::uint32_t id,std::uint32_t i)const{return actors.Kind(id)==CombatActorKind::player?actors.Player(id).CurrentPropertyWord(i):actors.Monster(id).CurrentPropertyWord(i);}
    void ValidateActor(CombatNumericActorHandle a)const override{(void)Id(a);}
    std::uint32_t ReadWord(std::uint32_t a)override{const auto id=a/4096u,offset=a%4096u;if(!actors.Contains(id) || offset<340u || offset>=676u || (offset-340u)%4u)throw std::out_of_range("Combat damage property field");return Word(id,(offset-340u)/4u);}
    void WriteWord(std::uint32_t,std::uint32_t)override{throw std::logic_error("Combat damage property is read-only");}
    void WriteByte(std::uint32_t,std::uint8_t)override{throw std::logic_error("Combat damage property is read-only");}
    std::int32_t CallIntGet(std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t)override{throw std::logic_error("unexpected Combat damage getter");}
    std::int32_t CallIntSet(std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,std::int32_t)override{throw std::logic_error("unexpected Combat damage setter");}
    double CallFloatGet(std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t)override{throw std::logic_error("unexpected Combat damage getter");}
    std::int32_t CallFloatSet(std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t)override{throw std::logic_error("unexpected Combat damage setter");}
    std::int32_t Stat(CombatNumericActorHandle a,std::uint32_t i)override{return std::bit_cast<std::int32_t>(ActorDamageAccessors::GetWord344(Address(a),i,*this));}
    std::int32_t CurrentStat(CombatNumericActorHandle a,std::uint32_t i)override{const auto id=Id(a);return actors.Kind(id)==CombatActorKind::player?actors.Player(id).CurrentStat(i):actors.Monster(id).CurrentStat(i);}
    std::int32_t Bonus(CombatNumericActorHandle a,std::uint32_t i)override{return std::bit_cast<std::int32_t>(ActorDamageAccessors::GetWord392(Address(a),i,*this));}
    std::int32_t Element(CombatNumericActorHandle a,std::uint32_t i)override{return std::bit_cast<std::int32_t>(ActorDamageAccessors::GetWord464(Address(a),i,*this));}
    double DamageFactor(CombatNumericActorHandle a,std::uint32_t i)override{return ActorDamageAccessors::GetFloat584(Address(a),std::bit_cast<std::int32_t>(i),*this);}
    double TargetFactor(CombatNumericActorHandle a,std::uint32_t i)override{return ActorDamageAccessors::GetFloat604(Address(a),std::bit_cast<std::int32_t>(i),*this);}
    double SecondaryFactor(CombatNumericActorHandle a,std::uint32_t i)override{return ActorDamageAccessors::GetFloat416(Address(a),std::bit_cast<std::int32_t>(i),*this);}
    double Reduction(CombatNumericActorHandle a,std::uint32_t i)override{return ActorDamageAccessors::GetFloat440(Address(a),std::bit_cast<std::int32_t>(i),*this);}
    std::uint32_t Race(CombatNumericActorHandle a)override{return Word(Id(a),0u);}
    bool HalfDamage(CombatNumericActorHandle a)override{return Word(Id(a),80u)==1u;}
    std::int32_t AddAttackHealth(CombatNumericActorHandle source,CombatNumericActorHandle target,std::int64_t delta)override{
        return skills.Property(Id(target)).AddAttackHealth(Id(source),delta);
    }
    std::int32_t AddCurrentStat(CombatNumericActorHandle a,std::uint32_t i,std::int64_t delta)override{
        const auto id=Id(a);
        const auto sum=std::bit_cast<std::uint32_t>(CurrentStat(a,i))+static_cast<std::uint32_t>(delta);
        return skills.Property(id).SetCurrentStat(i,std::bit_cast<std::int32_t>(sum));
    }
    void TargetFallback(CombatNumericActorHandle t,CombatNumericActorHandle s)override{(void)Id(s);(void)skills.NotifyImmunityNormal(Id(t));}
    std::vector<CombatNumericActorHandle> RelatedTargets(CombatNumericActorHandle t,std::uint8_t)override{
        const auto id=Id(t),element=Word(id,82u);std::vector<CombatNumericActorHandle> result;
        const auto add=[&](std::uint32_t candidate){const auto other=Word(candidate,82u);const bool match=element==0u || element==2u?other==1u:element==1u?(other==0u || other==2u):element==3u || element==5u?other==4u:element==4u?(other==3u || other==5u):false;if(match)result.push_back(candidate);};
        if(actors.Kind(id)==CombatActorKind::player){for(const auto& player:roster.Players())add(player.actor);}
        else for(std::size_t i=0;i<roster.Monsters().size();++i)add(roster.MonsterActor(i));
        return result;
    }
    std::uint32_t CombatMode(CombatNumericActorHandle a)override{return states.CombatMode(Id(a));}
    bool IsNotStateThree(CombatNumericActorHandle a)override{return states.SecondaryState(Id(a))!=3u;}
    void Apply(std::uint32_t callback,std::uint32_t record,std::uint32_t source,std::uint32_t target){
        if(callback!=0x5806d0u && callback!=0x5808e0u)throw std::invalid_argument("unsupported Combat damage callback");
        auto first=actors.Retain(source),second=actors.Retain(target);
        const auto value=[&](std::uint32_t offset){return std::bit_cast<float>(system.ReadSkillWord(record+offset));};
        const CombatNumericSkillAction action{value(20u),value(24u),value(28u),value(32u),value(36u),static_cast<std::uint8_t>(record)};
        if(callback==0x5806d0u)(void)damage.ApplySkill(action,source,target);
        else (void)damage.ApplyMagic(action,source,target);
    }
};
CombatSkillDamageProvider::CombatSkillDamageProvider(CombatSkillExecution& s,CombatSkillSystemOwner& y,CombatActorRegistry& a,CombatRoster& r,const CombatFormulaCatalog& f):impl_(std::make_unique<Impl>(s,y,a,r,f)){}
CombatSkillDamageProvider::~CombatSkillDamageProvider()=default;
}
