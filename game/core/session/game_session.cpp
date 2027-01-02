#include "ui/game/minimap.h"
#include "core/base/frame_profile.h"
#include "core/effects/frame_deferred.h"
#include "core/scripting/script_world_effects.h"
#include "core/base/diagnostic_snapshots.h"
#include "core/base/game_text_format.h"
#include "core/resources/game_path.h"
#include "core/session/game_session.h"
#include "core/saves/native_dialog_settings_snapshot.h"
#include "media/audio/sound_asset.h"
#include "core/session/scene_music.h"
#include "core/session/game_system_data.h"
#include "ui/game/dialog.h"
#include "core/scripting/script_money_transaction.h"
#include "core/scripting/tutorial.h"
#include "ui/game/tutorial_assets.h"
#include "core/session/save.h"
#include "core/session/save_load.h"
#include "core/session/cg.h"
#include "core/session/reward_discovery.h"
#include "core/scripting/event_progress_keys.h"
#include "core/scripting/script_state_name.h"
#include "core/session/controller_frame.h"
#include "core/characters/pal_actor_control_floor_sound.h"
#include "core/resources/gameplay_database.h"
#include "core/characters/original_player_data.h"
#include "ui/game/loading_diagnostics.h"
#include "core/resources/dff_collision.h"
#include "core/characters/party_magic_query.h"
#include "core/characters/actor_playback.h"
#include "core/characters/animation_table.h"
#include "core/scripting/script_party_membership.h"
#include "core/scripting/script_player_garb.h"
#include "core/scene/player_random_position.h"
#include "core/scripting/script_world_misc.h"
#include "core/scripting/script_builtin_forwarders.h"
#include "core/scripting/script_round_times.h"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iterator>
#include <map>
#include <sstream>
namespace pal4::portable {
using Clock=std::chrono::steady_clock;
namespace {
const char* StateName(ScriptState state){return ScriptStateName(state);}
void Error(ChapterHost& host,const std::exception& error){host.ready=false;host.error=error.what();host.trace<<"error="<<error.what()<<std::endl;}

class ChapterRoundCounter final : public IScriptRoundTimesRuntime {
public:
    explicit ChapterRoundCounter(ChapterHost& host):host_(host){
        if(!host_.global_settings || !host_.save_global_settings)
            throw std::logic_error("round counter has no live settings owner");
    }
    std::uint32_t GlobalData() override{return settings_token;}
    std::uint32_t ReadWord(std::uint32_t address) override{
        if(address!=settings_token+0x28u)throw std::invalid_argument("foreign round counter word");
        return host_.global_settings->Word(0x28u);
    }
    void WriteWord(std::uint32_t address,std::uint32_t value) override{
        if(address!=settings_token+0x28u)throw std::invalid_argument("foreign round counter word");
        host_.global_settings->SetWord(0x28u,value);
    }
    void SaveSettings(std::uint32_t token) override{
        if(token!=settings_token)throw std::invalid_argument("foreign round counter owner");
        host_.save_global_settings();
    }
private:
    static constexpr std::uint32_t settings_token=1u;
    ChapterHost& host_;
};

class ChapterLogoNavigation final : public IScriptLogoNavigationRuntime {
public:
    ChapterLogoNavigation(ChapterHost& host,ScriptToken token):host_(host),token_(token){}
    std::uint32_t GameInstance() override{return 1u;}
    std::uint32_t EnterState(std::uint32_t game,std::uint32_t state,std::uint32_t argument) override{
        if(game!=1u || state!=0u || argument!=0u || !host_.game || host_.game->TopId()!=token_.context)
            throw std::logic_error("invalid script return-to-title owner");
        host_.script_logo_context=token_.context;
        return 1u;
    }
private:
    ChapterHost& host_;
    ScriptToken token_;
};

class ChapterPlayerGarb final : public IScriptPlayerGarbRuntime {
public:
    explicit ChapterPlayerGarb(ChapterHost& host):host_(host) {
        Need(host_.players.Prepared() && host_.arena && host_.arena_source && host_.distance &&
             host_.scene_renderer && host_.player_scene && host_.player_actions);
    }
    std::uint32_t PlayerManager()override{return manager;}
    std::uint32_t PlayerByIndex(std::uint32_t owner,std::int32_t slot)override{
        Need(owner==manager);
        return slot>=0 && slot<4?manager+stride*static_cast<std::uint32_t>(slot):0u;
    }
    void AssignModelText(std::uint32_t buffer,std::string_view model)override{models_.at(Index(buffer-0xa18u))=model;}
    bool AllocateModelText(std::uint32_t buffer,std::uint32_t length,std::uint32_t preserve)override{
        Need(length==3 && preserve==1);models_.at(Index(buffer-0xa18u)).reserve(length);return true;
    }
    void WriteModelText(std::uint32_t buffer,std::string_view model)override{AssignModelText(buffer,model);}
    bool NeedsModelReload(std::uint32_t player)override{
        const auto index=Index(player);
        if(host_.players.Slots()[index].role.Text("RA_MODEL")==models_[index])return false;
        const auto& model=models_[index];
        auto actor=host_.arena_source->ReadOriginalActorResource("gamedata\\PALActor\\"+model+"\\",model,{},true);
        PrepareActorInstanceRoot(actor);
        staged_=std::make_unique<Actor>(std::move(actor));
        staged_distance_=std::make_unique<AtomicDistanceInstance>(*staged_,*host_.distance);
        return true;
    }
    std::uint32_t ReadDword(std::uint32_t address)override{
        if(address==manager+0x2c50u)return host_.players.Leader();
        return host_.players.Slots()[Index(address-0x1f0u)].active;
    }
    std::uint32_t ArenaManager()override{return arena;}
    void ScriptOnRemove(std::uint32_t owner,std::uint32_t player)override{
        Need(owner==arena);host_.player_scene->LeaveBlendPlayer(Index(player));
    }
    void ProcessAndCleanup(std::uint32_t player)override{
        const auto index=Index(player);
        Need(bool(staged_) && bool(staged_distance_));
        host_.player_actions->RetireModelPlayback(index);
        host_.scene_renderer->RetireDetachedPlayer(index);
        host_.player_distance[index].reset();
        host_.players.ReplaceDetachedModel(index,std::move(models_[index]),std::move(staged_));
        host_.player_distance[index]=std::move(staged_distance_);
        host_.player_actions->PrepareSceneResource(index);
        host_.scene_renderer->SetPlayerSceneGeometry(index,false);
        Need(host_.player_actions->SelectTaskAction(index,"C01"));
    }
    void SetStateFlag(std::uint32_t player,std::uint32_t flag)override{
        Need(flag==1);host_.player_scene->RestoreGarbActivity(Index(player),true);
    }
    void ScriptOnAdd(std::uint32_t owner,std::uint32_t player)override{
        Need(owner==arena);host_.player_scene->EnterBlendPlayer(Index(player));
    }
    std::uint32_t ActorControl()override{return control;}
    void SetActor(std::uint32_t owner,std::uint32_t player)override{
        Need(owner==control);BindChapterPlayerActor(host_,Index(player),host_.arena->description.type);
    }
private:
    static constexpr std::uint32_t manager=0x10000u,stride=0xb14u,arena=0x20000u,control=0x30000u;
    static void Need(bool condition){if(!condition)throw std::logic_error("player costume requires live scene/model owners");}
    static std::uint32_t Index(std::uint32_t player){
        Need(player>=manager && (player-manager)%stride==0 && (player-manager)/stride<4);
        return (player-manager)/stride;
    }
    ChapterHost& host_;
    std::array<std::string,4> models_;
    std::unique_ptr<Actor> staged_;
    std::unique_ptr<AtomicDistanceInstance> staged_distance_;
};

class ChapterSignpostBackend final : public ArenaSignpostBackend {
    struct Item {std::optional<Actor> source;std::unique_ptr<ActorPlayback> playback;std::string first_clip;std::array<float,3> position{};float yaw{};std::uint32_t restart{};bool attached{};};
    ChapterHost& host_;std::map<std::uint32_t,Item> actors_;std::uint32_t next_{0x6e000000u};
    Item& Get(std::uint32_t id){return actors_.at(id);}
    void Transform(std::uint32_t id){auto& a=Get(id);if(a.attached){if(!host_.scene_renderer)throw std::logic_error("signpost renderer unavailable");host_.scene_renderer->SetDynamicWorldActorTransform(id,InstanceMatrix(a.position,a.yaw));}}
public:
    explicit ChapterSignpostBackend(ChapterHost& host):host_(host){}
    std::optional<ArenaSignpostPlayer> Player(unsigned i)override{
        if(!host_.players.Prepared()||i>=host_.players.Slots().size())return std::nullopt;
        const auto& p=host_.players.Slots()[i];return ArenaSignpostPlayer{p.position,p.rotation[1]};
    }
    std::uint32_t CreateActor()override{
        if(next_==0xffffffffu)throw std::overflow_error("signpost identities exhausted");
        const auto id=++next_;actors_.emplace(id,Item{});return id;
    }
    void LoadActor(std::uint32_t id,unsigned index)override{
        if(index<1u||index>10u||!host_.arena_source)throw std::invalid_argument("signpost model source unavailable");
        auto& a=Get(id);if(a.source)throw std::logic_error("signpost model already loaded");
        a.source=host_.arena_source->ReadOriginalActorResource("gamedata\\PALObject\\M001\\","M001");
    }
    void LoadSnare(std::uint32_t id,std::uint32_t)override{
        if(!host_.arena_source)throw std::logic_error("snare model source unavailable");
        auto& a=Get(id);if(a.source)throw std::logic_error("snare model already loaded");
        constexpr std::string_view directory="gamedata\\PALObject\\OM05\\";
        const auto tab=host_.arena_source->ReadObjectMember(directory,"OM05.tab");
        if(!tab)throw std::runtime_error("original OM05 animation table missing");
        const auto table=ReadAnimationTable(*tab);
        if(table.empty()||!table.front().second.ends_with(".anm"))throw std::runtime_error("original OM05 first animation missing");
        a.first_clip=table.front().second.substr(0,table.front().second.size()-4u);
        a.source=host_.arena_source->ReadOriginalActorResource(directory,"OM05",{},true);
    }
    void SetAnimationRestart(std::uint32_t id,std::uint32_t flag)override{auto& a=Get(id);a.restart=flag;if(a.playback)a.playback->SetRestartFlagBits(flag);}
    void AdvanceActor(std::uint32_t id,float elapsed)override{auto& a=Get(id);if(!a.playback)throw std::logic_error("snare animation owner unavailable");a.playback->Advance(elapsed);}
    void PlaySkillSound(std::string_view name)override{
        if(!host_.sound_services||!name.ends_with(".wav"))throw std::logic_error("skill sound owner unavailable");
        (void)host_.sound_services->PlayUiSound(name.substr(0,name.size()-4u),1u);
    }
    void UpdateTreasureDiscovery(bool enabled)override{
        if(!host_.scene_objects||!host_.minimap)throw std::logic_error("treasure discovery scene owner unavailable");
        const auto objects=host_.scene_objects->DiscoveryObjects();host_.minimap->UpdateTreasureDiscovery(objects,enabled);
    }
    void UpdateOreDiscovery(bool enabled)override{
        if(!host_.scene_objects||!host_.minimap)throw std::logic_error("ore discovery scene owner unavailable");
        const auto objects=host_.scene_objects->DiscoveryObjects();host_.minimap->UpdateOreDiscovery(objects,enabled);
    }
    void SetPosition(std::uint32_t id,const std::array<float,3>& p)override{Get(id).position=p;Transform(id);}
    void SetRotation(std::uint32_t id,float yaw)override{Get(id).yaw=yaw;Transform(id);}
    void Attach(std::uint32_t id)override{
        auto& a=Get(id);if(a.attached)return;
        if(!a.source||!host_.scene_renderer)throw std::logic_error("signpost world owner unavailable");
        host_.scene_renderer->AddDynamicWorldActor(id,*a.source,InstanceMatrix(a.position,a.yaw));a.attached=true;
        if(!a.first_clip.empty()&&!a.playback){
            try{
                auto source=host_.arena_source;
                a.playback=std::make_unique<ActorPlayback>(*a.source,"OM05",[source](std::string_view member){
                    constexpr std::string_view prefix="OM05\\";if(!member.starts_with(prefix))throw std::logic_error("snare animation member owner");
                    return source->ReadObjectMember("gamedata\\PALObject\\OM05\\",member.substr(prefix.size()));
                },ActorMessageCallback{},false,ActorClipLoader{},host_.scene_renderer->DynamicWorldActorAnimationConsumer(id));
                if(!a.playback->Select(a.first_clip))throw std::runtime_error("original OM05 first animation unavailable");
                a.playback->SetRestartFlagBits(a.restart);
            }catch(...){a.playback.reset();host_.scene_renderer->RemoveDynamicWorldActor(id);a.attached=false;throw;}
        }
    }
    void Detach(std::uint32_t id)override{
        auto& a=Get(id);if(!a.attached)return;
        if(!host_.scene_renderer){
            if(host_.graphics_handoff||host_.graphics_abandoned){a.attached=false;return;}
            throw std::logic_error("signpost world owner unavailable");
        }
        host_.scene_renderer->RemoveDynamicWorldActor(id);a.attached=false;
    }
    void SetColor(std::uint32_t id,std::uint32_t color)override{
        auto& a=Get(id);if(!a.attached||!host_.scene_renderer)throw std::logic_error("signpost colour owner unavailable");
        host_.scene_renderer->SetDynamicWorldActorColour(id,color);
    }
    void DestroyActor(std::uint32_t id)override{Get(id).playback.reset();Detach(id);if(actors_.erase(id)!=1)throw std::logic_error("foreign signpost actor");}
    ArenaSignpostEffect CreateEffect(std::string_view name,const std::array<float,3>& p)override{
        if(!host_.effect_playback)throw std::logic_error("signpost effect owner unavailable");
        const auto h=host_.effect_playback->CreateAt(name,p,-1,false);return {h.id,h.system};
    }
    bool EffectActive(ArenaSignpostEffect h)override{return host_.effect_playback&&host_.effect_playback->Contains({h.id,h.owner});}
    void StopEffect(ArenaSignpostEffect h)override{
        if(!host_.effect_playback)throw std::logic_error("signpost effect owner unavailable");
        EffectPlayback::Handle value{h.id,h.owner};host_.effect_playback->Stop(value);
    }
};

void UpdateLocalFloatHint(ChapterHost& host,bool entering) {
    // ActorControl's embedded display database at +0x8c. The original
    // LocalFloat factory dispatches 0 on entry and 1 on departure.
    if(!host.controller.UpdateLocalFloatDisplayGate(entering)){
        host.scene_ui.jump_hint_visible=false;
        host.scene_ui.progress_visible=false;
        return;
    }
    if(!host.controller.State().actor || !host.players.Prepared() || !host.damage_projection)
        throw std::logic_error("EVF LocalFloat requires the active actor and Scene screen projection");
    const auto& actor=host.players.Slots()[*host.controller.State().actor];
    const auto bounds=actor.actor?ActorBindBox(*actor.actor):std::nullopt;
    if(!bounds)throw std::logic_error("EVF LocalFloat actor height is unavailable");
    auto point=actor.position;
    point[1]+=bounds->maximum[1]+20.f;
    auto& projection=*host.damage_projection;
    projection.RequireReady();
    host.scene_ui.jump_hint_position=projection.ConvertCoordinates(projection.Project(projection.ActiveCamera(),point));
    host.scene_ui.jump_hint_visible=true;
}
}

void ReleaseMonsterGraphics(ChapterHost& session) {
    session.monster_draws=session.monster_triangles=0;session.monster_render_result={};
    if(session.monster_graphics)session.monster_graphics->Release();
    session.monster_graphics.reset();
}
std::size_t ChapterNativeMonsterConsumerCount(const ChapterHost& host){
    return host.monster_scene_runtime&&!host.monster_scene_runtime->Closed()?host.monster_scene_runtime->Monsters().PoseConsumerCount():0;
}
void UploadMonsterGraphics(ChapterHost& session) {
    if(!session.monster_scene_runtime)return;
    if(!session.distance)throw std::logic_error("monster graphics require the shared distance owner");
    if(!session.monster_graphics)
        session.monster_graphics=std::make_unique<MonsterSceneGraphics>(session.monster_scene_runtime->Monsters(),*session.distance);
    if(session.scene_renderer&&session.staged_monster_render_resources){
        session.monster_graphics->Upload(session.scene_renderer->Backend(),*session.staged_monster_render_resources);
        session.staged_monster_render_resources.reset();
    }else if(session.scene_renderer)session.monster_graphics->Upload(session.scene_renderer->Backend());
    else session.monster_graphics->Upload();
}

namespace {
void EnsureActorPackage(ChapterHost& session) {
    if(session.actor_package)return;
    // Keep the stream and its index under the same chapter lifetime. Publish
    // neither until both are valid; retries cannot observe a half-open owner.
    auto stream=std::make_unique<std::ifstream>(ResolveOriginalPath(session.game_data+"/palactor.cpk"),std::ios::binary);
    if(!*stream)throw std::runtime_error("cannot open original palactor.cpk");
    auto package=std::make_unique<PackageReader>(*stream);
    session.actor_package_stream=std::move(stream);session.actor_package=std::move(package);
}
}
std::optional<std::vector<std::uint8_t>> ReadActorMember(ChapterHost& session,std::string_view name) {
    return session.actor_action_metadata.Read(name,[&session,name]()->std::optional<std::vector<std::uint8_t>>{
        EnsureActorPackage(session);
        if(!session.actor_package->Find(name))return {};
        auto bytes=session.actor_package->Read(name);session.trace<<"original actor member="<<name<<" bytes="<<bytes.size()<<'\n';return bytes;
    });
}
std::optional<std::vector<std::uint8_t>> ReadUiMember(ChapterHost& session,std::string_view member) {
    if(!session.ui_package){
        session.ui_package_stream=std::make_unique<std::ifstream>(ResolveOriginalPath(session.game_data+"/ui.cpk"),std::ios::binary);
        if(!*session.ui_package_stream)throw std::runtime_error("cannot open user ui.cpk");
        session.ui_package=std::make_unique<PackageReader>(*session.ui_package_stream);
    }
    std::string key(member);std::replace(key.begin(),key.end(),'/','\\');
    // The original cpk index is case-insensitive; normalize the cache key so
    // mixed-case references to the same layout/imageset share one entry.
    std::string cache_key=key;
    for(char& c:cache_key)if(c>='A'&&c<='Z')c=static_cast<char>(c-'A'+'a');
    if(const auto cached=session.ui_member_cache.find(cache_key);cached!=session.ui_member_cache.end())
        return cached->second;
    if(!session.ui_package->Find(key))return {};
    auto bytes=session.ui_package->Read(key);session.trace<<"original UI member="<<key<<" bytes="<<bytes.size()<<'\n';
    constexpr std::size_t max_entry_bytes=4u*1024u*1024u;
    constexpr std::size_t max_cache_bytes=64u*1024u*1024u;
    if(bytes.size()<=max_entry_bytes && bytes.size()<=max_cache_bytes-session.ui_member_cache_bytes){
        session.ui_member_cache_bytes+=bytes.size();
        session.ui_member_cache.emplace(std::move(cache_key),bytes);
    }
    return bytes;
}

void SelectGameAnimation(ChapterHost& session,std::uint32_t index,std::string_view action) {
    if(session.controller.State().actor!=index)throw std::logic_error("animation controller is not bound to player");
    const auto& actor=*session.players.Slots()[index].actor;bool found=false;
    for(std::size_t i=0;i<actor.clips.size();++i)if(actor.clips[i].name==action){session.clip=static_cast<int>(i);found=true;}
    if(!found)throw std::logic_error("selected player animation is missing");
    session.animation_start=Clock::now();
}
class PlacementServices final:public IPlayerPlacementServices {
public:
    explicit PlacementServices(ChapterHost& owner):session(owner){}
    void FollowPlayer(std::uint32_t index) override {
        if(!session.camera_follow || !session.controller.State().actor || !session.players.Prepared() || index>=4)throw std::logic_error("placement camera follow owner is unavailable");
        session.camera_follow->FollowPlayer();
    }
    void UpdateFloorAttributes(unsigned child,const FloorHit& hit) override {
        if(!session.arena || !session.floor_attributes || !session.game_movement)
            throw std::logic_error("placement floor owner is unavailable");
        const auto triangle=session.game_movement->ResolveFloorTriangle(child,hit,[&](std::uint32_t clump){
            if(!session.scene_objects)throw std::logic_error("placement platform geometry owner is unavailable");
            return session.scene_objects->LocalFloatGeometry(clump);
        });
        if(triangle)session.floor_attributes->Update(*triangle);
    }
    void UpdateGrid(Point3 position,Point3 rotation) override {
        if(!session.minimap)throw std::logic_error("placement minimap owner is not bound");
        session.minimap->UpdatePlayer(position,rotation);
        if(session.capture_frame_traces){
            session.Probe("minimap-player-probe.json",[&](std::ostream& report){session.minimap->WriteReport(report);});
            session.Probe("minimap-placement-probe.json",[&](std::ostream& placement){session.minimap->WriteReport(placement);});
        }
    }
    bool HasMovementComponent(std::uint32_t player)const override{return session.controller.State().actor && *session.controller.State().actor==player;}
    void SetAnimationRestart(std::uint32_t player,bool value) override{if(!session.player_actions)throw std::logic_error("placement animation restart owner unavailable");session.player_actions->SetTaskRestart(player,value);}
    void SelectAnimation(std::uint32_t player,std::string_view action) override {
        if(!session.player_actions || !session.player_actions->SelectTaskAction(player,action))throw std::logic_error("placement player animation is unavailable");
        if(session.controller.State().actor==player)SelectGameAnimation(session,player,action);
    }
private:ChapterHost& session;
};
class SceneFloorEffect final : public pal4::IActorControlFloorSoundRuntime {
public:
    explicit SceneFloorEffect(ChapterHost& session):session_(session){}
    pal4::ActorControlFloorText CurrentFloorText() override {
        const std::string_view path=session_.floor_attributes->SoundPath();
        return {static_cast<std::uint32_t>(path.size()),path};
    }
    std::uint32_t EffectTransform(std::uint32_t linked_object) override {
        if(!linked_object || linked_object!=session_.controller.OriginalState().words[223u])
            throw std::logic_error("scene floor effect has a foreign clump");
        return 1u;
    }
    std::uint32_t CreateEffect(std::string_view name,std::uint32_t transform,
                               std::uint32_t repeats,std::uint32_t flag) override {
        if(transform!=49u || repeats!=1u || flag!=0u || !session_.effect_playback)
            throw std::logic_error("scene floor effect requires the active scene owner");
        const auto& slot=session_.players.Slots().at(*session_.controller.State().actor);
        handle_=session_.effect_playback->CreateAt(name,slot.position,1,false);
        return 1u;
    }
    void UpdateEffect(std::uint32_t handle,std::uint32_t rotation,std::uint8_t option) override {
        if(handle!=1u || rotation!=session_.controller.OriginalState().words[1u]+160u || option!=0u)
            throw std::logic_error("scene floor effect has a foreign rotation");
        if(session_.effect_playback->Contains(handle_))
            session_.effect_playback->SetRotation(handle_,session_.players.Slots().at(*session_.controller.State().actor).rotation);
    }
    void ReleaseEffect(std::uint32_t) override {handle_={};}
private:
    ChapterHost& session_;
    EffectPlayback::Handle handle_{};
};
// ActorControl 0x421F80: a named FL/FR marker on the controlled actor, not
// the 0.2 s obstacle timer. Resolve actor and ground at dispatch, not on load.
void PlayerFootstep(ChapterHost& session,std::uint32_t slot,unsigned foot){
    auto& controller=session.controller;
    if(controller.State().actor!=slot || !controller.OriginalState().words[0] ||
       !session.floor_attributes || !session.players.Slots().at(slot).active)return;
    const auto& path=session.floor_attributes->SoundPath();
    if(path.empty())return;
    auto& audio=session.jump_audio;
    if(audio.field_listener && audio.spatial_sample && session.game_camera){
        auto camera=session.game_camera->Pose();
        auto position=session.players.Slots()[slot].position;
        camera.target[2]=-camera.target[2];
        camera.forward[2]=-camera.forward[2];
        position[2]=-position[2];
        const float gain=session.global_snapshot?session.global_snapshot->AudioLevel(1):1.f;
        audio.field_listener(camera.target,camera.forward,gain);
        if(gain>0.f){
            try{audio.spatial_sample(path,position,1u,600.f,300.f);}
            catch(const OriginalSoundNotFound&){/* Missing optional WAV does not suppress the foot effect. */}
        }
    }
    SceneFloorEffect floor(session);
    controller.DispatchFootEffect(foot,path,floor);
}
class ResetServices final:public IControllerResetServices {
public:
    explicit ResetServices(ChapterHost& owner):session(owner){}
    void SetDefaultCursor() override{session.scene_ui.cursor="default.cur";}
    void ClearPlatformInput() override{
        session.input_x=session.input_y=0;session.camera_yaw_input=session.camera_pitch_input=0;
        session.direction_input.Reset();
        session.requested_action.clear();
#if PAL4_MODERN_GAMEPAD
        if(session.modern_movement_active && session.controller.Initialized()){
            session.controller.SetMovementMode(session.controller.State().input.mode);
            session.controller.SetAnalogMovementResult(false);
        }
        session.modern_movement_active=false;
#endif
        if(session.player_actions && session.controller.State().actor)session.player_actions->SetTaskSpeed(*session.controller.State().actor,1);
    }
    void HideInteractionUi() override{session.scene_ui.HideInteraction();}
    void RequireMovementFrame() override{session.hud_movement->RequireBound();}
    void UpdateMovementFrame() override{session.hud_movement->Update();}
    std::uint32_t PetIdentity() const override {
        if (!session.pet_owner) throw std::logic_error("controller pet owner is unavailable");
        return session.pet_owner->Identity();
    }
    bool PetEnabled(std::uint32_t pet) const override {
        if (!session.pet_owner || session.pet_owner->Identity()!=pet)
            throw std::logic_error("controller pet owner identity mismatch");
        return session.pet_owner->Enabled();
    }
    void ResetPetScene() override { session.pet_owner->Detach(); }
    void UpdateFlashEffect(std::uint32_t actor,std::uint32_t mode) override{
        if(!session.effect_playback || !session.players.Prepared())throw std::logic_error("controller flash scene owner is unavailable");
        if(!session.controller_flash)session.controller_flash=std::make_unique<ControllerFlash>(*session.effect_playback);
        const auto& player=session.players.Slots().at(actor);
        session.controller_flash->Update(actor,mode,InstanceMatrix(player.position,player.rotation));
    }
    bool FlashEffectActive() const override{return session.controller_flash && session.controller_flash->Active();}
    void StopFlashEffect() override{if(session.controller_flash)session.controller_flash->Stop();}
    bool InvincibilityEffectActive(std::uint32_t* handle) override{return ChapterInvincibilityEffectActive(session,handle);}
    void StopInvincibilityEffect(std::uint32_t* handle) override{StopChapterInvincibilityEffect(session,handle);}
    void RefreshInvincibility(float seconds) override{RefreshChapterInvincibility(session,seconds);}
    void SetMonsterPursuitStopped(bool stopped) override {
        SetChapterMonsterPursuitStopped(session,stopped);
    }
private:ChapterHost& session;
};
void UpdateChapterPet(ChapterHost& session, float elapsed) {
    if (!session.pet_owner || !session.pet_owner->Enabled() ||
        !session.arena_source || !session.scene_renderer) return;
    const auto& control = session.controller.State();
    const bool attached = session.pet_owner->Attached();
    session.pet_owner->Update(*session.arena_source, *session.scene_renderer, session.players,
                              control.input.mode, control.enabled, elapsed);
    if (!attached && session.pet_owner->Attached())
        session.trace << "original pet actor 339 attached to leader slot 0" << std::endl;
}
void SetChapterMinimapLevel(ChapterHost& session,std::int32_t level) {
    if(!session.minimap)throw std::logic_error("minimap level owner is not bound");
    if(level>=0 && static_cast<std::size_t>(level)<session.minimap->LayerCount())
        session.minimap->SelectLayer(static_cast<std::size_t>(level));
    // Original SetTextureByIndex ignores invalid indices, but still refreshes the player grid.
    if(session.players.Prepared() && session.players.Leader()<session.players.Slots().size()) {
        const auto& player=session.players.Slots().at(session.players.Leader());
        session.minimap->UpdatePlayer(player.position,player.rotation);
    }
}
class ReadyServices final:public IArenaReadyServices {
public:
    void SetMinimapLevel(std::int32_t level) override {SetChapterMinimapLevel(session,level);}
    explicit ReadyServices(ChapterHost& owner):session(owner){
        names.reserve(session.original_scenes.size());hints.reserve(session.original_scenes.size());
        for(const auto& scene:session.original_scenes){
            auto upper=[](std::string text){for(auto& c:text)if(c>='a' && c<='z')c=static_cast<char>(c-'a'+'A');return text;};
            names.push_back({upper(scene.world),upper(scene.scene)});
            hints.push_back({names.back()[0],names.back()[1],scene.title});
        }
    }
    std::span<const pal4::ArenaReadyHintRecord> HintRecords() override{return hints;}
    std::uint32_t CreateHintWindow() override{if(!session.interaction_hints)throw std::logic_error("arena hint owner is missing");return session.interaction_hints->CreateHintWindow();}
    void ShowHint(std::uint32_t window,std::string_view text,float x,float y,float duration,std::uint32_t first,std::uint32_t second) override{
        if(!session.interaction_hints)throw std::logic_error("arena hint owner is missing");
        session.interaction_hints->InitializeHintWindow(window,text,x,y,duration,first,second);
    }
    void InitializePetStoredData() override {
        // PetManager::InitializeStoredPetData (0x43E2E0): source==0 returns.
        // No pet load service has completed in this runtime. Future loading
        // must populate this owner before enabling the nonempty branch.
        if(session.pet_stored_source)throw std::logic_error("stored pet initialization is not bound");
        if(!session.pet_owner)throw std::logic_error("pet owner is unavailable");
        session.pet_owner->InitializeStoredData();
    }
    void UpdateGrid(Point3 position,Point3 rotation) override {
        if(!session.minimap)throw std::logic_error("arena ready minimap owner is not bound");
        session.minimap->UpdatePlayer(position,rotation);
        session.Probe("minimap-player-probe.json",[&](std::ostream& report){session.minimap->WriteReport(report);});
    }
    std::uint32_t Milliseconds() override {
        return static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
    }
private:ChapterHost& session;std::vector<std::array<std::string,2>> names;std::vector<pal4::ArenaReadyHintRecord> hints;
};
void UnbindScriptOnlyCombat(ChapterHost& session) {
    if(!session.script_only_combat_bound)return;
    if(!session.application_states || !session.combat_scripts)throw std::logic_error("script-only Combat owner retired before handoff");
    auto& composition=session.application_states->CombatComposition();
    if(!composition.IsShutdown())composition.UnbindScripts(*session.combat_scripts);
    session.script_only_combat_bound=false;
}
void StopGame(ChapterHost& session) {
    if(session.recovery)session.recovery->Reset();
    if(session.status_windows)session.status_windows->Reset();
    if(session.scene_cg)session.scene_cg->Reset();
    // The Combat bootstrap shuts down the composition during retirement.
    // Release its borrowed script handoff before that shutdown begins.
    UnbindScriptOnlyCombat(session);
    if(session.stop_combat_application){
        auto stop=session.stop_combat_application;
        stop();
        session.stop_combat_application={};
    }
    auto* owned_combat_host=session.application_states
        ? &session.application_states->CombatHost() : nullptr;
    if(session.pal_object_owner){session.pal_object_owner->Close();session.pal_object_owner.reset();}
    session.player_gob_attachment.reset();session.npc_gob_attachment.reset();
    session.player_blends.reset();if(session.player_scene){session.player_scene->Close();session.player_scene.reset();}
    if(session.monster_gameplay){session.monster_gameplay->Close();session.monster_gameplay.reset();}
    if(session.combat_scripts)session.combat_scripts->UnbindHandoff();
    session.scene_uv.reset();
    // Machine tasks borrow inventory/equipment, hints/audio, effect playback
    // and render resources. Retire their consumers before any of those owners.
    session.chapter_jump.reset();
    session.scene_interaction.reset();session.free_movement.reset();
    if(session.scene_objects)session.scene_objects->UnbindLocalFloats();
    session.local_float_carrier.reset();session.local_float_helpers.reset();
    ReleaseObjectGraphics(session);session.scene_objects.reset();session.machine_services.reset();
    // Skill records borrow both the live world and effect playback. Retire
    // them while those owners are still available.
    if(session.arena_skill_state){session.arena_skill_state->Close();session.arena_skill_state.reset();}
    session.arena_signpost_backend.reset();
    session.graphics_handoff.reset();session.graphics_abandoned=false;
    if(session.pet_owner)session.pet_owner->Detach();
    if(session.scene_renderer)session.scene_renderer->Clear();
    session.render_scene_seconds=0;
    if(session.damage_feedback)session.damage_feedback->Clear();
    session.movement_input_gate.Reset();
    session.direction_input.Reset();
    session.trade.Reset();
    session.forge.reset();
    session.strengthening.reset();
    session.enchantment.reset();
    session.forge_prescriptions.reset();
    session.quest_dialog.Reset();
    session.reward_discovery.reset();session.inventory_services.reset();session.inventory.reset();session.property_catalog.clear();session.item_messages.clear();
    session.scene_interaction.reset();session.free_movement.reset();session.scene_events.reset();session.event_scripts.reset();session.interaction_hints.reset();session.interaction_text.clear();session.input_confirm=session.confirm_pending=session.confirm_suppressed=false;session.free_idle={};session.free_control_active=false;
    session.scene_effect_frames.close();session.scene_effect_capture_remaining=0;
    ClearChapterInvincibility(session);
    session.controller_flash.reset();session.gob_effect_preview.reset();session.weather.reset();session.effect_playback.reset();session.effect_camera_hosts.reset();session.playback_frames.close();session.playback_capture_remaining=0;session.playback_action.clear();
    ReleaseChapterPlaybackGraphics(session);
    session.effect_sequence.reset();session.effect_audio.reset();session.sequence_frames.close();session.sequence_capture_remaining=0;
    ReleaseChapterSequenceGraphics(session);
    session.particle_preview.reset();session.particle_frames.close();session.particle_capture_remaining=0;
    if(session.particle_counts.instances)throw std::logic_error("particle preview owner was not released");
    session.effect_preview_tasks.reset();session.effect_task_frames.close();session.effect_preview.reset();session.effect_preview_textures.reset();session.effect_preview_documents.reset();session.effect_preview_package.reset();session.effect_preview_stream.reset();session.effect_preview_triangles=0;
    if(session.effect_preview_counts.cylinders)throw std::logic_error("effect preview owners were not released");
    if(session.game)session.game->Clear();
    session.story_choice.Reset();
    session.sliding_puzzle.Reset();
    session.jigsaw_puzzle.Reset();
    session.world_map.Reset();
    session.world_map_script.clear();
    session.monster_scripts.reset();
    if(session.staged_monster_scene_runtime){session.staged_monster_scene_runtime->Close();session.staged_monster_scene_runtime.reset();}
    session.staged_monster_render_resources.reset();
    ReleaseMonsterGraphics(session);
    if(session.monster_scene_runtime){session.monster_scene_runtime->Close();session.monster_scene_runtime.reset();}
    if(session.game_media)session.game_media->Cancel();
    session.tutorial.reset();session.tutorial_catalog.clear();session.tutorial_presentation.reset();session.tutorial_presentation_id=0;
    session.dialog.reset();session.dialog_assets.reset();session.ui_package.reset();session.ui_package_stream.reset();session.ui_member_cache.clear();session.ui_member_cache_bytes=0;session.dialog_frames.close();session.dialog_revision=0;session.dialog_clear_pending=true;
    session.time_script.reset();
    session.ui_countdown.reset();session.ui_countdown_expiry.reset();
    session.game.reset();session.game_script_bytes.Clear();session.game_modules.clear();session.time_script_modules.clear();session.game_effect.reset();session.game_media.reset();session.game_settings.reset();session.game_arena.reset();session.sound_services.reset();session.game_services.reset();session.game_frames.close();
    session.game_placement.reset();session.placement_services.reset();session.game_movement.reset();
    session.player_rotation.reset();session.player_notifications.reset();
    session.arena_ready.reset();session.ready_input.reset();session.ready_services.reset();session.pet_stored_source=0;
    session.system_ui_permissions.reset();session.game_entries={};
    session.pet_show=0;session.player_valid_words={};session.saved_arena_cache.entries.clear();
    session.player_walks.reset();session.walk_frames.close();session.npc_action_frames.close();session.npc_walk_frames.close();
    session.player_equipment.reset();session.player_turns.reset();session.player_actions.reset();
    session.actor_action_metadata.WriteReport(session.trace);session.trace<<'\n';session.actor_action_metadata.Clear();
    session.actor_package.reset();session.actor_package_stream.reset();session.action_frames.close();
    for(auto& instance:session.player_distance)instance.reset();
    session.player_render_clip.Reset();session.player_pose_frames.clear();
    session.npc_blends.reset();session.npc_flights.reset();session.npc_walks.reset();session.npc_actions.reset();ReleaseNpcGraphics(session);session.scene_npcs.reset();
    session.scene_collision.reset();
    session.object_distance.clear();session.npc_distance.clear();session.environment_distance.reset();session.distance.reset();session.minimap.reset();
    ReleaseEnvironmentGraphics(session);session.arena.reset();session.game_modules.clear();session.scene_initializers=0;
    session.camera_follow.reset();session.controller.Shutdown();
    if(session.pet_owner){session.pet_owner->Close();session.pet_owner.reset();}
    session.players.Clear();
    session.camera_tracks.reset();session.camera_frames.close();session.game_camera.reset();
    session.arena_source.reset();
    session.floor_attributes.reset();session.temperature_floor_selection=4;session.minimap_absence_verified=false;
    session.scene_ui={};
    ++session.media_generation;session.media_cancel_pending=true;session.game_recorded_calls=0;
    session.requested_new_game=false;session.game_reported=false;session.game_frame=0;session.game_globals.fill(0);
    session.script_logo_context.reset();
    if(session.application_states){
        session.application_states->Shutdown();
        if(session.combat_host==owned_combat_host)session.combat_host=nullptr;
        session.application_states.reset();
    }
}
TutorialView ChapterTextWindowView(const ChapterHost& session){
    if(session.interaction_hints && session.interaction_hints->View().visible){
        const auto& hint=session.interaction_hints->View();TutorialView view;
        view.generation=hint.generation;view.id=hint.id;view.revision=hint.revision;view.visible=true;view.source=hint.text;return view;
    }
    if(session.tutorial)return session.tutorial->View();
    TutorialView view;view.generation=session.media_generation;return view;
}
bool CloseChapterTextWindow(ChapterHost& session,std::uint64_t generation,std::uint64_t id){
    const auto view=ChapterTextWindowView(session);
    if(!view.visible || view.generation!=generation || view.id!=id)return false;
    session.confirm_suppressed=session.input_confirm;session.confirm_pending=false;
    if(session.interaction_hints && session.interaction_hints->Close(generation,id))return true;
    return session.tutorial && session.tutorial->Close(generation,id);
}
void SetChapterInteractionInput(ChapterHost& session,bool pressed){
    if(session.status_windows && (session.status_windows->Visible(1) || session.status_windows->Visible(2))){
        // Map the platform confirm edge to the original Enter scan code. The
        // Click page consumes release; Repeat consumes press. Never leak the
        // same input into world interaction or a subsequent dialogue.
        if(pressed!=session.input_confirm){
            if(pressed)session.status_windows->KeyDown(28);
            else session.status_windows->KeyUp(28);
        }
        session.input_confirm=pressed;session.confirm_pending=false;session.confirm_suppressed=pressed;return;
    }
    if(session.sliding_puzzle.visible() || session.jigsaw_puzzle.visible() || session.story_choice.View().visible || session.world_map.View().visible){
        session.input_confirm=pressed;session.confirm_pending=false;session.confirm_suppressed=pressed;return;
    }
    if(!pressed)session.confirm_suppressed=false;
    if(pressed && ((session.tutorial && session.tutorial->View().visible) || (session.dialog && session.dialog->View().visible)))session.confirm_suppressed=true;
    if(pressed && !session.input_confirm && !session.confirm_suppressed)session.confirm_pending=true;
    session.input_confirm=pressed;
}
void SetChapterJumpInput(ChapterHost& host,bool held) noexcept {
    if(host.jump_key_held && !held){
        host.jump_key_released=!host.jump_key_suppressed;
        host.jump_key_suppressed=false;
    }
    host.jump_key_held=held;
}
void TutorialPresentationDeleter::operator()(TutorialPresentation* presentation) const noexcept { delete presentation; }
const TutorialPresentation* ChapterTextWindowPresentation(ChapterHost& session){
    const auto view=ChapterTextWindowView(session);if(!view.visible)return nullptr;
    if(!session.tutorial_presentation || session.tutorial_presentation_id!=view.id){
        if(!session.dialog_assets)throw std::logic_error("text window assets owner is missing");
        if(session.interaction_hints && session.interaction_hints->View().visible){const auto& hint=session.interaction_hints->View();session.tutorial_presentation.reset(new TutorialPresentation(PrepareHintPresentation(*session.dialog_assets,view.source,hint.x,hint.y)));}
        else session.tutorial_presentation.reset(new TutorialPresentation(PrepareTutorialPresentation(*session.dialog_assets,view.source)));
        session.tutorial_presentation_id=view.id;
    }
    return &*session.tutorial_presentation;
}
namespace {
void EnsureInventory(ChapterHost& session){
    if(session.inventory_services)return;
    if(!session.interaction_hints || !session.sound_services)throw std::logic_error("inventory UI/audio services are missing");
    session.inventory=std::make_unique<Inventory>(session.property_catalog);
    // InventorySlotArray::Construct creates three empty learned GameDB
    // collections. Loading a save subsequently restores their saved contents;
    // a new game must not inherit every database recipe as learned progress.
    session.inventory->InitializeGameDataCategories({});
    session.inventory_services=std::make_unique<InventoryServices>(*session.inventory,session.property_catalog,[&session](std::uint32_t key)->std::optional<std::string>{
        const auto found=session.item_messages.find(key);return found==session.item_messages.end()?std::nullopt:std::optional(found->second);
    },[&session](std::string_view text,float x,float y,float duration){session.interaction_hints->ShowMessage(text,x,y,duration);},
       [&session](std::string_view name,std::uint32_t repeats){(void)session.sound_services->PlayUiSound(name,repeats);});
    if(session.global_snapshot && session.player_equipment){
        if(!session.global_settings)throw std::logic_error("chapter global settings owner missing");
        session.reward_discovery=std::make_unique<ChapterRewardDiscovery>(*session.inventory,session.player_equipment->Stock(),*session.global_settings,*session.global_snapshot);
    }
}
}
void EnsureChapterInventory(ChapterHost& session){EnsureInventory(session);}
PortableForge& EnsureChapterForge(ChapterHost& session) {
    if(!session.player_equipment || !session.forge_prescriptions)
        throw std::logic_error("Foundry requires the chapter equipment owner and original prescriptions");
    EnsureChapterInventory(session);
    if(!session.forge)
        session.forge=std::make_unique<PortableForge>(*session.forge_prescriptions,*session.inventory,*session.player_equipment);
    return *session.forge;
}
PortableStrengthening& EnsureChapterStrengthening(ChapterHost& session) {
    if(!session.player_equipment || !session.forge_prescriptions)
        throw std::logic_error("Strengthening requires the chapter equipment owner and original prescriptions");
    EnsureChapterInventory(session);
    if(!session.strengthening)
        session.strengthening=std::make_unique<PortableStrengthening>(
            *session.forge_prescriptions,*session.inventory,*session.player_equipment,session.crt_random);
    return *session.strengthening;
}
PortableEnchantment& EnsureChapterEnchantment(ChapterHost& session) {
    if(!session.player_equipment || !session.forge_prescriptions)
        throw std::logic_error("Enchantment requires the chapter equipment owner and original prescriptions");
    EnsureChapterInventory(session);
    if(!session.enchantment)
        session.enchantment=std::make_unique<PortableEnchantment>(
            *session.forge_prescriptions,*session.inventory,*session.player_equipment);
    return *session.enchantment;
}
void CreateChapterSceneObjects(ChapterHost& session){
    if(session.scene_objects || session.machine_services || !session.arena || !session.minimap || !session.arena_source)
        throw std::logic_error("chapter scene creation requires a fresh arena/minimap owner");
    EnsureInventory(session);
    if(!session.player_equipment)throw std::logic_error("Machine services require chapter equipment owner");
    session.machine_services=std::make_unique<MachineServices>(*session.inventory,*session.player_equipment,
        session.property_catalog,session.equipment_catalog,session.item_messages,*session.interaction_hints,
        *session.sound_services,[&session](std::uint32_t key){
            if(session.global_snapshot)session.global_snapshot->RecordEventKey(key);
            else pal4::InsertEventProgressKey(session.opened_object_events,key);
        });
    auto bindings=session.machine_services->Bindings();
    bindings.obstacle_actor=[&session]()->std::optional<SceneObstacleActor>{
        if(!session.controller.Initialized() || !session.controller.OriginalState().words[0])return {};
        const auto index=session.controller.State().actor;
        if(!index)return {};
        const auto& slot=session.players.Slots().at(*index);
        const auto sphere=slot.actor?ActorBindSphere(*slot.actor):std::nullopt;
        if(!sphere)throw std::logic_error("obstacle push actor bounds unavailable");
        return SceneObstacleActor{slot.position,(*sphere)[3]*2.f,(*sphere)[3]};
    };
    bindings.obstacle_force=[&session](Point3 displacement,float elapsed){
        if(!session.free_movement || !session.floor_attributes)
            throw std::logic_error("obstacle push movement owners unavailable");
        (void)session.free_movement->ApplyWorldForce(displacement);
        SceneFloorEffect floor(session);
        session.controller.TickOriginalFloorSound(elapsed,floor);
    };
    bindings.control.reset_actor_and_sync=[&session](std::uint32_t flag){ResetServices reset(session);session.controller.ResetAndSync(flag!=0,reset);};
    bindings.control.process_ui_events=[&session](std::uint32_t flag){
        session.scene_ui.ShowScene(flag!=0);
        session.machine_services->SetControlLocked(flag==0);
    };
    bindings.control.current_actor=[&session](){const auto actor=session.controller.State().actor;return actor?session.players.ActorIdentity(*actor):0u;};
    bindings.control.set_actor_state=[&session](std::uint32_t actor,std::string_view action){
        const auto slot=session.controller.State().actor;
        if(!slot || session.players.ActorIdentity(*slot)!=actor || action!="C01" || !session.player_actions || !session.player_actions->SelectTaskAction(*slot,action))
            throw std::logic_error("Machine control actor action owner unavailable");
    };
    bindings.control.set_player_state=[&session](std::uint32_t flag){session.players.SetAutoSeek(flag!=0);};
    auto machine_contexts=std::make_shared<std::vector<std::pair<std::string,std::uint64_t>>>();
    const auto prune_machine_contexts=[&session,machine_contexts]{
        std::erase_if(*machine_contexts,[&session](const auto& entry){return !session.game || !session.game->HasActiveContext(entry.second);});
    };
    bindings.script.actor_control_active=[&session]{return session.game && session.game->State()!=ScriptState::failed && session.controller.State().enabled;};
    bindings.script.script_system_busy=[&session]{if(!session.game)return false;const auto state=session.game->State();return state==ScriptState::prepared || state==ScriptState::suspended || state==ScriptState::failed;};
    bindings.script.script_path_active=[machine_contexts,prune_machine_contexts]{prune_machine_contexts();return !machine_contexts->empty();};
    bindings.script.contains=[machine_contexts,prune_machine_contexts](std::string_view name){prune_machine_contexts();return std::any_of(machine_contexts->begin(),machine_contexts->end(),[name](const auto& entry){return entry.first==name;});};
    bindings.script.push=[&session,machine_contexts](std::string_view name){
        if(!session.event_scripts || !session.arena || !session.game)throw std::logic_error("Machine script owner unavailable");
        const auto& world=session.arena->description.world;session.event_scripts->LoadWorld(world);
        if(session.event_scripts->Push(world,"void "+std::string(name)+"()")!=0)return false;
        machine_contexts->emplace_back(name,session.game->TopId());return true;
    };
    bindings.quake.initialize=[&session](float duration,float amplitude,float frequency){if(!session.game_camera)throw std::logic_error("Machine quake camera unavailable");session.game_camera->InitializeQuake(duration,amplitude,frequency);};
    bindings.quake.active=[&session](bool active){if(!session.game_camera)throw std::logic_error("Machine quake camera unavailable");session.game_camera->SetQuakeActive(active);};
    bindings.camera.start_all=[&session](std::string_view name){
        if(!session.camera_tracks || !session.arena)throw std::logic_error("Machine camera track owner unavailable");
        const auto& area=session.arena->description;
        return session.camera_tracks->RunAll(area.world,area.scene,name);
    };
    bindings.camera.playing=[&session]{if(!session.camera_tracks)throw std::logic_error("Machine camera track owner unavailable");return session.camera_tracks->Playing();};
    bindings.camera.control_state=[&session]{return session.controller.OriginalState().words[0];};
    bindings.camera.set_control_state=[&session](std::uint32_t value){ResetServices reset(session);session.controller.ResetAndSync(value!=0,reset);};
    bindings.camera.camera_mode=[&session]{if(!session.game_camera)throw std::logic_error("Machine active camera unavailable");return session.game_camera->ActiveCollisionWord();};
    bindings.camera.set_camera_mode=[&session](std::uint32_t value){if(!session.game_camera)throw std::logic_error("Machine active camera unavailable");session.game_camera->SetActiveCollisionWord(value);};
    bindings.camera.auto_seek=[&session]{if(!session.game_camera || !session.camera_follow)throw std::logic_error("Machine camera follow owner unavailable");(void)session.game_camera->SetMode(session.game_camera->Mode());session.camera_follow->FollowPlayer();};
    bindings.move_audio.play=[&session](std::string_view name,std::int32_t repeats){return session.sound_services->PlayNamedSound(name,repeats);};
    bindings.move_audio.exists=[&session](std::uint32_t handle){return session.sound_services->SampleExists(handle);};
    bindings.move_audio.playing=[&session](std::uint32_t handle){return session.sound_services->SamplePlaying(handle);};
    bindings.move_audio.stop=[&session](std::uint32_t handle){session.sound_services->StopSample(handle);};
    bindings.move_audio.pause=[&session](std::uint32_t handle){session.sound_services->PauseSample(handle);};
    bindings.obstacle_damage=[&session](float damage){ApplyChapterStatusDamage(session,damage);};
    bindings.obstacle_timed_status=[&session](float duration,float interval,float damage){StartChapterStatusDamage(session,duration,interval,damage);};
    bindings.random_wait=[&session](float minimum,float maximum){
        const auto milliseconds=static_cast<std::uint32_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
        const auto seed=static_cast<float>(milliseconds);
        if(seed>0.f)
            session.crt_random.Seed(static_cast<std::uint32_t>(static_cast<std::uint64_t>(seed)),CrtRandomSite::game);
        const auto value=session.crt_random.Next15(CrtRandomSite::game);
        return static_cast<float>(static_cast<double>(value)*0.00003051850947599719*
            static_cast<double>(maximum-minimum)+minimum);
    };
    session.scene_objects=std::make_unique<SceneObjects>(*session.arena,*session.minimap,
        [&session](auto directory,auto member){return session.arena_source->ReadObjectMember(directory,member);},
        session.effect_playback.get(),session.scene_renderer?session.scene_renderer->ObjectResourceFactory():SceneObjectResourceFactory{},
        std::move(bindings));
}
void ChapterHost::SetRenderDistanceMultiplier(unsigned multiplier) {
    render_distance_multiplier=multiplier>=1 && multiplier<=8 ? multiplier : 1;
    if(distance)distance->SetRenderMultiplier(render_distance_multiplier);
}
void InitializeChapterGameSession(ChapterHost& session) {
    RequireChapterGraphicsRunning(session);
    StopGame(session);
    session.pet_owner=std::make_unique<ChapterPetOwner>();
    session.pal_object_owner=std::make_unique<ChapterPalObjectOwner>();
    session.last_diagnostic_error.clear();
    diagnostic_snapshots.Publish("error","{\"schema\":1,\"active\":false}");
    session.game_clock.Reset();
    session.game_entries.InitializeCoreDefaults();
    auto database=ReadGameplayDatabasePackage(session.game_data);
    auto player_data=ReadOriginalPlayerData(database);
    session.roles=std::move(player_data.roles);session.upgrades=std::move(player_data.upgrades);session.equipment_catalog=std::move(player_data.equipment);
    session.original_scenes=std::move(database.scenes);
    session.combat_areas=std::move(database.combat_areas);
    session.missions=std::move(database.missions);
    session.story_descriptions=std::move(database.story_descriptions);
    session.property_catalog=std::move(database.properties);
    session.tutorial_catalog=std::move(database.tutorials);
    session.help_topics=std::move(database.help_topics);
    session.help_tips=std::move(database.help_tips);
    session.interaction_text=std::move(database.game_strings);
    session.item_messages=session.interaction_text;
    session.scene_effect_frames.open(session.directory+"/scene-effect-frames.jsonl",std::ios::trunc);if(!session.scene_effect_frames)throw std::runtime_error("cannot write scene effect frames");
    session.arena_source=std::make_shared<ArenaSource>(session.game_data);
    session.game_services=std::make_unique<GameServices>(session.trace);
    session.ui_countdown=std::make_unique<ChapterUiCountdown>([&session](std::string_view callback){
        if(!session.arena)throw std::logic_error("portrait countdown requires its original world script");
        // A zero duration expires inside the initiating script call; defer
        // pushing until the VM is outside Tick.
        if(!session.ui_countdown_expiry)
            session.ui_countdown_expiry=std::pair{session.arena->description.world,std::string(callback)};
    });
    session.game_services->ui_countdown=session.ui_countdown.get();
    session.game_services->saved_ui_countdown=[&session]{
        return std::bit_cast<std::int32_t>(session.game_entries.Get(70u).value());
    };
    session.game_services->open_weather=[&session](std::int32_t type){if(!session.weather)throw std::logic_error("weather scene owner unavailable");session.weather->Open(type);};
    session.game_services->close_weather=[&session]{if(!session.weather)throw std::logic_error("weather scene owner unavailable");session.weather->Close();};
    session.game_services->bgm_is_in_area=[&session](std::string_view requested){
        if(!session.arena)throw std::logic_error("BGM area requires a loaded arena");
        return BgmAreaMatches(requested,session.arena->runtime_scene.empty()?session.arena->description.scene:session.arena->runtime_scene);
    };
    session.game_services->play_cg=[&session](std::int32_t index){
        if(!session.scene_cg)throw std::logic_error("Scene CG graphics owner is not bound");
        session.scene_cg->Play(index);
    };
    session.game_services->stop_cg=[&session]{
        if(!session.scene_cg)throw std::logic_error("Scene CG graphics owner is not bound");
        session.scene_cg->Stop();
    };
    BindChapterMonsterPursuitService(session);
    session.game_services->effect_at=[&session](std::string_view name,std::int32_t repeats,Point3 position){
        if(!session.effect_playback)throw std::logic_error("scene script effect owner is unavailable");
        CreateScriptEffectAt(*session.effect_playback,name,repeats,position);
    };
    session.game_services->effect_on_player=[&session](std::string_view name,std::int32_t repeats,std::int32_t index){
        if(!session.effect_playback||!session.players.Prepared())throw std::logic_error("scene script effect owner is unavailable");
        CreateScriptEffectOnPlayer(*session.effect_playback,[&session](std::int32_t player)->std::optional<ScriptEffectPlayer>{
            if(player<0||player>=4)return {};
            return ScriptEffectPlayer{session.players.ActorIdentity(static_cast<unsigned>(player)),session.players.Slots()[player].position};
        },name,repeats,index);
    };
    session.game_services->effect_on_current_player=[&session](std::string_view name,std::int32_t repeats){
        if(!session.players.Prepared() || !session.game_services || !session.game_services->effect_on_player)throw std::logic_error("current player effect owner is unavailable");
        session.game_services->effect_on_player(name,repeats,static_cast<std::int32_t>(session.players.Leader()));
    };
    session.game_services->effect_on_npc=[&session](std::string_view name,std::int32_t repeats,std::string_view npc){
        if(!session.effect_playback||!session.scene_npcs)throw std::logic_error("scene NPC script effect owner is unavailable");
        CreateScriptEffectOnNpc(*session.effect_playback,[&session](std::string_view target){
            return session.scene_npcs->EffectPosition(target);
        },name,repeats,npc);
    };
    if(!session.combat_scripts)session.combat_scripts=std::make_unique<ChapterCombatScripts>(session.trace);
    session.game_services->combat_script=[&session](const ScriptRequest& request){return session.combat_scripts->Invoke(request);};
    session.arena_skill_state=std::make_unique<ArenaSkillState>();
    session.arena_signpost_backend=std::make_unique<ChapterSignpostBackend>(session);
    session.arena_skill_state->BindSignpostBackend(*session.arena_signpost_backend);
    session.game_services->enable_status=[&session](std::int32_t mode){EnableChapterStatus(session,mode);};
    session.game_services->hide_skill_object=[&session] {
        if(!session.arena_skill_state)throw std::logic_error("arena skill owner is unavailable");
        (void)session.arena_skill_state->HideSkillObject();
    };
    session.game_services->show_signpost=[&session] {
        if(!session.arena_skill_state)throw std::logic_error("arena skill owner is unavailable");
        (void)session.arena_skill_state->ShowSignpost();
    };
    session.game_services->get_object_visible=[&session](std::string_view name) {
        if(!session.scene_objects)throw std::logic_error("object visibility query requires a loaded scene");
        return session.scene_objects->IsVisible(name);
    };
    session.game_services->attach_player_gob=[&session](std::string_view gob,std::string_view effect,std::int32_t player,bool left){
        if(!session.player_gob_attachment)throw std::logic_error("player GOB attachment requires active scene graphics and effects");
        session.player_gob_attachment->Attach(gob,effect,player,left);
    };
    session.game_services->detach_player_gob=[&session](std::int32_t player){
        if(!session.player_gob_attachment)throw std::logic_error("player GOB detachment requires active scene graphics and effects");
        session.player_gob_attachment->Detach(player);
    };
    session.game_services->attach_npc_gob=[&session](std::string_view gob,std::string_view effect,std::string_view npc,bool left){
        if(!session.npc_gob_attachment)throw std::logic_error("NPC GOB attachment requires active scene graphics and effects");
        session.npc_gob_attachment->Attach(gob,effect,npc,left);
    };
    session.game_services->detach_npc_gob=[&session](std::string_view npc){
        if(!session.npc_gob_attachment)throw std::logic_error("NPC GOB detachment requires active scene graphics and effects");
        session.npc_gob_attachment->Detach(npc);
    };
    session.game_services->attach_player_effect=[&session](std::int32_t player,std::string_view name,bool left){if(!session.player_gob_attachment)throw std::logic_error("player effect attachment requires active scene graphics and effects");session.player_gob_attachment->AttachPlayerEffect(player,name,left);};
    session.game_services->detach_player_effects=[&session](std::int32_t player){if(!session.player_gob_attachment)throw std::logic_error("player effect detachment requires active scene graphics and effects");session.player_gob_attachment->DetachPlayerEffects(player);};
    session.game_services->attach_npc_effect=[&session](std::string_view npc,std::string_view effect,bool left){
        if(!session.npc_gob_attachment)throw std::logic_error("NPC effect attachment requires active scene graphics and effects");
        const bool active=session.npc_gob_attachment->AttachEffect(npc,effect,left);
        session.trace<<"NPC hand effect npc="<<npc<<" effect="<<effect
                     <<" hook="<<(left?"hook_ef_lhand":"hook_ef_rhand")<<" active="<<active<<std::endl;
    };
    session.game_services->detach_npc_effects=[&session](std::string_view npc){
        if(!session.npc_gob_attachment)throw std::logic_error("NPC effect detachment requires active scene graphics and effects");
        session.npc_gob_attachment->DetachEffects(npc);
    };
    session.game_services->reset_object=[&session](std::string_view name) {
        if(!session.scene_objects)throw std::logic_error("GOB reset requires a loaded scene");
        (void)session.scene_objects->ResetConfiguration(name);
    };
    const auto inventory_change=[&session](std::uint32_t id,std::int32_t count,bool hint,bool adding){
        EnsureInventory(session);
        if(adding)session.inventory_services->Add(id,count,hint);else session.inventory_services->Remove(id,count,hint);
        session.Probe("inventory-probe.json",[&](std::ostream& report){session.inventory->WriteReport(report);});
    };
    session.game_services->add_property=[inventory_change](std::uint32_t id,std::int32_t count,bool hint){inventory_change(id,count,hint,true);};
    session.game_services->remove_property=[inventory_change](std::uint32_t id,std::int32_t count,bool hint){inventory_change(id,count,hint,false);};
    session.game_services->has_pack_property=[&session](std::int32_t id,std::int32_t required){
        EnsureChapterInventory(session);
        const auto count=session.inventory->Count(static_cast<std::uint32_t>(id));
        return count!=0u && std::bit_cast<std::int32_t>(count)>=required;
    };
    session.game_services->count_pack_property=[&session](std::int32_t id){
        EnsureChapterInventory(session);
        // Original 5D78A0 resolves the ID's property category, not equipment
        // stock. The portable inventory is keyed by ID across its categories.
        return std::bit_cast<std::int32_t>(session.inventory->Count(std::bit_cast<std::uint32_t>(id)));
    };
    session.distance=std::make_unique<DistanceOptimization>();
    session.distance->SetRenderMultiplier(session.render_distance_multiplier);
    if(session.global_settings)session.distance->SetScaleOption(session.global_settings->Word(12u));
    session.game_services->set_camera_distance=[&session](bool enabled){session.distance->SetEnabled(enabled);session.trace<<"Atomic distance optimization enabled="<<enabled<<std::endl;};
    session.game_camera=std::make_unique<GameCameraSystem>();
    session.game_camera->BindObstacleProbe([&session](const auto& segment,float& limit,auto& point){
        return session.scene_objects &&
               session.scene_objects->ProbeCameraObstacles(segment,limit,point);
    });
    session.game_services->adjust_camera_angles=[&session](std::array<float,3> delta,bool keep_target){
        session.game_camera->AdjustScriptAngles(delta,keep_target);
    };
    session.game_services->read_camera_parameter=[&session](unsigned service){
        // Live camera fields read by the original 0x5d30a0..0x5d30d0 handlers.
        const auto offset=service==61 ? 0x48u : 0x3cu+(service-62u)*4u;
        return std::bit_cast<float>(session.game_camera->TaskWord(0,offset));
    };
    session.game_camera->BindQuakeRandom([&session]{return static_cast<std::int32_t>(session.crt_random.Next15(CrtRandomSite::game));});
    session.camera_follow=std::make_unique<CameraFollow>(*session.game_camera,
        [&session,radii=std::array<std::optional<float>,4>{}]() mutable ->std::optional<CameraFollowTarget> {
            if(!session.players.Prepared() || !session.controller.State().actor)return {};
            const auto index=*session.controller.State().actor;const auto& player=session.players.Slots().at(index);
            if(!radii[index]){const auto sphere=ActorBindSphere(*player.actor);if(!sphere)throw std::runtime_error("camera follow requires original actor bounds");radii[index]=(*sphere)[3];}
            return CameraFollowTarget{player.position,player.rotation,*radii[index],player.auto_seek};
        },[&session](bool enabled){session.players.SetAutoSeek(enabled);});
    const auto report_camera=[&session] {
        session.Probe("camera-follow-probe.json",[&](std::ostream& out){
            out<<"{\"follow\":";session.camera_follow->WriteReport(out);out<<",\"camera\":";WriteGameCameraReport(out,*session.game_camera);out<<'}';
        });
    };
    session.game_services->set_camera_mode=[&session,report_camera](unsigned mode,bool sync){session.camera_follow->SetMode(mode,sync);report_camera();};
    session.game_services->flush_camera_tail_yaw=[&session,report_camera]{session.camera_follow->FlushTailYaw();report_camera();};
    session.game_services->seek_camera_player=[&session,report_camera]{session.camera_follow->SeekToPlayer();report_camera();};
    session.camera_tracks=std::make_unique<CameraTracks>(*session.game_camera,[&session](std::string_view member)->std::optional<std::vector<std::uint8_t>> {
        std::ifstream input(session.game_data+"/scenedata.cpk",std::ios::binary);
        if(!input)throw std::runtime_error("cannot open original scene camera package");
        PackageReader package(input);if(!package.Find(member))return {};
        auto bytes=package.Read(member);session.trace<<"original camera member="<<member<<" bytes="<<bytes.size()<<std::endl;return bytes;
    });
    session.camera_frames.open(session.directory+"/camera-frames.jsonl",std::ios::trunc);
    if(!session.camera_frames)throw std::runtime_error("cannot open camera frame evidence");
    session.RemoveProbe("camera-track-probe.json");
    session.game_services->prepare_camera=[&session](const ScriptRequest& request) {
        if(!session.arena)throw std::logic_error("camera prepare requires active arena");
        // Both script 287 and Machine camera11 read GameWorld +8/+12.
        // The runtime variant (+224) selects NPCs/events, not the CAM directory.
        const auto& area=session.arena->description;
        return session.camera_tracks->Prepare(area.world,area.scene,std::get<std::string>(request.call.arguments[0]));
    };
    session.game_services->run_camera=[&session](const ScriptRequest& request) {
        return session.camera_tracks->RunSingle(request.token,std::get<std::string>(request.call.arguments[0]),std::get<bool>(request.call.arguments[1]));
    };
    session.game_services->run_camera_circle=[&session](const ScriptRequest& request){return session.camera_tracks->RunCircle(request.token,std::get<bool>(request.call.arguments[0]));};
    session.game_services->wait_camera=[&session](const ScriptRequest& request){return session.camera_tracks->WaitCurrent(request.token);};
    session.player_equipment=std::make_unique<PlayerEquipment>(session.players,session.equipment_catalog);
    if(session.global_snapshot && session.inventory && !session.reward_discovery){
        if(!session.global_settings)throw std::logic_error("chapter global settings owner missing");
        session.reward_discovery=std::make_unique<ChapterRewardDiscovery>(*session.inventory,session.player_equipment->Stock(),*session.global_settings,*session.global_snapshot);
    }
    session.RemoveProbe("player-equipment-probe.json");
    session.game_services->acquire_equipment=[&session](std::uint32_t id,bool show_hint) {
        EnsureInventory(session);
        auto& stock=session.player_equipment->Stock();
        auto& hints=*session.interaction_hints;
        const auto window=hints.CreateHintWindow();
        const auto definition=stock.Catalog().definitions.find(id);
        if(!window || definition==stock.Catalog().definitions.end())return;
        (void)stock.Acquire(id);
        if(!show_hint)return;
        const auto& fields=definition->second.fields;
        const auto name=std::ranges::find(fields,"EA_NAME",&RoleField::name);
        if(name==fields.end())throw std::runtime_error("original equipment name absent");
        const auto text=pal4::FormatGameTextQuantity(session.item_messages.at(0xfb),std::get<std::string>(name->value),1);
        hints.InitializeHintWindow(window,text,0.5f,0.15f,1.f,0u,1u);
        (void)session.sound_services->PlayUiSound("WA06",1);
    };
    session.game_services->check_equipment_in_inventory=[&session](std::uint32_t id){
        return session.player_equipment->FindScriptInventoryEquipment(id).has_value();
    };
    session.game_services->remove_inventory_equipment=[&session](std::uint32_t id,bool show_hint){
        EnsureInventory(session);
        auto& hints=*session.interaction_hints;
        const auto window=hints.CreateHintWindow();
        if(!window)return;
        auto& equipment=*session.player_equipment;
        const auto sequence=equipment.FindScriptInventoryEquipment(id);
        if(!sequence)return;
        auto& stock=equipment.Stock();
        if(!stock.Remove(*sequence))throw std::logic_error("selected inventory equipment disappeared");
        if(!show_hint)return;
        const auto& fields=stock.Catalog().definitions.at(id).fields;
        const auto name=std::ranges::find(fields,"EA_NAME",&RoleField::name);
        if(name==fields.end())throw std::runtime_error("original equipment name absent");
        const auto text=pal4::FormatGameTextArgument(session.item_messages.at(0x7eu),std::get<std::string>(name->value));
        hints.InitializeHintWindow(window,text,0.5f,0.15f,1.f,0u,1u);
        (void)session.sound_services->PlayUiSound("WA07",1);
    };
    session.game_services->add_equipment=[&session](std::int32_t player,std::uint32_t equipment) {
        session.player_equipment->Add(player,equipment);
        session.Probe("player-equipment-probe.json",[&](std::ostream& output){session.player_equipment->WriteReport(output);});
    };
    const auto stunts=std::make_shared<const OriginalTable>(std::move(database.combat_tables.at("Stunt")));
    session.game_services->set_player_level=[&session,stunts](std::int32_t player,std::int32_t level) {
        session.player_equipment->SetPlayerLevel(player,level,session.upgrades,*stunts);
    };
    session.game_services->set_skill_forbidden=[&session](std::int32_t player,std::int32_t id,bool forbidden){
        session.players.SetSkillForbidden(player,id,forbidden);
    };
    session.game_services->add_player_stunt=[&session,stunts](std::int32_t player,std::uint32_t id,bool show_hint){
        if(player<0)throw std::invalid_argument("negative Stunt acquisition player index");
        if(static_cast<std::size_t>(player)>=session.players.Slots().size())return;
        if(!session.interaction_hints || !session.sound_services)
            throw std::logic_error("player Stunt acquisition hint owner is missing");

        const auto column=[&](std::string_view name){
            const auto field=std::ranges::find(stunts->fields,name,&RoleField::name);
            if(field==stunts->fields.end())throw std::logic_error("original Stunt acquisition field is missing");
            return static_cast<std::size_t>(field-stunts->fields.begin());
        };
        const auto id_column=column("ID");
        const auto record=std::ranges::find_if(stunts->rows,[&](const auto& row){
            return std::get<std::uint32_t>(row.at(id_column))==id;
        });
        if(record==stunts->rows.end())return;
        session.players.LearnStunt(static_cast<std::uint32_t>(player),id);
        if(!show_hint)return;
        const auto& source=session.players.Slots()[player].combat_source;
        const auto& name=std::get<std::string>(record->at(column("NAME")));
        const auto hint=pal4::FormatGameTextArguments(session.item_messages.at(0x118u),source.Role().texts[0],name);
        session.interaction_hints->ShowMessage(hint,0.5f,0.15f,1.f);
        (void)session.sound_services->PlayUiSound("WA17",1u);
    };
    session.game_services->restore_party_vital=[&session](bool health) {
        session.player_equipment->RestorePartyVital(health);
    };
    session.game_services->fill_party_rage=[&session] {
        session.player_equipment->FillPartyRage();
    };
    session.game_services->set_player_attributes=[&session](std::int32_t player,std::int32_t attribute,std::int32_t percent){session.player_equipment->SetPlayerAttributes(player,attribute,percent);};
    session.game_services->get_money=[&session] {EnsureChapterInventory(session);return session.inventory->Money();};
    session.game_services->add_money=[&session](std::int32_t amount,bool hint) {
        EnsureChapterInventory(session);
        struct MoneyRuntime final:pal4::IScriptMoneyTransactionRuntime {
            ChapterHost& session;std::string formatted;std::uint32_t key{};
            explicit MoneyRuntime(ChapterHost& h):session(h){}
            std::uint32_t Inventory()override{return 1;}
            void AdjustMoney(std::uint32_t owner,std::int32_t delta)override{if(owner!=1)throw std::logic_error("invalid money inventory");session.inventory->AdjustMoney(delta);}
            void InitializeText()override{formatted.clear();}
            std::uint32_t GameDatabase()override{return 2;}
            std::uint32_t FindGameString(std::uint32_t table,std::uint32_t id)override{if(table!=0x36 || id!=0xc2)throw std::logic_error("invalid money string");key=id;return 3;}
            std::uint32_t ReadWord(std::uint32_t address)override{if(address!=7)throw std::logic_error("invalid money string address");return 4;}
            std::uint32_t EmptyStringAddress()override{return 5;}
            void FormatText(std::uint32_t format,std::int32_t value)override{if(format!=4)throw std::logic_error("invalid money format");formatted=session.interaction_text.at(key);const auto at=formatted.find("%d");if(at==std::string::npos)throw std::runtime_error("money hint format is missing %d");formatted.replace(at,2,std::to_string(value));}
            std::uint32_t UiFrameManager()override{return 6;}
            std::uint32_t CreateHintWindow(std::uint32_t frames)override{if(frames!=6 || !session.interaction_hints)throw std::logic_error("money hint owner unavailable");return 7;}
            std::uint32_t FormattedTextAddress()override{return 8;}
            void ShowHint(std::uint32_t window,std::uint32_t text,float x,float y,float scale,std::uint32_t mode,std::uint32_t visible)override{if(window!=7||text!=8||mode!=0||visible!=1)throw std::logic_error("invalid money hint");session.interaction_hints->ShowMessage(formatted,x,y,scale);}
            std::uint32_t AudioManager()override{return 9;}
            void PlaySound(std::uint32_t audio,std::uint8_t,std::string_view path,std::uint32_t mode)override{if(audio!=9||path!="gamedata\\PALSound\\WA40.wav"||mode!=1||!session.sound_services)throw std::logic_error("invalid money sound");(void)session.sound_services->PlayNamedSound("WA40.wav",1);}
            std::int32_t CleanupText()noexcept override{formatted.clear();return 0;}
        } runtime(session);
        (void)pal4::ScriptMoneyTransaction::Add(amount,hint?1u:0u,runtime);
    };
    session.game_services->pay_money=[&session](std::int32_t amount,bool hint) {
        EnsureChapterInventory(session);
        const auto delta=std::bit_cast<std::int32_t>(0u-std::bit_cast<std::uint32_t>(amount));
        session.inventory->AdjustMoney(delta);
        if(hint){auto text=session.interaction_text.at(0x10bu);const auto at=text.find("%d");
            if(at==std::string::npos)throw std::runtime_error("money hint format is missing %d");
            text.replace(at,2,std::to_string(amount));session.interaction_hints->ShowMessage(text,.5f,.15f,1.f);}
    };
    session.game_services->take_party_rest=[&session] {
        session.player_equipment->RestorePartyVital(true);
        session.player_equipment->RestorePartyVital(false);
        (void)session.sound_services->PlayNamedSound("WJ063.wav",1);
    };
    session.game_services->show_script_hint=[&session](std::string_view text,float x,float y) {
        if(!session.interaction_hints)throw std::logic_error("script hint owner is missing");
        session.interaction_hints->ShowScriptHint(text,x,y);
    };
    session.player_actions=std::make_unique<PlayerActions>(session.players,[&session](std::string_view name)->std::optional<std::vector<std::uint8_t>> {
        return ReadActorMember(session,name);
    },[&session](std::uint32_t slot,const Actor& actor){
        if(!session.scene_renderer)return ActorPoseConsumer{};
        if(!session.arena_source)throw std::logic_error("player resource source unavailable");
        session.scene_renderer->BindPlayerResource(slot,session.players,*session.arena_source);
        return session.scene_renderer->PlayerAnimationConsumer(slot,actor);
    },[&session](std::uint32_t slot,unsigned foot){PlayerFootstep(session,slot,foot);});
    session.player_actions->BindEquipmentVisuals([&session](std::uint32_t slot,bool apply){
        if(!session.scene_renderer)return;
        if(!apply){session.scene_renderer->ClearPlayerWeaponVisuals(slot);return;}
        session.scene_renderer->SetPlayerWeaponVisuals(slot,session.arena_source,session.players.Slots()[slot],
            session.player_equipment->Instances(),session.effect_preview_textures.get(),
            [&session](std::string_view member)->std::optional<std::vector<std::uint8_t>>{
                if(!session.effect_preview_package || !session.effect_preview_package->Find(member))return {};
                return session.effect_preview_package->Read(member);
            },&session.crt_random);
    });
    session.npc_action_frames.open(session.directory+"/npc-action-frames.jsonl",std::ios::trunc);
    if(!session.npc_action_frames)throw std::runtime_error("cannot open NPC action evidence");
    session.game_services->npc_action=[&session](const ScriptRequest& request){
        if(!session.npc_actions)throw std::logic_error("NPC action requires a loaded scene");
        const auto& a=request.call.arguments;
        ScriptResponse result;
        if(request.call.system_id==119){session.npc_actions->Unhold(std::get<std::string>(a[0]));}
        else if(request.call.system_id==273){
            (void)std::get<bool>(a[1]); // 原处理器不读取注册的bool；结束等待始终阻塞。
            result=session.npc_actions->End(request.token,std::get<std::string>(a[0]));
        }else result=session.npc_actions->Start(request.token,std::get<std::string>(a[0]),std::get<std::string>(a[1]),std::get<std::int32_t>(a[2]),std::get<bool>(a[3]));
        session.Probe("npc-action-probe.json",[&](std::ostream& report){session.npc_actions->WriteReport(report);});return result;
    };
    session.game_services->npc_blend=[&session](const ScriptRequest& request){
        if(!session.npc_blends)throw std::logic_error("NPC blend requires a loaded scene");
        const auto& args=request.call.arguments;
        const auto& name=std::get<std::string>(args[0]);
        const auto seconds=std::get<float>(args[1]);
        const auto wait=std::get<bool>(args[2]);
        if(request.call.system_id==280)return session.npc_blends->StartIn(request.token,name,seconds,wait);
        return session.npc_blends->Start(request.token,name,seconds,wait);
    };
    session.game_services->player_blend=[&session](const ScriptRequest& request){
        if(!session.player_blends)throw std::logic_error("player blend requires a loaded scene");
        const auto& a=request.call.arguments;
        return session.player_blends->Start(request.token,std::get<std::int32_t>(a[0]),std::get<float>(a[1]),std::get<bool>(a[2]),request.call.system_id==262);
    };
    session.npc_walk_frames.open(session.directory+"/npc-walk-frames.jsonl",std::ios::trunc);
    if(!session.npc_walk_frames)throw std::runtime_error("cannot open NPC movement evidence");
    session.game_services->npc_fly=[&session](const ScriptRequest& request){
        if(!session.npc_flights)throw std::logic_error("NPC flight requires a loaded scene");
        const auto& args=request.call.arguments;
        return session.npc_flights->Start(request.token,std::get<std::string>(args[0]),
            {std::get<float>(args[1]),std::get<float>(args[2]),std::get<float>(args[3])},std::get<bool>(args[4]));
    };
    session.game_services->npc_walk=[&session](const ScriptRequest& request){
        if(!session.npc_walks)throw std::logic_error("NPC movement requires a loaded scene");
        const auto& a=request.call.arguments;
        const bool ending=request.call.system_id==285;
        const auto& name=std::get<std::string>(a[0]);
        const auto start=[&] {
            const Point3 destination{std::get<float>(a[1]),std::get<float>(a[2]),std::get<float>(a[3])};
            const bool wait=std::get<bool>(a[4]);
            if(request.call.system_id==271)return session.npc_walks->StartBack(request.token,name,destination,wait);
            return session.npc_walks->Start(request.token,name,destination,request.call.system_id==270,wait);
        };
        const auto result=ending?session.npc_walks->End(request.token,name):start();
        session.npc_walk_frames<<"{\"event\":\""<<(ending?"end":"start")<<"\",\"walk\":";session.npc_walks->WriteReport(session.npc_walk_frames);session.npc_walk_frames<<"}\n";
        if(!session.snapshots.Deferred())session.npc_walk_frames.flush();
        return result;
    };
    session.player_turns=std::make_unique<PlayerTurns>(session.players,*session.player_actions);
    session.walk_frames.open(session.directory+"/player-walk-frames.jsonl",std::ios::trunc);
    if(!session.walk_frames)throw std::runtime_error("cannot open player walk frame evidence");
    session.game_services->player_walk=[&session](const ScriptRequest& request){
        if(!session.player_walks)throw std::logic_error("player walk requires a loaded scene");
        const auto& a=request.call.arguments;
        const auto result=request.call.system_id==267?session.player_walks->End(request.token,std::get<std::int32_t>(a[0])):
            request.call.system_id==259?session.player_walks->StartCurrent(request.token,{std::get<float>(a[0]),std::get<float>(a[1]),std::get<float>(a[2])},std::get<bool>(a[3])):
            session.player_walks->Start(request.token,std::get<std::int32_t>(a[0]),{std::get<float>(a[1]),std::get<float>(a[2]),std::get<float>(a[3])},std::get<bool>(a[4]),request.call.system_id==260);
        session.Probe("player-walk-probe.json",[&](std::ostream& report){session.player_walks->WriteReport(report);});return result;
    };
    session.game_services->player_turn=[&session](const ScriptRequest& request){
        if(!session.player_turns)throw std::logic_error("player turn requires a loaded scene");
        const auto& a=request.call.arguments;
        if(request.call.system_id==254)return session.player_turns->FacePlayer(request.token,std::get<std::int32_t>(a[0]),std::get<std::int32_t>(a[1]),std::get<bool>(a[2]));
        if(request.call.system_id==256)return session.player_turns->FacePlayerToNpc(request.token,std::get<std::int32_t>(a[0]),std::get<std::string>(a[1]),std::get<bool>(a[2]));
        if(request.call.system_id==264)return session.player_turns->FaceCurrentToNpc(request.token,std::get<std::string>(a[0]),std::get<bool>(a[1]));
        if(request.call.system_id==312){
            if(!session.scene_objects)throw std::logic_error("GOB facing requires a live scene");
            const auto& name=std::get<std::string>(a[0]);
            const auto objects=session.scene_objects->States();
            const auto found=std::find_if(objects.begin(),objects.end(),[&](const auto& object){return object.name==name;});
            const auto position=found==objects.end()?std::optional<Point3>{}:std::optional<Point3>{found->position};
            return session.player_turns->FaceCurrentToObject(request.token,name,position,std::get<bool>(a[1]));
        }
        if(request.call.system_id==282)return session.player_turns->ResetNpcDirection(request.token,std::get<std::string>(a[0]));
        return session.player_turns->Start(request.token,std::get<std::int32_t>(a[0]),std::get<float>(a[1]),std::get<bool>(a[2]));
    };
    session.game_services->npc_behavior=[&session](std::string_view name,bool pause){
        if(!session.arena || !session.scene_npcs)throw std::logic_error("NPC behavior requires a loaded scene");
        session.scene_npcs->SetBehaviorPaused(name,pause);
    };
    session.game_services->npc_turn=[&session](const ScriptRequest& request){
        if(!session.scene_npcs || !session.player_turns)throw std::logic_error("NPC turn requires an active arena");
        const auto& a=request.call.arguments;
        if(request.call.system_id==277)return session.player_turns->FaceNpcToNpc(request.token,std::get<std::string>(a[0]),std::get<std::string>(a[1]),std::get<bool>(a[2]));
        if(request.call.system_id==278)return session.player_turns->FaceNpcToPlayer(request.token,std::get<std::string>(a[0]),std::get<std::int32_t>(a[1]),std::get<bool>(a[2]));
        if(request.call.system_id==281)return session.player_turns->FaceNpcToCurrent(request.token,std::get<std::string>(a[0]),std::get<bool>(a[1]));
        return session.player_turns->StartNpc(request.token,std::get<std::string>(a[0]),std::get<float>(a[1]),std::get<bool>(a[2]));
    };
    session.action_frames.open(session.directory+"/player-action-frames.jsonl",std::ios::trunc);
    if(!session.action_frames)throw std::runtime_error("cannot open player action frame evidence");
    session.game_services->player_action=[&session](const ScriptRequest& request) {
        const auto& args=request.call.arguments;
        ScriptResponse result;
        if(request.call.system_id==118)session.player_actions->Unhold(std::get<std::int32_t>(args[0]));
        else if(request.call.system_id==246)result=session.player_actions->End(request.token,std::get<std::int32_t>(args[0]));
        else if(request.call.system_id==247 || request.call.system_id==248){
            if(!session.players.Prepared())return result; // Original null-current branch.
            const auto leader=static_cast<std::int32_t>(session.players.Leader());
            if(request.call.system_id==247)
                result=session.player_actions->Start(request.token,leader,std::get<std::string>(args[0]),std::get<std::int32_t>(args[1]),std::get<bool>(args[2]));
            else result=session.player_actions->End(request.token,leader);
        }
        else result=session.player_actions->Start(request.token,std::get<std::int32_t>(args[0]),std::get<std::string>(args[1]),std::get<std::int32_t>(args[2]),std::get<bool>(args[3]));
        session.Probe("player-action-probe.json",[&](std::ostream& output){session.player_actions->WriteReport(output,false);});return result;
    };
    session.system_ui_permissions=std::make_unique<SystemUiPermissions>(session.game_entries);
    const auto report_permissions=[&session] {
        session.Probe("system-ui-permissions-probe.json",[&](std::ostream& output){session.system_ui_permissions->WriteReport(output);});
    };
    session.game_services->grant_magic=[&session,report_permissions](bool first,bool second) {
        session.system_ui_permissions->GrantMagic(first,second);report_permissions();
    };
    session.game_services->grant_smith=[&session,report_permissions](bool first,bool second,bool third,bool fourth) {
        session.system_ui_permissions->GrantSmith(first,second,third,fourth);report_permissions();
    };
    session.game_services->check_magic_mastered=[&session]{return PartyHasMasteredMagic(session.players);};
    session.game_services->grant_system_ui=[&session,report_permissions](std::int32_t index,bool enabled) {
        session.system_ui_permissions->Grant(index,enabled);report_permissions();
    };
    session.game_services->set_arena_skill_enabled=[&session](bool enabled) {
        // giArenaSkillEnable writes the HUD's skill permission, mirrored by
        // MinimapSceneUiVisibility::StoreGameFlag into game entry 26.
        session.game_entries.Set(pal4::GameSystemData::kMinimapSkillPermissionEntry,enabled);
    };
    session.player_notifications=std::make_unique<PlayerNotifications>();
    session.player_rotation=std::make_unique<PlayerRotation>(session.players,*session.player_notifications);
    session.game_services->set_npc_angle=[&session](std::string_view name,float angle) {
        if(!session.scene_npcs)throw std::logic_error("NPC rotation requires an active arena");
        session.player_rotation->SetNpcAngle(*session.scene_npcs,name,angle);
    };
    session.game_services->set_angle=[&session](float angle) {
        session.player_rotation->SetCurrentAngle(angle);
        session.Probe("player-rotation-probe.json",[&](std::ostream& output){
            session.player_rotation->WriteReport(output);
        });
        session.Probe("player-notifications-probe.json",[&](std::ostream& notifications){
            session.player_notifications->WriteReport(notifications);
        });
    };
    session.game_services->set_player_angle=[&session](std::int32_t index,float angle){
        session.player_rotation->SetAngle(index,angle);
        session.Probe("player-rotation-probe.json",[&](std::ostream& output){session.player_rotation->WriteReport(output);});
        session.Probe("player-notifications-probe.json",[&](std::ostream& notifications){session.player_notifications->WriteReport(notifications);});
    };
    session.game_services->ready_arena=[&session](bool restore) {
        if(!session.arena_ready)throw std::logic_error("arena ready requires loaded scene");
        const auto report=[&session] {
            session.Probe("arena-ready-probe.json",[&](std::ostream& output){session.arena_ready->WriteReport(output);});
        };
        try{if(restore)session.arena_ready->Restore();else session.arena_ready->Run();}catch(...){report();throw;}report();
    };
    session.game_services->object_visible=[&session](std::string_view name,bool visible){
        if(!session.scene_objects)throw std::logic_error("object visibility requires a loaded scene");
        const auto report=[&session]{
            session.Probe("scene-objects-probe.json",[&](std::ostream& output){session.scene_objects->WriteReport(output);});
        };
        try{(void)session.scene_objects->SetVisible(name,visible);}catch(...){report();throw;}
        report();
        if(session.capture_frame_traces){session.scene_effect_capture_remaining=300;session.scene_effect_frames<<"{\"event\":\"visibility\",\"name\":"<<std::quoted(std::string(name))<<",\"visible\":"<<(visible?"true":"false")<<",\"playback\":";session.effect_playback->WriteReport(session.scene_effect_frames);session.scene_effect_frames<<"}\n"<<std::flush;}
    };
    session.game_services->npc_visible=[&session](std::string_view name,bool visible){
        if(!session.scene_npcs)throw std::logic_error("NPC visibility requires a loaded scene");
        const auto report=[&session]{session.Probe("scene-npcs-probe.json",[&](std::ostream& output){session.scene_npcs->WriteReport(output,false);});};
        try{(void)session.scene_npcs->SetVisible(name,visible);}catch(...){report();throw;}report();
    };
    session.game_services->npc_create=[&session](std::string_view name,std::string_view model,float x,float y,float z){
        if(!session.scene_npcs||!session.scene_renderer||!session.arena_source||!session.npc_walks)
            throw std::logic_error("script NPC creation requires active scene owners");
        if(session.scene_npcs->FindPlacementNpc(name))return;
        auto actor=session.arena_source->ReadOriginalActorResource("gamedata\\PALActor\\"+std::string(model)+"\\",model,{},true);
        std::optional<std::size_t> registered;
        try {
            const auto factory=[&](std::size_t index,const SceneNpcState& state,const Actor& source){
                auto resource=session.scene_renderer->RegisterScriptNpc(index,state,source,*session.arena_source);
                registered=state.actor;return resource;
            };
            (void)session.scene_npcs->CreateScriptNpc(name,model,{x,y,z},std::move(actor),factory);
            session.npc_walks->SynchronizeNpcCount();
            if(session.npc_gob_attachment)session.npc_gob_attachment->SynchronizeNpcCount();
            if(!session.distance)throw std::logic_error("dynamic NPC requires distance owner");
            session.npc_distance.push_back(std::make_unique<AtomicDistanceInstance>(
                session.scene_npcs->ActorForNpc(session.scene_npcs->States().size()-1),*session.distance));
        } catch(...) {
            if(session.scene_npcs->FindPlacementNpc(name))(void)session.scene_npcs->DeleteScriptNpc(name);
            if(registered)session.scene_renderer->UnregisterScriptNpc(*registered);
            throw;
        }
    };
    session.game_services->npc_delete=[&session](std::string_view name){
        if(!session.scene_npcs||!session.scene_renderer)throw std::logic_error("script NPC deletion requires active scene owners");
        const auto handle=session.scene_npcs->FindPlacementNpc(name);if(!handle)return;
        if(session.npc_actions)session.npc_actions->RetireNpc(handle);
        if(session.npc_blends)session.npc_blends->RetireNpc(handle);
        if(session.npc_walks)session.npc_walks->RetireNpc(handle);
        if(session.npc_flights)session.npc_flights->RetireNpc(handle);
        if(session.player_turns)session.player_turns->RetireNpc(handle);
        const auto npc_index=(handle-0x100000u)/0x1000u;
        if(session.npc_gob_attachment)session.npc_gob_attachment->RetireNpc(npc_index);
        if(const auto index=session.scene_npcs->DeleteScriptNpc(name)){
            if(npc_index<session.npc_distance.size())session.npc_distance[npc_index].reset();
            session.scene_renderer->UnregisterScriptNpc(*index);
        }
    };
    session.floor_attributes=std::make_unique<FloorAttributes>();
    for(unsigned i=0;i<pal4::kTemperatureFloorRgba.size();++i)
        session.temperature_floor_colors[i]=FloorPixel8888(pal4::kTemperatureFloorRgba[i]);
    session.temperature_floor_colors[4]=session.floor_attributes->CurrentColor();
    for(auto pixel:session.temperature_floor_colors)
        session.floor_attributes->AddCallback(pixel,[&session](std::uint32_t observed) {
            (void)pal4::SelectTemperatureFloorColor(session.temperature_floor_colors,observed,session.temperature_floor_selection);
        });
    session.game_services->set_minimap_level=[&session](std::int32_t level) {SetChapterMinimapLevel(session,level);};
    session.game_services->set_pet_visible=[&session](bool enabled) {
        if (!session.pet_owner || !session.arena)
            throw std::logic_error("pet visibility requires a loaded scene");
        session.pet_owner->SetEnabled(enabled);
        session.pet_show = enabled ? 1u : 0u;
        UpdateChapterPet(session, 0.0f);
    };
    session.game_services->set_camera_collision=[&session](bool enabled) {
        session.game_camera->SetCollision(enabled);
        session.Probe("game-camera-probe.json",[&](std::ostream& report){
            WriteGameCameraReport(report,*session.game_camera);
        });
    };
    const auto report_players=[&session] {
        session.Probe("player-control-probe.json",[&](std::ostream& report){
            WritePlayerReport(report,session.players);
        });
    };
    session.game_services->change_party_membership=[&session,report_players](std::int32_t index,bool adding,bool show_hint) {
        if(!session.player_equipment)throw std::logic_error("party membership owner is not bound");
        if(!session.player_equipment->ChangePartyMembership(index,adding))return;
        report_players();
        if(!show_hint)return;
        if(!session.interaction_hints || !session.sound_services)throw std::logic_error("party membership hint owner is not bound");
        auto& hints=*session.interaction_hints;
        const auto window=hints.CreateHintWindow();
        if(!window)return;
        const auto format=session.interaction_text.find(adding?0xfdu:0xfeu);
        if(format==session.interaction_text.end())throw std::runtime_error("original party membership message is missing");
        const auto& player=session.players.Slots().at(static_cast<std::size_t>(index));
        const auto text=pal4::ScriptPartyMembership::FormatHint(format->second,player.role.Text("RA_NAME"));
        hints.InitializeHintWindow(window,text,0.5f,0.15f,1.0f,0u,1u);
        (void)session.sound_services->PlayUiSound(adding?"WA41":"WA42",1u);
    };
    session.game_services->add_player_favor=[&session](std::int32_t first,std::int32_t second,std::int32_t delta){
        session.players.AdjustFavor(first,second,delta);
    };
    session.game_services->set_always_jump=[&session](bool enabled){session.controller.SetAlwaysJump(enabled);};
    session.game_services->reset_player_to_jump_start=[&session]{
        if(!session.chapter_jump)throw std::logic_error("jump reset requires the original jump owner");
        session.chapter_jump->ResetPlayerToStart();
    };
    session.game_services->get_leader=[&session]{return static_cast<std::int32_t>(session.players.Leader());};
    session.game_services->set_leader=[&session,report_players](std::int32_t index) {
        PlayerLeaderSceneCallbacks scene;
        if(auto* owner=session.player_scene.get()){
            // These callbacks also drive script fades. Both callers use the
            // original arena remove/add, including the explicit draw queue.
            scene.leave=[owner](auto slot){owner->LeaveBlendPlayer(slot);};
            scene.enter=[owner](auto slot){owner->EnterBlendPlayer(slot);};
        }
        session.players.SetLeader(index,[&session](std::uint32_t selected_index) {
            if(!session.arena)throw std::logic_error("leader requires an active arena");
            BindChapterPlayerActor(session,selected_index,session.arena->description.type);
        },[&session](std::uint32_t slot,std::string_view action){
            if(!session.player_actions||!session.player_actions->SelectTaskAction(slot,action))throw std::logic_error("leader action resource unavailable");
        },scene);
        report_players();
    };
    session.game_services->set_auto_seek=[&session,report_players](bool enabled) {
        session.players.SetAutoSeek(enabled);report_players();
    };
    session.game_services->lock_player=[&session] {
        ResetServices services(session);
        LockPlayer(session.players,session.controller,session.scene_ui,services,[&session](std::uint32_t index,std::string_view action) {
            SelectGameAnimation(session,index,action);
        });
        session.Probe("player-lock-probe.json",[&](std::ostream& report){
            report<<"{\"controller\":";WriteControllerReport(report,session.controller);
            report<<",\"ui\":";WriteSceneUiReport(report,session.scene_ui);
            report<<",\"monsters_verified_empty\":"<<(session.arena->monsters_verified_empty?"true":"false")
                <<",\"monster_pursuit_stopped\":"<<(session.arena->monster_pursuit_stopped?"true":"false")<<'}';
        });
    };
    session.game_services->object_action=[&session](const ScriptRequest& request) {
        if(!session.scene_objects)throw std::logic_error("GOB action requires live scene objects");
        const auto& args=request.call.arguments;
        const bool wait=session.scene_objects->StartScriptObjectAction(request.token,
            std::get<std::string>(args[0]),std::get<std::string>(args[1]),
            std::get<std::int32_t>(args[2]),std::get<bool>(args[3]));
        return ScriptResponse{{},wait};
    };
    session.game_services->player_timed_move=[&session](const ScriptRequest& request){
        if(!session.game_placement)throw std::logic_error("player timed movement requires placement owner");
        const auto& a=request.call.arguments;
        const bool wait=session.game_placement->StartTimedMove(request.token,std::get<float>(a[0]),{std::get<float>(a[1]),std::get<float>(a[2]),std::get<float>(a[3])},std::get<bool>(a[4]));return ScriptResponse{{},wait};
    };
    session.game_services->object_movement=[&session](const ScriptRequest& request) {
        if(!session.scene_objects)throw std::logic_error("GOB movement requires live scene objects");
        const auto& args=request.call.arguments;
        const auto wait=session.scene_objects->StartScriptObjectMovement(request.token,
            std::get<std::string>(args[0]),std::get<float>(args[1]),
            {std::get<float>(args[2]),std::get<float>(args[3]),std::get<float>(args[4])},
            std::get<bool>(args[5]));
        return ScriptResponse{{},wait};
    };
    session.game_services->set_object_position=[&session](std::string_view name,Point3 position){
        if(!session.scene_objects)throw std::logic_error("GOB position requires live scene objects");
        (void)session.scene_objects->SetScriptObjectPosition(name,position);
    };
    session.game_services->object_blend=[&session](const ScriptRequest& request) {
        if(!session.scene_objects)throw std::logic_error("GOB blend requires live scene objects");
        const auto& args=request.call.arguments;
        const bool wait=session.scene_objects->StartScriptObjectBlend(request.token,
            std::get<std::string>(args[0]),std::get<float>(args[1]),std::get<bool>(args[2]),
            request.call.system_id==303);
        return ScriptResponse{{},wait};
    };
    session.game_services->object_scale=[&session](const ScriptRequest& request){
        if(!session.scene_objects)throw std::logic_error("GOB scale requires live scene objects");
        const auto& args=request.call.arguments;
        return ScriptResponse{{},session.scene_objects->StartScriptObjectScale(request.token,
            std::get<std::string>(args[0]),std::get<float>(args[1]),std::get<float>(args[2]),std::get<bool>(args[3]))};
    };
    session.game_services->touch_object=[&session](std::string_view name){
        if(!session.scene_objects || !session.event_scripts || !session.players.Prepared())
            throw std::logic_error("GOB touch requires live scene objects, scripts and players");
        session.scene_objects->TouchFromScript(name,session.players.Leader(),*session.event_scripts);
    };
    session.game_services->object_research=[&session](std::string_view name,bool enabled) {
        if(!session.scene_objects)throw std::logic_error("GOB research requires an active scene");
        (void)session.scene_objects->SetResearch(name,enabled);
    };
    session.game_services->event_visible=[&session](std::string_view name,bool visible) {
        if(!session.scene_events)throw std::logic_error("EVF visibility requires complete event cache");
        (void)session.scene_events->SetVisible(name,visible);
        session.Probe("scene-events-probe.json",[&](std::ostream& report){session.scene_events->WriteReport(report);});
    };
    session.game_services->unlock_player=[&session] {
        if(!session.placement_services)throw std::logic_error("player unlock placement owner is unavailable");
        ResetServices services(session);
        UnlockPlayer(session.players,session.controller,session.scene_ui,services,[&session](Point3 position,Point3 rotation) {
            session.placement_services->UpdateGrid(position,rotation);
        });
        session.Probe("player-unlock-probe.json",[&](std::ostream& report){
            report<<"{\"controller\":";WriteControllerReport(report,session.controller);
            report<<",\"ui\":";WriteSceneUiReport(report,session.scene_ui);report<<'}';
        });
    };
    session.game_services->get_current_player_position=[&session] {
        return session.players.Prepared()
            ? session.players.Slots().at(session.players.Leader()).position : Point3{};
    };
    session.game_services->set_position=[&session](Point3 position) {
        if(!session.game_placement)throw std::logic_error("player placement requires an active arena");
        const auto report=[&session] {
            session.Probe("player-placement-probe.json",[&](std::ostream& output){session.game_placement->WriteReport(output);});
            session.Probe("floor-attributes-probe.json",[&](std::ostream& floor_output){
                session.floor_attributes->WriteReport(floor_output);
            });
        };
        try{session.game_placement->SetCurrent(position);}catch(...){report();throw;}
        if(session.player_walks)session.player_walks->CancelForPlacement(session.players.Leader());
        report();
    };
    session.game_services->random_player_position=[&session](std::optional<std::int32_t> index,float minimum,float maximum){
        if(!session.arena || !session.game_movement || !session.minimap)
            throw std::logic_error("random player position requires active arena, floor and minimap");
        const bool moved=RelocatePlayerRandomly(session.players,*session.game_movement,*session.minimap,
                                               *session.arena,session.crt_random,index,minimum,maximum);
        session.trace<<"script player random position moved="<<moved<<'\n';
    };
    session.game_services->set_player_position=[&session](std::int32_t index,Point3 position) {
        if(!session.game_placement)throw std::logic_error("player placement requires an active arena");
        const auto report=[&session] {
            session.Probe("player-placement-probe.json",[&](std::ostream& output){session.game_placement->WriteReport(output);});
        };
        try{session.game_placement->Set(index,position);}catch(...){report();throw;}
        if(session.player_walks)session.player_walks->CancelForPlacement(index);
        report();
    };
    session.game_services->set_npc_position=[&session](std::string_view name,Point3 position) {
        if(!session.game_placement || !session.scene_npcs)throw std::logic_error("NPC placement requires an active arena");
        session.game_placement->SetNpc(*session.scene_npcs,name,position);
    };
    session.game_services->set_player_immediate_transform=[&session](std::int32_t index,Point3 position,float yaw) {
        if(!session.game_placement)throw std::logic_error("immediate player transform requires an active arena");
        session.game_placement->SetImmediateTransform(index,position,yaw);
        if(session.player_walks)session.player_walks->CancelForPlacement(index);
    };
    session.game_services->player_visible=[&session](std::int32_t index,bool visible){
        if(!session.player_scene)throw std::logic_error("player visibility requires the actual scene/resource owner");
        const auto report=[&]{session.Probe("player-scene-probe.json",[&](std::ostream& output){session.player_scene->WriteReport(output);});};
        try{(void)session.player_scene->SetVisible(index,visible);}catch(...){report();throw;}report();
    };
    session.game_services->player_emotion=[&session](std::int32_t index,std::string_view name){
        if(!session.player_actions || !session.arena_source)throw std::logic_error("player emotion requires an active arena");
        session.player_actions->SetEmotion(index,name,*session.arena_source);
    };
    session.game_services->reset_player_emotion=[&session](std::int32_t index){
        if(!session.player_actions)throw std::logic_error("player emotion reset requires the actual action owner");
        session.player_actions->ResetEmotion(index);
    };
    session.game_services->npc_emotion=[&session](std::string_view npc,std::string_view name){
        if(!session.scene_npcs || !session.arena_source)throw std::logic_error("NPC emotion requires an active arena");
        (void)session.scene_npcs->SetEmotion(npc,name,*session.arena_source);
    };
    session.game_services->reset_npc_emotion=[&session](std::string_view npc){
        if(!session.scene_npcs)throw std::logic_error("NPC emotion reset requires an active arena");
        (void)session.scene_npcs->ResetEmotion(npc);
    };
    session.game_services->set_party_shadows=[&session](bool enabled){
        session.players.VisitActive([&](std::uint32_t index){
            if(const auto resource=session.players.Resource(index))resource->SetShadowEnabled(enabled);
        });
    };
    session.game_services->script_random_integer=[&session](std::int32_t minimum,std::int32_t maximum){
        class Random final : public pal4::IScriptRandomIntegerRuntime {
        public:
            explicit Random(GameplayCrtRandom& owner):owner_(owner){}
            std::int32_t Rand()override{return owner_.Next15(CrtRandomSite::game);}
        private:
            GameplayCrtRandom& owner_;
        } runtime(session.crt_random);
        return pal4::ScriptWorldMisc::RandomInRange(minimum,maximum,runtime);
    };
    session.game_services->injure_lingsha_legs=[&session](std::string_view name){
        if(!session.player_actions || !session.arena_source)throw std::logic_error("leg injury requires an active arena");
        session.player_actions->SetLingshaLegs(name,*session.arena_source);
    };
    session.game_services->heal_lingsha_legs=[&session]{
        if(!session.player_actions)throw std::logic_error("leg healing requires an active arena");
        session.player_actions->RestoreLingshaLegs();
    };
    session.game_services->player_collision=[&session](std::int32_t index,bool attach){
        if(!session.player_scene)throw std::logic_error("player collision requires an active arena");
        if(attach)session.player_scene->AttachCollision(index);
        else session.player_scene->DetachCollision(index);
    };
    session.game_services->player_garb=[&session](std::uint32_t service,std::int32_t index){
        ChapterPlayerGarb runtime(session);
        if(service==150)ScriptPlayerGarb::ApplySecondToAll(runtime);
        else if(service==153)ScriptPlayerGarb::ApplyFirst(index,runtime);
        else throw std::logic_error("unknown player costume service");
    };
    session.game_services->current_player_visible=[&session](bool visible){
        if(!session.player_scene)throw std::logic_error("current player visibility requires the actual scene/resource owner");
        const auto report=[&]{session.Probe("player-scene-probe.json",[&](std::ostream& output){session.player_scene->WriteReport(output);});};
        try{(void)session.player_scene->SetCurrentVisible(visible);}catch(...){report();throw;}report();
    };
    session.game_services->monster_blend=[&session](const ScriptRequest& request){
        if(!session.monster_gameplay){
            if(session.arena && session.arena->monsters_verified_empty)return ScriptResponse{};
            throw std::logic_error("monster blend requires a loaded monster scene");
        }
        const auto& a=request.call.arguments;
        return session.monster_gameplay->StartBlend(request.token,std::get<std::string>(a[0]),std::get<float>(a[1]),std::get<bool>(a[2]),request.call.system_id==305);
    };
    session.game_services->set_monster_visible=[&session](std::string_view name,bool visible){
        if(session.monster_gameplay){(void)session.monster_gameplay->SetVisible(name,visible);return;}
        if(!session.arena || !session.arena->monsters_verified_empty)
            throw std::logic_error("monster visibility requires the actual scene gameplay owner");
    };
    session.game_services->get_monster_visible=[&session](std::string_view name){
        if(session.monster_gameplay)return session.monster_gameplay->GetVisible(name);
        if(session.arena && session.arena->monsters_verified_empty)return false;
        throw std::logic_error("monster visibility query requires the actual scene gameplay owner");
    };
    session.game_services->monster_hide=[&session](std::string_view name,bool enabled){
        if(!session.monster_gameplay){
            // giMonsterSetHide returns after an unsuccessful original name lookup.
            // An arena with a verified empty roster has no monster owner to query.
            if(session.arena && session.arena->monsters_verified_empty)return;
            throw std::logic_error("monster hide requires the actual scene gameplay owner");
        }
        const auto report=[&]{session.Probe("monster-scene-probe.json",[&](std::ostream& output){session.monster_gameplay->WriteReport(output);});};
        try{(void)session.monster_gameplay->SetHide(name,enabled);}catch(...){report();throw;}report();
    };
    session.RemoveProbe("players-probe.json");
    session.RemoveProbe("player-control-probe.json");
    session.RemoveProbe("player-lock-probe.json");
    session.RemoveProbe("player-placement-probe.json");
    session.RemoveProbe("controller-probe.json");
    session.RemoveProbe("arena-probe.json");
    session.game_services->prepare_players=[&session] {
        session.players.Prepare(session.roles,session.upgrades,[&session](std::string_view model) {
            auto actor=session.arena_source->ReadOriginalActorResource("gamedata\\PALActor\\"+std::string(model)+"\\",model,{},true);
            PrepareActorInstanceRoot(actor);return actor;
        });
        for(std::size_t i=0;i<session.player_distance.size();++i)session.player_distance[i]=std::make_unique<AtomicDistanceInstance>(*session.players.Slots()[i].actor,*session.distance);
        session.Probe("players-probe.json",[&](std::ostream& report){
            WritePlayerReport(report,session.players);
        });
        session.controller.Shutdown();
        session.controller.Initialize(session.width,session.height,[&session] {
            return session.arena_source->ReadOriginalActorResource("gamedata\\PALObject\\JDumy\\","JDumy");
        });
        session.Probe("controller-probe.json",[&](std::ostream& control_report){
            WriteControllerReport(control_report,session.controller);
        });
        session.trace<<"NewGame initialized four players and idle controller with original JDumy; no active scene actor"<<std::endl;
    };
    session.sound_services=std::make_unique<SoundServices>(*session.game_services,session.media_generation,[&session](std::string_view path) {
        auto bytes=session.ReadSound(path);
        session.trace<<"original sound path="<<path<<" bytes="<<bytes.size()<<std::endl;return bytes;
    });
    session.interaction_hints=std::make_unique<InteractionHints>(session.media_generation,[&session](std::uint32_t key)->std::optional<std::string>{
        const auto found=session.interaction_text.find(key);return found==session.interaction_text.end()?std::nullopt:std::optional(found->second);
    },[&session](std::string_view name,std::uint32_t repeat){(void)session.sound_services->PlayUiSound(name,repeat);});
    session.dialog_assets=std::make_unique<DialogAssets>([&session](std::string_view member)->std::optional<std::vector<std::uint8_t>> {
        return ReadUiMember(session,member);
    });
    session.dialog=std::make_unique<DialogServices>(*session.sound_services,*session.dialog_assets,session.media_generation,
        DialogVoiceBindings{[&session]{return session.settings.dialogue_voice_enabled;},
            [&session](std::string_view path){return session.sound_services->PlayDialogueVoice(path);},
            [&session](std::uint32_t handle){session.sound_services->StopSample(handle);}});
    session.dialog->Prepare();
    session.dialog->BindRandom([&session]{return static_cast<std::int32_t>(session.crt_random.Next15(CrtRandomSite::game));});
    session.dialog_frames.open(session.directory+"/dialog-frames.jsonl",std::ios::trunc);
    session.RemoveProbe("dialog-probe.json");
    session.game_arena=std::make_unique<ArenaServices>(*session.dialog);
    if(session.tutorial_ui_available){
        session.tutorial=std::make_unique<TutorialServices>(*session.game_arena,session.tutorial_catalog,session.media_generation,session.settings.tutorials_enabled,[&session](std::uint32_t key){
            if(!session.game_settings)throw std::logic_error("tutorial settings owner is missing");
            session.game_settings->SaveTutorial(key);session.trace<<"tutorial settings saved key="<<key<<std::endl;
        });
    }
    IScriptContextServices& tutorial_next=session.tutorial?static_cast<IScriptContextServices&>(*session.tutorial):static_cast<IScriptContextServices&>(*session.game_arena);
    session.game_settings=std::make_unique<SettingsServices>(tutorial_next,session.settings,*session.settings_store,
        [&session](std::uint32_t flags){
            if(!session.global_settings)return;
            if(!session.save_global_settings)throw std::logic_error("global settings save owner missing");
            session.global_settings->SetWord(24u,flags);
            session.save_global_settings();
        },[&session]{
            ChapterRoundCounter runtime(session);
            ScriptRoundTimes::Increment(runtime);
            session.trace<<"RoundTimes saved count="<<session.global_settings->Word(0x28u)<<std::endl;
        });
    session.game_services->go_to_logo=[&session](ScriptToken token){
        ChapterLogoNavigation runtime(session,token);
        (void)ScriptLogoNavigation::Go(runtime);
    };
    session.game_media=std::make_unique<MediaServices>(*session.game_settings,session.media_generation);
    session.game_effect=std::make_unique<ScreenEffectServices>(*session.game_media);
    session.game=std::make_unique<ScriptStack>(session.game_globals);
    session.game_services->story_choice=&session.story_choice;
    session.game_services->sliding_puzzle=&session.sliding_puzzle;
    session.jigsaw_puzzle.BindAudio([&session](std::string_view file){
        (void)session.sound_services->PlayNamedSound(file,1);
    });
    session.game_services->jigsaw=[&session](const ScriptRequest& request){
        auto response=session.jigsaw_puzzle.Invoke(request);
        if(request.call.system_id==301)session.trace<<"Jigsaw opened moves="<<session.jigsaw_puzzle.remaining()<<std::endl;
        return response;
    };
    session.game_services->world_map=[&session](const ScriptRequest& request)->ScriptResponse {
        const auto& call=request.call;
        if(call.system_id==130){
            if(call.arguments.size()!=2)throw std::invalid_argument("invalid WorldMap location arguments");
            if(session.world_map.View().visible)
                session.world_map.SetLocation(std::get<std::string>(call.arguments[0]),
                    std::get<std::int32_t>(call.arguments[1]));
            return {};
        }
        if(!call.arguments.empty() || !session.arena || !session.application_states ||
           session.application_states->CurrentStateId()!=1u || session.story_choice.View().visible)
            throw std::logic_error("WorldMap requires the current Scene and its own modal frame");
        if(session.world_map_script.empty()){
            std::ifstream stream(ResolveOriginalPath(session.game_data+"/script.cpk"),std::ios::binary);
            if(!stream)throw std::runtime_error("cannot open original WorldMap script.cpk");
            PackageReader package(stream);
            session.world_map_script=package.Read("worldMap.csb");
        }
        session.world_map.Open(request.token,session.arena->description.world,
            session.game_globals,session.world_map_script);
        session.trace<<"WorldMap opened from "<<session.arena->description.world<<std::endl;
        return {{},true};
    };
    session.game_services->quest_dialog=[&session](const ScriptRequest& request){
        return session.quest_dialog.Invoke(request);
    };
    const auto prescriptions=std::make_shared<const OriginalTable>(std::move(database.prescription_table));
    session.forge_prescriptions=prescriptions;
    session.game_services->add_prescription=[&session,prescriptions](std::uint32_t id,bool show_hint){
        EnsureInventory(session);
        session.inventory_services->AddPrescription(*prescriptions,id,show_hint);
    };
    session.game_services->trade=[&session,properties=std::move(database.property_table),prescriptions](const ScriptRequest& request)->ScriptResponse {
        const auto& args=request.call.arguments;
        if(args.size()!=2)
            throw std::invalid_argument("Trade requires a shop and quest name");
        const auto& shop=std::get<std::string>(args[0]);
        const auto& quest=std::get<std::string>(args[1]);
        if(quest.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_")!=std::string::npos)
            throw std::invalid_argument("invalid Trade quest name");
        if(!session.application_states || session.application_states->CurrentStateId()!=1u || !session.player_equipment)
            throw std::logic_error("trade requires active Scene and equipment owner");
        EnsureChapterInventory(session);
        const auto tables=ReadOriginalShopDatabasePackage(session.game_data);
        auto catalog=ReadTradeCatalog(tables.at("ShopProperty"),tables.at("Good"),session.equipment_catalog,
            properties,session.game_globals,shop,prescriptions.get());
        session.trade.Open(request.token,shop,*session.inventory,session.player_equipment->Stock(),
            *session.player_equipment,std::move(catalog),quest);
        return {{},true};
    };
    const auto cancel_script_wait=[&session](ScriptToken token){
        return session.sliding_puzzle.CancelWait(token) || session.jigsaw_puzzle.CancelWait(token) || session.story_choice.CancelWait(token) || session.world_map.CancelWait(token) || session.trade.CancelWait(token) ||
            session.quest_dialog.CancelWait(token) || (session.dialog && session.dialog->Cancel(token)) ||
            (session.monster_gameplay && session.monster_gameplay->CancelBlend(token)) ||
            (session.scene_objects && (session.scene_objects->CancelScriptObjectAction(token) ||
                session.scene_objects->CancelScriptObjectMovement(token) ||
                session.scene_objects->CancelScriptObjectScale(token) ||
                session.scene_objects->CancelScriptObjectBlend(token))) || (session.game_placement && session.game_placement->CancelTimedMove(token)) ||
            (session.npc_flights && session.npc_flights->Cancel(token)) ||
            (session.player_turns && session.player_turns->Cancel(token));
    };
    session.game_services->clear_other_script_contexts=[&session,cancel_script_wait](ScriptToken token){
        session.game->ClearExceptCurrent(token,cancel_script_wait);
    };
    session.monster_scripts=std::make_unique<MonsterSceneScripts>(*session.game,*session.game_effect,cancel_script_wait);
    session.time_script=std::make_unique<TimeScript>([&session](std::string_view callback) {
        if(!session.arena || !session.game)throw std::logic_error("time script requires an active arena");
        const auto& world=session.arena->description.world;
        const auto* source=session.game_script_bytes.Find(world);
        if(!source)throw std::logic_error("current world CSB is not loaded");
        const auto module="TimeScript["+std::string(callback)+"]";
        if(!session.game_modules.contains(module)) {
            session.game->LoadCsb(module,*source,DecodeGbk);
            session.game_modules.insert(module);
            session.time_script_modules.insert(module);
        }
        const auto declaration="void "+std::string(callback)+"()";
        // Original timed entry lookup returns asNO_FUNCTION without mutating the parent.
        if(!session.game->HasFunction(module,declaration)) {
            session.game->UnloadModule(module);
            session.game_modules.erase(module);
            session.time_script_modules.erase(module);
            session.trace<<"time script skipped optional entry world="<<world
                <<" entry="<<declaration<<std::endl;
            return;
        }
        while(session.game->State()==ScriptState::finished && session.game->Depth()) {
            if(!session.monster_scripts || !session.monster_scripts->RetireFinished())session.game->PopFinished();
            session.game_reported=false;
        }
        if(const auto context=PushTimeScriptCallback(*session.game,module,declaration,*session.game_effect)) {
            session.trace<<"time script callback="<<module<<" entry="<<declaration
                <<" context="<<*context<<std::endl;
        }
    });
    session.game_services->start_time_script=[&session](float delay,std::string_view callback) {
        if(!session.time_script)throw std::logic_error("time script owner is unavailable");
        session.time_script->Start(delay,callback);
    };
    session.game_services->terminate_time_script=[&session] {
        if(!session.time_script)throw std::logic_error("time script owner is unavailable");
        session.time_script->Terminate();
    };
    {
        std::ifstream input(ResolveOriginalPath(session.game_data+"/script.cpk"),std::ios::binary);
        if(!input)throw std::runtime_error("原始脚本包缺失："+session.game_data+"/script.cpk");
        PackageReader package(input);const auto bytes=package.Read("script.csb");session.game->LoadCsb("script",bytes,DecodeGbk);
        session.trace<<"original CSB loaded module=script member=script.csb bytes="<<bytes.size()<<std::endl;
    }
    session.game_modules.insert("script");
    session.game_frames.open(session.directory+"/game-frames.jsonl",std::ios::trunc);
    if(!session.game_frames)throw std::runtime_error("cannot write game frame evidence");
    session.input_x=session.input_y=0;
    if(!session.combat_host){
        session.application_states=std::make_unique<ChapterApplicationStates>(session);
        session.combat_host=&session.application_states->CombatHost();
        if(!session.application_states->EnterScene())
            throw std::logic_error("new-game PALIV_SCENE state was already active");
    }
    session.trace<<"game session initialized with screen effects and platform media"<<std::endl;
}
void BeginNewGame(ChapterHost& session) {
    InitializeChapterGameSession(session);
    if(!session.game->Push("script","void NewGame()",*session.game_effect))throw std::runtime_error("NewGame entry missing");
    session.trace<<"NewGame started with screen effects and platform media; remaining services fail explicitly"<<std::endl;
}
void EnsureEffectResources(ChapterHost& session);
namespace {
void LoadWorldScript(ChapterHost& session,std::string_view world) {
    const auto& bytes=session.game_script_bytes.Load(world,[&session](std::string_view name) {
        std::ifstream input(ResolveOriginalPath(session.game_data+"/script.cpk"),std::ios::binary);
        if(!input)throw std::runtime_error("cannot open original script.cpk");
        PackageReader package(input);return package.Read(std::string(name)+".csb");
    });
    if(session.game_modules.contains(std::string(world)))return;
    session.game->LoadCsb(world,bytes,DecodeGbk);
    session.trace<<"original CSB loaded module="<<world<<" bytes="<<bytes.size()<<std::endl;
    session.game_modules.insert(std::string(world));
}
void PushPortraitCountdownExpiry(ChapterHost& session) {
    if(!session.ui_countdown_expiry || !session.game || session.game->State()==ScriptState::failed)return;
    auto [world,callback]=std::move(*session.ui_countdown_expiry);
    session.ui_countdown_expiry.reset();
    const std::string module="PFNTimerScript[TimerScript]";
    if(session.game->HasActiveModule(module))return;
    if(session.game_modules.erase(module)){
        session.time_script_modules.erase(module);
        session.game->UnloadModule(module);
    }
    const auto* source=session.game_script_bytes.Find(world);
    if(!source)throw std::logic_error("portrait countdown world CSB is not loaded");
    session.game->LoadCsb(module,*source,DecodeGbk);
    const auto entry="void "+callback+"()";
    if(!session.game->HasFunction(module,entry)){
        session.game->UnloadModule(module);
        session.trace<<"portrait countdown callback unavailable world="<<world<<" entry="<<entry<<std::endl;
        return;
    }
    while(session.game->State()==ScriptState::finished && session.game->Depth()){
        if(!session.monster_scripts || !session.monster_scripts->RetireFinished())session.game->PopFinished();
    }
    const auto context=session.game->Push(module,entry,*session.game_effect);
    if(!context)throw std::logic_error("portrait countdown script could not start");
    session.game_modules.insert(module);
    session.time_script_modules.insert(module);
    session.game_reported=false;
    session.trace<<"portrait countdown expired world="<<world<<" entry="<<entry<<" context="<<*context<<std::endl;
}
class EventScripts final:public ISceneEventScripts {
    ChapterHost& session;
public:
    explicit EventScripts(ChapterHost& host):session(host){}
    bool Contains(std::string_view world,std::string_view declaration) override{return session.game->ContainsActive(world,declaration);}
    void LoadWorld(std::string_view world) override{LoadWorldScript(session,world);}
    std::int32_t Push(std::string_view world,std::string_view declaration) override {
        if(session.game->State()==ScriptState::failed)return -1;
        while(session.game->State()==ScriptState::finished){
            if(!session.monster_scripts || !session.monster_scripts->RetireFinished())session.game->PopFinished();
        }
        if(session.recovery)session.recovery->Checkpoint(session);
        const auto context=session.game->Push(world,declaration,*session.game_effect);
        session.trace<<"EVF push world="<<world<<" entry="<<declaration<<" context="<<context.value_or(0)<<std::endl;
        session.game_reported=false;return context?0:-6;
    }
};
void RetireInactiveWorldModules(ChapterHost& session) {
    if(!session.game || !session.arena)return;
    for(auto it=session.game_modules.begin();it!=session.game_modules.end();) {
        const auto& module=*it;
        const bool world_module=std::any_of(session.original_scenes.begin(),session.original_scenes.end(),
            [&](const auto& scene){return scene.world==module;});
        if(!world_module || module==session.arena->description.world ||
            session.game->HasActiveModule(module)) {
            ++it;continue;
        }
        session.game->UnloadModule(module);
        it=session.game_modules.erase(it);
    }
}
}
namespace {
void EnterLoadedPlayerScene(ChapterHost& session,std::string_view world,
    std::string_view scene,std::uint32_t type) {
    const auto index=session.players.Leader();
    session.players.EnterScene(world,scene,index);
    const auto& player=session.players.Slots()[index];
    if(!session.player_actions || !session.player_actions->SelectSceneAction(index,player.animation))
        throw std::logic_error("initial player action resource unavailable");
    BindChapterPlayerActor(session,index,type);
}
void LoadChapterArenaCommand(ChapterHost& session,ArenaLoadCommand load,
    bool saved_scene,const std::function<void()>& restore_cache) {
    RequireChapterGraphicsRunning(session);
    if(!session.game_arena || !session.game)throw std::logic_error("scene loading requires initialized game owners");
    load.generation=++session.scene_load_generation;
    if(!load.generation)throw std::overflow_error("scene loading generation exhausted");
    const auto* command=&load;
    session.movement_input_gate.Arm(session.input_x,session.input_y);session.input_x=session.input_y=0;
    LoadingDiagnostics diagnostics(command->world,command->scene,command->generation,session.trace);
    bool scene_committed=false;
    const auto present_loading=[&](std::optional<float> progress){
        session.loading_visible=progress.has_value();
        if(progress)session.loading_progress=*progress;
        if(!session.present_loading)return;
        if(!progress){session.present_loading(std::nullopt);return;}
        // A window can disappear between pumping events and acquiring the
        // progress frame. Skip that image, not the pending giArenaLoad.
        try{session.present_loading(progress);}
        catch(const FrameDeferred&){return;}
        ++session.loading_presentations;
    };
    try {
        present_loading(0.f);
        diagnostics.Phase("resource-read");
        const auto& runtime_scene=command->resource.empty()?command->scene:command->resource;
        auto next=std::make_unique<ArenaResources>(LoadArenaResources(command->world,command->scene,[&](std::string_view name) {
            return session.arena_source->Read(name);
        },[&] {return session.arena_source->ReadOriginalCollision(command->world,command->scene);},true,[&](const SceneGob& gob,const auto& actor_dff){
            return session.arena_source->ReadOriginalObjectCollision(gob,actor_dff);
        },[&]{return session.arena_source->ReadOriginalDescription(command->world,runtime_scene,session.original_scenes,command->scene);},
          [&](std::string_view kind){return session.arena_source->ReadOriginalEnvironment(command->world,command->scene,kind);},
          [&]{return session.arena_source->ReadOriginalWorld(command->world,command->scene);},
          [&](const SceneNpc& npc){return session.arena_source->ReadOriginalActorResource("gamedata\\PALActor\\"+npc.resource+"\\",npc.resource,{},true);},
          [&](const SceneGob& gob){return session.arena_source->ReadOriginalActorResource(gob.resource_directory,gob.model,
              gob.type==8?std::string_view{}:std::string_view(gob.variant),true);},
          [&](std::string_view member){return session.arena_source->ReadSceneMember(member);},runtime_scene));
        present_loading(.4f); // The complete original resource phase has returned.
        diagnostics.Phase("gameplay-prepare");
        PrepareArenaGameplayOwners(session,*next,command->generation);
        LoadWorldScript(session,command->world);
        if(session.scene_objects)session.scene_objects->FinishScriptObjectBlends(*session.game);
        if(session.status_windows)session.status_windows->Reset();
        // Preserve the live outgoing arena before its GOB, monster and minimap owners retire.
        if(!saved_scene && session.arena && session.scene_objects && session.minimap)
            CaptureChapterArenaCache(session);
        session.player_gob_attachment.reset();session.npc_gob_attachment.reset();
        session.player_blends.reset();if(session.player_scene){session.player_scene->Close();session.player_scene.reset();}
        if(session.monster_gameplay){session.monster_gameplay->Close();session.monster_gameplay.reset();}
        UnbindScriptOnlyCombat(session);
        ReleaseEnvironmentGraphics(session);
        auto next_environment_distance=std::make_unique<EnvironmentDistanceState>(*session.distance);
        std::shared_ptr<WorldUvAnimations> next_uv;
        diagnostics.Phase("graphics-upload");
        if(session.arena_skill_state)session.arena_skill_state->ResetForScene();
        if(session.scene_renderer){
            next_uv=std::make_shared<WorldUvAnimations>(*next,*session.arena_source);
            if(session.pet_owner)session.pet_owner->Detach();
            session.players.LeaveResourceScene();
            session.scene_renderer->LoadArena(*next,*session.arena_source,next_environment_distance.get());
            session.scene_renderer->BindUvSource(next_uv->Provider());
        }
        else UploadChapterWorldGraphics(session,next->world);
        session.render_scene_seconds=0;
        ReleaseChapterPlayerGraphics(session);session.scene={};
        session.actor.reset();session.level.reset();session.movement.reset();session.floor.reset();session.requested_action.clear();
        session.collision={};session.camera.Fit(next->world);
        // Type2 is a dungeon: the shared original519310 selection preserves
        // its current leader; it still enters/binds the actual player below.
        diagnostics.Phase("player-resource");
        session.players.PrepareSceneTransition(command->world,command->scene,next->description.type,
            [&session](bool enabled){session.controller.SetSceneMode(enabled);},
            [&session,&next](std::uint32_t index){BindChapterPlayerActor(session,index,next->description.type);},
            [&session](std::uint32_t index,std::string_view action){
                if(!session.player_actions||!session.player_actions->SelectTaskAction(index,action))throw std::logic_error("loading leader action resource unavailable");
            });
        // Original519960 selects C01 and enters the real player scene before
        // binding ActorControl. The actual action factory creates a missing
        // canonical resource before native selection; no eager control bind.
        if(!saved_scene)EnterLoadedPlayerScene(session,command->world,command->scene,next->description.type);
        session.Probe("arena-controller-probe.json",[&](std::ostream& binding_report){WriteControllerReport(binding_report,session.controller);});
        session.Probe("arena-probe.json",[&](std::ostream& report){WriteArenaReport(report,*next);});
        // Placement borrows movement, which borrows arena geometry. Release
        // those owners before replacing the arena, including failure paths.
        session.scene_interaction.reset();session.free_movement.reset();session.scene_events.reset();session.free_idle={};session.free_control_active=false;
        if(session.scene_objects)session.scene_objects->UnbindLocalFloats();
        session.local_float_carrier.reset();session.local_float_helpers.reset();
        session.chapter_jump.reset();session.player_walks.reset();session.game_placement.reset();session.placement_services.reset();session.game_movement.reset();
        (void)session.controller.UpdateLocalFloatDisplayGate(false);
        session.jump_key_suppressed=session.jump_key_held;session.jump_key_released=false;
        session.arena_ready.reset();session.ready_input.reset();session.ready_services.reset();
        if(session.player_turns)session.player_turns->BindNpcs(nullptr);
        session.npc_blends.reset();session.npc_flights.reset();session.npc_walks.reset();session.npc_actions.reset();ReleaseNpcGraphics(session);session.scene_npcs.reset();
        if(session.scene_objects)session.scene_objects->UnbindLocalFloats();
        session.local_float_carrier.reset();session.local_float_helpers.reset();
        ReleaseObjectGraphics(session);session.scene_objects.reset();session.machine_services.reset();session.scene_collision.reset();
        session.object_distance.clear();session.npc_distance.clear();
        session.controller_flash.reset();
        // The visual belongs to the old arena, but the controller's remaining
        // invincibility still needs a frame owner after the transition.
        if(session.controller_invincibility)session.controller_invincibility->Clear();
        session.weather.reset();
        if(session.effect_playback)session.effect_playback->Clear();
        ReleaseChapterPlaybackGraphics(session);
        ReleaseMonsterGraphics(session);
        if(session.arena && session.interaction_hints){
            // A visible hint belongs to the outgoing scene. Keeping it can
            // prevent the new arena's title hint from opening before its
            // Ready flag allows hint timers and scene script tasks to tick.
            const auto& hint=session.interaction_hints->View();
            if(session.interaction_hints->Close(hint.generation,hint.id))
                session.trace<<"retired outgoing scene hint "<<session.arena->description.world<<'/'
                             <<session.arena->description.scene<<'\n';
        }
        session.minimap.reset();session.arena=std::move(next);session.environment_distance=std::move(next_environment_distance);session.scene_uv=std::move(next_uv);scene_committed=true;
        if(session.monster_scene_runtime){session.monster_scene_runtime->Close();session.monster_scene_runtime.reset();}
        UploadEnvironmentGraphics(session);
        session.minimap=std::make_unique<SceneMinimap>(command->world,command->scene,[&session](auto member){return session.arena_source->ReadSceneMember(member);},[&session](auto member){return ReadUiMember(session,member);});
        session.minimap->SetSceneType(session.arena->description.type);
        session.monster_scene_runtime=std::move(session.staged_monster_scene_runtime);
        UploadMonsterGraphics(session);
        EnsureEffectResources(session);
        if(!session.effect_audio){if(!session.sound_services)throw std::logic_error("effect samples are not bound");session.effect_audio=std::make_unique<EffectAudio>(*session.sound_services);}
        if(!session.effect_playback){session.effect_playback=std::make_unique<EffectPlayback>([&session](std::string_view effect){return ReadEffectPlan(*session.effect_preview_documents->Load(effect));},*session.effect_preview_textures,session.crt_random,session.particle_counts,session.effect_preview_counts,session.effect_audio.get(),&session.effect_range_random,nullptr,session.effect_task_clock);if(session.scene_renderer){auto hosts=session.scene_renderer->Backend().createEffectCameraHosts(session.effect_playback->GroupToken(),session.effect_camera_object_count);if(hosts){session.effect_camera_hosts=std::make_unique<EffectCameraObjectFactoryProxy>();session.effect_camera_hosts->Bind(std::move(hosts));session.effect_playback->BindCameraHosts(*session.effect_camera_hosts);}}session.effect_playback->BindArenaMessages();}
        session.weather=std::make_unique<SceneWeather>(*session.effect_playback);
        diagnostics.Phase("scene-owners");
        CreateChapterSceneObjects(session);
        if(session.scene_renderer && session.effect_playback)session.player_gob_attachment=std::make_unique<ChapterPlayerGobAttachment>(session.players,*session.scene_objects,*session.scene_renderer,*session.effect_playback);
        if(saved_scene){
            if(!restore_cache)throw std::logic_error("saved scene cache owner is not bound");
            restore_cache();
        } else {
            RestoreChapterSavedArenaCache(session);
        }
        // Initial GOB activation can prewarm camera-facing particles
        // synchronously. Publish the real live camera before that work, not
        // only on the first scene tick. Cold load restores the saved camera
        // later in archive order; keep this activation and its RNG here.
        if(!session.game_camera)throw std::logic_error("initial GOB effects require a live scene camera");
        session.effect_playback->SetSceneCamera(session.game_camera->RenderPose(4.f/3.f));
        session.scene_objects->ActivateInitialEffects();
        diagnostics.Phase("scene-owners.object-distance");
        session.distance->SetEnabled(true);
        for(const auto& state:session.scene_objects->States()) {
            std::unique_ptr<AtomicDistanceInstance> instance;
            // Effect GOBs with a selection clump share the original Atomic
            // plugin gate even when their EFT supplies the visible geometry.
            if(state.actor && GobUsesAtomicDistance(state.type))
                instance=std::make_unique<AtomicDistanceInstance>(session.arena->actors[*state.actor].actor,*session.distance);
            session.object_distance.push_back(std::move(instance));
        }
        diagnostics.Phase("scene-owners.object-upload");
        UploadObjectGraphics(session);
        diagnostics.Phase("scene-owners.npc-actions");
        session.scene_npcs=std::make_unique<SceneNpcs>(*session.arena,[&session](auto member){return ReadActorMember(session,member);},
            NpcPoseConsumerFactory{},session.scene_renderer?session.scene_renderer->NpcResourceFactory():NpcSceneResourceFactory{});
        if(!session.monster_grid_identifiers)
            session.monster_grid_identifiers=std::make_unique<ChapterGridIdentifiers>();
        session.scene_npcs->BindBehaviorRuntime(
            [&session]{return static_cast<std::uint32_t>(session.crt_random.Next15(CrtRandomSite::game));},
            [&session]{return session.monster_grid_identifiers->Next();},session.npc_behavior_orientation);
        if(session.scene_renderer && session.effect_playback){
            session.npc_gob_attachment=std::make_unique<ChapterNpcGobAttachment>(*session.scene_npcs,*session.scene_objects,
                [&session]() -> ChapterSceneRenderer& {return *session.scene_renderer;},*session.effect_playback);
        }
        session.player_turns->BindNpcs(session.scene_npcs.get());
        session.npc_actions=std::make_unique<NpcActions>(*session.scene_npcs);
        session.npc_flights=std::make_unique<NpcFlights>(*session.scene_npcs);
        session.npc_blends=std::make_unique<NpcBlends>(*session.scene_npcs);
        session.npc_walks=std::make_unique<NpcWalks>(*session.scene_npcs,session.arena->collision,session.arena->world);
        diagnostics.Phase("scene-owners.npc-distance");
        for(const auto& state:session.scene_npcs->States())session.npc_distance.push_back(std::make_unique<AtomicDistanceInstance>(session.arena->actors[state.actor].actor,*session.distance));
        diagnostics.Phase("scene-owners.npc-upload");
        UploadNpcGraphics(session);
        diagnostics.Phase("scene-owners.probes");
        session.Probe("scene-npcs-probe.json",[&](std::ostream& output){session.scene_npcs->WriteReport(output,false);});
        session.Probe("scene-objects-probe.json",[&](std::ostream& output){session.scene_objects->WriteReport(output);});
        session.Probe("arena-source-probe.json",[&](std::ostream& output){session.arena_source->WriteReport(output);});
        session.minimap_absence_verified=false;
        diagnostics.Phase("scene-owners.package-presence");
        {
            const auto& world=command->world;const auto& scene=command->scene;
            // Reuse the arena's live CPK indices instead of decrypting both
            // tables again solely for these existence checks.
            const auto presence=session.arena_source->ReadOriginalSceneArchivePresence(world,scene);
            if(presence.intri_collision)
                throw std::runtime_error("original intri collision exists but its loader is not bound");
            session.minimap_absence_verified=!presence.scene_minimap && !presence.world_minimap;
            session.trace<<"minimap original package absence verified="<<session.minimap_absence_verified<<std::endl;
        }
        diagnostics.Phase("scene-owners.collision-and-bindings");
        session.scene_collision=std::make_unique<SceneCollision>([&session](auto resource,bool entering,auto previous){
            if(session.scene_objects && session.scene_objects->DispatchObstacleCollision(resource,entering))return;
            if(session.monster_gameplay){session.monster_gameplay->CollisionEvent(resource,entering,previous);return;}
            if(!session.scene_events)throw std::logic_error("EVF collision owner is not bound");
            session.scene_events->OnCollision(resource,entering,previous);
        });
        const auto& walls=session.arena->collision.wall;
        for(std::size_t first=0;first<walls.size();) {
            auto end=first+1;
            while(end<walls.size() && walls[end].atomic==walls[first].atomic)++end;
            session.scene_collision->Add(CollisionGroup::wall,std::span(walls).subspan(first,end-first));
            first=end;
        }
        if(session.arena->description.object_collision_cache) {
            session.scene_objects->BindMovement(*session.scene_collision,[&session](std::size_t object,std::size_t atomic) {
                const auto& instance=session.object_distance.at(object);
                if(!instance){
                    const auto type=session.scene_objects->States()[object].type;
                    if(type==3 || type==5)return true;
                    throw std::logic_error("GOB collision distance owner is missing: "+session.scene_objects->States()[object].name+" type "+std::to_string(type));
                }
                return instance->CollisionAllowed(atomic);
            });
            session.trace<<"scene collision bound: original walls and complete GOB cache"<<std::endl;
        } else session.trace<<"legacy arena cache: GOB collision unavailable; free movement remains disabled"<<std::endl;
        session.game_movement=std::make_unique<SceneMovement>(session.arena->collision.floor,std::span<const CollisionTriangle>{},
            [&session](auto resource,bool entering,auto previous){
                if(!session.scene_events)throw std::logic_error("secondary EVF collision owner is not bound");
                session.scene_events->OnCollision(resource,entering,previous);
            });
        if(session.arena->description.event_collision_cache) {
            if(!session.event_scripts)session.event_scripts=std::make_unique<EventScripts>(session);
            session.scene_events=std::make_unique<SceneEvents>(*session.arena,*session.scene_collision,*session.event_scripts,
                SceneEventControls{[&session](bool entering){UpdateLocalFloatHint(session,entering);},
                    [&session](bool suppress){session.game_movement->SuppressWallStage(suppress);}},
                &session.game_movement->SecondaryCollision());
            session.scene_events->ActivateAll();
            session.Probe("scene-events-probe.json",[&](std::ostream& output){session.scene_events->WriteReport(output);});
        }
        session.Probe("scene-collision-probe.json",[&](std::ostream& output){session.scene_collision->WriteReport(output);});
        session.Probe("scene-objects-probe.json",[&](std::ostream& output){session.scene_objects->WriteReport(output);});
        session.placement_services=std::make_unique<PlacementServices>(session);
        if(std::any_of(session.scene_objects->States().begin(),session.scene_objects->States().end(),[](const auto& object){return object.type==2;})){
            session.local_float_helpers=std::make_unique<MovementSecondaryHelpers>();
            session.game_movement->BindSecondaryHelpers(*session.local_float_helpers);
            session.local_float_carrier=std::make_unique<LocalFloatPlayerCarrier>(session.controller,session.players,*session.placement_services,[&session]{
                const auto triangle=session.local_float_helpers->StoredFloorTriangle([&session](std::uint32_t clump){return session.scene_objects->LocalFloatGeometry(clump);});
                if(triangle)session.floor_attributes->Update(*triangle);
                return 0u;
            });
            session.scene_objects->BindLocalFloats(*session.local_float_helpers,*session.local_float_carrier);
        }
        session.game_placement=std::make_unique<PlayerPlacement>(session.players,*session.game_movement,*session.placement_services,*session.player_notifications);
        if(session.arena->description.object_collision_cache && session.arena->description.event_collision_cache && session.arena->description.type<=2)
            session.free_movement=std::make_unique<PlayerFreeMovement>(session.players,session.controller,*session.player_actions,
                *session.game_movement,*session.scene_collision,*session.placement_services,[&session]{
                    if(!session.game_camera)throw std::logic_error("free movement camera is missing");
                    (void)session.game_camera->Pose();
                });
        session.ready_input=std::make_unique<ResetServices>(session);session.ready_services=std::make_unique<ReadyServices>(session);
        session.arena_ready=std::make_unique<ArenaReady>(command->world,command->scene,session.players,session.controller,*session.ready_input,*session.ready_services,saved_scene);
        session.player_walks=std::make_unique<PlayerWalks>(session.players,*session.player_actions,session.arena->collision,session.arena->world,[&session](unsigned index,Point3 position,Point3 rotation){
            if(index!=session.players.Leader())return;
            if(session.players.Slots()[index].auto_seek)session.placement_services->FollowPlayer(index);
            const auto sphere=ActorBindSphere(*session.players.Slots()[index].actor);if(!sphere)throw std::logic_error("walking player bounds are missing");
            const auto range=(*sphere)[3]*2;
            if(!session.game_movement->SelectAndUpdate(position,range*.35f,range*2.53f))throw std::logic_error("walking player has no movement surface");
            const auto hit=session.game_movement->LastHit();if(!hit || session.game_movement->ActiveChild()!=0)throw std::logic_error("walking secondary floor is not bound");
            session.floor_attributes->Update(session.arena->collision.floor.at(hit->triangle));session.minimap->UpdatePlayer(position,rotation);
        });
        if(session.scene_renderer){
            const auto* arena=session.arena.get();
            session.player_scene=std::make_unique<PlayerSceneScripts>(session.players,*session.player_actions,*session.player_walks,*arena,
                PlayerSceneGeometry{
                    [&session,arena](std::uint32_t index,bool enabled){
                        if(!session.scene_renderer||session.arena.get()!=arena)throw std::logic_error("retired player geometry scene");
                        session.scene_renderer->SetPlayerSceneGeometry(index,enabled);
                    },
                    [&session,arena](std::uint32_t index){
                        if(!session.scene_renderer||session.arena.get()!=arena)throw std::logic_error("retired player geometry query");
                        return session.scene_renderer->PlayerSceneGeometryRegistered(index);
                    }});
            session.player_scene->BindCollision(*session.scene_collision);
            session.player_blends=std::make_unique<PlayerBlends>(session.players,*session.player_scene);
        }
        if(!session.arena->catalog.monsters.empty()){
            // Cold saved scenes bind/select their player after scene restore.
            // Their monster action consumer must not depend on an incidental
            // earlier player/NPC metadata read having opened this package.
            EnsureActorPackage(session);
            session.monster_gameplay=std::make_unique<ChapterMonsterGameplay>(session);
        } else if(session.application_states && session.combat_scripts) {
            session.application_states->CombatComposition().BindScripts(*session.combat_scripts);
            session.script_only_combat_bound=true;
        }
        RestoreChapterMonsterCache(session);
        auto entry="void "+command->world+"_"+runtime_scene+"_init()";
        // Archive and save keys are uppercased, CSB declarations are not.
        // Recover the original SECTION spelling without changing cache keys
        // or masking an existing (possibly already active) declaration.
        if(!command->resource.empty() && !session.game->HasFunction(command->world,entry)){
            const auto& area=session.arena->description;
            for(const auto& row:session.original_scenes){
                if(row.id!=area.id || row.world!=area.world)continue;
                auto key=row.scene;
                for(auto& c:key)if(c>='a' && c<='z')c=static_cast<char>(c-'a'+'A');
                if(key!=runtime_scene)continue;
                entry="void "+command->world+"_"+row.scene+"_init()";
                break;
            }
        }
        // Original GameWorldSceneScriptLoader (51A820) only marks a queued
        // initializer when PushStackModule succeeds. Missing/active entries do
        // not abort loading; M01/2 has no initializer and its caller continues
        // into func2005 after giArenaLoad completes.
        const bool initializer_queued=session.game->Push(command->world,entry,*session.game_effect).has_value();
        if(saved_scene)session.arena_ready->RecordSavedSceneInitializer(initializer_queued);
        if(!initializer_queued)
            session.trace<<"scene initializer not queued entry="<<entry<<'\n';
        if(session.scene_events && session.interaction_hints){
            session.scene_interaction=std::make_unique<SceneInteraction>(*session.arena,*session.scene_npcs,*session.scene_objects,
                *session.scene_events,*session.event_scripts,*session.interaction_hints,session.controller,[&session](std::size_t npc,std::size_t atomic){
                    const auto& distance=session.npc_distance.at(npc);
                    if(!distance)throw std::logic_error("NPC interaction distance owner is missing");
                    return distance->CollisionAllowed(atomic);
                });
            session.scene_interaction->Reset(session.input_confirm);session.confirm_pending=false;
        }
        diagnostics.Phase("ready.loading-present");
        present_loading(1.f);
        diagnostics.Phase("ready.scene-music");
        RestoreChapterSceneMusic(session);
        present_loading(std::nullopt);
        diagnostics.Phase("ready.caller-complete");
        if(!saved_scene){
            if(!session.game->Complete(command->token))throw std::runtime_error("arena caller wait disappeared");
            if(!session.game_arena->Finish(command->token))throw std::runtime_error("arena command disappeared");
        }
        diagnostics.Phase("ready.archive-release");
        session.arena_source->ReleaseUnusedArchives();
        diagnostics.Phase("ready.finalize");
        ++session.scene_initializers;
        session.game_script_bytes.RetainOnly(session.arena->description.world);
        diagnostics.Complete();
        session.trace<<"Loaded original arena resources "<<command->world<<'/'<<command->scene<<(initializer_queued?"; queued ":"; skipped ")<<entry<<"; GOB/NPC draw owners loaded; EVF movement="<<bool(session.scene_events)<<"; interaction controller="<<bool(session.scene_interaction)<<std::endl;
    } catch(const std::exception& error) {
        diagnostics.Fail(error.what());
        try{present_loading(std::nullopt);}catch(const std::exception& cleanup){session.trace<<"loading UI cleanup failed: "<<cleanup.what()<<std::endl;}
        if(session.staged_monster_scene_runtime){session.staged_monster_scene_runtime->Close();session.staged_monster_scene_runtime.reset();}
        if(scene_committed){
            session.player_blends.reset();if(session.player_scene){session.player_scene->Close();session.player_scene.reset();}
            if(session.monster_gameplay){session.monster_gameplay->Close();session.monster_gameplay.reset();}
            UnbindScriptOnlyCombat(session);
            ReleaseMonsterGraphics(session);if(session.monster_scene_runtime){session.monster_scene_runtime->Close();session.monster_scene_runtime.reset();}
        }
        session.staged_monster_render_resources.reset();
        session.arena_source->ReleaseUnusedArchives();
        if(!saved_scene)session.game_arena->Finish(command->token);
        if(session.arena)session.game_script_bytes.RetainOnly(session.arena->description.world);
        else session.game_script_bytes.Clear();
        if(saved_scene)throw;
        if(!session.game->Complete(command->token,error.what())){session.game->Clear();Error(session,error);}
        session.trace<<"Arena load failed: "<<error.what()<<std::endl;
    }
}
}
void AdvanceArenaLoad(ChapterHost& session) {
    if(!session.game_arena)return;
    auto command=session.game_arena->TakeCommand();if(!command)return;
    LoadChapterArenaCommand(session,std::move(*command),false,{});
}
void LoadChapterSavedScene(ChapterHost& session,std::string world,std::string area,
    std::string diff,const std::function<void()>& restore_cache) {
    ArenaLoadCommand command{};command.world=std::move(world);command.scene=std::move(area);command.resource=std::move(diff);
    LoadChapterArenaCommand(session,std::move(command),true,restore_cache);
}
void InitializeChapterSavedPlayerScene(ChapterHost& session) {
    if(!session.arena || !session.arena_ready)throw std::logic_error("saved player scene requires a loaded arena and ready owner");
    EnterLoadedPlayerScene(session,session.arena->description.world,
        session.arena->description.scene,session.arena->description.type);
    session.arena_ready->CompleteSavedSceneLoad();
}
void ProcessChapterLoadedControlInput(ChapterHost& session,bool clear_vector) {
    ResetServices services(session);session.controller.ProcessInput(clear_vector,services);
}
void ResetChapterLoadedControl(ChapterHost& session) {
    ResetServices services(session);session.controller.ResetAndSync(true,services);
}
void SetChapterLoadedControlMode(ChapterHost& session,std::uint32_t mode) {
    ResetServices services(session);session.controller.SetOriginalModeConditional(mode,services);
}
void StageMonsterSceneRuntime(ChapterHost& session,std::uint64_t generation,
    std::span<const SceneMonster> monsters,std::span<const ScenePath> paths) {
    if(!generation || !session.arena_source)throw std::logic_error("monster scene staging requires a live arena source and generation");
    if(session.staged_monster_scene_runtime||session.staged_monster_render_resources)throw std::logic_error("previous monster scene staging owner is still live");
    auto prepared=session.scene_renderer?std::make_shared<MonsterRenderResources>(session.scene_renderer->Backend()):nullptr;
    auto next=std::make_unique<MonsterSceneRuntime>(generation,
        session.arena_source,std::span<const SceneMonster>(monsters),std::span<const ScenePath>(paths),
        [&session]() -> std::uint32_t {return static_cast<std::uint32_t>(session.crt_random.Next15(CrtRandomSite::monster));},MonsterMovementLimits{},
        prepared?MonsterPoseConsumerFactory{[prepared](SceneMonsterHandle h,const Actor& actor){return prepared->CreateAnimationConsumer(h,actor);}}:MonsterPoseConsumerFactory{},
        prepared?MonsterRootConsumerFactory{[prepared](SceneMonsterHandle h,const Actor& actor){return prepared->CreateRootConsumer(h,actor);}}:MonsterRootConsumerFactory{});
    session.staged_monster_scene_runtime=std::move(next);session.staged_monster_render_resources=std::move(prepared);
}
void SetChapterMonsterPursuitStopped(ChapterHost& session,bool stopped) {
    if(!session.arena)throw std::logic_error("monster control requires an active arena");
    if(session.monster_scene_runtime){
        if(session.monster_scene_runtime->Monsters().Size()!=session.arena->catalog.monsters.size())
            throw std::logic_error("monster control owner does not match the active arena");
        // The original return path projects the saved position; this call does
        // not advance simulation time (native world/player-lock adapter uses 0).
        session.monster_scene_runtime->SetPursuitStopped(stopped,0.f);
    } else if(!session.arena->monsters_verified_empty)
        throw std::logic_error("populated monster control owner does not match the active arena");
    session.arena->monster_pursuit_stopped=stopped;
}
void BindChapterMonsterPursuitService(ChapterHost& session) {
    if(!session.game_services)throw std::logic_error("monster pursuit script service requires GameServices");
    session.game_services->set_monster_pursuit_stopped=[&session](bool stopped) {
        SetChapterMonsterPursuitStopped(session,stopped);
    };
}
bool StartChapterMonsterScript(ChapterHost& session,std::string_view function) {
    if(!session.arena || !session.game || !session.monster_scripts)
        throw std::logic_error("monster script requires the active arena and script owners");
    LoadWorldScript(session,session.arena->description.world);
    const auto* bytes=session.game_script_bytes.Find(session.arena->description.world);
    if(!bytes)throw std::logic_error("monster world CSB was not retained");
    while(session.game->State()==ScriptState::finished){
        if(!session.monster_scripts->RetireFinished())session.game->PopFinished();
    }
    if(session.recovery)session.recovery->Checkpoint(session);
    const auto pushed=session.monster_scripts->Push(session.arena->description.world,
        (session.arena->runtime_scene.empty()?session.arena->description.scene:session.arena->runtime_scene),function,*bytes,DecodeGbk);
    if(pushed)session.game_reported=false;
    return pushed;
}
void PrepareArenaGameplayOwners(ChapterHost& session,const ArenaResources& arena,std::uint64_t generation) {
    StageMonsterSceneRuntime(session,generation,arena.catalog.monsters,arena.catalog.paths);
    try {
        auto& runtime=*session.staged_monster_scene_runtime;
        if(!runtime.Resources().Paths() || runtime.Resources().Paths()->Generation()!=generation)
            throw std::logic_error("staged pathway owner does not match scene generation");
        if(arena.catalog.monsters.empty()){
            ValidateArenaGameplaySupport(arena,runtime.Resources().Paths().get());
            runtime.AdoptActors({},[&runtime](MonsterHelperHandle helper) {return runtime.World().SecondaryObstacles(helper);});
        }else{
            if(!session.combat_host)throw std::logic_error("populated monster scene requires the registered Combat state host");
            if(!session.combat_scripts||!session.game||!session.arena_skill_state||!session.controller.Initialized())
                throw std::logic_error("populated monster scene requires live script/controller/skill owners");
            if(arena.monsters_verified_empty||!arena.description.object_collision_cache||!arena.description.event_collision_cache)
                throw std::logic_error("populated monster scene requires original collision and event resources");
            if(!session.monster_grid_identifiers)session.monster_grid_identifiers=std::make_unique<ChapterGridIdentifiers>();
            // The active scene owns collision/graphics; bind actors after its
            // real owners exist and before publishing the scene initializer.
        }
    } catch(...) {
        session.staged_monster_scene_runtime->Close();
        session.staged_monster_scene_runtime.reset();
        session.staged_monster_render_resources.reset();
        throw;
    }
}
void EnsureEffectResources(ChapterHost& session){
    if(session.effect_preview_documents)return;
    session.effect_preview_stream=std::make_unique<std::ifstream>(ResolveOriginalPath(session.game_data+"/effect.cpk"),std::ios::binary);
    if(!*session.effect_preview_stream)throw std::runtime_error("user original effect.cpk is missing");
    session.effect_preview_package=std::make_unique<PackageReader>(*session.effect_preview_stream);
    const EffectMemberReader read=[&session](auto member)->std::optional<std::vector<std::uint8_t>>{if(!session.effect_preview_package->Find(member))return {};return session.effect_preview_package->Read(member);};
    session.effect_preview_documents=std::make_unique<EffectDocuments>(read);session.effect_preview_textures=std::make_unique<EffectTextures>(read);
}
std::vector<std::uint8_t> ChapterHost::ReadSound(std::string_view path) const {
    return sound_archive ? sound_archive(path) : ReadOriginalSound(game_data,path);
}

void InitializeChapterHost(ChapterHost& host){
    host.settings_store=std::make_unique<FileSettingsStore>(host.directory+"/pal4-port.set");host.settings=host.settings_store->Load();
    if(host.global_settings)host.settings.movie_flags=host.global_settings->Word(24u);
}
void AdvanceChapterMonsters(ChapterHost& session,float step){
    if(!session.monster_scene_runtime)return;
    if(!session.arena)throw std::logic_error("monster update requires the active arena");
    if(session.monster_gameplay){
        if(session.arena->catalog.monsters.empty() || session.arena->monsters_verified_empty ||
           session.monster_scene_runtime->ActorCount()!=session.arena->catalog.monsters.size())
            throw std::logic_error("monster world owner does not match the active arena");
        session.monster_scene_runtime->Advance(step,session.monster_gameplay->WorldToken());
    }else{
        if(!session.arena->monsters_verified_empty || !session.arena->catalog.monsters.empty())
            throw std::logic_error("monster update requires its live world collision owner");
        session.monster_scene_runtime->AdvanceEmpty(step);
    }
}
bool ChapterWorldReady(const ChapterHost& session) noexcept {
    return session.arena && session.arena_ready && session.arena_ready->Ready();
}
ChapterFrame AdvanceChapterScene(ChapterHost& session,float step){
    RequireChapterGraphicsRunning(session);
    profile::Scope timing("game.advance");
    if(!std::isfinite(step) || step<0)throw std::logic_error("invalid chapter frame delta");
    {
    profile::Scope stage("game.input_clock");
    SampleChapterDirectionInput(session,step);
    (void)session.game_clock.Advance(step);
    }
    session.jigsaw_puzzle.Advance(step);
    if(session.scene_ui.game_state==10 || session.scene_ui.game_state==2 ||
       session.sliding_puzzle.visible() || session.jigsaw_puzzle.visible() || session.story_choice.View().visible || session.quest_dialog.Visible()){++session.modal_render_frames;return {};}
    if (const auto quest = session.trade.TakeQuestRequest()) {
        if (!session.game || !session.arena || !session.game_services || !session.game->Pending())
            throw std::logic_error("Trade quest requires the waiting shop script");
        const auto& world = session.arena->description.world;
        const auto entry = "void " + *quest + "()";
        if (!session.game->Push(world, entry, *session.game_services))
            throw std::runtime_error("original Trade quest callback could not start: " + entry);
        session.trace << "Trade quest pushed world=" << world << " entry=" << entry << std::endl;
    }
    if(const auto completion=session.trade.TakeCompletion()){
        if(!session.game || !session.game->Complete(*completion))throw std::logic_error("Trade completion lost its script wait");
    }
    if (const auto completion = session.quest_dialog.TakeCompletion()) {
        if (!session.game || !session.game->Complete(*completion))
            throw std::logic_error("QuestDialog completion lost its script wait");
    }
    if(const auto puzzle=session.sliding_puzzle.TakeCompletion()){
        if(!session.game || !session.game->Complete(*puzzle))throw std::logic_error("sliding puzzle lost its script wait");
    }
    if(const auto puzzle=session.jigsaw_puzzle.TakeCompletion()){
        if(!session.game || !session.game->Complete(*puzzle))throw std::logic_error("Jigsaw lost its script wait");
        session.trace<<"Jigsaw completed context="<<puzzle->context<<" sequence="<<puzzle->sequence<<std::endl;
    }
    if(const auto completion=session.story_choice.TakeCompletion()){
        if(!session.game || !session.game->Complete(*completion))
            throw std::logic_error("SelectDialog completion lost its script wait");
        session.trace<<"SelectDialog completed context="<<completion->context
            <<" sequence="<<completion->sequence<<std::endl;
    }
    bool camera_frame=false;
    bool action_completed=false;
    // The script executor dispatch precedes camera/world simulation in the
    // original Scene frame. A giArenaReady reached here enables this frame's
    // world update, rather than delaying it to the following frame.
        {
        profile::Scope stage("game.scripts");
        if(session.game && session.game->State()==ScriptState::finished &&
           session.monster_scripts && session.monster_scripts->RetireFinished()) {
            session.game_reported=false;
        }else if(session.game && session.game->State()==ScriptState::finished && session.game->Depth()>1) {
            session.game->PopFinished();session.game_reported=false;
        }
        if(session.time_script && session.game) {
            auto state=session.game->State();
            const bool failed=state==ScriptState::failed;
            const bool actor_control_active=session.controller.State().enabled && !failed;
            const bool script_executor_busy=state==ScriptState::prepared || state==ScriptState::suspended || failed;
            session.time_script->Advance(step,actor_control_active,script_executor_busy);
        }
        if(session.game && session.game_effect)
            for(const auto token:session.game_effect->Advance(step))session.game->Complete(token);
        PushPortraitCountdownExpiry(session);
        if(session.game && (session.game->State()==ScriptState::prepared || session.game->State()==ScriptState::suspended)) {
            if(session.game->Tick(step,10000,ScriptRunMode::original_steps)==ScriptState::failed)session.trace<<"NewGame stopped: "<<session.game->Error()<<std::endl;
            if(session.sliding_puzzle.visible() || session.jigsaw_puzzle.visible() || session.story_choice.View().visible || session.world_map.View().visible ||
               session.trade.View().visible || session.quest_dialog.Visible()){
                session.confirm_pending=false;
                session.confirm_suppressed=session.input_confirm;
                ++session.modal_render_frames;
                return {};
            }
            AdvanceArenaLoad(session);
        }
        if(session.game)for(auto it=session.time_script_modules.begin();it!=session.time_script_modules.end();) {
            if(session.game->HasActiveModule(*it)){++it;continue;}
            session.game->UnloadModule(*it);session.game_modules.erase(*it);it=session.time_script_modules.erase(it);
        }
        RetireInactiveWorldModules(session);
        }
        {
        profile::Scope child("game.camera_tracks");
        if(session.camera_tracks && session.game) {
            camera_frame=session.camera_tracks->Playing() || session.camera_tracks->Waiting();
            for(const auto& completion:session.camera_tracks->Advance(step)) {
                if(!session.game->Complete(completion.token,completion.error))throw std::logic_error("camera completion lost its script wait");
                session.trace<<"camera completed context="<<completion.token.context<<" sequence="<<completion.token.sequence<<std::endl;
            }
        }
        }
    // WorldState::Update (0x58EFD0) excludes world consumers until the actual
    // ArenaReady flag is 1. Keep the existing script/camera dispatch outside;
    // loading an arena alone does not make its effects or actors advance.
    const bool world_ready=ChapterWorldReady(session);
    if(world_ready){
    if(session.arena)session.render_scene_seconds+=step;
    if(session.player_scene && !session.players.GraphicsSuspended())session.player_scene->SyncCollision();
    UpdateChapterPet(session, step);
    if(session.arena_skill_state)session.arena_skill_state->UpdateSceneSkills(step);
    {
    profile::Scope stage("game.scene_uv");
    if(session.scene_uv)session.scene_uv->Advance(step);
    }
    ++session.scene_update_frames;
    {
    profile::Scope stage("game.monsters_hints");
    AdvanceChapterMonsters(session,step);
    if(session.interaction_hints)session.interaction_hints->Advance(step);
    }
        if(session.effect_playback){
            { profile::Scope stage("game.effect_camera");
            if(session.game_camera){const auto camera=session.game_camera->RenderPose(4.f/3.f);session.effect_playback->SetSceneCamera(camera);if(session.weather)session.weather->Sync(camera.eye);} }
            session.effect_playback->Advance(step);
            { profile::Scope stage("game.effect_capture");
            if(session.playback_capture_remaining){session.playback_frames<<std::setprecision(9)<<"{\"delta\":"<<step<<",\"action\":"<<std::quoted(session.playback_action)<<",\"context_generation\":"<<session.context_generation<<",\"playback\":";session.effect_playback->WriteReport(session.playback_frames);session.playback_frames<<"}\n"<<std::flush;--session.playback_capture_remaining;}
            session.playback_action.clear();
            }
        }
        if(session.game_placement && session.game)session.game_placement->AdvanceTimedMoves(step,*session.game);
        if(session.scene_objects){
            session.scene_objects->Advance(step);
            if(session.game)session.scene_objects->AdvanceScriptObjectActions(*session.game,session.trace);
        }
        if(session.scene_npcs)session.scene_npcs->Advance(step);
        if(session.arena && session.pal_object_owner)session.pal_object_owner->Update(step);
        {
        profile::Scope stage("game.npc_tasks_dialog");
        if(session.npc_flights && session.game)for(const auto token:session.npc_flights->Advance(step)){
            if(!session.game->Complete(token))throw std::logic_error("NPC flight completion lost its script wait");
            session.trace<<"NPC flight completed context="<<token.context<<" sequence="<<token.sequence<<std::endl;
        }
        if(session.npc_walks && session.game){
            for(const auto& completion:session.npc_walks->Advance(step)){
                if(!session.game->Complete(completion.token,completion.error))throw std::logic_error("NPC movement completion lost script wait");
                session.trace<<"NPC walk completed context="<<completion.token.context<<" sequence="<<completion.token.sequence<<std::endl;
            }
            if(session.capture_frame_traces && session.npc_walks->Requested()){
                session.npc_walk_frames<<std::setprecision(9)<<"{\"event\":\"frame\",\"delta\":"<<step<<",\"walk\":";session.npc_walks->WriteReport(session.npc_walk_frames);session.npc_walk_frames<<",\"scene\":";session.scene_npcs->WriteReport(session.npc_walk_frames,false);session.npc_walk_frames<<"}\n"<<std::flush;
            }
        }
        if(session.npc_actions && session.game)for(const auto& completion:session.npc_actions->Advance(step)){
            if(!session.game->Complete(completion.token,completion.error))throw std::logic_error("NPC action completion lost its script wait");
            session.trace<<"NPC action completed context="<<completion.token.context<<" sequence="<<completion.token.sequence<<std::endl;
        }
        if(session.npc_blends && session.game)for(const auto& completion:session.npc_blends->Advance(step)){if(!session.game->Complete(completion.token,completion.error))throw std::logic_error("NPC blend completion lost its script wait");session.trace<<"NPC blend completed context="<<completion.token.context<<" sequence="<<completion.token.sequence<<std::endl;}
        if(session.monster_gameplay && session.game)for(const auto token:session.monster_gameplay->AdvanceBlends(step)){if(!session.game->Complete(token))throw std::logic_error("monster blend completion lost its script wait");session.trace<<"monster blend completed context="<<token.context<<" sequence="<<token.sequence<<std::endl;}
        if(session.player_blends && session.game)for(const auto& completion:session.player_blends->Advance(step)){if(!session.game->Complete(completion.token))throw std::logic_error("player blend completion lost its script wait");session.trace<<"player blend completed context="<<completion.token.context<<" sequence="<<completion.token.sequence<<std::endl;}
        if(session.dialog && session.game){
            session.dialog->Advance(step);
            if(const auto completion=session.dialog->TakeCompletion()){
                if(!session.game->Complete(*completion))throw std::logic_error("dialog completion lost its script wait");
                session.trace<<"dialog completed context="<<completion->context<<" sequence="<<completion->sequence<<std::endl;
            }
        }
        }
    }
        {
        profile::Scope stage("game.player_tasks");
        // ScriptPlayerTurn registers with the script executor, not WorldState.
        // Q03/XN04 waits for a facing change *before* calling giArenaReady.
        // Only run with a bound arena; keep simulation and visuals gated below.
        if(session.arena && session.arena_ready){
            profile::Scope child("game.player_turns");
            if(session.player_turns && session.game)for(const auto& completion:session.player_turns->Advance(step)){
                if(!session.game->Complete(completion.token,completion.error))throw std::logic_error("turn completion lost its script wait");
                session.trace<<"turn completed context="<<completion.token.context<<" sequence="<<completion.token.sequence<<std::endl;
            }
        }
        if(world_ready){
        {
        profile::Scope child("game.player_actions");
        if(session.player_actions && session.game)for(const auto& completion:session.player_actions->Advance(step)) {
            if(!session.game->Complete(completion.token,completion.error))throw std::logic_error("player action completion lost its script wait");
            action_completed=true;session.trace<<"player action completed context="<<completion.token.context<<" sequence="<<completion.token.sequence<<std::endl;
        }
        if(session.scene_renderer)session.scene_renderer->AdvancePlayerWeaponVisuals(step);
        }
        {
        profile::Scope child("game.player_walks");
        if(session.player_walks && session.game){
            for(const auto& completion:session.player_walks->Advance(step)){
                if(!session.game->Complete(completion.token,completion.error))throw std::logic_error("walk completion lost its script wait");
                session.trace<<"walk completed context="<<completion.token.context<<" sequence="<<completion.token.sequence<<std::endl;
            }
            if(session.capture_frame_traces && session.player_walks->Requested() && !session.game_reported){session.walk_frames<<"{\"context_generation\":"<<session.context_generation<<",\"script_state\":\""<<StateName(session.game->State())<<"\",\"walk\":";session.player_walks->WriteReport(session.walk_frames);session.walk_frames<<"}\n"<<std::flush;}
        }
        }
        }
        {
        profile::Scope child("game.tutorial");
        if(session.game && session.tutorial){if(const auto token=session.tutorial->Advance()){
            if(!session.game->Complete(*token))throw std::logic_error("tutorial completion lost its script wait");
            session.trace<<"tutorial completed context="<<token->context<<" sequence="<<token->sequence<<std::endl;
        }}
        }
        }


    {
    profile::Scope stage("game.diagnostics");
    if(session.game && session.game->State()==ScriptState::failed && session.last_diagnostic_error!=session.game->Error()){
        session.last_diagnostic_error=session.game->Error();
        std::ostringstream failure;
        failure<<"{\"schema\":1,\"active\":true,\"kind\":\"script\",\"message\":"<<JsonText(session.game->Error())
            <<",\"frame\":"<<profile::current.id<<",\"world\":"<<JsonText(session.arena?session.arena->description.world:"")
            <<",\"scene\":"<<JsonText(session.arena?session.arena->description.scene:"")
            <<",\"story\":"<<session.game_globals[0]<<",\"last_service\":"<<(session.game_services?session.game_services->last_service:0)
            <<",\"script\":"<<session.game->DebugReport()<<'}';
        const auto text=failure.str();diagnostic_snapshots.Publish("error",text);
        const auto name="script-error-"+std::to_string(static_cast<std::uint64_t>(profile::Now()))+".json";
        std::ofstream evidence(session.directory+'/'+name,std::ios::binary|std::ios::trunc);
        evidence<<text;evidence.close();
        session.trace<<"script error snapshot="<<name<<" persisted="<<bool(evidence)<<std::endl;
    }
    }
    {
    profile::Scope stage("game.damage_feedback");
    if(session.damage_feedback && session.arena_ready && session.arena_ready->Ready())session.damage_feedback->Advance(step);
    }
    { profile::Scope stage("game.free_control");
    AdvanceChapterFreeControl(session,step);
    }
    {
    profile::Scope stage("game.flash_camera_ui");
    if(session.controller_flash)session.controller_flash->RefreshParent([&](std::uint32_t actor){
        const auto& player=session.players.Slots().at(actor);return InstanceMatrix(player.position,player.rotation);
    });
    if(session.camera_follow)session.camera_follow->Advance();
    // WorldState::Update advances UI after world components, only when the
    // actual arena is ready. Keep UI simulation out of the render pass.
    if(session.status_windows && session.arena_ready && session.arena_ready->Ready())session.status_windows->Advance(step);
    if(session.ui_countdown)session.ui_countdown->Advance(step);
    }
    return {camera_frame,action_completed};
}
void AdvanceChapterWorldMap(ChapterHost& session,float elapsed) {
    RequireChapterGraphicsRunning(session);
    if(!session.game || !session.game_effect || !session.world_map.View().visible)
        throw std::logic_error("WorldMap update requires its live Scene script wait");
    (void)session.game_clock.Advance(elapsed);
    ++session.modal_render_frames;
    if(!session.world_map.Advance(elapsed))return;
    const auto arrival=session.world_map.TakeArrival();
    if(!arrival || session.game->Pending()!=arrival->token)
        throw std::logic_error("WorldMap arrival lost its invoking wait");
    const auto module="WorldMapArrival["+std::to_string(arrival->token.context)+
        ":"+std::to_string(arrival->token.sequence)+"]";
    session.game->LoadCsb(module,session.world_map_script,DecodeGbk);
    session.game_modules.insert(module);
    session.time_script_modules.insert(module);
    if(!session.game->Complete(arrival->token))
        throw std::logic_error("WorldMap invoking wait could not complete");
    const auto entry="void "+std::string(arrival->destination)+"()";
    if(!session.game->Push(module,entry,*session.game_effect))
        throw std::runtime_error("WorldMap destination missed its original CSB function: "+entry);
    session.trace<<"WorldMap destination queued="<<arrival->destination<<std::endl;
}
bool QueueChapterEarthBall(ChapterHost& session) {
    constexpr std::uint32_t earthball_item=3067;
    constexpr std::string_view module="PFNSkipScript[EarthBall]", declaration="void EarthBall()";
    if(!session.arena || !session.inventory || !session.inventory->Count(earthball_item) ||
       !session.arena->description.earthball || !session.game || !session.game_effect ||
       session.game_modules.contains(std::string(module)))return false;
    if(session.game->Depth() && session.game->State()!=ScriptState::finished)return false;
    const auto* bytes=session.game_script_bytes.Find(session.arena->description.world);
    if(!bytes)return false;
    session.game->LoadCsb(module,*bytes,DecodeGbk);
    if(!session.game->HasFunction(module,declaration)){
        session.game->UnloadModule(module);return false;
    }
    while(session.game->Depth() && session.game->State()==ScriptState::finished) {
        if(!session.monster_scripts || !session.monster_scripts->RetireFinished())session.game->PopFinished();
        session.game_reported=false;
    }
    const auto context=session.game->Push(module,declaration,*session.game_effect);
    if(!context){session.game->UnloadModule(module);return false;}
    session.game_modules.insert(std::string(module));
    session.time_script_modules.insert(std::string(module));
    if(session.sound_services)(void)session.sound_services->PlayUiSound("WA43",1u);
    session.trace<<"inventory used EarthBall item=3067 world="<<session.arena->description.world<<" context="<<*context<<std::endl;
    return true;
}
ChapterFrame AdvanceChapterHost(ChapterHost& session,float step){
    if(session.application_states)return session.application_states->Update(step);
    return AdvanceChapterScene(session,step);
}
bool TakeChapterScriptLogoRequest(ChapterHost& session){
    // giGotoLogo may be followed by a waiting fade in the same original
    // event. Do not destroy its VM or screen services before that tail runs.
    if(!session.script_logo_context || !session.game || session.game->State()==ScriptState::failed ||
       session.game->HasActiveContext(*session.script_logo_context))
        return false;
    session.script_logo_context.reset();
    return true;
}
}
