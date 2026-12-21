#include "core/combat/combat_target_command_owner.h"
#include "core/combat/combat_command_selection.h"
#include "core/combat/combat_actor_registry.h"
#include "core/combat/combat_stage_entry.h"
#include "core/combat/combat_monster_model.h"
#include "core/combat/combat_player_model.h"
#include "core/combat/portable_combat_actor_state_queries.h"
#include "core/combat/system_owner.h"
#include "core/combat/combat_joint_event_owner.h"
#include "core/objects/object_memory.h"
#include "core/scripting/native_script_event_router.h"
#include "core/characters/actor_manager_target_selection_controller.h"
#include "core/characters/actor_facet_event_record.h"
#include "core/combat/combat_action_dispatcher.h"
#include <algorithm>
#include <array>
#include <map>
#include <stdexcept>
#include <vector>

namespace pal4::portable {
struct CombatTargetCommandOwner::Impl final : IActorManagerTargetControlRuntime,
    IActorManagerTargetCandidatesRuntime {
    static constexpr std::uint32_t controller=0x1000u;
    ObjectMemory& memory;CombatActorRegistry& actors;CombatStageEntry& stage;
    NativeScriptEventRouter& router;CombatCommandSelection& commands;ICombatTargetVisuals& visuals;
    ICombatActionDispatchRuntime& action;CombatActorStateQueries& state_queries;std::uint32_t action_owner;std::array<std::uint32_t,21> words{};
    std::array<std::uint8_t,84> bytes{};std::map<std::uint32_t,std::vector<std::uint32_t>> iterators;
    std::map<std::uint32_t,std::size_t> positions;std::uint32_t next{1},start{},commit{},record{};
    std::array<std::uint32_t,4> stop_events{};
    CombatActorRegistry::Lease source_lease;
    ChapterCombatSystemOwner* restart_system{};CombatJointEventOwner* restart_events{};
    bool closed{};
    Impl(ObjectMemory& m,CombatActorRegistry& a,CombatStageEntry& s,NativeScriptEventRouter& r,
         CombatCommandSelection& c,ICombatTargetVisuals& v,std::uint32_t owner,ICombatActionDispatchRuntime& x,CombatActorStateQueries& q)
        :memory(m),actors(a),stage(s),router(r),commands(c),visuals(v),action(x),state_queries(q),action_owner(owner){
        if(!owner)throw std::invalid_argument("Combat extended event owner");
        static const int domain{};router.ClaimTypedPayloadOwner(this,&domain);
        try{
            start=router.Subscribe(router.Key("start_select_target"),2,[this](auto p){OnStart(p);});
            commit=router.Subscribe(router.Key("re_select_command_target"),2,[this](auto p){OnCommit(p);});
            constexpr std::array names{"stop_select_target","close_system","combat_over","combat_prepare"};
            for(unsigned i=0;i<names.size();++i)
                stop_events[i]=router.Subscribe(router.Key(names[i]),i==0?2u:3u,[this](auto){
                    if(!Active())return;
                    Clear();
                    (void)router.Dispatch("hide_monster_tips",0);
                });
        }catch(...){
            for(auto id:stop_events)if(id)(void)router.Unsubscribe(id);
            if(commit)(void)router.Unsubscribe(commit);
            if(start)(void)router.Unsubscribe(start);
            router.ReleaseTypedPayloadOwner(this);
            throw;
        }
    }
    ~Impl(){try{Close();}catch(...){std::terminate();}}
    void Close(){
        if(closed)return;
        if(restart_system || restart_events || !iterators.empty() || !positions.empty())
            throw std::logic_error("Combat target owner still dispatching or iterating");
        Clear();
        if(start && !router.Unsubscribe(start))throw std::logic_error("Combat target start subscription changed");
        start=0u;
        if(commit && !router.Unsubscribe(commit))throw std::logic_error("Combat target commit subscription changed");
        commit=0u;
        for(auto& id:stop_events){
            if(id && !router.Unsubscribe(id))throw std::logic_error("Combat target stop subscription changed");
            id=0u;
        }
        router.ReleaseTypedPayloadOwner(this);
        closed=true;
    }
    void Live()const{if(closed)throw std::logic_error("Combat target owner is closed");}
    bool Active()const{return bytes[82]!=0;}
    std::uint32_t Source()const{return ActorFacetEventRecord::ActorFromFacetValue(words[10]);}
    const std::vector<std::uint32_t>& Candidates(bool opposite)const {
        const bool source_is_player=actors.Kind(Source())==CombatActorKind::player;
        return source_is_player!=opposite?stage.PlayerStage():stage.Stage();
    }
    void Clear(){if(words[16])visuals.SetSelected(words[16],false);words[16]=0;bytes[82]=0;source_lease.Reset();}
    void OnStart(std::uint32_t p){
        if(!commands.OwnsCurrentPayload(p))return;
        if(Active())throw std::logic_error("Combat target selection already active");
        std::array<std::uint32_t,4> payload{};for(unsigned i=0;i<4;++i)payload[i]=commands.ReadWord(p,i*4);
        const auto kind=static_cast<CombatActionKind>(payload[3]);
        if(kind!=CombatActionKind::Attack && kind!=CombatActionKind::Magic &&
           kind!=CombatActionKind::Stunt && kind!=CombatActionKind::Property)
            throw std::logic_error("unsupported Combat target command");
        const auto source=ActorFacetEventRecord::ActorFromFacetValue(payload[0]);
        const auto& own=actors.Kind(source)==CombatActorKind::player?stage.PlayerStage():stage.Stage();
        if(std::find(own.begin(),own.end(),source)==own.end())throw std::invalid_argument("Combat command source is not staged");
        auto lease=actors.Retain(source);
        source_lease=std::move(lease);
        try{(void)ActorManagerTargetSelectionController::StartSelecting(controller,payload,*this);}
        catch(...){Clear();throw;}
    }
    void OnCommit(std::uint32_t p){
        if(!commands.OwnsCurrentPayload(p) && !(router.CurrentTypedPayloadOwner()==this && p==record))return;
        if(memory.ReadDword(p+12)>static_cast<std::uint32_t>(CombatActionKind::Defend))
            throw std::logic_error("unsupported Combat action command");
        (void)CombatActionDispatcher::Handle(action_owner,p,action);
        if(Active())Clear();
    }
    std::uint32_t ReadWord(std::uint32_t a) override {
        if(restart_system && a==restart_system->Token()+508u)return restart_system->ReadWord(a);
        if(a<controller || a>=controller+84 || (a-controller)%4)throw std::out_of_range("target word");return words[(a-controller)/4];}
    std::uint8_t ReadByte(std::uint32_t a) override {if(a<controller || a>=controller+84)throw std::out_of_range("target byte");return bytes[a-controller];}
    void WriteWord(std::uint32_t a,std::uint32_t v) override {if(a<controller || a>=controller+84 || (a-controller)%4)throw std::out_of_range("target word");words[(a-controller)/4]=v;}
    void WriteByte(std::uint32_t a,std::uint8_t v) override {if(a<controller || a>=controller+84)throw std::out_of_range("target byte");bytes[a-controller]=v;}
    void InitializeSelectionData(std::uint32_t,std::uint32_t) override {throw std::logic_error("unsupported target construction");}
    std::uint32_t EventKey(std::string_view n) override {return router.Key(n);}
    std::uint32_t EventRouter() override{return 1;}
    std::uint32_t Subscribe(std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t) override {throw std::logic_error("unsupported target subscription");}
    std::uint32_t CombatSystem() override{return restart_system?restart_system->Token():2;}
    std::uint32_t InputManager() override{return 3;}
    std::uint32_t DispatchSimple(std::uint32_t,std::string_view n,std::uint8_t v,std::uint32_t) override{return router.Dispatch(n,v);}
    std::uint32_t InitializeInputState(std::uint32_t input) override {if(input!=3)throw std::logic_error("target input identity");return 0;}
    std::uint32_t SetTargetSelected(std::uint32_t a,std::uint32_t v) override {visuals.SetSelected(a,v!=0);return 0;}
    void UnsubscribeEvent(std::uint32_t,std::uint32_t,std::uint32_t) override {throw std::logic_error("unsupported target subscription");}
    std::uint32_t DetermineSelectionTargetMode(std::uint32_t c) override {
        if(c!=controller)throw std::logic_error("unsupported target mode");
        bytes[80]=1;
        const auto kind=static_cast<CombatActionKind>(words[13]);
        if(kind==CombatActionKind::Attack)return 1;
        const auto mode=commands.ResourceTargetMode(kind,words[12]);
        if(mode!=1 && mode!=2)throw std::logic_error("unsupported target mode");
        bytes[80]=commands.ResourceCommandType(kind,words[12])==5u?0u:1u;
        return mode-1;
    }
    std::uint32_t RefreshTargetSelection(std::uint32_t c) override {return ActorManagerTargetSelectionController::RefreshSelection(c,*this);}
    std::uint32_t SelectionDialog(std::uint32_t p) override {if(p!=controller+40)throw std::logic_error("target dialog identity");return Source();}
    std::uint32_t CreateSelectionIterator(std::uint32_t actor,bool opposite) override {
        if(actor!=Source() || !next)throw std::logic_error("target iterator identity");
        const auto id=next++;iterators.emplace(id,Candidates(opposite));positions.emplace(id,0);return id;
    }
    std::uint32_t CloneSelectionIterator(std::uint32_t i) override {if(!next)throw std::overflow_error("target iterator exhaustion");auto id=next++;iterators.emplace(id,iterators.at(i));positions.emplace(id,positions.at(i));return id;}
    void DeleteTemporaryIterator(std::uint32_t i,std::uint32_t flags) override {(void)DeleteIterator(i,flags);}
    bool IteratorHasData(std::uint32_t i) override{return !iterators.at(i).empty();}
    bool IteratorAtEnd(std::uint32_t i) override{return positions.at(i)>=iterators.at(i).size();}
    std::uint32_t IteratorValue(std::uint32_t i) override{return iterators.at(i).at(positions.at(i));}
    void IteratorNext(std::uint32_t i) override{++positions.at(i);}
    std::uint32_t DeleteIterator(std::uint32_t i,std::uint32_t flags) override {if(flags!=1 || !iterators.erase(i) || !positions.erase(i))throw std::logic_error("target iterator release");return 0;}
    bool TargetStateNotThree(std::uint32_t a) override {
        return state_queries.SecondaryState(a)!=3u;
    }
    std::uint32_t DispatchAddress(std::uint32_t r,std::string_view event,std::uint32_t payload,std::uint32_t mode) override {
        if(!restart_events || r!=1u || event!="re_start_ui_control" || payload!=controller+40u || mode!=1u)
            throw std::logic_error("unsupported target address route");
        return restart_events->EmitUiControl(Source());
    }
    std::uint32_t DispatchWords(std::uint32_t r,std::string_view n,const std::array<std::uint32_t,4>& payload,std::uint32_t mode) override {
        if(r!=1 || n!="re_select_command_target" || mode!=1 || record)throw std::logic_error("target confirm route");
        record=memory.Allocate(16);struct Guard{Impl& p;~Guard(){(void)p.memory.Free(p.record);p.record=0;}} guard{*this};
        for(unsigned i=0;i<4;++i)memory.WriteDword(record+4*i,payload[i]);
        auto target=actors.Retain(payload[1]);return router.DispatchTyped(n,record,this);
    }
};
CombatTargetCommandOwner::CombatTargetCommandOwner(ObjectMemory& m,CombatActorRegistry& a,CombatStageEntry& s,NativeScriptEventRouter& r,CombatCommandSelection& c,ICombatTargetVisuals& v,std::uint32_t owner,ICombatActionDispatchRuntime& d,CombatActorStateQueries& q):impl_(std::make_unique<Impl>(m,a,s,r,c,v,owner,d,q)){}
CombatTargetCommandOwner::~CombatTargetCommandOwner()=default;
void CombatTargetCommandOwner::Close(){impl_->Close();}
bool CombatTargetCommandOwner::Active()const noexcept{return impl_->Active();}
#ifdef PAL4_ANDROID_DUAL_SCREEN
CombatActionKind CombatTargetCommandOwner::CurrentAction()const noexcept{return static_cast<CombatActionKind>(impl_->words[13]);}
#endif
std::uint32_t CombatTargetCommandOwner::CurrentTarget()const noexcept{return impl_->words[16];}
std::vector<std::uint32_t> CombatTargetCommandOwner::Candidates()const{if(!impl_->Active())return {};return impl_->Candidates(impl_->words[18]!=0);}
bool CombatTargetCommandOwner::CanCycleTarget()const{
    const auto current=CurrentTarget();
    if(!current || !IsValidTarget(current))return false;
    const auto& candidates=impl_->Candidates(impl_->words[18]!=0);
    return std::any_of(candidates.begin(),candidates.end(),[&](auto actor){
        return actor!=current && ActorManagerTargetSelectionController::CandidateAllowed(Impl::controller,actor,*impl_);
    });
}
bool CombatTargetCommandOwner::IsValidTarget(std::uint32_t a)const{
    auto& p=*impl_;
    if(!p.Active())return false;
    const auto& candidates=p.Candidates(p.words[18]!=0);
    return std::find(candidates.begin(),candidates.end(),a)!=candidates.end() &&
        ActorManagerTargetSelectionController::CandidateAllowed(Impl::controller,a,p);
}
void CombatTargetCommandOwner::Select(std::uint32_t a){auto& p=*impl_;if(!IsValidTarget(a))throw std::invalid_argument("invalid Combat target");(void)ActorManagerTargetSelectionController::SwitchActiveActor(Impl::controller,a,p);}
void CombatTargetCommandOwner::Confirm(){auto& p=*impl_;if(IsValidTarget(CurrentTarget()))(void)ActorManagerTargetSelectionController::DispatchSelectedTarget(Impl::controller,p);}
void CombatTargetCommandOwner::Cancel(){impl_->Clear();}
void CombatTargetCommandOwner::StopSelection(ChapterCombatSystemOwner& system){
    auto& p=*impl_;
    p.Live();
    if(&system.Memory()!=&p.memory || p.restart_system)throw std::invalid_argument("Combat target stop owner mismatch or reentry");
    p.restart_system=&system;
    struct Guard {Impl& owner;~Guard(){owner.restart_system=nullptr;}} guard{p};
    (void)ActorManagerTargetSelectionController::StopSelecting(Impl::controller,{},p);
    p.source_lease.Reset();
}
void CombatTargetCommandOwner::RestartUiControl(ChapterCombatSystemOwner& system,CombatJointEventOwner& events){
    auto& p=*impl_;
    p.Live();
    if(&system.Memory()!=&p.memory || p.restart_system)throw std::invalid_argument("Combat target restart owner mismatch or reentry");
    if(!p.Active())return;
    p.restart_system=&system;p.restart_events=&events;
    struct Guard {Impl& owner;~Guard(){owner.restart_events=nullptr;owner.restart_system=nullptr;}} guard{p};
    if(p.words[16]){
        (void)ActorManagerTargetSelectionController::RestartUiControl(Impl::controller,p);
    }else{
        (void)events.EmitUiControl(p.Source());
        (void)ActorManagerTargetSelectionController::StopSelecting(Impl::controller,{},p);
    }
    p.source_lease.Reset();
}
void CombatTargetCommandOwner::ResetCommandState(){impl_->Live();(void)ActorManagerTargetSelectionController::ResetCommandStateSecond(Impl::controller,*impl_);}
}
