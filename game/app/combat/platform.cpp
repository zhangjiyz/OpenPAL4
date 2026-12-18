#include "platform.h"
#include "staged_services.h"
#include "scene_platform.h"
#include "combat_host_services.h"
#include "start_managers.h"
#include "sound_events.h"
#include "live_battle.h"
#include "render_hooks.h"
#include "input.h"
#include "core/combat/combat_scene_frame.h"
#include "core/combat/encounter_entry.h"
#include "core/combat/combat_stage_entry.h"
#include "core/combat/combat_actor_start_motion.h"
#include "core/characters/actor_manager_player_scene_transition.h"
#include "core/characters/actor_manager_combat_actor_motion.h"
#include "core/combat/combat_console_hint_events.h"
#include "core/combat/combat_console_message_events.h"
#include "core/base/preview_text_codec.h"
#include "core/scripting/native_script_event_router.h"
#include "core/characters/native_animation_event_queue_runtime.h"
#include "core/scene/application_states.h"
#include "core/combat/composition.h"
#include "core/combat/cold_owner.h"
#include "core/combat/game_stats.h"
#include "core/combat/stats_actors.h"
#include "core/combat/battle_session.h"
#include "core/combat/roster_retirement.h"
#include "core/combat/combat_start_input_callback_provider.h"
#include "core/combat/host_actions.h"
#include "core/combat/render_platform.h"
#include "core/combat/start_preparation.h"
#include "core/combat/system_owner.h"
#include "core/session/game_session.h"
#include "core/scene/world_frame_context.h"
#include "core/scene/world_frame_phases.h"
#include "core/scene/world_frame_runtime.h"
#include "core/combat/combat_prepare_event_owner.h"
#include "core/combat/combat_prepare_playback_services.h"
#include "core/combat/combat_manager_over_events.h"
#include "core/combat/combat_actor_start_factory.h"
#include "core/combat/combat_actor_action_events.h"
#include "core/combat/combat_attack_actions.h"
#include "core/combat/combat_actor_registry.h"
#include "core/combat/combat_skill_execution.h"
#include "core/combat/combat_player_state_events.h"
#include "core/combat/combat_actor_effect_owner.h"
#include "core/combat/combat_actor_manager_identity.h"
#include "core/effects/effect_system_registry.h"
#include "core/combat/combat_task_queue.h"
#include "core/scene/scene_renderer.h"
#include "core/saves/native_dialog_settings_snapshot.h"
#include "core/combat/combat_skill_system_owner.h"
#include "media/audio/sound.h"
#include "core/resources/original_database.h"
#include "core/combat/combat_runtime_owner.h"
#include "core/combat/combat_start_ready_owner.h"
#include "core/combat/combat_system_manager_aoe_event_owner.h"
#include "core/combat/combat_system_manager_aoe_runtime.h"
#include <stdexcept>
#include <bit>
#include <utility>
#include <cstdio>
#include <vector>

