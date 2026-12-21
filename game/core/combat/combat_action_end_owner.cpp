#include "core/combat/combat_action_end_owner.h"
#include "core/combat/combat_actor_event_callbacks.h"
#include "core/combat/combat_event_processor.h"
#include "core/combat/combat_actor_state_queries.h"
#include "core/scripting/native_script_event_router.h"
#include "core/combat/system_owner.h"
#include "core/combat/combat_actor_action_events.h"
#include "core/combat/combat_actor_registry.h"
#include "core/combat/portable_combat_actor_state_queries.h"
#include "core/combat/combat_actor_turn_services.h"
#include "core/combat/combat_roster.h"
#include "core/combat/combat_start_owner.h"
#include "core/combat/combat_system_manager_events.h"
#include "core/combat/stats_actors.h"
#include "core/combat/combat_stage_entry.h"
#include <bit>
#include <map>
#include <stdexcept>
#include <vector>
namespace pal4::portable {
struct CombatActionEndOwner::Impl final:pal4::ICombatActorActionEndRuntime,
    pal4::ICombatActorReplacementRuntime,pal4::ICombatActorReadyRosterRuntime {
    std::function<void(std::uint32_t)> prepare;
    struct Cursor{std::vector<std::uint32_t> actors;std::size_t pos{};};
    ChapterCombatSystemOwner& system;CombatStartOwner& start;CombatActorActionEvents& events;
    CombatActorStateQueries& states;CombatActorTurnServices& turns;CombatSystemManagerEvents& manager;pal4::NativeScriptEventRouter& router;
    std::map<std::uint32_t,Cursor> cursors;std::uint32_t next{1u},owner{},subscription{},prepare_subscription{},death_subscription{},actor{},payload{};bool busy{},closed{};
    ChapterCombatStatsActors* death_events{};ICombatDeathExitServices* death_services{};
    Impl(ChapterCombatSystemOwner& s,CombatStartOwner& st,CombatActorActionEvents& e,CombatActorStateQueries& q,
         CombatActorTurnServices& t,CombatSystemManagerEvents& m,pal4::NativeScriptEventRouter& r):system(s),start(st),events(e),states(q),turns(t),manager(m),router(r){
        owner=system.Memory().Allocate(140u);
        try{subscription=router.Subscribe(router.Key("ae_end_action"),2u,[this](auto p){Handle(p);});
            prepare_subscription=router.Subscribe(router.Key("combat_prepare"),3u,[this](auto token){
                if(closed || busy)throw std::logic_error("Combat outcome prepare reentered");
                busy=true;
                struct Guard{bool& busy;~Guard(){busy=false;}} guard{busy};
                system.Memory().WriteByte(owner+136u,0u);
                if(prepare)prepare(token);
            });
        }catch(...){if(subscription)(void)router.Unsubscribe(subscription);(void)system.Memory().Free(owner);throw;}
    }
    ~Impl(){try{Close();}catch(...){std::terminate();}}
    void Close(){if(closed)return;if(busy || !cursors.empty())throw std::logic_error("Combat outcome callback still active");if(subscription)(void)router.Unsubscribe(subscription);if(prepare_subscription)(void)router.Unsubscribe(prepare_subscription);if(death_subscription)(void)router.Unsubscribe(death_subscription);subscription=prepare_subscription=death_subscription=0;(void)system.Memory().Free(owner);owner=0;closed=true;}
    void BindDeath(ChapterCombatStatsActors& records,ICombatDeathExitServices& services){
        if(closed || busy || death_subscription)throw std::logic_error("Combat death callback already bound or unavailable");
        death_events=&records;death_services=&services;
        try{death_subscription=router.Subscribe(router.Key("ae_become_dead"),3u,[this](auto p){HandleDeath(p);});}
        catch(...){death_events=nullptr;death_services=nullptr;throw;}
    }
    void HandleDeath(std::uint32_t p){
        if(closed || busy || !death_events || !death_events->OwnsCurrentPayload(p))throw std::invalid_argument("Combat death payload");
        actor=death_events->Actor(p);auto lease=start.Registry().Retain(actor);payload=p;busy=true;
        struct Guard{Impl& p;~Guard(){p.busy=false;p.actor=p.payload=0;}} guard{*this};
        struct DeathRuntime final:pal4::ICombatEventProcessRuntime {
            Impl& x;explicit DeathRuntime(Impl& value):x(value){}
            std::uint32_t ActorFromFacet(std::uint32_t v)override{return x.ActorFromFacet(v);}
            std::uint32_t ReadWord(std::uint32_t v)override{return x.ReadWord(v);}
            std::uint8_t ReadByte(std::uint32_t v)override{return x.ReadByte(v);}
            void WriteWord(std::uint32_t a,std::uint32_t v)override{x.WriteWord(a,v);}
            void WriteByte(std::uint32_t a,std::uint8_t v)override{x.WriteByte(a,v);}
            std::uint32_t CombatSystem()override{return x.CombatSystem();}
            std::uint32_t ActorId(std::uint32_t v)override{return x.ActorId(v);}
            bool HandleActorEvent(std::uint32_t v)override{return x.HandleActorEvent(v);}
            void FinalizeActor(std::uint32_t v)override{x.FinalizeActor(v);}
            void GameInstance()override{x.GameInstance();}
            void HandleActorProgress(std::uint32_t v)override{x.HandleActorProgress(v);}
            std::uint32_t CreateActorIterator(std::uint32_t v)override{return x.CreateActorIterator(v);}
            bool IteratorAtEnd(std::uint32_t v)override{return x.IteratorAtEnd(v);}
            std::uint32_t IteratorCurrent(std::uint32_t v)override{return x.IteratorCurrent(v);}
            void IteratorAdvance(std::uint32_t v)override{x.IteratorAdvance(v);}
            void DestroyIterator(std::uint32_t v)override{x.DestroyIterator(v);}
            bool IsActorReady(std::uint32_t v)override{return x.IsActorReady(v);}
            bool ActorCondition(std::uint32_t v)override{return x.ActorCondition(v);}
            std::uint8_t ObjectStatus(std::uint32_t v)override{return x.ObjectStatus(v);}
            std::uint8_t CheckActorState(std::uint32_t v)override{return x.CheckActorState(v);}
            std::uint8_t CheckActorsReady()override{return x.CheckActorsReady();}
            std::uint8_t IsCombatStateActive(std::uint32_t v)override{return x.IsCombatStateActive(v)?1u:0u;}
            std::uint32_t ScriptEventRouter()override{return x.ScriptEventRouter();}
            std::uint8_t ProcessScriptEvent(std::uint32_t a,std::uint32_t b,std::uint32_t c,std::uint32_t d)override{return static_cast<std::uint8_t>(x.ProcessScriptEvent(a,b,c,d));}
        } runtime(*this);
        (void)pal4::CombatEventProcessor::Process(owner,p,runtime);
    }
    void MonsterFled(std::uint32_t id){
        if(closed || busy || !death_services || start.Registry().Kind(id)!=CombatActorKind::monster)
            throw std::logic_error("Combat Monster Fled owner unavailable");
        auto lease=start.Registry().Retain(id);
        actor=id;busy=true;
        struct Guard{Impl& x;~Guard(){x.busy=false;x.actor=0;}} guard{*this};
        struct Runtime final:pal4::ICombatActorFledRuntime {
            Impl& x;explicit Runtime(Impl& value):x(value){}
            std::uint32_t ActorFromFacet(std::uint32_t value)override{
                if(value!=x.actor)throw std::invalid_argument("foreign monster fled actor");
                return value;
            }
            std::uint32_t ReadWord(std::uint32_t field)override{return x.ReadWord(field);}
            bool IsLastActor(std::uint32_t value)override{return x.CheckActorState(value)!=0u;}
            void SetActorState(std::uint32_t value,std::uint32_t state,std::uint32_t notify)override{
                x.events.SetState(value,state,notify!=0u);
            }
            std::uint8_t FinalizeActor(std::uint32_t value)override{x.FinalizeActor(value);return 1u;}
            bool ReplaceActor(std::uint32_t value)override{return x.HandleActorEvent(value);}
            std::uint32_t DispatchResult(std::uint32_t result)override{
                return x.ProcessScriptEvent(x.ScriptEventRouter(),0x8b8b8cu,result,1u);
            }
        } runtime(*this);
        (void)pal4::CombatActorEventCallbacks::HandleFled(id,runtime);
    }
    void Handle(std::uint32_t p){if(closed || busy || !events.OwnsCurrentPayload(p))throw std::invalid_argument("Combat action end payload");
        actor=events.Actor(p);auto lease=start.Registry().Retain(actor);payload=p;busy=true;
        struct Guard{Impl& p;~Guard(){p.busy=false;p.actor=p.payload=0;}} guard{*this};
        (void)pal4::CombatActorEventCallbacks::HandleExtended(owner,p,*this);
    }
    std::uint32_t CursorFor(bool player){std::vector<std::uint32_t> list;
        if(player){for(const auto& entry:start.Roster().Players())list.push_back(entry.actor);}
        else{for(std::size_t i=0;i<start.Roster().Monsters().size();++i)list.push_back(start.Roster().MonsterActor(i));}
        if(!next)throw std::overflow_error("Combat outcome iterator");
        const auto token=next++;cursors.emplace(token,Cursor{std::move(list),0});return token;
    }
    std::uint32_t FirstPlayerIterator()override{return CursorFor(true);}
    std::uint32_t FirstMonsterIterator()override{return CursorFor(false);}
    std::uint32_t CreateCandidateIterator(std::uint32_t a)override{return CursorFor(start.Registry().Kind(a)==CombatActorKind::player);}
    std::uint32_t CreateActorIterator(std::uint32_t a){
        auto* stage=start.StageEntry();if(!stage)throw std::logic_error("Combat death stage absent");
        const auto& source=start.Registry().Kind(a)==CombatActorKind::player?stage->PlayerStage():stage->Stage();
        if(!next)throw std::overflow_error("Combat outcome iterator");
        const auto token=next++;cursors.emplace(token,Cursor{source,0});return token;
    }
    std::uint32_t CreateExtendedIterator(std::uint32_t a)override{if(a!=actor)throw std::invalid_argument("Combat outcome actor");return CursorFor(start.Registry().Kind(a)==CombatActorKind::monster);}
    bool IteratorAtEnd(std::uint32_t token)override{const auto& c=cursors.at(token);return c.pos>=c.actors.size();}
    std::uint32_t IteratorCurrent(std::uint32_t token)override{const auto& c=cursors.at(token);return c.actors.at(c.pos);}
    void IteratorAdvance(std::uint32_t token)override{auto& c=cursors.at(token);if(c.pos>=c.actors.size())throw std::out_of_range("Combat outcome iterator");++c.pos;}
    void DestroyIterator(std::uint32_t token)override{if(cursors.erase(token)!=1u)throw std::invalid_argument("Combat outcome iterator cleanup");}
    bool IsActorReady(std::uint32_t a)override{const auto state=manager.ActionState(a);return (state==1u || state==2u || state==5u) && states.SecondaryState(a)!=3u;}
    bool IsStateZero(std::uint32_t a)override{return manager.ActionState(a)==0u;}
    std::uint32_t ReadWord(std::uint32_t a)override{
        if(a==system.Token()+444u || a==system.Token()+508u)return system.ReadWord(a);
        if(a==actor+804u)return start.Registry().Kind(actor)==CombatActorKind::monster?2u:1u;
        if(a==actor+964u)return static_cast<std::uint32_t>(death_services->ProgressEnabled(actor));
        for(const auto& entry:start.Roster().Players())if(a==entry.actor+828u)return manager.ActionState(entry.actor);
        for(std::size_t i=0;i<start.Roster().Monsters().size();++i){const auto id=start.Roster().MonsterActor(i);if(a==id+828u)return manager.ActionState(id);}
        throw std::out_of_range("Combat death field");
    }
    void WriteWord(std::uint32_t a,std::uint32_t value){if(a!=system.Token()+508u || value!=3u)throw std::invalid_argument("Combat death phase");system.WriteWord(a,value);}
    std::uint32_t ActorId(std::uint32_t a){if(start.Registry().Kind(a)!=CombatActorKind::monster)throw std::logic_error("Player death ID is not bound");return static_cast<std::uint32_t>(start.Registry().Monster(a).Id());}
    std::int32_t ActorSlot(std::uint32_t a)override{return death_services->Slot(a);}
    void RetireReplacementActor(std::uint32_t a)override{death_services->Retire(a);}
    void FinalizeActor(std::uint32_t a){death_services->Retire(a);}
    void InitializeEffects(std::uint32_t a,std::int32_t slot)override{death_services->InitializeReplacement(a,slot);}
    bool HandleActorEvent(std::uint32_t a){return pal4::CombatActorEventCallbacks::HandleActorEvent(a,*this);}
    void GameInstance(){if(!busy)throw std::logic_error("Combat death progress outside event");}
    void HandleActorProgress(std::uint32_t id){death_services->RecordMonsterProgress(id);}
    bool ActorCondition(std::uint32_t a){return death_services->Slot(a)!=0;}
    std::uint8_t ObjectStatus(std::uint32_t a){return death_services->HasReviveStatus(a)?1u:0u;}
    std::uint8_t CheckActorState(std::uint32_t a){return pal4::CombatActorEventCallbacks::CheckActorState(a,*this)?1u:0u;}
    std::uint8_t CheckActorsReady(){return pal4::CombatActorStateQueries::CheckActorsReady(*this)?1u:0u;}
    std::uint32_t ActorFromFacet(std::uint32_t p)override{if(!busy || p!=payload)throw std::invalid_argument("Combat outcome event");return actor;}
    std::uint32_t CombatSystem()override{return system.Token();}
    bool IsCombatStateActive(std::uint32_t token)override{if(token!=system.Token())throw std::invalid_argument("Combat outcome System");const auto state=system.ReadWord(token+508u);return state>=2u && state<=5u;}
    bool ObjectStateNotThree(std::uint32_t a)override{return states.SecondaryState(a)!=3u;}
    std::uint32_t ActorVisualMode(std::uint32_t a)override{return states.ActionState(a);}
    void SetVisualScalar(std::uint32_t facet,std::uint32_t bits)override{if(facet!=actor+716u)throw std::invalid_argument("Combat outcome facet");turns.SetProgress(actor,std::bit_cast<float>(bits));}
    std::uint32_t CheckActorStateExtended(std::uint32_t token)override{if(token!=owner)throw std::invalid_argument("Combat outcome owner");return pal4::CombatActorStateQueries::CheckExtended(*this);}
    std::uint8_t ReadByte(std::uint32_t address)override{if(address!=owner+136u)throw std::invalid_argument("Combat outcome latch");return system.Memory().ReadByte(address);}
    void WriteByte(std::uint32_t address,std::uint8_t value)override{if(address!=owner+136u || value!=1u)throw std::invalid_argument("Combat outcome latch");system.Memory().WriteByte(address,value);}
    std::uint32_t ScriptEventRouter()override{return 1u;}
    std::uint32_t ProcessScriptEvent(std::uint32_t bus,std::uint32_t descriptor,std::uint32_t result,std::uint32_t mode)override{
        if(bus!=1u || descriptor!=0x8b8b8cu || mode!=1u || result>2u)throw std::invalid_argument("Combat outcome event");
        auto& memory=system.Memory();const auto token=memory.Allocate(4u);struct Guard{ObjectMemory& m;std::uint32_t token;~Guard(){(void)m.Free(token);}} guard{memory,token};memory.WriteDword(token,result);return router.Dispatch("combat_over",token);
    }
};
CombatActionEndOwner::CombatActionEndOwner(ChapterCombatSystemOwner& s,CombatStartOwner& st,CombatActorActionEvents& e,CombatActorStateQueries& q,CombatActorTurnServices& t,CombatSystemManagerEvents& m,pal4::NativeScriptEventRouter& r):impl_(std::make_unique<Impl>(s,st,e,q,t,m,r)){}
CombatActionEndOwner::~CombatActionEndOwner()=default;
void CombatActionEndOwner::BindDeath(ChapterCombatStatsActors& records,ICombatDeathExitServices& services){impl_->BindDeath(records,services);}
void CombatActionEndOwner::MonsterFled(std::uint32_t actor){impl_->MonsterFled(actor);}
void CombatActionEndOwner::BindPrepare(std::function<void(std::uint32_t)> callback){
    if(!callback || impl_->closed || impl_->prepare)throw std::logic_error("Combat prepare already bound or unavailable");
    impl_->prepare=std::move(callback);
}
void CombatActionEndOwner::Close(){impl_->Close();}
}
