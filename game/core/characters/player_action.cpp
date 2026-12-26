#include "core/characters/player_action.h"
#include "core/base/frame_profile.h"
#include "core/characters/player_notifications.h"
#include "core/scene/scene_object_resource.h"
#include "core/scene/arena_source.h"
#include "core/scripting/script_player_action.h"
#include "core/scripting/script_action_hold_release.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <iomanip>
#include <ostream>
#include <stdexcept>
#include <exception>
namespace pal4::portable {
namespace {[[noreturn]] void Missing(){throw std::logic_error("player action equipment/NPC/RPE service is not bound");}
void Need(bool value,const char* message){if(!value)throw std::logic_error(message);}}
struct PlayerActions::Impl final:pal4::IScriptPlayerActionRuntime,pal4::IScriptActionHoldRuntime {
    struct Handler {pal4::PlayerActionWaitState state{};std::string name;ScriptToken token;bool blocking{},closed{};};
    struct EndHandler {pal4::PlayerEndActionWaitState state{};ScriptToken token;float elapsed{};bool closed{};};
    PlayerRoster& players;ActorMemberReader read;PlayerPoseConsumerFactory pose_factory;bool graphics_suspended{},graphics_transition{};unsigned operations{};std::array<std::unique_ptr<ActorPlayback>,4> playbacks;
    bool resource_graphics_suspended{};
    std::array<std::optional<SceneObjectGraphicsRuntimeState>,4> resource_states;
    std::weak_ptr<PlayerGraphicsResume::Data> pending_resume;
    std::array<float,4> speeds{1,1,1,1};
    Footstep footstep;
    std::function<void(std::uint32_t,bool)> equipment_visuals;
    std::unique_ptr<Handler> pending;std::vector<std::unique_ptr<Handler>> handlers;
    std::unique_ptr<EndHandler> pending_end;std::vector<std::unique_ptr<EndHandler>> end_handlers;
    std::vector<PlayerActionCompletion> completions;
    std::string name;ScriptToken starting_token{};unsigned calls{},completed{},last_index{};std::int32_t last_flag{};bool last_wait{};
    float wait_elapsed{};std::array<double,4> checksums{};
    unsigned unhold_calls{},end_calls{},completed_end{};float unhold_time{},end_elapsed{},end_time{};bool end_observed_complete{};std::string end_action;
    Impl(PlayerRoster& p,ActorMemberReader r,PlayerPoseConsumerFactory f):players(p),read(std::move(r)),pose_factory(std::move(f)){}
    void RequireRunning()const{if(graphics_suspended||graphics_transition||players.GraphicsSuspended())throw std::logic_error("player actions are frozen for graphics retirement");}
    struct Operation {
        Impl& owner;explicit Operation(Impl& s):owner(s){s.RequireRunning();++s.operations;}
        ~Operation(){--owner.operations;}
    };
    struct GraphicsTransition {
        Impl& owner;bool active{true};explicit GraphicsTransition(Impl& s):owner(s){if(s.operations||s.graphics_transition)throw std::logic_error("graphics transition during player action operation");s.graphics_transition=true;}
        ~GraphicsTransition(){if(active)owner.graphics_transition=false;}
    };
    unsigned Index(unsigned actor) const {
        const auto index=players.FindActorIdentity(actor);
        if(!index)throw std::logic_error("invalid action player handle");
        return *index;
    }
    ActorPlayback& Animation(unsigned actor) {
        RequireRunning();const auto index=Index(actor);auto& playback=playbacks[index];
        if(!playback){
            const auto& player=players.Slots()[index];
            auto consumer=pose_factory?pose_factory(index,*player.actor):ActorPoseConsumer{};
            playback=std::make_unique<ActorPlayback>(*player.actor,player.role.Text("RA_MODEL"),read,ActorMessageCallback{},false,ActorClipLoader{},std::move(consumer));
            if(footstep)playback->BindFootsteps([this,index](unsigned foot){footstep(index,foot);});
            if(!player.animation.empty() && !playback->Select(player.animation))throw std::logic_error("current player action is missing from cache");
            playback->SetRestart(true);
        }
        return *playback;
    }
    unsigned PlayerManager() override{return 0x8000;}
    unsigned PlayerByIndex(unsigned manager,int index) override {
        if(manager!=0x8000 || index<0 || index>=4 || !players.Prepared())throw std::logic_error("invalid action player lookup");
        return players.ActorIdentity(static_cast<unsigned>(index));
    }
    unsigned CurrentPlayer(unsigned manager) override{return PlayerByIndex(manager,static_cast<int>(players.Leader()));}
    unsigned NpcManager() override{Missing();}
    unsigned NpcByName(unsigned,std::string_view) override{Missing();}
    std::int32_t SetAction(unsigned actor,std::string_view action) override {
        auto& animation=Animation(actor);
        if(!animation.Select(action))return 0; // Original SetAction preserves the current animation when absent.
        players.SelectAction(Index(actor),action);players.EnterResource(Index(actor));return 1;
    }
    void SetFlag(unsigned actor,unsigned flag) override{Animation(actor).SetRestart(flag!=0);}
    void ClearFlag(unsigned actor,unsigned flag) override{Animation(actor).SetPause(flag!=0);}
    bool GetFlag(unsigned actor) override{return Animation(actor).Completed();}
    std::string_view ActionName(unsigned actor) override{return Animation(actor).MessageName();}
    void ApplyEquipmentVisuals(unsigned actor) override{
        if(!equipment_visuals)Missing();
        equipment_visuals(Index(actor),true);
    }
    void ClearWeaponEffects(unsigned actor) override {
        if(equipment_visuals)equipment_visuals(Index(actor),false);
        for(const auto& effect:players.Slots()[Index(actor)].named_weapon_effects)if(effect)Missing();
    }
    void UpdateEffectList(unsigned) override{Missing();}
    void UpdateEffectList2(unsigned) override{Missing();}
    void UpdateEffectList3(unsigned actor) override{Animation(actor).AttachHoldListener();}
    void UpdateEffectList4(unsigned actor) override{Animation(actor).RemoveHoldListener();}
    void CleanupWeaponEffects(unsigned actor) override{ClearWeaponEffects(actor);}
    std::string_view FormatActorName(unsigned actor) override{name=players.Slots()[Index(actor)].name+"-Player-Movment";return name;}
    pal4::PlayerActionWaitState* AllocateAction(unsigned size) override {
        if(pending || size!=sizeof(pal4::PlayerActionWaitState))throw std::logic_error("invalid action handler allocation");
        pending=std::make_unique<Handler>();pending->token=starting_token;return &pending->state;
    }
    pal4::PlayerEndActionWaitState* AllocateEnd(unsigned size) override {
        if(pending_end || size!=sizeof(pal4::PlayerEndActionWaitState))throw std::logic_error("invalid end action allocation");
        pending_end=std::make_unique<EndHandler>();pending_end->token=starting_token;return &pending_end->state;
    }
    unsigned ScriptExecutor() override{return PlayerNotifications::executor;}
    void ConstructAction(pal4::PlayerActionWaitState& state,std::uint8_t mode,unsigned queue) override {
        RequirePending(state);if(queue!=PlayerNotifications::queue || mode>1)throw std::logic_error("invalid action queue construction");
        pending->blocking=mode!=0;state.base[1]=static_cast<std::byte>(mode);
    }
    void ConstructEnd(pal4::PlayerEndActionWaitState& state,unsigned mode,unsigned queue) override {
        if(!pending_end || &pending_end->state!=&state || mode!=1 || queue!=PlayerNotifications::queue)throw std::logic_error("invalid end action queue");
    }
    void RequirePending(pal4::PlayerActionWaitState& state) const{if(!pending || &pending->state!=&state)throw std::logic_error("invalid pending action record");}
    void AssignName(pal4::PlayerActionWaitState& state,std::string_view value) override{RequirePending(state);pending->name=value;}
    void FlushAction(pal4::PlayerActionWaitState& state) override{RequirePending(state);}
    void FlushEnd(pal4::PlayerEndActionWaitState& state) override {
        if(!pending_end || &pending_end->state!=&state || state.vtable_address!=pal4::ScriptPlayerAction::kEndVtable)throw std::logic_error("invalid end action handler");
    }
    void AddAction(unsigned queue,pal4::PlayerActionWaitState* state) override {
        if(!state)throw std::logic_error("null action handler");
        RequirePending(*state);
        if(queue!=PlayerNotifications::queue || state->phase!=3 || state->vtable_address!=pal4::ScriptPlayerAction::kActionVtable)throw std::logic_error("invalid action notification");
        for(const auto& handler:handlers)if(handler->name==pending->name && handler->blocking)completions.push_back({handler->token,"player action replaced"});
        std::erase_if(handlers,[&](const auto& handler){return handler->name==pending->name;});handlers.push_back(std::move(pending));
    }
    unsigned AddEnd(unsigned queue,pal4::PlayerEndActionWaitState* state) override {
        if(!state || !pending_end || &pending_end->state!=state || queue!=PlayerNotifications::queue)throw std::logic_error("invalid end action registration");
        end_handlers.push_back(std::move(pending_end));return 1;
    }
    unsigned CleanupName() override{return 0;}
    void CloseAction(pal4::PlayerActionWaitState& state) override {
        for(auto& handler:handlers)if(&handler->state==&state){handler->closed=true;state.base[0]=std::byte{1};return;}
        throw std::logic_error("action close outside active queue");
    }
    void CloseEnd(pal4::PlayerEndActionWaitState& state) override {
        for(auto& handler:end_handlers)if(&handler->state==&state){handler->closed=true;return;}
        throw std::logic_error("end action close outside active queue");
    }
    unsigned ReadWord(unsigned) override{Missing();}
    unsigned EmptyStringAddress() override{Missing();}
    unsigned FindNpc(unsigned,unsigned) override{Missing();}
    void ClearAnimationFlag(unsigned component,unsigned value) override {
        if(value!=0 || component<0x170)throw std::logic_error("invalid animation hold release");
        auto& animation=Animation(component-0x170);unhold_time=animation.Time();animation.SetPause(false);
    }
    unsigned UpdatePlayerEffects(unsigned actor) override{Animation(actor).RemoveHoldListener();return 1;}
    unsigned UpdateNpcEffects(unsigned) override{Missing();}
};
struct PlayerGraphicsResume::Data {
    struct Prepared {std::shared_ptr<RestoredSceneObjectResource> resource;ActorPoseConsumer animation;};
    PlayerActions::Impl* owner{};std::array<Prepared,4> next;PlayerPoseConsumerFactory future;
    bool validated{},committed{};
    void Abort()noexcept{
        if(!owner)return;
        for(auto& p:next){p.animation={};p.resource.reset();}future={};
        owner->pending_resume.reset();owner->graphics_transition=false;owner=nullptr;validated=false;
    }
    ~Data(){Abort();}
    void ValidateResource(std::size_t i,const std::shared_ptr<RestoredSceneObjectResource>& resource)const{
        const auto& s=*owner;const auto& original=s.players.resources_[i];
        Need(resource&&resource->PreparedForResume()&&original.words&&original.owner&&s.resource_states[i],"canonical player prepared resource/checkpoint missing");
        Need(resource->RetainsCanonicalStorage(original.words),"canonical player candidate does not retain actual storage ownership");
        Need(resource->CaptureGraphicsStateWithShadow()==*s.resource_states[i],"canonical player main/shadow checkpoint differs");
        Need(resource->ActorUvAbsenceVerified()==original.owner->ActorUvAbsenceVerified(),"canonical player UV policy differs");
        Need(std::bit_cast<std::array<std::uint32_t,16>>(resource->Model())==std::bit_cast<std::array<std::uint32_t,16>>(original.owner->Model()),"canonical player cached model differs");
        Need(!resource->WorldHandle().value,"canonical player candidate is not explicit mode");
        Need(!s.playbacks[i]||s.playbacks[i]->CanRebindPoseConsumer(),"canonical player producer changed during preparation");
    }
    void Validate(){
        validated=false;
        Need(owner&&!committed&&owner->graphics_suspended&&owner->resource_graphics_suspended&&owner->graphics_transition&&
             owner->players.Prepared()&&owner->players.graphics_suspended_&&owner->pending_resume.lock().get()==this&&future,"canonical player plan is cancelled or source phase differs");
        for(std::size_t i=0;i<next.size();++i){
            const auto& original=owner->players.resources_[i];Need(bool(next[i].resource)==bool(original.owner),"canonical player resource collection changed");
            if(original.owner){Need(original.owner->GraphicsRetired()&&owner->resource_states[i],"canonical player lost retired source state");ValidateResource(i,next[i].resource);Need(!owner->playbacks[i]||bool(next[i].animation),"canonical player candidate animation missing");}
        }
        validated=true;
    }
};
PlayerGraphicsResume::PlayerGraphicsResume(std::shared_ptr<Data> data)noexcept:data_(std::move(data)){}
PlayerGraphicsResume::~PlayerGraphicsResume()=default;
void PlayerGraphicsResume::Validate(){data_->Validate();}
bool PlayerGraphicsResume::Committed()const noexcept{return data_->committed;}
void PlayerGraphicsResume::Commit(){Validate();CommitValidated();}
void PlayerGraphicsResume::CommitValidated()noexcept{
    auto& d=*data_;if(!d.owner||!d.validated||d.committed)std::terminate();auto& s=*d.owner;
    if(!s.graphics_suspended||!s.resource_graphics_suspended||!s.graphics_transition||!s.players.graphics_suspended_||s.pending_resume.lock().get()!=&d)std::terminate();
    for(std::size_t i=0;i<d.next.size();++i)if(const auto& p=d.next[i];p.resource)
        if(!p.resource->PreparedForResume()||(s.playbacks[i]&&(!p.animation||!s.playbacks[i]->CanRebindPoseConsumer())))std::terminate();
    for(std::size_t i=0;i<d.next.size();++i)if(auto& p=d.next[i];p.resource){
        if(s.playbacks[i])s.playbacks[i]->RebindPoseConsumer(std::move(p.animation));
        p.resource->CommitResume();s.players.resources_[i].owner=std::move(p.resource);s.resource_states[i].reset();
    }
    s.pose_factory=std::move(d.future);s.graphics_suspended=false;s.resource_graphics_suspended=false;s.players.graphics_suspended_=false;
    s.pending_resume.reset();s.graphics_transition=false;d.owner=nullptr;d.validated=false;d.committed=true;
}
PlayerActions::PlayerActions(PlayerRoster& p,ActorMemberReader r,PlayerPoseConsumerFactory f,Footstep step):impl_(std::make_unique<Impl>(p,std::move(r),std::move(f))){impl_->footstep=std::move(step);}
void PlayerActions::BindEquipmentVisuals(std::function<void(std::uint32_t,bool)> visuals){impl_->equipment_visuals=std::move(visuals);}
PlayerActions::~PlayerActions(){if(auto pending=impl_->pending_resume.lock())pending->Abort();}
bool PlayerActions::CanSuspendGraphics()const noexcept{
    const auto& s=*impl_;if(s.operations||s.graphics_transition||s.players.ResourceCount())return false;if(s.graphics_suspended)return true;
    return std::all_of(s.playbacks.begin(),s.playbacks.end(),[](const auto& p){return !p||!p->PoseConsumerRequired()||p->CanDetachPoseConsumer();});
}
void PlayerActions::SuspendGraphics(){
    auto& s=*impl_;Impl::GraphicsTransition transition(s);Need(!s.resource_graphics_suspended,"canonical player retirement scope differs");if(s.graphics_suspended)return;
    if(s.players.ResourceCount())throw std::logic_error("canonical player resources require coordinated shadow/root graphics retirement");
    for(const auto& player:s.playbacks)if(player&&player->PoseConsumerRequired()&&!player->CanDetachPoseConsumer())
        throw std::logic_error("player animation producer cannot retire during an operation");
    for(auto& player:s.playbacks)if(player&&player->PoseConsumerRequired())player->DetachPoseConsumer();
    s.graphics_suspended=true;
}
void PlayerActions::ResumeGraphics(PlayerPoseConsumerFactory factory){
    auto& s=*impl_;Impl::GraphicsTransition transition(s);if(!s.graphics_suspended)throw std::logic_error("player graphics are not retired");
    Need(!s.resource_graphics_suspended,"canonical player owners require their complete restore factory");
    std::array<ActorPoseConsumer,4> next;
    for(std::size_t i=0;i<s.playbacks.size();++i)if(const auto& player=s.playbacks[i];player&&player->PoseConsumerRequired()){
        if(!player->CanRebindPoseConsumer()||!factory)throw std::logic_error("player producer cannot resume its original graphics");
        next[i]=factory(static_cast<std::uint32_t>(i),*s.players.Slots()[i].actor);
        if(!next[i])throw std::logic_error("player resume factory returned no consumer");
    }
    // All factories/preconditions completed before publishing any producer.
    for(std::size_t i=0;i<next.size();++i)if(next[i])s.playbacks[i]->RebindPoseConsumer(std::move(next[i]));
    s.pose_factory=std::move(factory);s.graphics_suspended=false;
}
bool PlayerActions::GraphicsSuspended()const noexcept{return impl_->graphics_suspended;}
bool PlayerActions::CanSuspendResourceGraphics()const noexcept{
    const auto& s=*impl_;if(s.operations||s.graphics_transition||!s.players.Prepared()||!s.players.ResourceCount())return false;
    if(s.graphics_suspended)return s.resource_graphics_suspended&&s.players.graphics_suspended_;
    try{
        for(std::size_t i=0;i<s.playbacks.size();++i){const auto& p=s.playbacks[i];const auto& binding=s.players.resources_[i];
            if(p&&p->PoseConsumerRequired()&&!p->PoseConsumerDetached()&&!p->CanDetachPoseConsumer())return false;
            if(p&&p->PoseConsumerRequired()&&!binding.owner)return false;
            if(binding.owner&&(!binding.words||!binding.owner->RetainsCanonicalStorage(binding.words)||binding.owner->WorldHandle().value||
                !binding.owner->CanRetireGraphicsWithShadow(p&&p->PoseConsumerRequired()&&!p->PoseConsumerDetached()?1:0)))return false;
        }
        return true;
    }catch(...){return false;}
}
void PlayerActions::SuspendResourceGraphics(){
    auto& s=*impl_;Impl::GraphicsTransition transition(s);
    Need(s.players.Prepared()&&s.players.ResourceCount()&&(!s.graphics_suspended||s.resource_graphics_suspended),"canonical player resource retirement scope unavailable");
    std::array<std::optional<SceneObjectGraphicsRuntimeState>,4> saved;
    for(std::size_t i=0;i<s.playbacks.size();++i){const auto& p=s.playbacks[i];const auto& binding=s.players.resources_[i];
        Need(!p||!p->PoseConsumerRequired()||p->PoseConsumerDetached()||p->CanDetachPoseConsumer(),"canonical player animation cannot detach");
        Need(!p||!p->PoseConsumerRequired()||binding.owner,"mixed pose-only/canonical player retirement is not coordinated");
        if(binding.owner&&!binding.owner->GraphicsRetired()){
            Need(binding.words&&binding.owner->RetainsCanonicalStorage(binding.words)&&!binding.owner->WorldHandle().value,"canonical player storage/world ownership differs");
            Need(binding.owner->CanRetireGraphicsWithShadow(p&&p->PoseConsumerRequired()&&!p->PoseConsumerDetached()?1:0),"canonical player has external animation borrowers");
            if(!s.resource_states[i])saved[i]=binding.owner->CaptureGraphicsStateWithShadow();
        }
    }
    for(std::size_t i=0;i<saved.size();++i)if(saved[i])s.resource_states[i]=std::move(saved[i]);
    s.graphics_suspended=true;s.resource_graphics_suspended=true;s.players.graphics_suspended_=true;
    for(auto& p:s.playbacks)if(p&&p->PoseConsumerRequired()&&!p->PoseConsumerDetached())p->DetachPoseConsumer();
    for(auto& binding:s.players.resources_)if(binding.owner&&!binding.owner->GraphicsRetired())binding.owner->RetireGraphicsWithShadow();
    s.pose_factory={};
}
std::unique_ptr<PlayerGraphicsResume> PlayerActions::PrepareResourceGraphics(const PlayerResourceRestoreFactory& factory,PlayerPoseConsumerFactory future){
    auto& s=*impl_;Impl::GraphicsTransition transition(s);
    Need(s.graphics_suspended&&s.resource_graphics_suspended&&s.players.Prepared()&&s.players.graphics_suspended_&&factory&&future,"canonical player resource resume source/factory missing");
    auto data=std::make_shared<PlayerGraphicsResume::Data>();data->owner=&s;data->future=std::move(future);s.pending_resume=data;
    for(std::size_t i=0;i<s.players.resources_.size();++i)if(const auto& binding=s.players.resources_[i];binding.owner){
        Need(binding.owner->GraphicsRetired()&&binding.words&&s.resource_states[i],"canonical player has no retired complete checkpoint");
        Need(!s.playbacks[i]||s.playbacks[i]->CanRebindPoseConsumer(),"canonical player producer cannot rebind");
        auto resource=factory(static_cast<std::uint32_t>(i),*s.players.Slots()[i].actor,binding.owner->Model(),binding.words,*s.resource_states[i]);
        data->ValidateResource(i,resource);data->next[i].resource=std::move(resource);
        if(s.playbacks[i]){data->next[i].animation=data->next[i].resource->AnimationConsumer();Need(bool(data->next[i].animation),"canonical player animation candidate missing");}
    }
    data->Validate();auto result=std::unique_ptr<PlayerGraphicsResume>(new PlayerGraphicsResume(std::move(data)));transition.active=false;return result;
}
bool PlayerActions::UsesPoseConsumer(std::uint32_t index)const{const auto* player=Playback(index);return player&&player->PoseConsumerRequired();}
std::size_t PlayerActions::PoseConsumerCount()const{return std::count_if(impl_->playbacks.begin(),impl_->playbacks.end(),[](const auto& p){return p&&p->PoseConsumerRequired();});}

ScriptResponse PlayerActions::Start(ScriptToken token,std::int32_t index,std::string_view action,std::int32_t flag,bool wait) {
    Impl::Operation operation(*impl_);
    if(index<0 || index>=4)throw std::out_of_range("action player index");
    auto& s=*impl_;++s.calls;s.last_index=static_cast<unsigned>(index);s.last_flag=flag;s.last_wait=wait;s.wait_elapsed=0;s.starting_token=token;
    pal4::ScriptPlayerAction runtime(s);(void)runtime.StartIndexed(index,action,flag,wait);
    return {{},wait};
}
bool PlayerActions::SelectTaskAction(std::uint32_t index,std::string_view action,float blend) {
    Impl::Operation operation(*impl_);
    auto& s=*impl_;if(index>=4 || !s.players.Prepared())throw std::out_of_range("task action player index");
    if(!std::isfinite(blend) || blend<0)throw std::invalid_argument("invalid task action blend");
    auto& animation=s.Animation(s.players.ActorIdentity(index));
    const bool selected=blend>0?animation.SelectBlended(action,blend):animation.Select(action);
    if(selected){s.players.SelectAction(index,action);s.players.EnterResource(index);}
    return selected;
}
bool PlayerActions::SelectSceneAction(std::uint32_t index,std::string_view action) {
    Impl::Operation operation(*impl_);
    auto& s=*impl_;if(index>=4 || !s.players.Prepared())throw std::out_of_range("scene action player index");
    auto& animation=s.Animation(s.players.ActorIdentity(index));
    if(!animation.Select(action))return false;
    s.players.SelectAction(index,action);
    animation.SetRestart(true);
    s.players.EnterResource(index);
    return true;
}
void PlayerActions::SetTaskRestart(std::uint32_t index,bool enabled) {
    Impl::Operation operation(*impl_);
    if(index>=4)throw std::out_of_range("task restart player index");
    impl_->Animation(impl_->players.ActorIdentity(index)).SetRestart(enabled);
}
void PlayerActions::BindTaskMessage(std::uint32_t index,ActorMessageCallback callback) {
    Impl::Operation operation(*impl_);
    impl_->Animation(impl_->players.ActorIdentity(index)).BindMessageCallback(std::move(callback));
}
void PlayerActions::UnbindTaskMessage(std::uint32_t index) {
    Impl::Operation operation(*impl_);
    impl_->Animation(impl_->players.ActorIdentity(index)).UnbindMessageCallback();
}
void PlayerActions::RetireModelPlayback(std::uint32_t index){
    Impl::Operation operation(*impl_);
    auto& s=*impl_;
    // Notifications retain the stable Player identity, not this model's
    // playback. Keep them queued across the original in-place garb reload;
    // subsequent updates resolve the new model's playback by that identity.
    (void)s.players.ActorIdentity(index);
    s.playbacks.at(index).reset();
    s.speeds.at(index)=1.f;
}
void PlayerActions::PrepareSceneResource(std::uint32_t index){
    Impl::Operation operation(*impl_);
    if(index>=4||!impl_->players.Prepared())throw std::out_of_range("scene player resource index");
    (void)impl_->Animation(impl_->players.ActorIdentity(index));
}
void PlayerActions::SetEmotion(std::int32_t index,std::string_view name,ArenaSource& source){
    if(index<0 || static_cast<std::size_t>(index)>=impl_->players.Slots().size())return;
    const auto slot=static_cast<std::uint32_t>(index);
    PrepareSceneResource(slot);
    const auto resource=impl_->players.Resource(slot);
    Need(bool(resource) && !resource->GraphicsRetired(),"player emotion requires its live resource");
    const auto model=impl_->players.Slots()[slot].role.Text("RA_MODEL");
    const auto directory="gamedata\\PALActor\\"+std::string(model)+"\\";
    if(auto texture=source.TryReadOriginalTexture(directory,name))resource->SetFaceTexture(*texture,name);
}
void PlayerActions::ResetEmotion(std::int32_t index){
    if(index<0 || static_cast<std::size_t>(index)>=impl_->players.Slots().size())return;
    const auto slot=static_cast<std::uint32_t>(index);
    PrepareSceneResource(slot);
    const auto resource=impl_->players.Resource(slot);
    Need(bool(resource) && !resource->GraphicsRetired(),"player emotion reset requires its live resource");
    resource->RestoreFaceTexture();
}
void PlayerActions::SetLingshaLegs(std::string_view name,ArenaSource& source){
    constexpr unsigned slot=1;
    if(!impl_->players.Prepared())return;
    PrepareSceneResource(slot);
    const auto resource=impl_->players.Resource(slot);
    Need(bool(resource) && !resource->GraphicsRetired(),"Lingsha leg texture requires its live resource");
    const auto model=impl_->players.Slots()[slot].role.Text("RA_MODEL");
    const auto directory="gamedata\\PALActor\\"+std::string(model)+"\\";
    if(auto texture=source.TryReadOriginalTexture(directory,name))resource->SetLegTexture(*texture,name);
}
void PlayerActions::RestoreLingshaLegs(){
    constexpr unsigned slot=1;
    if(!impl_->players.Prepared())return;
    PrepareSceneResource(slot);
    const auto resource=impl_->players.Resource(slot);
    Need(bool(resource) && !resource->GraphicsRetired(),"Lingsha leg texture requires its live resource");
    resource->RestoreLegTexture();
}
void PlayerActions::SetTaskSpeed(std::uint32_t index,float speed) {
    Impl::Operation operation(*impl_);
    if(index>=4 || !std::isfinite(speed) || speed<0)throw std::invalid_argument("invalid task animation speed");
    impl_->speeds[index]=speed;
}
void PlayerActions::CleanupTaskWeaponEffects(std::uint32_t index) {
    Impl::Operation operation(*impl_);
    if(index>=4)throw std::out_of_range("task effect player index");
    impl_->ClearWeaponEffects(impl_->players.ActorIdentity(index));
}
void PlayerActions::Unhold(std::int32_t index) {
    Impl::Operation operation(*impl_);
    auto& s=*impl_;++s.unhold_calls;
    if(index<0 || index>=4 || !s.players.Prepared())return;
    (void)pal4::ScriptActionHoldRelease::Player(index,s);
}
ScriptResponse PlayerActions::End(ScriptToken token,std::int32_t index) {
    Impl::Operation operation(*impl_);
    auto& s=*impl_;++s.end_calls;
    if(index<0 || index>=4 || !s.players.Prepared())return {};
    s.starting_token=token;s.last_index=static_cast<unsigned>(index);
    s.end_elapsed=0;s.end_observed_complete=false;s.end_action.clear();
    pal4::ScriptPlayerAction runtime(s);(void)runtime.EndIndexed(index);return {{},true};
}
std::vector<PlayerActionCompletion> PlayerActions::Advance(float elapsed) {
    Impl::Operation operation(*impl_);
    if(!std::isfinite(elapsed) || elapsed<0)throw std::invalid_argument("invalid player action elapsed");
    auto& s=*impl_;if(!s.handlers.empty())s.wait_elapsed+=elapsed;
    for(std::size_t i=0;i<s.playbacks.size();++i)if(s.playbacks[i] && s.playbacks[i]->Clip()>=0){
        { profile::Scope timing("player_actions.resource");
        s.players.UpdateResource(static_cast<std::uint32_t>(i),elapsed);
        }
        { profile::Scope timing("player_actions.playback");
        s.playbacks[i]->Advance(elapsed*s.speeds[i]);
        }
    }
    pal4::ScriptPlayerAction runtime(s);
    for(auto& handler:s.handlers) {
        runtime.UpdateAction(handler->state);
        if(handler->closed){++s.completed;if(handler->blocking)s.completions.push_back({handler->token,{}});}
    }
    std::erase_if(s.handlers,[](const auto& handler){return handler->closed;});
    for(auto& handler:s.end_handlers){
        handler->elapsed+=elapsed;
        s.end_elapsed=handler->elapsed;
        auto& animation=s.Animation(handler->state.actor);
        const bool done=animation.Completed();const auto action=std::string(animation.Action());const auto time=animation.Time();
        runtime.UpdateEnd(handler->state);
        if(handler->closed){++s.completed_end;s.end_elapsed=handler->elapsed;s.end_action=action;s.end_time=time;s.end_observed_complete=done;s.completions.push_back({handler->token,{}});}
    }
    std::erase_if(s.end_handlers,[](const auto& handler){return handler->closed;});
    auto completed=std::move(s.completions);s.completions.clear();return completed;
}
const ActorPlayback* PlayerActions::Playback(std::uint32_t index) const{return impl_->playbacks.at(index).get();}
void PlayerActions::SampleFrames(std::uint32_t index,std::vector<Matrix>& frames) {
    Impl::Operation operation(*impl_);
    auto& playback=impl_->playbacks.at(index);if(!playback)throw std::logic_error("player animation has not been selected");playback->SampleFrames(frames);
}
void PlayerActions::Sample(std::uint32_t index,std::vector<Vertex>& output,std::vector<Matrix>* frames) {
    Impl::Operation operation(*impl_);
    auto& playback=impl_->playbacks.at(index);if(!playback)throw std::logic_error("player animation has not been selected");playback->Sample(output,frames);
    double checksum=0;for(std::size_t i=0;i<output.size();++i)for(unsigned axis=0;axis<3;++axis)checksum+=output[i].position[axis]*double((i%17+1)*(axis+1));impl_->checksums[index]=checksum;
}
void PlayerActions::WriteReport(std::ostream& output,bool include_source) const {
    const auto& s=*impl_;output<<std::setprecision(9)<<"{\"calls\":"<<s.calls<<",\"native_pose_players\":"<<PoseConsumerCount()<<",\"active_handlers\":"<<s.handlers.size()<<",\"completed_handlers\":"<<s.completed
        <<",\"player\":"<<s.last_index<<",\"execute_flag\":"<<s.last_flag<<",\"wait_mode\":"<<(s.last_wait?1:0)<<",\"wait_elapsed\":"<<s.wait_elapsed
        <<",\"unhold_calls\":"<<s.unhold_calls<<",\"unhold_time\":"<<s.unhold_time<<",\"end_calls\":"<<s.end_calls
        <<",\"active_end_handlers\":"<<s.end_handlers.size()<<",\"completed_end_handlers\":"<<s.completed_end
        <<",\"end_elapsed\":"<<s.end_elapsed<<",\"end_observed_complete\":"<<(s.end_observed_complete?"true":"false")
        <<",\"end_action\":"<<std::quoted(s.end_action)<<",\"end_time\":"<<s.end_time
        <<",\"pose_checksum\":"<<std::setprecision(14)<<s.checksums[s.last_index]<<",\"playback\":";
    if(s.playbacks[s.last_index])s.playbacks[s.last_index]->WriteReport(output,include_source);else output<<"null";
    output<<'}';
}
}
