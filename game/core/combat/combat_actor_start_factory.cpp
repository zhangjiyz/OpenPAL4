#include "core/combat/combat_actor_start_factory.h"
#include "core/combat/combat_actor_effect_owner.h"
#include "core/combat/combat_actor_start_motion.h"
#include "core/combat/combat_player_source_preparation.h"
#include "core/combat/combat_monster_alive_events.h"
#include "core/combat/combat_skill_execution.h"
#include "core/combat/combat_model_binding.h"
#include "core/combat/combat_player_model_cache.h"
#include "core/combat/combat_property_chain.h"
#include "core/characters/actor_manager_effect_setup.h"
#include "core/characters/actor_manager_combat_actor_motion.h"
#include "core/characters/actor_manager_player_scene_transition.h"
#include <map>
#include <stdexcept>

namespace pal4::portable {
struct CombatActorStartFactory::Impl {
    struct Actor { bool monster{}, stats{}, skills{}, motion{}; };
    CombatSkillSystemOwner& system; pal4::RandomNumberGenerator& random;
    const PlayerRoster& players;ICombatActorStartHost& host; CombatActorRegistry* registry{};
    pal4::NativeScriptEventRouter* router{};ICombatSchedulingContext* context{};
    CombatSystemManagerEvents* manager{};
    std::unique_ptr<CombatMonsterAliveEvents> alive;
    std::unique_ptr<CombatMonsterStateEvents> events;
    std::unique_ptr<CombatSkillExecution> skills;
    CombatActorEffectOwner* skill_effects{};
    std::unique_ptr<CombatActorStartMotion> motion;
    std::map<std::uint32_t,Actor> actors;
    bool service_live{};
    Impl(CombatSkillSystemOwner& s,pal4::RandomNumberGenerator& r,const PlayerRoster& p,ICombatActorStartHost& h)
        :system(s),random(r),players(p),host(h){}

