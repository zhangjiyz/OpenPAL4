#include "core/session/jump.h"

#include "core/characters/actor_control_update.h"
#include "core/characters/actor_control_display.h"
#include "core/scene/clump_vector_motion.h"
#include "core/math/game_vector_math.h"
#include "core/session/game_session.h"
#include "core/compat/rw_math_compat.h"
#include "core/scene/scene_object_resource.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>

namespace pal4::portable {
namespace {
constexpr std::size_t database_word=35u;
constexpr std::uint32_t database_dispatch=140u;
constexpr std::uint32_t dummy_identity=1u;
void Require(bool valid,const char* message){if(!valid)throw std::logic_error(message);}
ClumpMotionVector Vector(Point3 p){return {p[0],p[1],p[2]};}
Point3 Point(ClumpMotionVector v){return {v.x,v.y,v.z};}
std::string_view Message(std::span<const std::byte> event){
    Require(event.size()>192,"jump animation event size");
    const auto* start=reinterpret_cast<const char*>(event.data()+128);
    const auto* end=static_cast<const char*>(std::memchr(start,0,64));
    Require(end!=nullptr,"unterminated jump animation event");
    return {start,static_cast<std::size_t>(end-start)};
}
}

struct ChapterJump::Impl final:IActorControlUpdateRuntime,IClumpVectorMotionRuntime,IActorControlDisplayResetRuntime {
    ChapterHost& host;
    ActorControlDatabasePrefix database;
    ActorControlPlayerPrefix player;
    std::unique_ptr<ActorRenderer> preview;
    Point3 preview_position{};
    std::optional<std::uint32_t> message_actor;
    ActorControlInput input{};
    std::uint32_t index{};
    bool preview_active{},landing_event{},danger_reset_pending{},missing_danger_recovery{};
    std::string danger_key;
    explicit Impl(ChapterHost& host):host(host){}
    const PlayerSlot& Slot() const{return host.players.Slots().at(index);}
    void SetPosition(Point3 p){
        host.players.SetPosition(index,p);
        if(Slot().auto_seek)host.placement_services->FollowPlayer(index);
    }
    ActorControlVector PlayerForward(const ActorControlPlayerPrefix&) override {
        const auto resource=host.players.Resource(index);
        const auto root=resource?resource->Model():InstanceMatrix(Slot().position,Slot().rotation);
        return {root[8],root[9],root[10]};
    }
    double PlayerProperty(const ActorControlPlayerPrefix&) override {
        return 2.0*std::bit_cast<float>(player.words[55]);
    }
    bool InteractionBlocked(ActorControlDatabasePrefix& value) override {
        return ActorControlDatabase::GetDisplayState(value)!=0u;
    }
    bool ProgressVisible() override{return host.scene_ui.progress_visible;}
    double ProgressValue() override{return host.scene_ui.jump_progress;}
    void SetProgressVisible(bool value) override {
        host.scene_ui.progress_visible=value;
        if(value)host.scene_ui.jump_progress=0.f;
    }
    ActorControlInput ReadInput() override{return input;}
    void Normalize(Point3& value) override {auto original=value;(void)rw_math::Normalize(value,original);}
    void Normalize(ClumpMotionVector& value) override {auto v=Point(value);Normalize(v);value=Vector(v);}
    double ApproximateMagnitude(const ClumpMotionVector& value) override{return GameVectorMath::ApproximateMagnitude(Point(value));}
    double PlanarRangeMagnitude(const Point3& value) override{return GameVectorMath::ApproximateMagnitude(value);}
    float VectorLength(const Point3& value) override{return std::sqrt(value[0]*value[0]+value[1]*value[1]+value[2]*value[2]);}
    ActorControlGroundResult FindGround(const Point3& value,float above,float below) override {
        const auto hit=host.game_movement->ProbeFloor(value,above,below);
        return {hit.has_value(),hit?hit->position[1]:std::numeric_limits<float>::lowest()};
    }
    ActorControlGroundResult CheckGround(const Point3& value,float above,float below) override {
        const bool found=host.game_movement->CheckActive(value,above,below);
        const auto hit=host.game_movement->LastHit();
        return {found && bool(hit),hit?hit->position[1]:std::numeric_limits<float>::lowest()};
    }
    void SetResourcePosition(ActorControlDatabasePrefix&,const Point3& position,std::uint32_t mode) override {
        Require(mode==0,"invalid jump preview transform");
        preview_position=position;
    }
    void MoveResource(ActorControlDatabasePrefix&,const Point3& delta,std::uint32_t mode) override {
        Require(mode==1,"invalid jump preview translation");
        for(std::size_t axis=0;axis<3;++axis)preview_position[axis]+=delta[axis];
    }
    std::uint32_t HAnimFrameId(std::uint32_t clump) override {
        Require(clump==dummy_identity,"invalid jump preview identity");
        return preview_active?dummy_identity:0u;
    }
    void AddClump(std::uint32_t clump) override {
        Require(clump==dummy_identity && host.controller.Dummy(),"missing original jump preview actor");
        if(host.scene_renderer && !preview){
            auto renderer=host.scene_renderer->Backend().createActor();
            Require(bool(renderer),"jump preview actor backend is unavailable");
            renderer->Build(*host.controller.Dummy());
            preview=std::move(renderer);
        }
        preview_active=true;
    }
    void RemoveClump(std::uint32_t clump) override {
        Require(clump==dummy_identity,"invalid jump preview removal");
        preview_active=false;
    }
    void ProcessClumpAtomics(std::uint32_t clump) override {
        // Actual source is built and traversed during the Scene render phase.
        Require(clump==dummy_identity && preview_active,"invalid jump preview registration");
    }
    ClumpVectorMotionState Motion() const {
        std::array<std::uint32_t,12> words;
        std::copy_n(database.words.begin()+1,words.size(),words.begin());
        return std::bit_cast<ClumpVectorMotionState>(words);
    }
    void StoreMotion(const ClumpVectorMotionState& motion){
        const auto words=std::bit_cast<std::array<std::uint32_t,12>>(motion);
        std::copy(words.begin(),words.end(),database.words.begin()+1);
    }
    void ConfigureTransition(ActorControlDatabasePrefix&,const Point3& start,const Point3& finish,float gravity) override {
        auto motion=Motion();ClumpMotionVector unused{};
        (void)ClumpVectorMotion::Initialize(motion,unused,Vector(start),Vector(finish),
            std::bit_cast<float>(database.words[21]),gravity,*this);
        StoreMotion(motion);
    }
    Point3 ScaleMovement(float elapsed) override {
        auto motion=Motion();ClumpMotionVector result{};
        (void)ClumpVectorMotion::ScaleAndSetStatus(motion,result,elapsed);
        StoreMotion(motion);
        return Point(result);
    }
    void PlayerCommand(ActorControlPlayerPrefix&,std::string_view command) override {
        Require(host.player_actions->SelectTaskAction(index,command),"original jump action unavailable");
        SelectGameAnimation(host,index,command);
        if(command=="C06_2"){
            host.player_actions->BindTaskMessage(index,[this](auto event){
                const auto message=Message(event);
                if(IsJumpDisplayResetMessage(message))landing_event=true;
                // JL is a native RET-only listener. Other fallback messages
                // are unrelated to the jump listener and must not stop play.
            });
            message_actor=index;
        }
    }
    void SnapPlayerPosition(ActorControlPlayerPrefix&,const Point3& p,std::uint32_t mode) override {
        Require(mode==0,"invalid jump snap mode");SetPosition(p);
    }
    void SetAnimationFlag(ActorControlPlayerPrefix&,std::uint32_t flag) override {
        Require(flag<=1,"invalid jump animation flag");host.player_actions->SetTaskRestart(index,flag!=0);
    }
    void ProcessUiEvents(std::uint32_t mode) override {
        Require(mode==0,"invalid jump UI event");host.scene_ui.jump_hint_visible=false;
    }
    void SetMonsterFlags() override {SetChapterMonsterPursuitStopped(host,true);}
    void PlayMusic(std::string_view path,std::uint32_t mode) override {
        Require(host.sound_services && mode==1,"jump takeoff sound owner unavailable");
        (void)host.sound_services->PlayEffectSample(path,true);
    }
    float MovementHeight() override{return host.controller.State().collision_radius;}
    void ProcessMovement(ActorControlPlayerPrefix&,std::uint32_t first,std::uint32_t second,
                         std::uint32_t third,const ActorControlMovementBounds& bounds,Point3& move) override {
        Require(first==1 && second<=1 && third==1,"invalid jump collision modes");
        auto upper=bounds.upper,lower=bounds.lower;
        host.game_movement->ResolvePlayerCollision(*host.scene_collision,upper,lower,move,host.players.ActorIdentity(index),second!=0);
    }
    void AdjustPlayerPosition(Point3& position,float radius,float range,std::uint32_t mode) override {
        Require(mode==0,"invalid jump floor selection mode");
        (void)host.game_movement->SelectAndUpdate(position,radius,range);
    }
    void SetPlayerPosition(ActorControlPlayerPrefix&,const Point3& position) override {SetPosition(position);}
    void UpdateMinimap(const ActorControlPlayerPrefix&) override {
        host.placement_services->UpdateGrid(Slot().position,Slot().rotation);
    }
    Point3 CameraPosition() override{return host.game_camera->Pose().eye;}
    void SetAudioPosition(const Point3& value) override {
        Require(bool(host.jump_audio.listener),"jump scene spatial listener is not bound");
        host.jump_audio.listener(value);
    }
    std::uint32_t CollisionObject() override {
        if(host.game_movement->ActiveChild()==1)return 2u;
        return host.arena->collision.floor.empty()?0u:1u;
    }
    bool SweepCollision(const Point3& start,const Point3& finish,std::uint32_t object,ActorControlCollisionResult& result) override {
        Require(object==CollisionObject(),"invalid jump landing geometry");
        const auto hit=host.game_movement->SweepFloor(start,finish);
        if(!hit)return false;
        result.response=hit->position;
        return true;
    }
    void ResolvePlayerCollision(ActorControlPlayerPrefix& p,const Point3& hit,std::uint32_t mode) override {
        SnapPlayerPosition(p,hit,mode);
        if(host.game_movement->SelectAndUpdate(hit,1.f,1.f) && host.game_movement->ActiveChild()==0){
            if(const auto floor=host.game_movement->LastHit())host.placement_services->UpdateFloorAttributes(0,*floor);
        }
    }
    EffectPlayback::Handle DangerHandle() const{return {database.words[128],database.words[129]};}
    bool NameNodeNeedsUpdate(ActorControlDatabasePrefix&) override{return host.effect_playback && host.effect_playback->Contains(DangerHandle());}
    void HandleNameEvent(ActorControlDatabasePrefix&) override {
        auto handle=DangerHandle();host.effect_playback->Stop(handle);
        database.words[128]=handle.id;database.words[129]=handle.system;
    }
    void HandleNameEventWithContext(ActorControlDatabasePrefix& state,std::uint32_t,std::uint32_t mode) override {
        Require(mode==1,"invalid jump effect cleanup");HandleNameEvent(state);
    }
    std::string_view FloorSound() override {return host.floor_attributes->SoundPath();}
    void PlayFloorSound(std::string_view sound,const Point3& position,std::uint32_t count,float radius,float volume) override {
        Require(bool(host.jump_audio.spatial_sample),"jump landing spatial sample owner is not bound");
        host.jump_audio.spatial_sample(sound,position,count,radius,volume);
    }
    std::array<std::uint32_t,2> CreateEffect(std::string_view name,const Point3& position,std::uint32_t count,std::uint32_t flag) override {
        const auto handle=host.effect_playback->CreateAt(name,position,static_cast<std::int32_t>(count),flag!=0);
        return {handle.id,handle.system};
    }
    void ReleaseTemporaryEffect() override {} // Value handle; ownership stays with EffectPlayback.
    void SetEffectVisibility(ActorControlDatabasePrefix&,const ActorControlPlayerPrefix&) override {
        if(host.effect_playback->Contains(DangerHandle()))
            host.effect_playback->SetPositionFollower(DangerHandle(),[this]{return Slot().position;});
    }
    void InitializeScript() override {Require(bool(host.event_scripts),"jump danger script owner is not bound");}
    std::string_view ArenaScriptPath() override{return host.arena->description.world;}
    bool ScriptCached(std::string_view) override{return host.event_scripts->Contains(ArenaScriptPath(),"void danger()");}
    std::uint32_t CreateInterpreter(std::string_view world,std::string_view path,std::string_view name) override {
        Require(world==ArenaScriptPath() && name=="danger","invalid jump danger script request");
        danger_key=path;return 1u;
    }
    bool InterpreterRaisedException(std::uint32_t id) override {
        Require(id==1 && !danger_key.empty(),"invalid jump danger interpreter");
        host.event_scripts->LoadWorld(ArenaScriptPath());
        return host.game->HasFunction(ArenaScriptPath(),"void danger()");
    }
    void HandleScriptException(std::uint32_t id) override {
        Require(id==1 && host.event_scripts->Push(ArenaScriptPath(),"void danger()")==0,"jump could not queue original danger script");
        // The danger script locks the player before asking to return to the
        // takeoff point. That lock clears the controller's flight dispatch.
        danger_reset_pending=true;
    }
    void ReleaseInterpreter(std::uint32_t id) override {Require(id==1,"invalid jump script release");danger_key.clear();}
    void ShowScriptError() override {
        // Some original world modules have no danger() at all. Without a
        // script to invoke service 209, the completed flight cannot unlock.
        host.trace << "jump danger script unavailable; restore takeoff position" << std::endl;
        missing_danger_recovery=true;
        danger_reset_pending=true;
    }
    void CleanupScripts() override {danger_key.clear();}
    void UnbindMessage(){
        if(message_actor && host.player_actions)host.player_actions->UnbindTaskMessage(*message_actor);
        message_actor.reset();
    }
    ActorControlWorldPoint ActorPosition(std::uint32_t actor) override {
        Require(actor==index+1,"invalid jump display actor");return Slot().position;
    }
    float ActorHeight(std::uint32_t actor) override {
        Require(actor==index+1,"invalid jump display height actor");
        const auto bounds=ActorBindBox(*Slot().actor);
        Require(bool(bounds),"jump display actor box unavailable");return bounds->maximum[1];
    }
    std::uint32_t CameraSubsystem() override {return 1u;}
    std::uint32_t ActiveCamera(std::uint32_t subsystem) override {
        Require(subsystem==1 && host.damage_projection,"jump display camera unavailable");
        return host.damage_projection->ActiveCamera();
    }
    ActorControlScreenPoint Project(std::uint32_t camera,const ActorControlWorldPoint& position) override {
        return host.damage_projection->Project(camera,position);
    }
    std::uint32_t UiFrameManager() override {return 1u;}
    void ProcessUiState(std::uint32_t manager,std::uint32_t mode) override {
        Require(manager==1 && mode==1,"invalid jump scene display");host.scene_ui.ShowScene(true);
    }
    std::uint32_t MonsterManager() override {return 1u;}
    void ClearMonsterFlags(std::uint32_t manager) override {
        Require(manager==1,"invalid jump monster owner");SetChapterMonsterPursuitStopped(host,false);
    }
    ActorControlScreenPoint ConvertCoordinates(std::uint32_t manager,const ActorControlScreenPoint&,
                                                const ActorControlScreenPoint& mixed) override {
        Require(manager==1 && host.damage_projection,"jump screen coordinates unavailable");
        return host.damage_projection->ConvertCoordinates(mixed);
    }
    std::uint8_t ProcessUiEvents(std::uint32_t manager,std::uint32_t mode,
                                 const ActorControlScreenPoint& position) override {
        Require(manager==1 && mode<=1,"invalid jump display event");
        host.scene_ui.jump_hint_visible=mode!=0;
        if(mode)host.scene_ui.jump_hint_position=position;
        return 1u;
    }
};

ChapterJump::ChapterJump(ChapterHost& host):impl_(std::make_unique<Impl>(host)){}
ChapterJump::~ChapterJump(){
    impl_->UnbindMessage();
    if(impl_->NameNodeNeedsUpdate(impl_->database))impl_->HandleNameEvent(impl_->database);
}
bool ChapterJump::InFlight() const noexcept {
    return impl_->host.controller.OriginalState().words[183]==database_dispatch;
}
void ChapterJump::CancelCharge(){
    auto& runtime=*impl_;auto& host=runtime.host;
    if(InFlight())return;
    host.controller.original_->words[database_word+29]=0u;
    host.scene_ui.progress_visible=false;
    runtime.preview_active=false;
    host.jump_key_suppressed=host.jump_key_held;
    host.jump_key_released=false;
}
bool ChapterJump::Advance(float elapsed){
    auto& runtime=*impl_;auto& host=runtime.host;auto& words=host.controller.original_->words;
    if(runtime.danger_reset_pending)return InFlight();
    if(!InFlight() && !host.jump_key_held && !host.jump_key_released)return false;
    Require(host.controller.State().actor && host.game_movement && host.scene_collision &&
        host.placement_services && host.effect_playback && host.player_actions && host.floor_attributes &&
        host.game_camera,"jump requires live Scene owners");
    runtime.index=*host.controller.State().actor;
    auto& database=runtime.database.words;
    std::copy_n(words.begin()+database_word,database.size(),database.begin());
    database[40]=dummy_identity;
    database[127]=runtime.index+1;
    if(!database[20]){
        database[20]=std::bit_cast<std::uint32_t>(100.f);
        database[21]=std::bit_cast<std::uint32_t>(15.f);
    }
    const auto actor=runtime.Slot().actor.get();
    Require(actor!=nullptr,"jump actor resource unavailable");
    const auto sphere=ActorBindSphere(*actor);
    Require(bool(sphere),"jump actor sphere unavailable");
    runtime.player.words[55]=std::bit_cast<std::uint32_t>((*sphere)[3]);
    for(std::size_t axis=0;axis<3;++axis){
        const auto position=runtime.Slot().position[axis];
        runtime.player.words[43+axis]=std::bit_cast<std::uint32_t>(position);
        runtime.player.words[56+axis]=std::bit_cast<std::uint32_t>(position+(*sphere)[axis]);
    }
    runtime.player.words[59]=std::bit_cast<std::uint32_t>((*sphere)[3]);
    if(host.scene_ui.progress_visible){
        const auto charge=static_cast<double>(host.scene_ui.jump_progress)+static_cast<double>(elapsed)*0.40000001f;
        host.scene_ui.jump_progress=charge>1.0?0.f:static_cast<float>(charge);
    }
    runtime.input={host.jump_key_held && !host.jump_key_suppressed?1:0,1u,std::exchange(host.jump_key_released,false)?1u:0u};
    if(runtime.landing_event){
        runtime.UnbindMessage();
        runtime.landing_event=false;
        (void)ActorControlDatabase::ResetAndUpdateDisplay(runtime.database,runtime);
        words[183]=0u;
    }else if(ActorControlDatabase::Update(runtime.database,runtime.player,elapsed,runtime)){
        words[183]=database_dispatch;
    }
    // +128 is owned by live EVF callbacks. The remaining written slots
    // contain only motion and effect data, outside the overlapped subobject.
    std::copy_n(database.begin()+1,31,words.begin()+database_word+1);
    words[database_word+34]=database[34];
    words[database_word+128]=database[128];
    words[database_word+129]=database[129];
    if(runtime.missing_danger_recovery){
        runtime.missing_danger_recovery=false;
        ResetPlayerToStart();
        (void)ActorControlDatabase::ResetAndUpdateDisplay(runtime.database,runtime);
    }
    return InFlight();
}
void ChapterJump::ResetPlayerToStart(){
    auto& runtime=*impl_;auto& host=runtime.host;auto& words=host.controller.original_->words;
    if(!runtime.danger_reset_pending && !InFlight())return;
    runtime.UnbindMessage();
    runtime.landing_event=false;
    ActorControlDatabase::ResetPlayer(runtime.database,&runtime.player,0u,runtime);
    runtime.danger_reset_pending=false;
    words[183]=0u;
    std::copy_n(runtime.database.words.begin()+28,4,words.begin()+database_word+28);
    words[database_word+128]=runtime.database.words[128];
    words[database_word+129]=runtime.database.words[129];
}
void ChapterJump::DrawPreview(){
    auto& runtime=*impl_;auto& host=runtime.host;
    if(!runtime.preview_active)return;
    Require(runtime.preview && host.scene_renderer,"jump preview renderer is unavailable");
    runtime.preview->SetInstanceMatrix(InstanceMatrix(runtime.preview_position,0.f));
    runtime.preview->Render();
}
}