namespace pal4::sdl_game {
namespace {
class ActionHintRuntime final : public ICombatConsoleHintRuntime {
    ChapterCombatPlatformInputs& in_;IChapterCombatUiServices& hints_;
    std::uint32_t event_,record_,text_offset_;
public:
    ActionHintRuntime(ChapterCombatPlatformInputs& in,IChapterCombatUiServices& hints,std::uint32_t event,std::uint32_t record,std::uint32_t text_offset)
        :in_(in),hints_(hints),event_(event),record_(record),text_offset_(text_offset){}
    std::uint32_t ReadWord(std::uint32_t address) override {
        if(address!=event_+8u && address!=record_+text_offset_)throw std::out_of_range("Combat action hint field");
        return in_.system.Memory().ReadDword(address);
    }
    std::uint32_t UiManager() override{return 1u;}
    std::uint32_t HintWindow(std::uint32_t manager) override{if(manager!=1u)throw std::invalid_argument("Stunt hint manager");return 1u;}
    std::uint32_t CombatHintWindow2(std::uint32_t manager) override{if(manager!=1u)throw std::invalid_argument("Stunt hint manager");return hints_.EnsureHint(2u);}
    void CloseHint(std::uint32_t window) override{
        if(window!=1u)throw std::invalid_argument("Stunt hint window");
        (void)portable::ChapterCombatHostActions(in_.host,in_.application.CombatComposition().Requests()).CloseInteractionHint();
    }
    std::uint32_t EmptyText() override{return 0u;}
    std::uint32_t ShowCombatHint(std::uint32_t window,std::uint32_t text,const std::array<std::uint32_t,2>& position,
        std::uint32_t duration,std::uint32_t parent,std::uint32_t flag) override{
        if(parent || flag || text!=ReadWord(record_+text_offset_))throw std::invalid_argument("Combat action hint text or flags");
        std::string value;
        if(text){const auto length=in_.system.Memory().ReadDword(record_+text_offset_+4u);value.reserve(length);
            for(std::uint32_t i=0;i<length;++i)value.push_back(static_cast<char>(in_.system.Memory().ReadByte(text+i)));}
        hints_.ShowHint(window,PreviewTextCodec::DecodeUtf8(value),std::bit_cast<float>(position[0]),
                    std::bit_cast<float>(position[1]),std::bit_cast<float>(duration),0u);
        return 0u;
    }
    std::uint32_t DialogData(std::uint32_t) override{throw std::logic_error("Stunt hint has no actor lookup");}
    void CleanupCombatHint(std::uint32_t) override{throw std::logic_error("unexpected Stunt hint cleanup");}
    std::uint32_t ShowHint(std::uint32_t,std::uint32_t,const std::array<std::uint32_t,2>&,std::uint32_t,std::uint32_t,std::uint32_t) override{throw std::logic_error("unexpected Stunt hint variant");}
    std::uint32_t GameDbInstance() override{throw std::logic_error("Stunt hint borrows record text");}
    std::uint32_t FindGameString(std::uint32_t,std::uint32_t) override{throw std::logic_error("Stunt hint borrows record text");}
};
class ConsoleMessageHintRuntime final : public ICombatConsoleMessageRuntime {
    ChapterCombatPlatformInputs& in_;IChapterCombatUiServices& hints_;
    std::uint32_t event_,monster_;std::vector<std::uint32_t> words_;std::string format_,name_;
    static constexpr std::uint32_t database=0x1000u,string_record=0x2000u,format_token=0x3000u,property_record=0x4000u,name_token=0x5000u;
public:
    ConsoleMessageHintRuntime(ChapterCombatPlatformInputs& in,IChapterCombatUiServices& hints,
        std::uint32_t event,std::vector<std::uint32_t> words,std::uint32_t monster=0u)
        :in_(in),hints_(hints),event_(event),monster_(monster),words_(std::move(words)){}
    std::uint32_t ReadWord(std::uint32_t a) override {
        if(monster_ && a==monster_+804u)return 2u; // Original actor type for a validated monster.
        if(a>=event_ && (a-event_)%4u==0u && (a-event_)/4u<words_.size())return words_[(a-event_)/4u];
        if(a==string_record+4u)return format_.empty()?0u:format_token;
        if(a==property_record+20u)return name_.empty()?0u:name_token;
        throw std::invalid_argument("Combat loot hint field");
    }
    std::uint32_t GameDbInstance() override{return database;}
    std::uint32_t FindGameString(std::uint32_t table,std::uint32_t key) override{
        if(table!=database+52u)throw std::invalid_argument("Combat loot GameString table");
        const auto it=in_.database.game_strings.find(key);if(it==in_.database.game_strings.end())throw std::runtime_error("Combat loot GameString missing");
        format_=it->second;return string_record;
    }
    std::uint32_t FindCombatRecord(std::uint32_t db,std::uint32_t id) override{
        if(db!=database)throw std::invalid_argument("Combat loot database");
        const auto it=in_.database.properties.find(id);if(it==in_.database.properties.end())throw std::runtime_error("Combat stolen Property definition missing");
        name_=it->second.name;return property_record;
    }
    std::uint32_t EmptyText() override{return 0u;}
    std::uint32_t UiManager() override{return 1u;}
    std::uint32_t HintWindow(std::uint32_t m) override{if(m!=1u)throw std::invalid_argument("Combat loot hint manager");return hints_.EnsureHint(1u);}
    std::uint32_t CombatHintWindow2(std::uint32_t m) override{if(m!=1u)throw std::invalid_argument("Combat loot hint manager");return hints_.EnsureHint(2u);}
    void CleanupCombatHint(std::uint32_t h) override{hints_.CleanupHint(h);}
    void CloseHint(std::uint32_t h) override{
        if(h!=HintWindow(1u))throw std::invalid_argument("Combat general hint owner");
        (void)portable::ChapterCombatHostActions(in_.host,in_.application.CombatComposition().Requests()).CloseInteractionHint();
    }
    std::string FormatText(std::uint32_t token,std::span<const std::uint32_t> args) override{
        if(token!=(format_.empty()?0u:format_token) || (args.size()!=1u && args.size()!=2u) || (args.size()==2u && args[0]!=(name_.empty()?0u:name_token)))throw std::invalid_argument("Combat loot hint format");
        const auto value=std::bit_cast<std::int32_t>(args.back());
        const auto format=[&](char* out,std::size_t n){return args.size()==2u?std::snprintf(out,n,format_.c_str(),name_.c_str(),value):std::snprintf(out,n,format_.c_str(),value);};
        const auto size=format(nullptr,0u);if(size<0)throw std::runtime_error("Combat loot hint formatting failed");
        std::vector<char> buffer(static_cast<std::size_t>(size)+1u);if(format(buffer.data(),buffer.size())!=size)throw std::runtime_error("Combat loot hint formatting changed");return {buffer.data(),static_cast<std::size_t>(size)};
    }
    void ShowFormattedHint(std::uint32_t h,std::string_view text,const std::array<std::uint32_t,2>& pos,std::uint32_t duration) override{
        hints_.ShowHint(h,PreviewTextCodec::DecodeUtf8(text),std::bit_cast<float>(pos[0]),std::bit_cast<float>(pos[1]),std::bit_cast<float>(duration),0u);
    }
    std::uint32_t ShowHint(std::uint32_t h,std::uint32_t text,const std::array<std::uint32_t,2>& pos,std::uint32_t duration,std::uint32_t a,std::uint32_t b) override{
        if(text!=(format_.empty()?0u:format_token) || a || b)throw std::invalid_argument("Combat loot hint text");ShowFormattedHint(h,format_,pos,duration);return 0u;
    }
    std::uint32_t ShowCombatHint(std::uint32_t h,std::uint32_t text,const std::array<std::uint32_t,2>& pos,std::uint32_t duration,std::uint32_t a,std::uint32_t b) override{
        if(h!=CombatHintWindow2(1u) || text!=(format_.empty()?0u:format_token) || a || b)throw std::invalid_argument("Combat protection hint text");
        ShowFormattedHint(h,format_,pos,duration);return 0u;
    }
    std::uint32_t DialogData(std::uint32_t actor) override{
        if(!monster_ || actor!=monster_)throw std::invalid_argument("Combat flee hint actor identity");
        return actor;
    }
    std::uint32_t CombatSystem() override{if(!in_.system.Token())throw std::logic_error("Combat loot system unavailable");return in_.system.Token();}
    void PlaySoundEffect(std::uint32_t e,std::string_view name,std::uint32_t mode) override{
        if(e!=event_ || name!="WA06.WAV" || mode!=1u || !in_.host.sound_services)throw std::invalid_argument("Combat loot hint sound");
        (void)in_.host.sound_services->PlayEffectSample("gamedata\\PALSound\\WA06.WAV",true);
    }
    std::uint32_t CleanupFormattedText(std::string_view) override{return 0u;}
};
std::array<portable::CombatRoster::PlayerBinding,4> PlayerBindings(
    portable::ChapterHost& host,portable::CombatPlayerStateEvents& events,
    portable::CombatActorStartFactory& actors,portable::IPlayerCacheActivation& activation){
    std::array<portable::CombatRoster::PlayerBinding,4> result{};
    for(std::size_t i=0;i<result.size();++i){
        const auto& player=host.players.Slots()[i];
        // Party membership can change between battles while this platform lives.
        // Bind every slot now; resolve an inactive slot's model when it joins.
        result[i]={player.inventory_enabled?player.combat_source.Role().texts[2]:std::string{},
                   &events.Receiver(static_cast<std::uint32_t>(i),actors),&activation};
    }
    return result;
}
class ConsoleActivityBinding final : public IAnimationEventQueueActivityRuntime {
public:
    void Bind(IAnimationEventQueueActivityRuntime& owner){if(owner_)throw std::logic_error("Combat console activity already bound");owner_=&owner;}
    void Unbind(IAnimationEventQueueActivityRuntime& owner){if(owner_!=&owner)throw std::logic_error("Combat console activity owner mismatch");owner_=nullptr;}
    bool Bound() const noexcept{return owner_!=nullptr;}
    void DeleteAnimation(std::uint32_t id) override{Owner().DeleteAnimation(id);}
    void AdvanceAnimation(std::uint32_t id,float dt) override{Owner().AdvanceAnimation(id,dt);}
    void CallAnimationEvent(std::uint32_t id,std::uint32_t argument) override{Owner().CallAnimationEvent(id,argument);}
    std::uint32_t AnimationFinished(std::uint32_t id) override{return Owner().AnimationFinished(id);}
private:
    IAnimationEventQueueActivityRuntime& Owner(){if(!owner_)throw std::logic_error("Combat console activity is not bound");return *owner_;}
    IAnimationEventQueueActivityRuntime* owner_{};
};
class ActorStartHost final : public portable::ICombatActorStartHost {
public:
    explicit ActorStartHost(portable::EffectPlayback& effects):effects_(effects) {}
    void Bind(portable::CombatActorEffectOwner& owner) {
        if(owner_)throw std::logic_error("Combat actor effect owner already bound");
        owner_=&owner;
    }
    void Unbind() noexcept { owner_=nullptr; }
    void ValidateReady() override {
        if(!owner_ || !effects_.GroupToken())throw std::logic_error("Combat actor effect group is not bound");
    }
    IActorManagerEffectSetupRuntime& Effects(std::uint32_t actor,std::uint32_t image) override {
        ValidateReady();return owner_->Setup(actor,image);
    }
    portable::CombatActorEffectOwner* SkillEffects() noexcept override {return owner_;}
private:
    portable::EffectPlayback& effects_;
    portable::CombatActorEffectOwner* owner_{};
};

class PrepareBinding final : public portable::ICombatPreparePayloadOwner {
public:
    explicit PrepareBinding(NativeScriptEventRouter& router):router_(router) {}
    void Bind(portable::CombatPrepareEventOwner& owner) {
        if (owner_ || &owner.Router()!=&router_ || !owner.Subscription())
            throw std::logic_error("invalid Combat prepare binding");
        owner_=&owner;
    }
    void Unbind() noexcept { owner_=nullptr; }
    NativeScriptEventRouter& Router() noexcept override { return router_; }
    std::uint32_t Subscription() const noexcept override { return owner_?owner_->Subscription():0; }
    std::uint32_t Publish(std::int32_t value) override {
        if (!owner_) throw std::logic_error("Combat prepare owner is not bound");
        return owner_->Publish(value);
    }
    void Release(std::uint32_t token) override {
        if (!owner_) throw std::logic_error("Combat prepare owner is not bound");
        owner_->Release(token);
    }
private:
    NativeScriptEventRouter& router_;
    portable::CombatPrepareEventOwner* owner_{};
};

class InputBinding final : public portable::ICombatStartInputCallback {
public:
    void Bind(portable::ICombatStartInputCallback& owner) {
        if (owner_) throw std::logic_error("Combat input is already bound");
        owner_=&owner;
    }
    void Unbind() noexcept { owner_=nullptr; }
    bool Available() const noexcept override { return owner_ && owner_->Available(); }
    bool Installed() const noexcept override { return owner_ && owner_->Installed(); }
    void Install() override {
        if (!owner_) throw std::logic_error("Combat input owner is not bound");
        owner_->Install();
    }
private:
    portable::ICombatStartInputCallback* owner_{};
};

// The shared outer frame dispatch first renders the Scene arena when Combat is
// waiting or inactive. That draw and Combat's UI must share one device frame.
class PhaseFrame final : public ICombatSceneFrameRuntime,
                         public portable::ICombatSceneFrameBinding,
                         public ICombatSystemFrameRenderer {
public:
    explicit PhaseFrame(ChapterCombatPlatformInputs& in)
        : in_(in), world_(in.host,in.arena_token,in.camera_token,matrix_),
          context_(in.arena_token,world_),
          frame_(in.system.Token(),in.system.Frame(),context_,context_) {}
    void BindFrame(std::uint32_t token) override {
        frame_.BindFrame(token);
        scene_frame_=in_.system.Frame().inactive || in_.system.Frame().phase==0;
        if (!scene_frame_) return;
        try {
            auto& host=in_.host;
            const auto request=in_.application.ActiveRenderRequest();
            if (!host.game_camera || !host.scene_renderer || !host.prepare_scene_target ||
                request.width<=0 || request.height<=0 || host.width<=0 || host.height<=0)
                throw std::logic_error("Combat waiting frame requires the live Scene camera and renderer");
            matrix_=request.view_projection;
            context_.Begin(token,in_.camera_token,*host.game_camera);
            context_bound_=true;
            host.monster_draws=host.monster_triangles=0;host.monster_render_result={};
            host.object_draws=host.object_triangles=0;host.shadow_frame={};
            host.prepare_scene_target(request.width,request.height);
            portable::ChapterWorldFramePhases phases(host,matrix_,in_.camera_token);
            phases.PrepareActors();
            // This is the chapter scene while combat is waiting, not the battle
            // arena. Match the chapter projection in request.view_projection.
            host.scene_renderer->BeginFrame(host.game_camera->RenderPose(
                static_cast<float>(host.width)/host.height,0,
                portable::GameCameraFit::preserve_vertical_widescreen),host.render_scene_seconds);
            frame_active_=true;
        } catch (...) { ClearFrame(); throw; }
    }
    void ClearFrame() noexcept override {
        if (frame_active_) { try { in_.host.scene_renderer->EndFrame(); } catch (...) {} frame_active_=false; }
        if (context_bound_) { try { context_.End(); } catch (...) {} context_bound_=false; }
        frame_.ClearFrame();scene_frame_=false;
    }
    std::uint32_t ReadWord(std::uint32_t address) override { return frame_.ReadWord(address); }
    std::uint32_t CombatSystem() override { return frame_.CombatSystem(); }
    bool IsCombatSystemInactive(std::uint32_t system) override { return frame_.IsCombatSystemInactive(system); }
    std::uint32_t ArenaManager() override { return frame_.ArenaManager(); }
    void ProcessArenaFrame(std::uint32_t manager,std::uint32_t value) override { frame_.ProcessArenaFrame(manager,value); }
    void Render(std::uint32_t token) override {
        if (!scene_frame_) {
            auto& renderer=in_.render.FrameRenderer();
            renderer.SetReadback(in_.application.ActiveRenderRequest().readback);
            try {
                renderer.Render(token);
                std::string error;
                if (!in_.host.scene_renderer->Backend().device().present(error))
                    throw std::runtime_error("Combat frame presentation failed: " + error);
            }
            catch (...) { renderer.SetReadback({});throw; }
            renderer.SetReadback({});return;
        }
        if (!frame_active_) throw std::logic_error("Combat waiting frame is not active");
        in_.render.SceneRenderer().Render(token);
        const auto request=in_.application.ActiveRenderRequest();
        if (request.readback) request.readback(in_.host.scene_renderer->Backend().device());
        in_.host.scene_renderer->EndFrame();frame_active_=false;
    }
private:
    ChapterCombatPlatformInputs& in_;
    portable::Matrix matrix_{};
    portable::ChapterWorldFrameRuntime world_;
    portable::ChapterWorldFrameContext context_;
    portable::CombatSceneFrameRuntime frame_;
    bool scene_frame_{},context_bound_{},frame_active_{};
};
}

struct ChapterCombatPlatform::Impl {
    ChapterCombatPlatformInputs in;
    ChapterCombatPlatform& owner;
    ActorStartHost actor_host;
    portable::CombatActorStartFactory actor_start;
    PrepareBinding prepare_binding;
    InputBinding input_binding;
    ConsoleActivityBinding console_activity;
    ChapterCombatConsoleQueue console_queue;
    ChapterCombatStartConsoleServices console;
    ChapterCombatHostStartServices host_services;
    portable::ChapterCombatStartTaskBinding task_binding;
    portable::ChapterCombatStartServices services;
    portable::CombatStartReadyOwner ready;
    portable::CombatStartOwner start;
    portable::CombatActorEffectOwner actor_effects;
    std::unique_ptr<portable::ICombatStartInputCallback> input;
    std::unique_ptr<portable::CombatTaskQueue> tasks;
    std::unique_ptr<IChapterCombatStagedServices> staged;
    std::function<void(ChapterCombatLiveBattle&)> staged_consumers;
    std::function<void()> rollback_consumers;
    std::function<void()> cleanup_game_object;
    portable::CombatSystemManagerAoERuntime aoe;
    portable::CombatSystemManagerAoEEventOwner aoe_events;
    portable::CombatPrepareEventOwner prepare;
    // ActorManager 0x53d3a0 owns the victory shot, not the results UI.
    portable::CombatManagerOverEvents over;
    ChapterCombatSoundEvents sound_events;
    PhaseFrame frame;
    bool bound{},closed{};

