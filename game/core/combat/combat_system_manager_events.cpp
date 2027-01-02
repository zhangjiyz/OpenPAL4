#include "core/combat/combat_system_manager_events.h"
#include "core/combat/system_owner.h"
#include "core/combat/combat_actor_state_event_records.h"
#include "core/characters/actor_manager_selection.h"
#include "core/session/system_manager_handlers.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <stdexcept>
#include <vector>

namespace pal4::portable {
struct CombatSystemManagerEvents::Impl final : ISystemManagerCallbackRuntime,
    ISystemManagerUpdateRuntime,IActorManagerActionProgressRuntime {
    static constexpr std::uint32_t array=0x20000000u,facet=0x40000000u;
    enum EventIndex : std::size_t { BecameAlive=2, StateChanged=6, StartAction, EndAction, EventCount };
    struct Actor {float progress{};std::int32_t level_mirror{};CombatActorRegistry::Lease lease;};
    struct Cursor {std::vector<std::uint32_t> actors;std::size_t index{};};
    CombatActorRegistry& registry;pal4::NativeScriptEventRouter& router;ICombatSchedulingContext& context;
    CombatStageEntry* stage{};std::map<std::uint32_t,Actor> actors;std::vector<std::uint32_t> objects;
    std::map<std::uint32_t,Cursor> cursors;std::array<std::uint32_t,EventCount> subscriptions{};
    ChapterCombatSystemOwner* system{};
    ICombatActorStateEventRecords* action_events{};
    ICombatActorStateEventRecords* death_events{};
    ICombatTurnDispatcher* frame_turns{};
    const std::function<std::uint32_t(std::uint32_t)>* secondary_state{};
    std::uint32_t manager{0x10000000u},next_cursor{1},focus{};bool active{},busy{},closed{},frame_dispatching{};
    Impl(CombatActorRegistry& r,pal4::NativeScriptEventRouter& e,ICombatSchedulingContext& c,ChapterCombatSystemOwner* s=nullptr):registry(r),router(e),context(c),system(s){
        if(system){
            if(system->ReadWord(system->Token()+396u))throw std::logic_error("Combat SystemManager member already bound");
            manager=system->Memory().Allocate(128u);
        }
        constexpr std::array names{"re_join_stage","me_join_stage","ae_become_alive","ae_become_dead","me_leave_stage","re_leave_stage","ae_state_changed","ae_start_action","ae_end_action"};
        try{
            if(system) { context.TouchSkillSystem(); system->Memory().WriteByte(manager+124u,0u); }
            const auto count=system?names.size():static_cast<std::size_t>(StartAction);
            for(std::size_t i=0;i<count;++i)subscriptions[i]=router.Subscribe(router.Key(names[i]),i>=StateChanged?3u:2u,[this,i](std::uint32_t actor){Event(i,actor);});
            if(system)system->WriteWord(system->Token()+396u,manager);
        } catch(...){Unsubscribe();if(system)(void)system->Memory().Free(manager);throw;}
    }
    ~Impl(){Unsubscribe();}
    void Unsubscribe() noexcept {for(auto& id:subscriptions){if(id)(void)router.Unsubscribe(id);id=0;}}
    void Live() const {if(closed)throw std::logic_error("Combat SystemManager closed");}
    Actor& Get(std::uint32_t actor){const auto it=actors.find(actor);if(it==actors.end())throw std::out_of_range("unbound Combat action facet");return it->second;}
    const Actor& Get(std::uint32_t actor) const {const auto it=actors.find(actor);if(it==actors.end())throw std::out_of_range("unbound Combat action facet");return it->second;}
    std::uint32_t State(std::uint32_t actor) const {
        (void)Get(actor);
        return registry.Kind(actor)==CombatActorKind::player?registry.Player(actor).FacetState():registry.Monster(actor).FacetState();
    }
    void RequireStage() const {if(!stage || stage->closed_)throw std::logic_error("Combat SystemManager stage is unbound");}
    bool OnStage(std::uint32_t actor) const {
        const auto& group=registry.Kind(actor)==CombatActorKind::player?stage->PlayerStage():stage->Stage();
        return std::find(group.begin(),group.end(),actor)!=group.end();
    }
    struct Guard {bool& busy;explicit Guard(bool& value):busy(value){if(busy)throw std::logic_error("Combat SystemManager reentered");busy=true;}~Guard(){busy=false;}};
    void Event(std::size_t index,std::uint32_t actor){
        if(index==3 && router.CurrentTypedPayloadOwner()) {
            if(!death_events || !death_events->OwnsCurrentPayload(actor))return;
            actor=death_events->Actor(actor);
        }
        if(index>=StateChanged && router.CurrentTypedPayloadOwner()) {
            if(!action_events || !action_events->OwnsCurrentPayload(actor))return;
            actor=action_events->Actor(actor);
        }
        Live();RequireStage();Guard guard(busy);
        // A living reserve still owns stats, but has no motion or turn
        // receiver until its join-stage event. Do not let a late revive
        // put a retired actor back on the turn list.
        if(index==BecameAlive){
            (void)Get(actor);
            if(!OnStage(actor))return;
        }
        if(index<3)SystemManagerCallbacks::AddObject(manager,actor,*this);
        else if(index<StateChanged)SystemManagerCallbacks::ProcessObject(manager,actor,*this);
        else if(index==StateChanged)(void)SystemManagerUpdate::HandleDialogParam(manager,actor,*this);
        else if(index==StartAction)(void)SystemManagerUpdate::SetCombatStateFromParam(actor,*this);
        else if(index==EndAction)(void)SystemManagerUpdate::UpdateCombatState(manager,*this);
    }
    std::uint32_t ReadWord(std::uint32_t address) override {
        if(address==manager+112u)return array;
        if(address==manager+116u)return array+static_cast<std::uint32_t>(objects.size()*4u);
        if(address==facet+112u)return State(focus);
        if(address>=array && (address-array)%4u==0 && (address-array)/4u<objects.size())return objects[(address-array)/4u];
        throw std::out_of_range("Combat SystemManager read");
    }
    void WriteWord(std::uint32_t address,std::uint32_t value) override {
        if(address==manager+116u){
            if(value<array || (value-array)%4u || (value-array)/4u>objects.size())throw std::out_of_range("Combat SystemManager end");
            objects.resize((value-array)/4u);return;
        }
        if(address>=array && (address-array)%4u==0 && (address-array)/4u<objects.size()){objects[(address-array)/4u]=value;return;}
        throw std::out_of_range("Combat SystemManager write");
    }
    std::uint8_t ReadByte(std::uint32_t address) override {if(address!=manager+124u)throw std::out_of_range("Combat SystemManager byte");return system?system->Memory().ReadByte(address):(active?1:0);}
    void SetActive(bool value){if(system)system->Memory().WriteByte(manager+124u,value?1u:0u);else active=value;}
    std::uint32_t InternalObject(std::uint32_t event) override {if(event)(void)Get(event);return event;}
    void PrepareObject(std::uint32_t object) override{Get(object).progress=0;}
    void AppendObject(std::uint32_t owner,std::uint32_t object) override{if(owner!=manager)throw std::invalid_argument("foreign Combat manager");objects.push_back(object);}
    void TouchSkillSystem() override{context.TouchSkillSystem();}
    void TouchGlobalSystem() override{context.TouchGlobalSystem();}
    void Update(std::uint32_t owner) override{if(owner!=manager)throw std::invalid_argument("foreign Combat manager");SystemManagerUpdate::Update(owner,*this);}
    std::uint32_t InvokeManagerSlot0(std::uint32_t owner) override{if(owner!=manager)throw std::invalid_argument("foreign Combat manager");TouchSkillSystem();SetActive(true);return 0;}
    void InvokeManagerSlot4(std::uint32_t owner) override{if(owner!=manager)throw std::invalid_argument("foreign Combat manager");TouchSkillSystem();SetActive(false);}
    std::uint32_t CombatState() override{return context.CombatState();}
    bool ObjectReady(std::uint32_t object) override {
        focus=object;
        try{const auto result=ActorManagerSelection::IsStateOne(facet,*this);focus=0;return result;}
        catch(...){focus=0;throw;}
    }
    std::uint32_t BeginActors(std::uint32_t group) override {
        RequireStage();if(group>1 || !next_cursor)throw std::out_of_range("Combat stage iterator");
        const auto token=next_cursor++;cursors.emplace(token,Cursor{group==0?stage->PlayerStage():stage->Stage(),0});return token;
    }
    bool IteratorFinished(std::uint32_t iterator) override {const auto& c=cursors.at(iterator);return c.index==c.actors.size();}
    std::uint32_t IteratorCurrent(std::uint32_t iterator) override {const auto& c=cursors.at(iterator);return c.actors.at(c.index);}
    void IteratorAdvance(std::uint32_t iterator) override {auto& c=cursors.at(iterator);if(c.index>=c.actors.size())throw std::out_of_range("Combat stage iterator end");++c.index;}
    void ReleaseActorIterator(std::uint32_t iterator) override {if(cursors.erase(iterator)!=1)throw std::logic_error("foreign Combat stage iterator");}
    std::uint8_t ActorReady(std::uint32_t actor) override {
        const auto state=State(actor);
        if(state!=1 && state!=2 && state!=5)return 0;
        if(secondary_state)return (*secondary_state)(actor)!=3u;
        const auto health=registry.Kind(actor)==CombatActorKind::monster?registry.Monster(actor).HealthState():
            static_cast<std::int32_t>(registry.Player(actor).ActorState().current[77]);
        return health!=3;
    }
    double CriticalDamageMultiplier(std::uint32_t) override{throw std::logic_error("Combat action rate is not bound");}
    std::uint32_t DialogDataFromParam(std::uint32_t actor) override{(void)Get(actor);return actor;}
    std::uint32_t CombatSystemAddress() override{if(!system)throw std::logic_error("Combat system address is not exposed");return system->Token();}
    bool CombatInactive() override{if(!system)throw std::logic_error("Combat frame system is not bound");return system->ReadByte(system->Token()+516u)!=0;}
    float ObjectRate(std::uint32_t a) override{if(!frame_turns)throw std::logic_error("Combat action rate is not bound");(void)Get(a);return frame_turns->Rate(a);}
    float ObjectProperty(std::uint32_t a) override{return Get(a).progress;}
    void SetObjectProperty(std::uint32_t a,float value) override{if(!frame_turns)throw std::logic_error("Combat progress facet is not bound");(void)Get(a);frame_turns->SetProgress(a,value);}
    void SetCombatState(std::uint32_t value) override{context.SetState(value);}
    void PauseManager(std::uint32_t a) override{(void)InvokeManagerSlot0(a);}
    void StartObject(std::uint32_t a) override{if(!frame_turns)throw std::logic_error("Combat turn owner is not bound");(void)Get(a);frame_turns->StartTurn(a);}
    std::uint32_t ReleaseEvents(const std::vector<std::uint32_t>&) override{return 0u;}
};
CombatSystemManagerEvents::CombatSystemManagerEvents(CombatActorRegistry& registry,pal4::NativeScriptEventRouter& router,ICombatSchedulingContext& context)
    :impl_(std::make_unique<Impl>(registry,router,context)){}
CombatSystemManagerEvents::CombatSystemManagerEvents(CombatActorRegistry& registry,pal4::NativeScriptEventRouter& router,ICombatSchedulingContext& context,ChapterCombatSystemOwner& system)
    :impl_(std::make_unique<Impl>(registry,router,context,&system)){}
CombatSystemManagerEvents::~CombatSystemManagerEvents(){try{Close();}catch(...){std::terminate();}}
void CombatSystemManagerEvents::BindStage(CombatStageEntry& stage){
    auto& p=*impl_;p.Live();Impl::Guard guard(p.busy);
    if(p.stage || stage.closed_ || &stage.router_!=&p.router || &stage.roster_.registry_!=&p.registry || !stage.Stage().empty() || !stage.PlayerStage().empty())
        throw std::invalid_argument("Combat SystemManager stage mismatch");
    p.stage=&stage;
}
void CombatSystemManagerEvents::UnbindStage(CombatStageEntry& stage){
    auto& p=*impl_;p.Live();Impl::Guard guard(p.busy);
    if(p.stage!=&stage || !p.objects.empty() || !p.actors.empty() || !p.cursors.empty())
        throw std::logic_error("Combat SystemManager cannot release active stage");
    p.stage=nullptr;
}
void CombatSystemManagerEvents::Reset(){
    auto& p=*impl_;p.Live();Impl::Guard guard(p.busy);
    p.TouchSkillSystem();(void)SystemManagerUpdate::SwapBuffers(p.manager,p);
}
std::uint32_t CombatSystemManagerEvents::Address() const noexcept{return impl_->closed?0u:impl_->manager;}
void CombatSystemManagerEvents::BindActor(std::uint32_t actor){
    auto& p=*impl_;p.Live();Impl::Guard guard(p.busy);(void)p.registry.Kind(actor);
    if(p.actors.contains(actor))throw std::logic_error("Combat action facet already bound");
    auto lease=p.registry.Retain(actor);p.actors.emplace(actor,Impl::Actor{0,0,std::move(lease)});
    if(p.registry.Kind(actor)==CombatActorKind::player){p.registry.Player(actor).SetFacetState(0);p.registry.Player(actor).SetTurnCount(0);}
    else {p.registry.Monster(actor).SetFacetState(0);p.registry.Monster(actor).SetTurnCount(0);}
}
void CombatSystemManagerEvents::RetireActor(std::uint32_t actor){
    auto& p=*impl_;p.Live();Impl::Guard guard(p.busy);
    if(std::find(p.objects.begin(),p.objects.end(),actor)!=p.objects.end())throw std::logic_error("Combat action facet still scheduled");
    if(p.stage && p.OnStage(actor))throw std::logic_error("Combat action facet still staged");
    if(p.actors.erase(actor)!=1)throw std::out_of_range("unknown Combat action facet");
}
void CombatSystemManagerEvents::BindActorActionEvents(ICombatActorStateEventRecords& owner){auto& p=*impl_;p.Live();Impl::Guard guard(p.busy);if(p.action_events)throw std::logic_error("Combat action event owner already bound");p.action_events=&owner;}
void CombatSystemManagerEvents::UnbindActorActionEvents(ICombatActorStateEventRecords& owner){auto& p=*impl_;p.Live();Impl::Guard guard(p.busy);if(p.action_events!=&owner)throw std::logic_error("foreign Combat action event owner");p.action_events=nullptr;}
void CombatSystemManagerEvents::BindDeathEventRecords(ICombatActorStateEventRecords& owner){auto& p=*impl_;p.Live();Impl::Guard guard(p.busy);if(p.death_events)throw std::logic_error("Combat death event owner already bound");p.death_events=&owner;}
void CombatSystemManagerEvents::UnbindDeathEventRecords(ICombatActorStateEventRecords& owner){auto& p=*impl_;p.Live();Impl::Guard guard(p.busy);if(p.death_events!=&owner)throw std::logic_error("foreign Combat death event owner");p.death_events=nullptr;}
void CombatSystemManagerEvents::SetActionState(std::uint32_t actor,std::uint32_t state){auto& p=*impl_;p.Live();Impl::Guard guard(p.busy);(void)p.Get(actor);if(p.registry.Kind(actor)==CombatActorKind::player)p.registry.Player(actor).SetFacetState(state);else p.registry.Monster(actor).SetFacetState(state);}
std::uint32_t CombatSystemManagerEvents::ActionState(std::uint32_t actor) const{return impl_->State(actor);}
void CombatSystemManagerEvents::SetTurnCount(std::uint32_t actor,std::uint32_t value){auto& p=*impl_;p.Live();Impl::Guard guard(p.busy);(void)p.Get(actor);if(p.registry.Kind(actor)==CombatActorKind::player)p.registry.Player(actor).SetTurnCount(value);else p.registry.Monster(actor).SetTurnCount(value);}
std::uint32_t CombatSystemManagerEvents::TurnCount(std::uint32_t actor) const{const auto& p=*impl_;(void)p.Get(actor);return p.registry.Kind(actor)==CombatActorKind::player?p.registry.Player(actor).TurnCount():p.registry.Monster(actor).TurnCount();}
void CombatSystemManagerEvents::SetLevelMirror(std::uint32_t actor,std::int32_t value){auto& p=*impl_;p.Live();Impl::Guard guard(p.busy);p.Get(actor).level_mirror=value;}
std::int32_t CombatSystemManagerEvents::LevelMirror(std::uint32_t actor) const{return impl_->Get(actor).level_mirror;}
void CombatSystemManagerEvents::SetProgress(std::uint32_t actor,float value){auto& p=*impl_;p.Live();Impl::Guard guard(p.busy);p.Get(actor).progress=value;}
float CombatSystemManagerEvents::Progress(std::uint32_t actor) const{return impl_->Get(actor).progress;}
bool CombatSystemManagerEvents::HasActor(std::uint32_t actor) const noexcept{return impl_->actors.contains(actor);}
bool CombatSystemManagerEvents::AllObjectsReady(const std::function<std::uint32_t(std::uint32_t)>& secondary){
    if(!secondary)throw std::invalid_argument("Combat secondary state provider");
    auto& p=*impl_;p.Live();Impl::Guard guard(p.busy);
    p.secondary_state=&secondary;struct Reset{Impl& p;~Reset(){p.secondary_state=nullptr;}} reset{p};
    return SystemManagerUpdate::AllObjectsReady(p.manager,p);
}
std::uint32_t CombatSystemManagerEvents::AoEReadWord(std::uint32_t address) const {
    const auto& p=*impl_;p.Live();
    const auto manager=p.manager;constexpr auto array=Impl::array;
    if(address==manager+112u)return array;
    if(address==manager+116u)return array+static_cast<std::uint32_t>(p.objects.size()*4u);
    if(address>=array && (address-array)%4u==0u && (address-array)/4u<p.objects.size())
        return p.objects[(address-array)/4u];
    throw std::out_of_range("Combat SystemManager AoE read");
}
void CombatSystemManagerEvents::AoESetProgress(std::uint32_t actor,float value) {
    auto& p=*impl_;p.Live();Impl::Guard guard(p.busy);p.Get(actor).progress=value;
}
void CombatSystemManagerEvents::AoEInvokeManagerSlot4() {
    auto& p=*impl_;p.Live();Impl::Guard guard(p.busy);(void)p.InvokeManagerSlot4(p.manager);
}
void CombatSystemManagerEvents::Pause(){auto& p=*impl_;p.Live();Impl::Guard guard(p.busy);(void)p.InvokeManagerSlot0(p.manager);}
void CombatSystemManagerEvents::BindFrame(ICombatTurnDispatcher& turns){auto& p=*impl_;p.Live();Impl::Guard guard(p.busy);
    if(!p.system || p.frame_turns || p.frame_dispatching)throw std::logic_error("Combat frame owner cannot bind");
    p.frame_turns=&turns;}
void CombatSystemManagerEvents::UnbindFrame(){auto& p=*impl_;p.Live();Impl::Guard guard(p.busy);if(p.frame_dispatching)throw std::logic_error("Combat frame is dispatching");p.frame_turns=nullptr;}
std::uint8_t CombatSystemManagerEvents::DispatchFrame(float seconds){auto& p=*impl_;p.Live();p.RequireStage();
    if(p.busy || p.frame_dispatching || !p.frame_turns)throw std::logic_error("Combat frame is unbound or reentered");
    if(!std::isfinite(seconds)||seconds<0.f)throw std::invalid_argument("invalid Combat frame elapsed");
    p.frame_dispatching=true;struct Reset{bool& busy;~Reset(){busy=false;}} reset{p.frame_dispatching};return SystemManagerUpdate::Dispatch(p.manager,seconds,p);}
bool CombatSystemManagerEvents::Paused() const noexcept{return impl_->system?impl_->system->Memory().ReadByte(impl_->manager+124u)!=0u:impl_->active;}
std::size_t CombatSystemManagerEvents::Count() const noexcept{return impl_->objects.size();}
void CombatSystemManagerEvents::Close(){auto& p=*impl_;if(p.closed)return;Impl::Guard guard(p.busy);if(!p.objects.empty() || !p.actors.empty() || !p.cursors.empty() || p.action_events || p.death_events || p.frame_turns || p.frame_dispatching)throw std::logic_error("Combat SystemManager still owns actors or action events");if(p.system && p.system->ReadWord(p.system->Token()+396u)!=p.manager)throw std::logic_error("Combat SystemManager member ownership changed");p.Unsubscribe();p.stage=nullptr;if(p.system){p.system->WriteWord(p.system->Token()+396u,0u);(void)p.system->Memory().Free(p.manager);}p.closed=true;}
bool CombatSystemManagerEvents::Uses(CombatActorRegistry& registry,pal4::NativeScriptEventRouter& router,ICombatSchedulingContext& context) const noexcept{
    return &impl_->registry==&registry && &impl_->router==&router && &impl_->context==&context && !impl_->closed;
}
CombatSchedulingStartServices::CombatSchedulingStartServices(CombatSystemManagerEvents& manager,ICombatActorStartServices& next):manager_(manager),next_(next){}
void CombatSchedulingStartServices::ValidateReady(){next_.ValidateReady();}
void CombatSchedulingStartServices::PreparePlayerSource(std::uint32_t index){next_.PreparePlayerSource(index);}
void CombatSchedulingStartServices::PrepareMonster(CombatMonsterModel& model,std::uint32_t actor){manager_.BindActor(actor);next_.PrepareMonster(model,actor);}
void CombatSchedulingStartServices::PreparePlayer(CombatPlayerModel& model,std::uint32_t actor){manager_.BindActor(actor);next_.PreparePlayer(model,actor);}
void CombatSchedulingStartServices::InitializeMonster(CombatMonsterModel& model,std::uint32_t actor,std::uint32_t slot,CombatStageEntry& stage){next_.InitializeMonster(model,actor,slot,stage);}
void CombatSchedulingStartServices::InitializePlayer(CombatPlayerModel& model,std::uint32_t actor,std::uint32_t slot,CombatStageEntry& stage){next_.InitializePlayer(model,actor,slot,stage);}
}