    struct Entry final : pal4::IActorManagerEffectSetupRuntime {
        Impl& owner; CombatSystemManagerEvents& manager; CombatStageEntry& stage;
        std::uint32_t actor, image, slot; bool player;
        pal4::IActorManagerEffectSetupRuntime& effects;
        Entry(Impl& o,CombatSystemManagerEvents& m,CombatStageEntry& s,
              std::uint32_t a,std::uint32_t pos,bool p)
            :owner(o),manager(m),stage(s),actor(a),image(o.motion->ActorImage(a)),slot(pos),player(p),effects(o.host.Effects(a,image)) {
            if(!image || image>UINT32_MAX-1308u)throw std::invalid_argument("invalid Combat actor image");
        }
        void WriteByte(std::uint32_t a,std::uint8_t v) override {effects.WriteByte(a,v);}
        void WriteWord(std::uint32_t a,std::uint32_t v) override {
            if(a==image+828u) manager.SetActionState(actor,v);
            else if(a==image+832u) manager.SetTurnCount(actor,v);
            else throw std::out_of_range("Combat entry word");
        }
        std::uint32_t ReadWord(std::uint32_t a) override{
            if(a!=image+808u)throw std::out_of_range("Combat entry child word");
            const auto child=effects.ReadWord(a);
            const bool active=player?owner.registry->Player(actor).HasModelChild():
                owner.registry->Monster(actor).HasModelChild();
            if(child!=(active?image+0x800u:0u))throw std::logic_error("Combat entry child image mismatch");
            return child;
        }
        void InvokeActorSlot(std::uint32_t a,std::uint32_t op,std::uint32_t arg) override {
            if(a!=image)throw std::invalid_argument("foreign Combat entry actor");
            switch(op) {
            case 24u:
                if(arg!=slot || (!player && owner.registry->Monster(actor).Slot()!=slot))
                    throw std::logic_error("Combat entry slot mismatch");
                if(player)(void)owner.registry->Player(actor).SetMirroredStageSlot(arg);
                else (void)owner.registry->Monster(actor).SetMirroredStageSlot(arg);
                break;
            case 584u: if(player)owner.skills->ResetPlayerSkills(actor);
                       else owner.skills->ResetMonsterSkills(actor); break;
            case 276u: if(player)(void)owner.skills->RebuildPlayerStats(actor);
                       else (void)owner.skills->RebuildMonsterStats(actor); break;
            case 572u: if(player)stage.JoinPlayer(actor);else stage.Join(actor);break;
            case 396u: owner.motion->Update(actor,arg);break;
            case 548u: if(player)owner.alive->BecomePlayerAlive(actor);
                       else owner.alive->BecomeAlive(owner.registry->Monster(actor),actor);break;
            default: throw std::out_of_range("unsupported Combat entry slot");
            }
        }
        void ResetEffect(std::uint32_t a,std::uint32_t h) override{effects.ResetEffect(a,h);}
        pal4::ActorEffectHandle LoadBottomEffect(std::uint32_t a,std::uint32_t f,std::string_view h) override{return effects.LoadBottomEffect(a,f,h);}
        pal4::ActorEffectHandle LoadNamedEffect(std::uint32_t a,std::string_view n,std::string_view h) override{return effects.LoadNamedEffect(a,n,h);}
        void StoreEffect(std::uint32_t a,pal4::ActorEffectHandle h) override{effects.StoreEffect(a,h);}
        void ResetTemporary(pal4::ActorEffectHandle h) override{effects.ResetTemporary(h);}
        std::uint32_t ModelId(std::uint32_t a) override{return effects.ModelId(a);}
    };
    struct Services final : ICombatActorStartServices {
        Impl& owner;CombatSystemManagerEvents& manager;
        Services(Impl& p,CombatSystemManagerEvents& m):owner(p),manager(m){}
        ~Services() override {
            if(!owner.actors.empty())std::terminate();
            if(owner.skill_effects){owner.skills->UnbindActorEffects(*owner.skill_effects);owner.skill_effects=nullptr;}
            owner.motion.reset();owner.skills.reset();owner.events.reset();owner.alive.reset();
            owner.registry=nullptr;owner.router=nullptr;owner.context=nullptr;owner.manager=nullptr;owner.service_live=false;
        }
        void ValidateReady() override{owner.host.ValidateReady();}
        void PreparePlayerSource(std::uint32_t index) override{(void)CombatPlayerSourcePriority(owner.players,index);}
        void PrepareMonster(CombatMonsterModel& model,std::uint32_t actor) override {
            if(&owner.registry->Monster(actor)!=&model)throw std::invalid_argument("foreign Combat Monster");
            auto [it,inserted]=owner.actors.emplace(actor,Actor{true});
            if(!inserted)throw std::logic_error("Combat actor already prepared");
            (void)owner.events->BindMonster(actor,model);it->second.stats=true;
            owner.skills->RegisterActor(actor);it->second.skills=true;
        }
        void PreparePlayer(CombatPlayerModel& model,std::uint32_t actor) override {
            if(&owner.registry->Player(actor)!=&model)throw std::invalid_argument("foreign Combat Player");
            auto [it,inserted]=owner.actors.emplace(actor,Actor{});
            if(!inserted)throw std::logic_error("Combat actor already prepared");
            owner.skills->RegisterActor(actor);it->second.skills=true;
        }
        void InitializeMonster(CombatMonsterModel&,std::uint32_t actor,std::uint32_t slot,CombatStageEntry& stage) override {
            owner.motion->Bind(actor,slot,stage);owner.actors.at(actor).motion=true;
            Entry entry(owner,manager,stage,actor,slot,false);pal4::ActorManagerEffectSetup::Initialize(entry.image,slot,entry);
        }
        void ApplyMonsterEntrySkill(std::uint32_t actor,std::uint32_t skill) override {
            // 0x5334A0 still applies 17020 after me_new_added when all six slots
            // are occupied. The reserve owns +892 and its skill-effect tree
            // (0x52C5C0) even though it has no stage motion or model child.
            if(owner.skill_effects && !owner.actors.at(actor).motion)
                (void)owner.skill_effects->Setup(actor,owner.motion->RegisteredImage(actor));
            owner.skills->ApplySelfStatus(actor,skill);
        }
        void InitializePlayer(CombatPlayerModel&,std::uint32_t actor,std::uint32_t slot,CombatStageEntry& stage) override {
            owner.motion->Bind(actor,slot,stage);owner.actors.at(actor).motion=true;
            Entry entry(owner,manager,stage,actor,slot,true);pal4::ActorManagerEffectSetup::Initialize(entry.image,slot,entry);
        }
    };
};
CombatActorStartFactory::CombatActorStartFactory(CombatSkillSystemOwner& s,pal4::RandomNumberGenerator& r,const PlayerRoster& p,ICombatActorStartHost& h)
    :impl_(std::make_unique<Impl>(s,r,p,h)){}
CombatActorStartFactory::~CombatActorStartFactory(){if(impl_->service_live || !impl_->actors.empty())std::terminate();}
std::unique_ptr<ICombatActorStartServices> CombatActorStartFactory::Create(CombatActorRegistry& registry,
    pal4::NativeScriptEventRouter& router,CombatSystemManagerEvents& manager,ICombatSchedulingContext& context) {
    auto& p=*impl_;if(p.service_live || !p.actors.empty())throw std::logic_error("Combat actor factory already active");
    p.motion.reset();p.skills.reset();p.events.reset();p.alive.reset();p.registry=&registry;p.router=&router;p.context=&context;p.manager=&manager;
    p.alive=std::make_unique<CombatMonsterAliveEvents>(registry,router,manager,context,
        [&p](auto actor) -> CombatPropertyChainOwner& {return p.skills->Property(actor);});
    p.events=std::make_unique<CombatMonsterStateEvents>(registry,router,context,*p.alive);
    p.skills=std::make_unique<CombatSkillExecution>(p.system,registry,router,p.random,p.events.get());
    auto* effects=p.host.SkillEffects();
    if(effects){p.skills->BindActorEffects(*effects);p.skill_effects=effects;}
    try{
        p.motion=std::make_unique<CombatActorStartMotion>(registry,*p.skills,context);
        auto services=std::make_unique<Impl::Services>(p,manager);p.service_live=true;return services;
    }catch(...){if(effects){p.skills->UnbindActorEffects(*effects);p.skill_effects=nullptr;}throw;}
}
void CombatActorStartFactory::PrepareRetirement(){
    for(const auto& [actor,state]:impl_->actors)if(state.skills)impl_->skills->CleanupActorSkills(actor);
}
std::size_t CombatActorStartFactory::RetainedActorLeases(std::uint32_t actor) const {
    const auto it=impl_->actors.find(actor);if(it==impl_->actors.end())return 0;
    return static_cast<std::size_t>(it->second.stats)+static_cast<std::size_t>(it->second.skills);
}
void CombatActorStartFactory::RetireMonster(CombatMonsterModel& model,std::uint32_t actor){
    auto& p=*impl_;auto it=p.actors.find(actor);if(it==p.actors.end())return;
    if(!it->second.monster || &p.registry->Monster(actor)!=&model)throw std::invalid_argument("foreign Combat Monster retirement");
    if(it->second.motion){p.motion->Retire(actor);it->second.motion=false;}
    if(it->second.skills){p.skills->RetireActor(actor);it->second.skills=false;}
    if(it->second.stats){p.events->RetireMonster(actor);it->second.stats=false;}p.actors.erase(it);
}
void CombatActorStartFactory::RetirePlayer(CombatPlayerModel& model,std::uint32_t actor){
    auto& p=*impl_;auto it=p.actors.find(actor);if(it==p.actors.end())return;
    if(it->second.monster || &p.registry->Player(actor)!=&model)throw std::invalid_argument("foreign Combat Player retirement");
    if(it->second.motion){p.motion->Retire(actor);it->second.motion=false;}
    if(it->second.skills){p.skills->RetireActor(actor);it->second.skills=false;}p.actors.erase(it);
}
CombatSkillExecution& CombatActorStartFactory::Skills(){if(!impl_->skills)throw std::logic_error("Combat skills are not active");return *impl_->skills;}
CombatMonsterStateEvents& CombatActorStartFactory::MonsterEvents(){if(!impl_->events)throw std::logic_error("Combat Monster events are not active");return *impl_->events;}
CombatActorStartMotion& CombatActorStartFactory::Motion(){if(!impl_->motion)throw std::logic_error("Combat motion is not active");return *impl_->motion;}
void CombatActorStartFactory::RetirePlayerStageMotion(std::uint32_t actor){
    auto& p=*impl_;auto it=p.actors.find(actor);
    if(!p.motion || it==p.actors.end() || it->second.monster || !it->second.motion)
        throw std::logic_error("Combat Player staged motion is not bound");
    p.motion->Retire(actor);it->second.motion=false;
}
void CombatActorStartFactory::BecomePlayerAlive(std::uint32_t actor){
    if(!impl_->service_live || !impl_->manager || !impl_->actors.contains(actor))throw std::logic_error("Combat Player alive owner is not active");
    impl_->alive->BecomePlayerAlive(actor);
}
void CombatActorStartFactory::MirrorLevel(CombatPlayerModel& model,std::uint32_t actor,std::int32_t value){
    if(!impl_->service_live || !impl_->manager || !impl_->registry || &impl_->registry->Player(actor)!=&model)
        throw std::invalid_argument("foreign Combat Player level mirror");
    impl_->manager->SetLevelMirror(actor,value);
}
void CombatActorStartFactory::BecomeAlive(CombatPlayerModel& model,std::uint32_t actor){
    if(!impl_->registry || &impl_->registry->Player(actor)!=&model)throw std::invalid_argument("foreign Combat Player alive actor");
    BecomePlayerAlive(actor);
}
}