    explicit Impl(ChapterCombatPlatformInputs dependencies,ChapterCombatPlatform& platform)
        : in(std::move(dependencies)),owner(platform), actor_host(in.combat_effects),
          actor_start(in.skill_system,in.random,in.host.players,actor_host),prepare_binding(in.router),
          console_queue(in.system,in.cold,console_activity),
          console(in.system,in.cold,console_queue,in.camera,in.router),
          host_services(in.application,in.system,console,in.system_ui,in.managers),
          services(in.system,in.cold,task_binding,in.timed_events,in.stats,host_services),
          ready(services,in.system.Frame(),in.router,input_binding,prepare_binding,in.listener),
          start(in.application.CombatComposition().Requests(),ready,in.original,in.host.players,
                in.inventory,PlayerBindings(in.host,in.player_events,actor_start,in.player_activation),
                [this](const portable::Actor& actor){return in.render.SceneRenderer().CreateActorRenderConsumers(actor);},
                in.model_lifecycle,in.render.SceneRenderer(),in.render.SceneRenderer(),
                in.router,in.scheduling,actor_start,&in.system),
          actor_effects(start.Registry(),in.combat_effects,in.router,in.system.Memory()),
          input(in.create_input?in.create_input(start):nullptr),
          aoe(start.Registry(),start.ManagerEvents(),in.formulas,in.random,
              [this](std::uint32_t token){return prepare.ResolveStartType(token);}),
          aoe_events(start.ManagerEvents().Address(),in.router,aoe),
          prepare(in.system.Token(),in.actor_manager_token,in.router_token,in.system.Frame(),
                  in.router,aoe_events.StartSubscription(),in.prepare_services),
          over(in.system,in.effect_manager,in.prepare_services,in.router),
          sound_events(in.host,in.system,in.router),frame(in) {
        if(in.host.application_states.get()!=&in.application || in.host.game_data.empty())
            throw std::logic_error("Combat platform requires the live Chapter application and game data");
        if(in.host.validate_combat_services || in.host.validate_combat_cleanup ||
           in.application.CombatConfigurationOwnerBound() || in.application.CombatComposition().IsRuntimeBound())
            throw std::logic_error("Combat platform application or readiness verifier already bound");
        if(in.scene.IsBound() || !in.scene.UsesFrameManager(in.ui_frame) || !in.scene.UsesSystemUi(in.system_ui))
            throw std::logic_error("Combat platform scene, UI or frame manager identity mismatch");
        if(!input || !input->Available() || !in.listener.Available() || !aoe_events.Bound())
            throw std::logic_error("Combat platform input, audio listener or AoE listener unavailable");
        if(!in.cold.UsesSkillSystem(in.skill_system) || &in.skill_system.Random()!=&in.random)
            throw std::logic_error("Combat platform skill system or random owner mismatch");
        if(!in.render.UsesEffects(in.combat_effects) || !in.prepare_services.UsesEffects(in.combat_effects) ||
           in.host.effect_playback.get()==&in.combat_effects)
            throw std::logic_error("Combat platform effect playback owner mismatch");
        if(!in.host.player_equipment || &in.host.player_equipment->Stock()!=&in.inventory)
            throw std::logic_error("Combat platform player equipment owner mismatch");
        if(in.system.ReadWord(in.system.Token()+424u)!=in.actor_manager_token || in.effect_manager.Token()!=in.actor_manager_token)
            throw std::logic_error("Combat platform actor manager publication mismatch");
        if(!in.host.effect_system_registry || !in.host.effect_system_registry->Available())
            throw std::logic_error("Combat platform process effect registry unavailable");
        if(!in.ui || !in.ui->Uses(in.system_ui,in.ui_frame))
            throw std::logic_error("Combat platform requires the live UI services owner");
        auto* start_managers=dynamic_cast<ChapterCombatStartManagers*>(&in.managers);
        if(!start_managers)throw std::logic_error("Combat platform requires the live Start manager owner");
        bool manager_bound=false,render_bound=false,effects_bound=false,completion_bound=false,configuration_bound=false,ui_bound=false,console_bound=false,hints_bound=false,writeback_bound=false,tasks_bound=false,start_managers_bound=false,hands_bound=false,verifiers_bound=false,pre_actor_bound=false;
        try {
            start.BindHandModels(in.hand_models);hands_bound=true;
            tasks=std::make_unique<portable::CombatTaskQueue>(start.Registry(),in.skill_system);
            task_binding.Bind(*tasks);tasks_bound=true;
            if(!in.create_staged)throw std::logic_error("Combat staged services factory is unavailable");
            staged=in.create_staged({in,start,actor_start,actor_effects,*tasks,owner});
            if(!staged)throw std::logic_error("Combat staged services factory returned no owner");
            // Actor creation can fail after monsters (or earlier players) have
            // joined the stage. Retire the whole partial roster before Start
            // releases its world lease; closing only visuals leaves borrowers.
            start.BindPreActorUi([this]{staged->CreateVisuals();},[this]{RollbackStagedRoster();});pre_actor_bound=true;
            ready.BindStagedRoster([this]{
                staged->CreateBattle();
                if(!staged_consumers)throw std::logic_error("Combat staged consumers are not bound");
                auto* battle=staged->Battle();if(!battle)throw std::logic_error("Combat staged provider returned no live battle");
                battle->BindPrepare([this](std::uint32_t token){PrepareEncounter(token);});
                staged_consumers(*battle);
            },[this]{RollbackStagedRoster();});
            start_managers->BindStart(start,*tasks);start_managers_bound=true;
            in.application.BindCombatConfigurationOwner(in.system);
            configuration_bound=true;
            if(!in.prepare_services.Available())throw std::logic_error("Combat prepare settings are not bound to the application configuration");
            prepare.BindManagerStorage(in.system.Memory());
            actor_host.Bind(actor_effects);
            services.BindManager(start.ManagerEvents());manager_bound=true;
            ready.BindStartOwner(start);
            in.render.BindStart(start);render_bound=true;
            in.render.BindActorEffects(actor_effects);effects_bound=true;
            input_binding.Bind(*input);
            prepare_binding.Bind(prepare);
            in.prepare_services.BindCompletion(prepare);completion_bound=true;
            in.ui->BindInput();ui_bound=true;
            in.ui->BindConsole(console);console_bound=true;
            in.ui->BindHints();hints_bound=true;
            in.ui->BindPlayerWriteback(start,in.host.players,*in.host.player_equipment,in.skill_system);writeback_bound=true;
            in.host.validate_combat_services=[this]{ValidateServices();};
            try{in.host.validate_combat_cleanup=[this]{ValidateCleanup();};}
            catch(...){in.host.validate_combat_services={};throw;}
            verifiers_bound=true;
            in.application.BindCombatRuntime(in.system.Token(),in.host.game_data,in.cold,start,
                in.scene,frame,frame,in.render.SceneUpdate(),&start);
            in.scene.BindCombat(in.application.CombatComposition().Combat());
            bound=true;
        } catch (...) {
            if(verifiers_bound){in.host.validate_combat_services={};in.host.validate_combat_cleanup={};}
            if(pre_actor_bound)start.UnbindPreActorUi();
            ready.UnbindStagedRoster();
            if(hands_bound)start.UnbindHandModels(in.hand_models);
            if(writeback_bound)in.ui->UnbindPlayerWriteback();
            if(hints_bound)in.ui->UnbindHints();
            if(console_bound)in.ui->UnbindConsole();
            if(configuration_bound && !in.application.IsShutdown() && in.application.CombatConfigurationOwnerBound())
                in.application.UnbindCombatConfigurationOwner(in.system);
            if(completion_bound)in.prepare_services.UnbindCompletion();
            if(ui_bound)in.ui->UnbindInput();
            input_binding.Unbind();
            prepare_binding.Unbind();
            if(effects_bound)in.render.UnbindActorEffects(actor_effects);
            if(render_bound)in.render.UnbindStart(start);
            if(manager_bound)services.UnbindManager(start.ManagerEvents());
            actor_host.Unbind();
            if(start_managers_bound)start_managers->UnbindStart(start);
            staged.reset();
            if(tasks_bound)task_binding.Unbind(*tasks);
            tasks.reset();
            throw;
        }
    }
    void ValidateServices() {
        if(closed || !tasks || !input || !input->Available() || !in.listener.Available() ||
           !in.prepare_services.Available() || !aoe_events.Bound() || !prepare_binding.Subscription() ||
           !in.host.effect_system_registry || !in.host.effect_system_registry->Available() ||
           in.system.ReadWord(in.system.Token()+424u)!=in.effect_manager.Token() ||
           !in.host.player_equipment || &in.host.player_equipment->Stock()!=&in.inventory ||
           !in.scene.UsesFrameManager(in.ui_frame) || !in.scene.UsesSystemUi(in.system_ui))
            throw std::logic_error("Combat platform live services are unavailable or changed");
        actor_host.ValidateReady();
    }
    void PrepareEncounter(std::uint32_t token){
        auto* stage=start.StageEntry();
        if(!stage)throw std::logic_error("Combat prepare requires the active stage");
        const auto type=prepare.ResolveStartType(token);
        const auto groups=std::bit_cast<std::int32_t>(in.system.ReadWord(in.system.Token()+440u));
        auto& motion=actor_start.Motion();
        portable::PrepareEncounter(*stage,type,groups,[&](std::uint32_t actor){
            const auto image=motion.ActorImage(actor);
            if(type==1)(void)ActorManagerCombatActorMotion::StartAnimation(image,motion.MonsterRuntime());
            else (void)ActorManagerPlayerSceneTransition::Begin(image,motion.PlayerRuntime());
        },[&](std::int32_t count){
            const auto text=in.database.game_strings.find(0x100u);
            if(text==in.database.game_strings.end())return;
            const auto notice=portable::EncounterNotice(text->second,count);
            in.ui->ShowHint(in.ui->EnsureHint(1u),PreviewTextCodec::DecodeUtf8(notice),0.5f,0.2f,4.f,0u);
        });
    }
    void RollbackStagedRoster() {
        if(input && input->Installed()) {
            auto* actual=dynamic_cast<ChapterCombatInput*>(input.get());
            if(!actual)throw std::logic_error("Combat rollback requires the actual input owner");
            actual->Provider().Close();
        }
        if(rollback_consumers)rollback_consumers();
        if(staged)staged->CloseGameplayUi();
        if(staged && staged->Battle())staged->CloseBattle();
        else if(staged)staged->CloseVisuals();
        if(cleanup_game_object)cleanup_game_object();
        if(staged && staged->Battle()){
            staged->RetireBattle();
        } else if(start.StageEntry()) {
            portable::ChapterCombatRosterRetirement retirement(start,actor_start,actor_effects);
            retirement.Run();
        }
        if(staged)staged->CloseVisuals();
        in.ui->ClosePages();
    }
    void ValidateCleanup() {
        std::string remaining;
        const auto add=[&](bool condition,const char* name){if(condition){if(!remaining.empty())remaining+=", ";remaining+=name;}};
        add(staged && staged->Battle(),"battle");add(staged && staged->HasVisuals(),"actor visuals");add(staged && staged->HasGameplayUi(),"gameplay UI");
        add(start.StageEntry()!=nullptr,"stage");add(start.WorldScene()!=nullptr,"world scene");
        add(start.Registry().Size()!=0,"actor registry");add(!tasks || !tasks->ReadyForRetirement(),"tasks");
        add(input && input->Installed(),"input");add(console_activity.Bound(),"console activity");
        add(!console_queue.ReadyForActivityRebind(),"console queue");
        add(in.host.effect_system_registry->Contains(in.system.Memory(),in.effect_manager.Token()),"effect registry");
        add(in.combat_effects.ActiveCount()!=0,"active effects");add(in.combat_effects.PendingCount()!=0,"pending effects");
        add(in.combat_effects.CachedCount()!=0,"cached effects");
        const auto pages=in.ui->PageVisibility();
        add(pages[0],"main UI");add(pages[1],"action UI");
        add(pages[2],"role UI");add(pages[3],"ending UI");
        if(!remaining.empty())throw std::logic_error("Combat platform fault cleanup retains: "+remaining);
    }
    void Close() {
        if (closed) return;
        if (!in.application.IsShutdown())
            throw std::logic_error("Combat application must shut down before its platform");
        if(staged && staged->Battle())throw std::logic_error("Combat live battle must retire before its platform");
        if(!tasks || !tasks->ReadyForRetirement())
            throw std::logic_error("Combat task domains and owned tasks must retire before the platform");
        if(console_activity.Bound() || !console_queue.ReadyForActivityRebind())
            throw std::logic_error("Combat console activity and queued animations must retire before the platform");
        actor_effects.RetireAll();
        if (bound) in.scene.UnbindCombat(in.application.CombatComposition().Combat());
        in.ui->UnbindPlayerWriteback();in.ui->UnbindHints();
        in.ui->UnbindConsole();
        in.ui->UnbindInput();
        in.prepare_services.UnbindCompletion();prepare_binding.Unbind();
        input_binding.Unbind();
        in.render.UnbindActorEffects(actor_effects);actor_host.Unbind();
        in.render.UnbindStart(start);services.UnbindManager(start.ManagerEvents());
        dynamic_cast<ChapterCombatStartManagers&>(in.managers).UnbindStart(start);
        in.host.validate_combat_services={};in.host.validate_combat_cleanup={};
        ready.UnbindStagedRoster();
        start.UnbindPreActorUi();
        start.UnbindHandModels(in.hand_models);
        staged.reset();task_binding.Unbind(*tasks);tasks.reset();
        over.Close();prepare.Close();aoe_events.Close();closed=true;
    }
    ~Impl() { if (!closed && bound) std::terminate(); }
};
ChapterCombatPlatform::ChapterCombatPlatform(ChapterCombatPlatformInputs inputs)
    : impl_(std::make_unique<Impl>(std::move(inputs),*this)) {}
ChapterCombatPlatform::~ChapterCombatPlatform() = default;
portable::CombatStartOwner& ChapterCombatPlatform::Start() noexcept { return impl_->start; }
portable::CombatActorStartFactory& ChapterCombatPlatform::ActorStart() noexcept { return impl_->actor_start; }
portable::CombatActorEffectOwner& ChapterCombatPlatform::ActorEffects() noexcept { return impl_->actor_effects; }
portable::CombatTaskQueue& ChapterCombatPlatform::Tasks() noexcept { return *impl_->tasks; }
ChapterCombatConsoleQueue& ChapterCombatPlatform::ConsoleAnimations() noexcept { return impl_->console_queue; }
void ChapterCombatPlatform::BindConsoleActivity(IAnimationEventQueueActivityRuntime& activity){
    if(!impl_->console_queue.ReadyForActivityRebind())throw std::logic_error("Combat console queue must be idle and empty before binding");
    impl_->console_activity.Bind(activity);
}
void ChapterCombatPlatform::UnbindConsoleActivity(IAnimationEventQueueActivityRuntime& activity){
    if(!impl_->console_queue.ReadyForActivityRebind())throw std::logic_error("Combat console queue must be idle and empty before unbinding");
    impl_->console_activity.Unbind(activity);
}
::ChapterUiFrameManager& ChapterCombatPlatform::UiFrame() {
    auto* frame=impl_->in.ui->LegacyFrameManager();
    if(!frame)throw std::logic_error("legacy Combat UI frame manager is unavailable");
    return *frame;
}
::ChapterCombatHints& ChapterCombatPlatform::Hints() {
    auto* hints=impl_->in.ui->Hints();
    if(!hints)throw std::logic_error("legacy Combat hint presentation is unavailable");
    return *hints;
}
portable::ChapterCombatTimedEvents& ChapterCombatPlatform::TimedEvents() noexcept { return impl_->in.timed_events; }
ChapterCombatLiveBattle* ChapterCombatPlatform::LiveBattle() noexcept{return impl_->staged?impl_->staged->Battle():nullptr;}
void ChapterCombatPlatform::DispatchConsoleVisual(std::uint32_t callback,std::uint32_t payload){
    auto& p=*impl_;
    if(callback==0x540100u){
        auto* live=p.staged?p.staged->Battle():nullptr;
        if(!live || !live->Battle().Attacks().OwnsProtectionPayload(payload))
            throw std::logic_error("Combat protection hint requires a live protection event");
        ConsoleMessageHintRuntime runtime(p.in,*p.in.ui,payload,{});
        (void)CombatConsoleHintEvents::ShowDefault(payload,runtime);
        return;
    }
    if(callback==0x5409a0u || callback==0x540b40u || callback==0x540d20u){
        if(!p.staged || !p.staged->Battle())throw std::logic_error("Combat loot hint requires a live battle");
        auto words=p.actor_start.Skills().ReadEventPayload(payload);
        if(words.size()!=(callback==0x5409a0u?2u:1u))throw std::invalid_argument("Combat loot event payload shape");
        ConsoleMessageHintRuntime runtime(p.in,*p.in.ui,payload,std::move(words));
        if(callback==0x5409a0u)(void)CombatConsoleMessageEvents::ShowCombatRecord(payload,runtime);
        else if(callback==0x540b40u)(void)CombatConsoleMessageEvents::ShowSignedValue(payload,runtime);
        else (void)CombatConsoleHintEvents::ShowKey10c(payload,runtime);
        return;
    }
    if(callback==0x540170u || callback==0x5401f0u){
        auto* live=p.staged?p.staged->Battle():nullptr;
        if(!live || !live->Battle().ActorEvents().OwnsCurrentPayload(payload))
            throw std::logic_error("Combat Flee hint requires a live actor event");
        const auto actor=live->Battle().ActorEvents().Actor(payload);
        // Original 540170/5401f0 return before hint lookup for Players.
        if(p.start.Registry().Kind(actor)==portable::CombatActorKind::player)return;
        ConsoleMessageHintRuntime runtime(p.in,*p.in.ui,payload,{},actor);
        if(callback==0x540170u)(void)CombatConsoleHintEvents::ShowFleeingMonsterHint(actor,runtime);
        else (void)CombatConsoleHintEvents::ShowFleeFailedMonsterHint(actor,runtime);
        return;
    }
    if(callback==0x540360u || callback==0x5403d0u || callback==0x540440u){
        auto* battle=p.staged?p.staged->Battle():nullptr;
        if(!battle || !battle->Battle().Stats().OwnsCurrentPayload(payload))
            throw std::logic_error("Combat action hint requires a live typed event");
        const auto record=p.in.system.Memory().ReadDword(payload+8u);
        const bool owned=callback==0x540360u?battle->OwnsMagicRecord(record):callback==0x5403d0u?battle->OwnsPropertyRecord(record):battle->OwnsStuntRecord(record);
        if(!owned)throw std::logic_error("Combat action hint record is not owned by a live task");
        const auto offset=callback==0x540360u?16u:callback==0x5403d0u?20u:12u;
        ActionHintRuntime runtime(p.in,*p.in.ui,payload,record,offset);
        if(callback==0x540360u)(void)CombatConsoleHintEvents::ShowEventTextAt16(payload,runtime);
        else if(callback==0x5403d0u)(void)CombatConsoleHintEvents::ShowEventTextAt20(payload,runtime);
        else (void)CombatConsoleHintEvents::ShowEventTextAt12(payload,runtime);
        return;
    }
    if(!p.staged || !p.staged->HasVisuals() || !p.in.host.scene_renderer || p.in.host.width<=0 || p.in.host.height<=0)
        throw std::logic_error("Combat console visual owner is not ready");
    auto active=p.in.camera.Activate();std::string error;
    auto& device=p.in.host.scene_renderer->Backend().device();
    // Stat events arrive between frames. Project against the last visible
    // shot instead of replacing the scripted battle shot with CombatCamera.
    const auto shot=p.in.render.SceneRenderer().OverlayCamera();
    if(!device.setCamera(shot?*shot:p.in.camera.RenderPose(static_cast<float>(p.in.host.width)/p.in.host.height),error))
        throw std::runtime_error("Combat console camera setup: "+error);
    if(callback==0x540270u){
        p.staged->ShowImmunity(p.actor_start.Skills().EventPayloadActor(payload));
        return;
    }
    p.staged->DispatchConsole(callback,payload);
}
portable::CombatSceneRender& ChapterCombatPlatform::SceneRenderer() noexcept{return impl_->in.render.SceneRenderer();}
void ChapterCombatPlatform::SetElapsed(float elapsed){impl_->in.render_hooks.SetElapsed(elapsed);}
void ChapterCombatPlatform::BindStagedConsumers(std::function<void(ChapterCombatLiveBattle&)> staged,std::function<void()> rollback,std::function<void()> cleanup){
    if(impl_->staged_consumers || !staged || !rollback || !cleanup)throw std::logic_error("invalid Combat staged consumers");
    impl_->staged_consumers=std::move(staged);impl_->rollback_consumers=std::move(rollback);impl_->cleanup_game_object=std::move(cleanup);
}
void ChapterCombatPlatform::UnbindStagedConsumers(){
    if(impl_->staged && impl_->staged->Battle())throw std::logic_error("Combat staged consumers still borrow battle");
    impl_->staged_consumers={};impl_->rollback_consumers={};impl_->cleanup_game_object={};
}
void ChapterCombatPlatform::RetireGameplayUi(){
    if(!impl_->staged || !impl_->staged->HasGameplayUi())throw std::logic_error("Combat gameplay UI is absent");
    impl_->staged->CloseGameplayUi();
}
void ChapterCombatPlatform::RetireBattle(){
    if(!impl_->staged || !impl_->staged->Battle())throw std::logic_error("Combat live battle is absent");
    if(impl_->staged->HasGameplayUi())throw std::logic_error("Combat gameplay UI must retire before battle");
    impl_->staged->CloseBattle();impl_->staged->ReleaseBattle();impl_->staged->CloseVisuals();
}
void ChapterCombatPlatform::CleanupInterruptedBattle(){impl_->RollbackStagedRoster();}
void ChapterCombatPlatform::Close() { impl_->Close(); }
}
