#include "core/combat/combat_start_owner.h"
#include "core/combat/roster_retirement.h"
#include "core/characters/actor_manager_effect_cleanup.h"
#include "core/combat/combat_start_ready_owner.h"
#include "core/combat/system_owner.h"
#include "core/combat/combat_system_manager_aoe_runtime.h"
#include "core/combat/combat_system_manager_aoe_event_owner.h"
#include "core/base/random_number_generator.h"
#include "core/combat/combat_scene_render.h"
#include "core/characters/actor_renderer.h"
#include "core/combat/combat_player_model_cache.h"
#include "core/combat/runtime.h"
#include "core/combat/combat_player_equipment.h"
#include "core/characters/original_player_data.h"
#include "render/librw/librw_backend.h"

#include <tinyxml.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <exception>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>
#include <charconv>
#include <optional>
#ifdef PAL4_COMBAT_UI_STAGE_HOST
#include "native_host_fixture.h"
#endif
#ifdef PAL4_COMBAT_PHYSICAL_TEST
#include "core/combat/combat_actor_start_factory.h"
#include "core/combat/combat_actor_start_motion.h"
#include "core/combat/combat_skill_system_owner.h"
#include "core/combat/combat_actor_effect_owner.h"
#include "core/combat/combat_actor_manager_identity.h"
#include "render/librw/librw_device.h"
#include "render/librw/librw_combat_screen_catalog.h"
#include "core/combat/combat_player_source_preparation.h"
#include "core/effects/effect_document.h"
#include "core/effects/effect_playback.h"
#include "media/audio/effect_audio.h"
#include "core/effects/effect_range_random.h"
#include "core/session/gameplay_crt_random.h"
#include "core/resources/game_path.h"
#include "core/resources/package.h"
#include "media/audio/sound.h"
#include "combat_actor_start_factory_test_support.h"
#include <fstream>
#endif
#ifdef PAL4_COMBAT_END_HOST_TEST
#include "combat_end_original_graphics.h"
#include "combat_start_original_input.h"
#include "combat_start_original_prepare.h"
#include "core/combat/combat_player_state_events.h"
#include "media/audio/openal_sound_3d.h"
#include "media/audio/openal_combat_listener.h"
#include "core/combat/combat_formula_catalog.h"
#include "core/saves/game_save_snapshot.h"
#include "core/characters/player_manager_equipment_restore.h"
#include "core/inventory/inventory.h"
#include "core/session/system_ui.h"
#include "core/combat/combat_camera_provider.h"
#include "core/effects/render_backend.h"
#include "render/librw/librw_effect_camera_object_host.h"
#include "core/combat/combat_system_render.h"
#include "ui/cegui/cegui_system_initializer.h"
#include "render/librw/librw_combat_matfx.h"
#include "core/combat/cold_owner.h"
#include "core/combat/game_stats.h"
#include "core/combat/stats_actors.h"
#include "core/combat/portable_combat_actor_state_queries.h"
#include "core/combat/combat_monster_state_events.h"
#include "../../app/combat/actor_visual_events.h"
#endif
#ifdef PAL4_COMBAT_UI_STAGE_TEST
#include "core/characters/actor_facet_event_record.h"
#include "chapter_ui_session.h"
#include "chapter_combat_ui.h"
#include "core/effects/dialog_manager_lifecycle.h"
#include "core/session/game_session.h"
#include "core/combat/combat_skill_execution.h"
#include "core/combat/combat_property_chain.h"
#include "core/scripting/tutorial.h"
#include "core/combat/combat_joint_event_owner.h"
#include "core/combat/combat_actor_start_motion.h"
#include "core/combat/combat_actor_turn_services.h"
#include "core/combat/combat_death_state_reset.h"
#include "combat_player_ready.h"
#include "../../app/combat/main_input.h"
#include "combat_joint_result.h"
#include "chapter_combat_target_visuals.h"
#include "chapter_combat_hints.h"
#include "chapter_combat_role_state.h"
#include "chapter_combat_ending_window.h"
#include "../../app/combat/ending_tasks.h"
#include "core/combat/combat_task_queue.h"
#include "media/audio/sound.h"
#include "core/combat/timed_events.h"
#include "core/combat/combat_player_state_events.h"
#include "core/combat/report.h"
#include "core/combat/growth.h"
#include "core/combat/game_stats.h"
#include "core/combat/native_skill_numeric.h"
#include "core/combat/combat_actor_action_events.h"
#include "core/combat/portable_combat_actor_state_queries.h"
#include "core/combat/combat_attack_actions.h"
#include "core/combat/combat_formula_catalog.h"
#include "core/combat/combat_command_selection.h"
#include "core/combat/combat_target_command_owner.h"
#include "core/combat/combat_actor_event_dispatcher.h"
#include "combat_action_ui_fixture.h"
#include "combat_turn_progress_fixture.h"
#include "CEGUI.h"
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#endif

using namespace pal4::portable;
#ifdef PAL4_COMBAT_UI_STAGE_TEST
void CheckChapterCombatExternalVisualsContract(ChapterHost&,ChapterUiSession&,
    ChapterCombatEndingTasks&,ChapterCombatEndingWindow&,ChapterCombatSystemOwner&);
void CheckChapterCombatEndingTasksContract(ChapterCombatEndingWindow&,CombatStartOwner&,ChapterCombatSystemOwner&,
    SoundServices&,CombatTaskQueue&,std::span<const UpgradeRecord>,std::uint32_t);
namespace pal4::portable {
void TestOriginalPlayerWriteback(CombatRoster&,PlayerRoster&,std::span<const EquipmentInstance>);
void TestOriginalScenePlayerScalar(CombatSkillSystemOwner&,PlayerRoster&,std::uint32_t);
void CheckChapterCombatGrowthContract(ChapterCombatGrowth&,CombatStartOwner&,std::uint32_t,
    const OriginalDatabaseCatalogs&,std::span<const UpgradeRecord>);
void TestOriginalScenePlayerSkillCollection(CombatSkillSystemOwner&,PlayerRoster&,std::uint32_t);
void TestOriginalScenePlayerPassiveSkills(const OriginalCombatData&,CombatSkillSystemOwner&);
void TestOriginalPassivePlayerWriteback(CombatRoster&,PlayerRoster&,PlayerEquipment&,
    const OriginalCombatData&,CombatSkillSystemOwner&);
}
#endif
#ifdef PAL4_COMBAT_PHYSICAL_TEST
namespace pal4::portable {
void VerifyActorEffectOwnerOriginal(CombatActorEffectOwner&,CombatActorRegistry&,EffectPlayback&,
    pal4::NativeScriptEventRouter&,ObjectMemory&,std::uint32_t,std::uint32_t);
void TestPhysicalFromOriginalStart(CombatStartOwner&,ChapterCombatSystemOwner&,
    CombatActorStartFactory&,CombatSkillSystemOwner&,pal4::RandomNumberGenerator&,
    pal4::NativeScriptEventRouter&,const OriginalCombatData&,const std::filesystem::path&,
    EffectPlayback&,SoundServices&,CombatActorEffectOwner&,CombatActorManagerIdentity&,pal4::graphics::LibrwCombatScreenCatalog&
#ifdef PAL4_COMBAT_END_HOST_TEST
    ,CombatEndOriginalGraphics&,CombatStartOriginalInput&,CombatStartOriginalPrepare&,PlayerRoster&,PlayerEquipment&,CombatPlayerStateEvents&,
    const OriginalDatabaseCatalogs&,std::span<const UpgradeRecord>,GameDataEntries*,Inventory*
#endif
    );
}
#endif
namespace {
void Check(bool value, const std::string& message) {
    if (!value) throw std::runtime_error(message);
}

struct StatEvents final : ICombatLiveStatEvents {
    unsigned updates{};
    void MirrorCurrentStat4(std::int32_t) override { ++updates; }
    void HealthStateChanged(std::int32_t, std::int32_t) override { ++updates; }
    void BecameAlive() override { ++updates; }
    void CurrentStatChanged(std::uint32_t, std::int32_t, std::int32_t) override { ++updates; }
};

struct Skills final : ICombatSkillRemovalEvents {
    void SkillRemoved(const CombatOwnedSkill&) override {
        throw std::logic_error("unexpected Combat skill cleanup in M01 start fixture");
    }
};

struct EmptyEffectCleanup final : pal4::IActorManagerEffectCleanupRuntime {
    std::uint32_t image{},actor{};std::vector<std::uint32_t> completed;
    CombatRetirementEffectOwner Resolve(std::uint32_t id){actor=id;image=0x40000000u+id*0x1000u;return {image,this};}
    std::uint32_t ReadWord(std::uint32_t address) override {
        if(address==image+840u)return image+960u;
        if(address==image+960u)return image+960u;
        if(address==image+848u)return 0u;
        throw std::out_of_range("fixture effect tree read");
    }
    void WriteWord(std::uint32_t,std::uint32_t) override{throw std::logic_error("unexpected fixture effect tree write");}
    std::uint32_t NilNode() override{throw std::logic_error("unexpected fixture effect nil");}
    std::uint32_t AdvanceTreeCursor(std::uint32_t) override{throw std::logic_error("unexpected fixture effect cursor");}
    void ResetDynamicEffect(std::uint32_t) override{throw std::logic_error("unexpected fixture dynamic effect");}
    void ClearTreeRange(std::uint32_t,std::uint32_t) override{throw std::logic_error("unexpected fixture tree range");}
    void EraseTreeNode(std::uint32_t,std::uint32_t) override{throw std::logic_error("unexpected fixture tree node");}
    void UpdateEffect(std::uint32_t address) override{
        if(address!=image+868u && address!=image+876u && address!=image+884u)
            throw std::invalid_argument("foreign fixture effect handle");
    }
    std::uint32_t InvokeActorSlot(std::uint32_t address,std::uint32_t slot,std::uint32_t value) override{
        if(address!=image || slot!=24u || value!=6u)throw std::invalid_argument("foreign fixture retirement slot");
        completed.push_back(actor);return value;
    }
};

struct ModelLifecycle final : ICombatModelLifecycle {
    CombatSceneRender* actual_scene{};
    bool inactive{};
    unsigned initialized{}, disabled{}, deactivated{};
    bool CombatInactive() const override { return inactive; }
    void InitializeFrame(Actor& actor, ActorPlayback&) override {
        Check(!actor.mesh.vertices.empty(), "Combat model frame has no original geometry");
        ++initialized;
    }
    void DisableCamera(Actor&, ActorPlayback&) override { ++disabled; }
    void Deactivate(Actor&, ActorPlayback&, std::uint32_t) override { ++deactivated; }
    ActorRenderer& Renderer(Actor& actor) override {
        if(!actual_scene)throw std::logic_error("original fixture has no live Combat renderer");
        return actual_scene->ModelRenderer(actor);
    }
    Matrix SetScale(Actor& actor,std::array<float,3> value) override {
        if(!actual_scene)throw std::logic_error("original fixture has no canonical Combat renderer");
        return actual_scene->SetModelScale(actor,value);
    }
};

struct RenderBindings final {
    struct State {
        Matrix root{};
        const AnimationClip* clip{};
        float time{};
        std::shared_ptr<ActorRenderer> renderer;
        ActorPoseConsumer native_animation;
        ActorRootConsumer native_root;
        std::function<void(std::uint32_t)> native_material;
        std::function<void()> native_refresh_alpha;
        std::function<Matrix(std::array<float,3>)> native_position,native_rotation;
    };
    RenderBackend* backend{};
    CombatSceneRender* actual_scene{};
    std::map<const Actor*, std::weak_ptr<State>> states;
    unsigned created{}, animation_events{}, root_events{}, transform_events{};

    CombatActorRenderConsumers Create(const Actor& actor) {
        auto state = std::make_shared<State>();
        if(actual_scene){
            auto native=actual_scene->CreateActorRenderConsumers(actor);
            state->native_animation=std::move(native.animation);state->native_root=std::move(native.root);
            state->native_material=std::move(native.material);state->native_refresh_alpha=std::move(native.refresh_alpha);
            state->native_position=std::move(native.position);state->native_rotation=std::move(native.rotation);
        } else if(backend){
            state->renderer=backend->createActor();
            Check(bool(state->renderer),"Physical original actor renderer unavailable");
            state->renderer->Build(actor);
            state->native_animation=state->renderer->OriginalAnimationConsumer();
            state->native_root=state->renderer->OriginalRootConsumer();
        }
        state->root[0] = state->root[5] = state->root[10] = state->root[15] = 1.f;
        states[&actor] = state;
        ++created;
        auto animation = [this, state, &actor](const ActorPoseEvent& event) {
            ++animation_events;
            if(state->native_animation)return state->native_animation(event);
            ActorPoseResult result;
            switch (event.operation) {
            case ActorPoseOperation::select:
                state->clip = event.clip;
                break;
            case ActorPoseOperation::add_time:
                state->time += event.value;
                result.time = state->time;
                break;
            case ActorPoseOperation::set_time:
                state->time = event.value;
                result.time = state->time;
                break;
            case ActorPoseOperation::blend:
                break;
            case ActorPoseOperation::update_matrices:
                SampleActorClipFrames(actor, state->clip, state->time,
                    AnimationTimeMode::clamp, result.frames);
                result.time = state->time;
                break;
            }
            return result;
        };
        auto root = [this, state](const ActorRootEvent& event) {
            ++root_events;
            if(state->native_root){state->root=state->native_root(event);return state->root;}
            if (event.operation == ActorRootOperation::identity) {
                state->root = {};
                state->root[0] = state->root[5] = state->root[10] = state->root[15] = 1.f;
                state->root[12] = state->root[13] = state->root[14] = 0.f;
            } else if (event.operation == ActorRootOperation::translate) {
                state->root[12] += event.vector[0];
                state->root[13] += event.vector[1];
                state->root[14] += event.vector[2];
            }
            return state->root;
        };
        if(state->native_material){
            auto position=[this,state](std::array<float,3> value){++transform_events;state->root=state->native_position(value);return state->root;};
            auto rotation=[this,state](std::array<float,3> value){++transform_events;state->root=state->native_rotation(value);return state->root;};
            if(!state->native_position || !state->native_rotation)throw std::logic_error("Combat renderer transform consumers unavailable");
            return {std::move(animation),std::move(root),state->native_material,state->native_refresh_alpha,std::move(position),std::move(rotation)};
        }
        if(state->renderer)return {std::move(animation),std::move(root),
            [state](std::uint32_t color){state->renderer->SetMaterialColor(color);},[state]{state->renderer->RefreshAlphaBindings();}};
        return {std::move(animation), std::move(root)};
    }

    const State& For(const Actor& actor) const {
        const auto found = states.find(&actor);
        if (found == states.end()) throw std::out_of_range("Combat render actor was not bound");
        auto state = found->second.lock();
        if (!state) throw std::logic_error("Combat render actor slot expired early");
        return *state;
    }
    std::size_t LiveCount() const {
        return static_cast<std::size_t>(std::count_if(states.begin(), states.end(),
            [](const auto& entry) { return !entry.second.expired(); }));
    }
};

struct WorldModels final : ICombatWorldModelServices,
                           ICombatWorldSceneRenderOwner {
    std::set<const Actor*> members;
    RenderBindings& render_bindings;
    CombatSceneRender* actual_scene{};
    unsigned prepares{}, releases{};
    explicit WorldModels(RenderBindings& bindings) : render_bindings(bindings) {}
    void PrepareWorld(CombatWorldScene& scene) override {
        Check(scene.World().vertices.size() >= 3u, "render owner received an empty leased BSP");
        if(actual_scene)actual_scene->PrepareWorld(scene);
        ++prepares;
    }
    void ReleaseWorld(CombatWorldScene& scene) override {
        Check(scene.ModelCount() == 0u && members.empty(),
              "renderer world release preceded actual model detachment");
        if(actual_scene)actual_scene->ReleaseWorld(scene);
        ++releases;
    }
    void Activate(const CombatBoundModelView& model, const Scene& world) override {
        Check(model.parent && !model.actor.mesh.vertices.empty() && !world.vertices.empty(),
              "Combat world activation did not receive original models");
        const auto& root = render_bindings.For(model.actor).root;
        for (std::size_t i = 0; i < model.position.size(); ++i)
            Check(std::abs(root[12u + i] - model.position[i]) < 0.001f,
                  "native root consumer and Combat formation position diverged");
        Check(members.insert(&model.actor).second, "Combat model entered the world twice");
        if(actual_scene)try{actual_scene->Activate(model,world);}catch(...){members.erase(&model.actor);throw;}
    }
    void Deactivate(const CombatBoundModelView& model, const Scene& world) override {
        if(actual_scene)actual_scene->Deactivate(model,world);
        Check(members.erase(&model.actor) == 1u, "Combat world lost its actual model owner");
    }
};

struct System final : ICombatSchedulingContext {
    std::uint32_t target{2501u};
    std::uint32_t state{1u};
    pal4::CombatSystemFrameState* frame{};
    ChapterCombatSystemOwner* owner{};
    std::function<void()> touch_skill;
    std::uint32_t TargetId() const override { return owner?owner->ReadWord(owner->Token()+444u):target; }
    void SetState(std::uint32_t value) override { if(frame)frame->phase=value;else state=value; }
    std::uint32_t CombatState() const override { return frame?frame->phase:state; }
    void TouchSkillSystem() override {if(touch_skill)touch_skill();}
    void TouchGlobalSystem() override {}
};

struct Platform final : pal4::ICombatSystemStartServices {
    pal4::CombatSystemFrameState frame;
    ChapterCombatSystemOwner* system{};
    bool cold{true};
    unsigned collection_resets{}, roster_clears{}, manager_inits{};
    void InitializeRequest(std::uint32_t mode) override {
        if(system){system->InitializeRequest(mode);return;}
        frame.phase=7u; frame.result=1u; frame.elapsed=0.f; frame.inactive=static_cast<std::uint8_t>(mode);
    }
    std::int32_t ConfigChildCount(std::uint32_t) override {
        throw std::logic_error("CombatStartOwner did not use assigned request XML");
    }
    std::optional<std::string> FindAttributeString(std::uint32_t,
                                                   std::string_view) override {
        throw std::logic_error("CombatStartOwner bypassed its request owner");
    }
    std::int32_t GetConfigInt(std::uint32_t, std::string_view,
                              std::int32_t) override {
        throw std::logic_error("CombatStartOwner bypassed its request owner");
    }
    bool ColdInitialized() override { return cold; }
    void InitializeCold() override { throw std::logic_error("unexpected cold init"); }
    void ResetCollections() override { ++collection_resets; }
    void ClearRosters() override { ++roster_clears; }
    void ResetConsole() override {}
    bool Inactive() override { return system?system->Frame().inactive!=0u:false; }
    void LoadWorld(std::string_view scene, std::string_view area) override {
        Check(scene == "combatWorld" && area == "M01",
              "CombatStartOwner changed the request's scene/area mapping");
    }
    void InitializeGameManager() override { ++manager_inits; }
    void ShowUi() override {}
    void CreateMonsters(std::uint32_t, std::int32_t) override {
        throw std::logic_error("monster creation fell through to platform");
    }
    void CreatePlayers() override {
        throw std::logic_error("Player creation fell through to platform");
    }
    bool HasPlayers() override {
        throw std::logic_error("Player readiness bypassed the actual staged roster");
    }
    bool CommitReady(std::int32_t) override {
        throw std::logic_error("Start bypassed the portable Ready owner");
    }
};

// These probes verify Ready ordering; no platform device is claimed.
struct ReadyInput final : ICombatStartInputCallback {
    bool installed{};
    bool Available() const noexcept override { return true; }
    bool Installed() const noexcept override { return installed; }
    void Install() override { installed = true; }
};
struct ReadyListener final : ICombatStartSpatialListener {
    bool reset{};
    bool Available() const noexcept override { return true; }
    void SetPosition(const std::array<float,3>& p) override {
        Check(p == std::array<float,3>{}, "Ready listener did not reset to origin");
        reset=true;
    }
};
struct ReadyPayload final : ICombatPreparePayloadOwner {
    pal4::NativeScriptEventRouter& router;
    std::uint32_t subscription{};
    std::optional<std::int32_t> value;
    explicit ReadyPayload(pal4::NativeScriptEventRouter& r) : router(r) {}
    ~ReadyPayload() override { if(subscription) (void)router.Unsubscribe(subscription); }
    pal4::NativeScriptEventRouter& Router() noexcept override { return router; }
    std::uint32_t Subscription() const noexcept override { return subscription; }
    std::uint32_t Publish(std::int32_t type) override { value=type; return 1u; }
    void Release(std::uint32_t token) override {
        Check(token==1u && value.has_value(), "unexpected Prepare payload release");
        value.reset();
    }
};

struct ActorStart final : ICombatActorStartServices {
    CombatStartOwner* owner{};
    StatEvents& events;
    Skills skills;
    unsigned* destroyed{};
    std::set<std::uint32_t> prepared_monsters;
    std::map<std::uint32_t, CombatActorRegistry::Lease> actor_leases;
    std::vector<std::uint32_t> requested_slots;
    unsigned player_sources{};
    ActorStart(StatEvents& stats, unsigned& destructions)
        : events(stats), destroyed(&destructions) {}
    ~ActorStart() override {
        Check(owner && owner->Roster().Monsters().empty() && owner->Roster().Players().empty(),
              "actor-start services were destroyed before their model owners");
        ++*destroyed;
    }
    void Bind(CombatStartOwner& start) { owner = &start; }
    void ValidateReady() override {
        Check(owner && owner->WorldScene() && owner->WorldScene()->World().vertices.size() >= 3u,
              "actor start ran without the leased original M01 world");
    }
    void PreparePlayerSource(std::uint32_t index) override {
        Check(index < 4u, "Combat Start used an invalid Player source slot");
        ++player_sources;
    }
    void PrepareMonster(CombatMonsterModel& model, std::uint32_t actor) override {
        Check(owner && model.Id() == 2501 && owner->Registry().Monster(actor).Id() == 2501,
              "request did not create MonsterId 2501");
        Check(prepared_monsters.insert(actor).second,
              "M01 request reused a Monster actor identity");
        actor_leases.emplace(actor, owner->Registry().Retain(actor));
        requested_slots.push_back(model.Slot());
        (void)model.BindStats(events);
        model.CleanupSkills(skills);
        (void)model.RebuildStats();
    }
    void PreparePlayer(CombatPlayerModel& model, std::uint32_t actor) override {
        Check(owner && owner->Registry().Player(actor).RoleId() == model.RoleId(),
              "Combat Player did not resolve through the shared actor registry");
        actor_leases.emplace(actor, owner->Registry().Retain(actor));
    }
    void InitializeMonster(CombatMonsterModel&, std::uint32_t actor,
                           std::uint32_t, CombatStageEntry& stage) override {
        stage.Join(actor);
    }
    void InitializePlayer(CombatPlayerModel&, std::uint32_t actor,
                          std::uint32_t, CombatStageEntry& stage) override {
        stage.JoinPlayer(actor);
    }
};

struct ActorStartFactory final : ICombatActorStartServicesFactory {
    CombatStartOwner* owner{};
    StatEvents& events;
    ActorStart* services{};
    CombatSystemManagerEvents* manager_seen{};
    unsigned created{}, destroyed{}, retired_monsters{}, retired_players{};
    explicit ActorStartFactory(StatEvents& stats) : events(stats) {}
    void PrepareRetirement() override {}
    std::size_t RetainedActorLeases(std::uint32_t actor) const override {
        return services ? services->actor_leases.count(actor) : 0u;
    }
    std::unique_ptr<ICombatActorStartServices> Create(
        CombatActorRegistry& registry, pal4::NativeScriptEventRouter& router,
        CombatSystemManagerEvents& manager, ICombatSchedulingContext& scheduling) override {
        Check(owner && &registry == &owner->Registry() && owner->WorldScene() &&
              router.SubscriptionCount() >= 17u,
              "real actor-start services were not built with the staged Combat owners");
        manager_seen = &manager;
        (void)scheduling;
        auto result = std::make_unique<ActorStart>(events, destroyed);
        result->owner = owner;
        services = result.get();
        ++created;
        return result;
    }
    void RetireMonster(CombatMonsterModel& model, std::uint32_t actor) override {
        Check(model.Id() == 2501 && actor, "retirement lost its Monster owner");
        Check(model.Skills().Empty(), "Combat Monster skills remain at retirement");
        Check(services->actor_leases.erase(actor) == 1u, "Monster service lease missing");
        ++retired_monsters;
    }
    void RetirePlayer(CombatPlayerModel& model, std::uint32_t actor) override {
        Check(model.RoleId() >= 1001u && actor, "retirement lost its Player owner");
        Check(services->actor_leases.erase(actor) == 1u, "Player service lease missing");
        ++retired_players;
    }
};

#ifdef PAL4_COMBAT_PHYSICAL_TEST
struct PhysicalStartHost final : ICombatActorStartHost {
    CombatActorEffectOwner* effects{};
    void ValidateReady() override {if(!effects)throw std::logic_error("Physical startup effect owner is not bound");}
    pal4::IActorManagerEffectSetupRuntime& Effects(std::uint32_t actor,std::uint32_t image) override {
        ValidateReady();return effects->Setup(actor,image);
    }
};
struct PhysicalSoundFallback final : IScriptContextServices {
    ScriptResponse Invoke(const ScriptRequest&) override {throw std::logic_error("unexpected Physical sound script request");}
};
#endif
#ifdef PAL4_COMBAT_END_HOST_TEST
struct EndFramePhases final : pal4::ICombatSystemFrameServices {
    ChapterCombatSystemOwner& system;
    explicit EndFramePhases(ChapterCombatSystemOwner& value):system(value){}
    bool Inactive() override{return system.ReadByte(system.Token()+516u)!=0u;}
    void World(std::uint32_t) override{throw std::logic_error("Combat End fixture world phase is renderer-owned");}
    void GameObject(std::uint32_t) override{throw std::logic_error("Combat End fixture does not run the game-object frame");}
    void Actors(std::uint32_t) override{throw std::logic_error("Combat End fixture actor phase is renderer-owned");}
    void Ui(std::uint32_t) override{throw std::logic_error("Combat End fixture does not run the UI frame");}
    void Console(std::uint32_t) override{throw std::logic_error("Combat End fixture does not run the console frame");}
    void Debug(std::uint32_t) override{throw std::logic_error("Combat End fixture does not run the debug frame");}
};
#endif

#ifdef PAL4_COMBAT_UI_STAGE_TEST
void VerifyOriginalCombatUiStage(const std::filesystem::path& game_data,
    CombatStartOwner& start,ChapterCombatSystemOwner& system,
    pal4::NativeScriptEventRouter& router,const OriginalCombatData& combat_data,
    const OriginalPlayerData& player_data,ICombatSchedulingContext& scheduling,PlayerRoster& party,
    CombatPlayerStateEvents& player_events) {
    auto* previous_window=SDL_GL_GetCurrentWindow();auto previous_context=SDL_GL_GetCurrentContext();
#ifdef PAL4_COMBAT_UI_STAGE_HOST
    Check(eglGetCurrentContext()!=EGL_NO_CONTEXT,"M01 UI test requires the existing HOST context");
#else
    Check(previous_window && previous_context,"M01 UI test requires the existing SDL context");
#endif
    struct Context final {
        SDL_Window* window;SDL_GLContext previous;
        EGLDisplay previous_display{eglGetCurrentDisplay()};
        EGLContext previous_egl{eglGetCurrentContext()};
        EGLSurface previous_draw{eglGetCurrentSurface(EGL_DRAW)},previous_read{eglGetCurrentSurface(EGL_READ)};
        EGLDisplay display{EGL_NO_DISPLAY};EGLSurface surface{EGL_NO_SURFACE};EGLContext context{EGL_NO_CONTEXT};
        bool Restore(){
            if(display!=EGL_NO_DISPLAY){eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
                if(context!=EGL_NO_CONTEXT)eglDestroyContext(display,context);
                if(surface!=EGL_NO_SURFACE)eglDestroySurface(display,surface);
                if(display!=previous_display)eglTerminate(display);
                display=EGL_NO_DISPLAY;}
#ifdef PAL4_COMBAT_UI_STAGE_HOST
            return eglMakeCurrent(previous_display,previous_draw,previous_read,previous_egl)==EGL_TRUE;
#else
            return SDL_GL_MakeCurrent(window,previous)==0;
#endif
        }
        ~Context(){if(display!=EGL_NO_DISPLAY)(void)Restore();}
    } egl{previous_window,previous_context};
    egl.display=eglGetDisplay(EGL_DEFAULT_DISPLAY);
    Check(egl.display!=EGL_NO_DISPLAY && eglInitialize(egl.display,nullptr,nullptr),"M01 UI EGL initialize");
    const EGLint attributes[]{EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,
        EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
    EGLConfig config{};EGLint count{};Check(eglChooseConfig(egl.display,attributes,&config,1,&count) && count,"M01 UI EGL config");
    const EGLint dimensions[]{EGL_WIDTH,800,EGL_HEIGHT,600,EGL_NONE},version[]{EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
    egl.surface=eglCreatePbufferSurface(egl.display,config,dimensions);
    egl.context=eglCreateContext(egl.display,config,EGL_NO_CONTEXT,version);
    Check(egl.surface!=EGL_NO_SURFACE && egl.context!=EGL_NO_CONTEXT &&
          eglMakeCurrent(egl.display,egl.surface,egl.surface,egl.context),"M01 UI EGL context");
    {
        ChapterHost host;host.game_data=game_data.string();host.width=800;host.height=600;
        ChapterUiSession session(host,800,600,"/dev/null");
        ChapterCombatUi ui(session,system,router);pal4::DialogManagerState settings;
        settings.SetWord(4u,2u);ui.Stage();ui.ShowTemplate(ChapterCombatUi::Page::Main,true);
        CombatJointEventOwner* joint_decoder{};
        const auto baseline=router.SubscriptionCount();ui.BindSequenceEvents(start,settings,[&](std::uint32_t payload){
            if(joint_decoder && joint_decoder->OwnsActor(payload))return joint_decoder->DecodeActor(payload);
            return pal4::ActorFacetEventRecord::ActorFromFacetValue(system.Memory().ReadDword(payload));
        });
        Check(ui.SequenceEventCount()==9u && ui.SelectionEventCount()==2u && router.SubscriptionCount()==baseline+11u,"M01 UI sequence subscriptions");
        auto& roster=start.Roster();auto* stage=start.StageEntry();
        Check(stage && roster.Monsters().size()==2u && roster.Players().size()==1u,"M01 UI requires actual stage roster");
        const auto monster=roster.MonsterActor(0);const auto slot=roster.Monsters()[0]->Slot();
        const auto player_slot=roster.Players()[0].position;
        Check(slot<6u && player_slot<3u,"M01 UI actor slot bounds");
        start.ManagerEvents().SetProgress(monster,32.f);
        (void)router.Dispatch("combat_start",0u);
        const auto monster_name="StaticMonster"+std::to_string(slot+1u);
        const auto player_name="StaticRole"+std::to_string(player_slot+1u);
        auto& monster_icon=ui.Window(ChapterCombatUi::Page::Main,monster_name.c_str());
        auto& player_icon=ui.Window(ChapterCombatUi::Page::Main,player_name.c_str());
        Check(monster_icon.isVisible(false) && player_icon.isVisible(false),"M01 stage icons did not refresh");
        Check(ui.Window(ChapterCombatUi::Page::Main,"guaishuliang").getText()=="2","M01 stage Monster count");
        const auto& image=static_cast<const CEGUI::StaticImage&>(monster_icon);
        const auto* icon_value=roster.Monsters()[0]->BaseProperties().Find("MA_ICON");
        const auto* icon=icon_value?std::get_if<std::string>(icon_value):nullptr;
        Check(icon && image.getImage() && image.getImage()->getName()==CEGUI::String(icon->c_str()),"M01 stage MA_ICON binding");
        const auto& bar=ui.Window(ChapterCombatUi::Page::Main,"StaticActionSequence");
        const auto left=bar.getXPosition(CEGUI::Absolute)-10.f;
        const auto right=bar.getXPosition(CEGUI::Absolute)+bar.getWidth(CEGUI::Absolute)-55.f;
        Check(std::abs(monster_icon.getXPosition(CEGUI::Absolute)-(left+(right-left)*.5f))<=1.f,"M01 stage progress position");
        const auto player=roster.Players()[0].actor;
        {
            ScenePlayerCombatSource source_copy;
            source_copy.Initialize(player_data.roles[0],InitialPlayerProgress(player_data.roles[0],player_data.upgrades));
            Check(!CopyPlayerActorState(source_copy).turn_values[0],"Player source tail starts indeterminate");
            source_copy.SetTurnValue(0u,123u);source_copy.SetTurnValue(1u,456u);
            const auto copied_source=CopyPlayerActorState(source_copy);
            Check(copied_source.turn_values[0]==123u && copied_source.turn_values[1]==456u,"Player source tail copy");
            pal4::RandomNumberGenerator random;
            CombatSkillSystemOwner skill_system(combat_data,random,std::filesystem::temp_directory_path(),[]{return 123u;});
            (void)skill_system.Construct();
            {
                CombatSkillExecution skills(skill_system,start.Registry(),router,random);
                if(std::getenv("PAL4_TEST_SCENE_PLAYER_SKILL"))
                    TestOriginalScenePlayerScalar(skill_system,party,roster.Players()[0].source_index);
                if(std::getenv("PAL4_TEST_SCENE_SKILL_COLLECTION")) {
                    TestOriginalScenePlayerPassiveSkills(combat_data,skill_system);
                    TestOriginalScenePlayerSkillCollection(skill_system,party,roster.Players()[0].source_index);
                }
                struct Next final:IScriptContextServices {ScriptResponse Invoke(const ScriptRequest&)override{return {};}} next;
                const TutorialCatalog catalog{{9u,"fixture tutorial"}};unsigned saved{};
                TutorialServices tutorial(next,catalog,7u,true,[&](std::uint32_t key){Check(key==9u,"Action tutorial saved key");++saved;});
                CombatJointEventOwner joint(system.Memory(),start.Registry(),router);
                joint_decoder=&joint;
                auto services=MakeCombatActionServices(start,skills,tutorial,[&](std::uint32_t value){return joint.DecodeActor(value);});
                auto& chain=skills.Property(player);
                for(std::uint32_t command=0;command<6u;++command)
                    Check(services.actor_property(player,command)==chain.CommandAvailability(command),"Action original Player command query");
                bool magic{};for(const auto& values:roster.Players()[0].model->Collections().indexed)magic|=!values.empty();
                Check(services.has_magic()==magic,"Action original Player copied magic");
                (void)chain.CreateStatus(1u,2u);
                Check(services.actor_property(player,3u)==0u && services.actor_property(player,4u)==0u && services.actor_property(player,2u)!=0u,"Action real status command filter");
                CombatActionFixtureServices input_services;ChapterUiFrameManager manager(input_services);manager.SetEnabled(true);
                {
                    const auto events_before=manager.Timer().EventCount();
                    ChapterCombatHints hints(session,manager);
                    const auto first=hints.Ensure(1u),second=hints.Ensure(2u);
                    Check(first && second && first!=second && hints.Ensure(1u)==first,"M01 original Combat hint identities");
                    hints.Show(first,U"M01 hint",.5f,.5f,.1f,0u);
                    hints.Show(second,U"M01 hint 2",.5f,.5f,.2f,0u);
                    Check(manager.Timer().EventCount()==events_before+2u,"M01 Combat hints scheduled original close timers");
                    manager.Advance(.3f);
                    hints.Cleanup(first);hints.Cleanup(second);
                    manager.Advance(.001f);
                    Check(manager.Timer().EventCount()==events_before,"M01 Combat hints leave no close timers");
                }
                CombatActionFixtureInput input(manager,session,ui);ChapterUiFrameManager::Handler activity;
                activity.on_push=[] {return 1u;};activity.on_resume=[] {return 1u;};activity.on_update=[] {return 1u;};
                activity.contains_top=[](auto){return std::uint8_t{0};};activity.contains=[](auto){return std::uint8_t{0};};
                ui.BindActionFrame(manager,start.Registry(),input,std::move(activity),std::move(services));
                struct ActionRetire {ChapterCombatUi& ui;~ActionRetire(){try{ui.UnbindActionFrame();}catch(...){}}} action_retire{ui};
                ui.ProcessUiEvent("show_combat_action_console",1u,ui.MainConsoleAddress());
                CombatActorStartMotion motion(start.Registry(),skills,scheduling);motion.Bind(player,player_slot,*stage);
                struct MotionRetire {CombatActorStartMotion& motion;std::uint32_t actor;~MotionRetire(){motion.Retire(actor);}} motion_retire{motion,player};
                const auto prior_state=start.ManagerEvents().ActionState(player);const auto prior_progress=start.ManagerEvents().Progress(player);
                const auto prior_phase=system.ReadWord(system.Token()+508u);
                start.ManagerEvents().SetActionState(player,1u);start.ManagerEvents().SetProgress(player,32.f);
                const auto old_primary=roster.Players()[0].model->CurrentPropertyWord(74u);
                roster.Players()[0].model->WritePrimaryMotionRaw(0u);
                int typed_owner{},typed_domain{};router.ClaimTypedPayloadOwner(&typed_owner,&typed_domain);
                struct TypedRetire {pal4::NativeScriptEventRouter& router;const void* owner;~TypedRetire(){router.ReleaseTypedPayloadOwner(owner);}} typed_retire{router,&typed_owner};
                {
                    ChapterCombatPlayerReady ready(start,system,skills,motion,joint,router,[&](std::uint32_t value){
                        Check(router.CurrentTypedPayloadOwner()==&typed_owner && value==player,"Player ready typed fixture");return value;
                    });
                    (void)router.DispatchTyped("re_can_take_action",player,&typed_owner);
                    Check(ready.ReadyActor()==player && ready.ControlActor()==player && ready.ControlStarted() && system.ReadWord(system.Token()+508u)==4u && start.ManagerEvents().Progress(player)==32.f,"M01 PlayerReady publishes UI control after motion");
                    {
                        struct Selection final:ICombatAttackSelection {
                            CombatActorRegistry& actors;CombatStageEntry& stage;
                            Selection(CombatActorRegistry& a,CombatStageEntry& s):actors(a),stage(s){}
                            std::uint32_t AttackMode(std::uint32_t actor)override{return actors.Player(actor).RoleData().words[6];}
                            std::optional<std::uint32_t> FirstOpposingActor(std::uint32_t)override{return stage.Stage().empty()?std::nullopt:std::optional<std::uint32_t>(stage.Stage().front());}
                        } selection(start.Registry(),*stage);
                        struct UnusedActorEvents final:ICombatActorEventDispatcher {
                            std::uint32_t DispatchActorEvent(std::string_view,std::uint32_t,std::optional<std::uint32_t>)override{throw std::logic_error("unexpected substitute in repeat contract");}
                        } actor_dispatch;
                        auto& memory=system.Memory();const auto owner=memory.Allocate(80u);
                        struct FreeOwner{ObjectMemory& m;std::uint32_t id;~FreeOwner(){(void)m.Free(id);}} free_owner{memory,owner};
                        CombatActorActionEvents actor_events(start.Registry(),router,skill_system,skills,start.ManagerEvents());
                        CombatAttackActions attacks(start.Registry(),skill_system,actor_events,start.ManagerEvents(),system,router,owner);
                        CombatActorStateQueries queries(skills);ChapterCombatTargetVisuals visuals(joint);
                        auto formulas=CombatFormulaCatalog::ReadFromGameData(game_data);
                        CombatPhysicalActionServices physical;
                        BindCombatPhysicalStateServices(physical,*stage,formulas,queries,start.ManagerEvents(),[&]{return random.Next();});
                        attacks.BindPhysicalServices(std::move(physical));
                        struct ClearAttacks{CombatAttackActions& a;~ClearAttacks(){a.Clear();}} clear_attacks{attacks};
                        const auto prior_monster_state=start.ManagerEvents().ActionState(monster);
                        start.ManagerEvents().SetActionState(monster,1u);
                        struct RestoreMonsterState{CombatSystemManagerEvents& manager;std::uint32_t actor,state;~RestoreMonsterState(){manager.SetActionState(actor,state);}} restore_monster_state{start.ManagerEvents(),monster,prior_monster_state};
                        CombatCommandSelection commands(memory,start.Registry(),router,selection);
                        CombatTargetCommandOwner targets(memory,start.Registry(),*stage,router,commands,visuals,owner,attacks.CommandRuntime(),queries);
                        ChapterCombatJointResult result(ui,system,start.Registry(),attacks,actor_dispatch,router,joint);
                        ChapterCombatMainInput main_input(manager,system,start,targets,router,actor_dispatch,result,joint);
                        {
                            ui.BindMainTimer(manager.Memory(),manager.Address(),manager.Timer());
                            struct UnbindTimer{ChapterCombatUi& ui;~UnbindTimer(){ui.UnbindMainTimer();}} unbind_timer{ui};
                            ChapterCombatTimedEvents role_timers(system);
                            const auto before_role=router.SubscriptionCount();
                            ChapterCombatRoleState role(ui,manager,start,skills,system,role_timers,party,router,actor_dispatch,
                                [&](std::uint32_t payload){if(router.CurrentTypedPayloadOwner()==&typed_owner)return payload;return joint.DecodeActor(payload);},
                                [&](std::uint32_t payload){const auto& event=player_events.Record(payload);return std::pair{event.actor,event.index};},
                                []{throw std::logic_error("unexpected Role status click");});
                            Check(router.SubscriptionCount()==before_role+9u,"M01 Role installed original event subscriptions");
                            ui.BindRoleState(role);ui.ProcessUiEvent("show_combat_role_state",1u,ui.MainConsoleAddress());
                            role.RefreshActor(player);role.RefreshStatus(player);role_timers.Update(.51f);
                            const auto hp_name="StaticRoleHp"+std::to_string(player_slot+1u);
                            Check(ui.Window(ChapterCombatUi::Page::Role,hp_name.c_str()).getText()==std::to_string(roster.Players()[0].model->CurrentStat(7u)).c_str(),"M01 Role displays actual Player HP");
                            auto& model=*roster.Players()[0].model;const auto hp=model.CurrentStat(7u);
                            Check(hp>1,"M01 Role stat test requires living Player");
                            (void)model.SetCurrentStat(7u,hp-1);
                            Check(ui.Window(ChapterCombatUi::Page::Role,hp_name.c_str()).getText()==std::to_string(hp-1).c_str(),"M01 real Player stat event refreshed Role HP");
                            (void)model.SetCurrentStat(7u,hp);
                            Check(role_timers.TimerCount()==1u,"M01 Role colour timer installed");
                            ui.ProcessUiEvent("show_combat_role_state",0u,0u);ui.UnbindRoleState();role.Close();
                            role_timers.Update(.001f);
                            Check(router.SubscriptionCount()==before_role && role_timers.TimerCount()==0u,"M01 Role cleanup removed events and timer");
                            if(std::getenv("PAL4_TEST_COMBAT_ENDING_VISUALS") || std::getenv("PAL4_TEST_COMBAT_ENDING_TASKS")){
                                if(host.sound_services)throw std::logic_error("Ending visual fixture sound already bound");
                                host.sound_services=std::make_unique<SoundServices>(next,1u,[&](std::string_view path){return ReadOriginalSound(game_data,path);});
                                struct SoundRetire{ChapterHost& host;~SoundRetire(){host.sound_services.reset();}} sound_retire{host};
                                ChapterCombatHints ending_hints(session,manager);
                                CombatTaskQueue ending_queue(start.Registry(),skill_system);
                                struct Consumer final:IChapterCombatEndingConsumer {
                                    void SetResult(std::uint32_t)override{}
                                    void ProcessPrize(std::uint32_t)override{throw std::logic_error("unexpected Ending prize event");}
                                    bool MouseDown(std::uint32_t)override{return false;}
                                } consumer;
                                ChapterUiFrameManager::Handler ending_activity;
                                ending_activity.on_push=[] {return 1u;};ending_activity.on_resume=[] {return 1u;};ending_activity.on_update=[] {return 1u;};
                                ending_activity.key=[](auto){return std::uint8_t{0};};ending_activity.contains_top=[](auto){return std::uint8_t{0};};ending_activity.contains=[](auto){return std::uint8_t{0};};
                                ChapterCombatEndingWindow ending(ui,manager,ending_hints,ending_queue,*host.sound_services,router,consumer,
                                    std::move(ending_activity),MakeChapterCombatEndingIcons(party));
                                ChapterCombatEndingTasks ending_tasks(ending,start,system,*host.sound_services,player_data.upgrades,{
                                    []{},[](std::uint32_t){},[](std::uint32_t,std::int32_t,std::uint32_t,std::uint32_t,std::uint32_t){},[](std::uint32_t){}});
                                if(std::getenv("PAL4_TEST_COMBAT_ENDING_VISUALS"))
                                    CheckChapterCombatExternalVisualsContract(host,session,ending_tasks,ending,system);
                                if(std::getenv("PAL4_TEST_COMBAT_ENDING_TASKS"))
                                    CheckChapterCombatEndingTasksContract(ending,start,system,*host.sound_services,ending_queue,player_data.upgrades,player);
                                ending_tasks.Close();ending.Close();
                            }
                        }
                        const auto subscriptions=router.SubscriptionCount();main_input.BindRepeatAction(ready,attacks);
                        Check(router.SubscriptionCount()==subscriptions+2u,"repeat subscriptions installed");
                        // Substitute is a battle-owned event, not a statistics
                        // event. A full/no-reserve roster must leave the active
                        // command intact rather than dispatching to stats.
                        unsigned substitute_calls=0;const int substitute_owner=0;
                        start.BindSubstitution(&substitute_owner,[&](std::uint32_t value){
                            Check(value==player,"substitution received the selected live Player");
                            ++substitute_calls;return false;
                        });
                        main_input.DispatchActorEvent("re_substitute",player,1u);
                        Check(substitute_calls==1u,"substitution reached the battle owner");
                        start.UnbindSubstitution(&substitute_owner);
                        commands.DispatchAttack(player);Check(targets.Active(),"repeat fixture entered target selection");
                        targets.Select(monster);targets.Confirm();
                        Check(attacks.OwnedChild(player)!=0u && attacks.Queued()==1u,"repeat fixture created actual owned attack");
                        (void)router.DispatchTyped("re_can_take_action",player,&typed_owner);
                        commands.DispatchAttack(player);Check(targets.Active() && targets.CurrentTarget(),"repeat fixture reopened target selection");
                        std::vector<std::string> closed;
                        const auto stop=router.Subscribe(router.Key("stop_select_target"),1u,[&](auto){closed.emplace_back("stop");});
                        const auto close=router.Subscribe(router.Key("re_close_ui_control"),1u,[&](auto){closed.emplace_back("close");});
                        struct Unsubscribe{pal4::NativeScriptEventRouter& r;std::uint32_t a,b;~Unsubscribe(){(void)r.Unsubscribe(a);(void)r.Unsubscribe(b);}} unsub{router,stop,close};
                        const auto input=manager.Memory().Allocate(20u);
                        struct FreeInput{ObjectMemory& m;std::uint32_t id;~FreeInput(){(void)m.Free(id);}} free_input{manager.Memory(),input};
                        manager.Memory().WriteDword(input+16u,19u);main_input.DispatchInputEvent("repeat_action",input,1u);
                        Check(attacks.Queued()==2u && !ready.ControlStarted() && !ready.ReadyActor() && !ready.ControlActor(),"repeat queued actual followup and cleared control");
                        Check(closed==std::vector<std::string>({"stop","close"}) && !targets.Active() && !targets.CurrentTarget() && system.ReadWord(system.Token()+508u)==2u,"repeat close order, selection and system state");
                        main_input.DispatchInputEvent("repeat_action",input,1u);
                        Check(attacks.Queued()==2u && closed.size()==2u,"idle repeat does not enqueue or close again");
                        main_input.UnbindRepeatAction();
                        Check(router.SubscriptionCount()==subscriptions+2u,"repeat subscriptions removed");
                        (void)router.DispatchTyped("re_can_take_action",player,&typed_owner);
                    }
                }
                roster.Players()[0].model->WritePrimaryMotionRaw(old_primary);
                start.ManagerEvents().SetActionState(player,prior_state);start.ManagerEvents().SetProgress(player,prior_progress);
                system.WriteWord(system.Token()+508u,prior_phase);
                Check(ui.ActionActorId()==player && manager.Active()!=0 && ui.Window(ChapterCombatUi::Page::Action,"StaticControlPanel").isVisible(false),"M01 typed Player Action open");
                Check(ui.Window(ChapterCombatUi::Page::Action,"BtnMagic").isDisabled(false) && ui.Window(ChapterCombatUi::Page::Action,"BtnArticle").isDisabled(false) && !ui.Window(ChapterCombatUi::Page::Action,"BtnStunt").isDisabled(false),"M01 Action buttons use live status");
                Check(saved==1u && tutorial.View().visible && tutorial.View().key==9u,"Action actual tutorial service");
                (void)router.Dispatch("re_close_ui_control",0u);
                Check(!ui.ActionActorId() && manager.Active()==0,"M01 Action close releases Player activity");
                ui.ProcessUiEvent("show_combat_action_console",0u,0u);ui.UnbindActionFrame();
                {
                    std::vector<std::uint32_t> monsters=stage->Stage();
                    for(const auto id:monsters)motion.Bind(id,start.Registry().Monster(id).Slot(),*stage);
                    struct RetireMonsters {CombatActorStartMotion& motion;std::vector<std::uint32_t>& actors;
                        ~RetireMonsters(){for(auto id:actors)motion.Retire(id);}} retire_monsters{motion,monsters};
                    auto formulas=CombatFormulaCatalog::ReadFromGameData(game_data);pal4::RandomNumberGenerator frame_random;
                    CombatSystemManagerAoERuntime rates(start.Registry(),start.ManagerEvents(),formulas,frame_random,
                        [](std::uint32_t)->std::int32_t{throw std::logic_error("frame does not decode prepare payload");});
                    UnusedCombatTurnState turn_state;
                    CombatActorTurnServices turn(start.Registry(),start.ManagerEvents(),system,motion,rates,joint,turn_state);
                    auto& scheduler=start.ManagerEvents();const bool was_paused=scheduler.Paused();
                    if(was_paused)scheduler.AoEInvokeManagerSlot4();
                    const auto old_state=scheduling.CombatState();scheduling.SetState(2u);
                    std::vector<std::pair<std::uint32_t,float>> previous;
                    previous.emplace_back(player,scheduler.Progress(player));scheduler.SetProgress(player,0.f);
                    for(const auto id:monsters){previous.emplace_back(id,scheduler.Progress(id));scheduler.SetProgress(id,0.f);}
                    scheduler.BindFrame(turn);
                    struct FrameRetire {CombatSystemManagerEvents& manager;~FrameRetire(){manager.UnbindFrame();}} frame_retire{scheduler};
                    (void)scheduler.DispatchFrame(.001f);
                    Check(scheduler.Progress(player)>0.f && scheduler.Progress(player)<64.f,"M01 actual frame advanced Player progress");
                    for(const auto id:monsters)Check(scheduler.Progress(id)>0.f && scheduler.Progress(id)<64.f,"M01 actual frame advanced Monster progress");
                    for(const auto& [id,value]:previous)scheduler.SetProgress(id,value);
                    scheduling.SetState(old_state);if(was_paused)scheduler.Pause();
                }
                chain.ClearPrimaryStatuses();
                {
                    ChapterCombatGameStats report_stats(system,combat_data,router);
                    const auto rng_before=random;auto expected_rng=random;
                    struct RestoreRng{pal4::RandomNumberGenerator& actual;pal4::RandomNumberGenerator previous;~RestoreRng(){actual=previous;}} restore_rng{random,rng_before};
                    std::vector<std::pair<std::uint32_t,std::uint32_t>> old_states;
                    struct RestoreStates{CombatSystemManagerEvents& manager;std::vector<std::pair<std::uint32_t,std::uint32_t>>& states;~RestoreStates(){for(auto [actor,state]:states)manager.SetActionState(actor,state);}} restore_states{start.ManagerEvents(),old_states};
                    std::int32_t expected_money{},expected_exp{};std::map<std::int32_t,std::uint32_t> expected_items;
                    const auto field=[](const OriginalCombatRecord& record,const std::string& name){
                        const auto* v=record.Find(name);if(!v)throw std::logic_error("M01 report field missing: "+name);
                        if(const auto* n=std::get_if<std::uint32_t>(v))return *n;
                        if(const auto* n=std::get_if<float>(v))return std::bit_cast<std::uint32_t>(*n);
                        throw std::logic_error("M01 report field is not numeric");
                    };
                    for(std::size_t n=0;n<roster.Monsters().size();++n){
                        const auto id=roster.MonsterActor(n);auto& model=*roster.Monsters()[n];old_states.emplace_back(id,start.ManagerEvents().ActionState(id));start.ManagerEvents().SetActionState(id,4u);
                        const auto& data=model.BaseProperties();const auto maximum=std::bit_cast<std::int32_t>(field(data,"MA_MAX_DROP_MONEY"));
                        const auto minimum=std::bit_cast<std::int32_t>(field(data,"MA_MIN_DROP_MONEY"));const auto roll=expected_rng.Next()%1000u;
                        const auto low=std::min(static_cast<float>(maximum),static_cast<float>(minimum));
                        const auto high=std::max(static_cast<float>(maximum),static_cast<float>(minimum));
                        expected_money=static_cast<std::int32_t>(static_cast<std::uint32_t>(pal4::TruncateSkillFloat(static_cast<double>(expected_money)+static_cast<double>(roll)*static_cast<double>(.001f)*(static_cast<double>(high)-static_cast<double>(low))+static_cast<double>(low))));
                        expected_exp+=model.CurrentStat(5u);
                        for(unsigned i=1;i<=4u;++i){const auto id_value=field(data,"MDT_"+std::to_string(i)+"_ID");if(!id_value)continue;
                            const auto chance=std::bit_cast<float>(field(data,"MDT_"+std::to_string(i)+"_RATE"));const auto item_roll=expected_rng.Next()%1000u;
                            if(std::isnan(chance) || static_cast<double>(item_roll)*static_cast<double>(.001f)<=static_cast<double>(chance))++expected_items[std::bit_cast<std::int32_t>(id_value)];}
                    }
                    const auto total=report_stats.Total();const auto rank=report_stats.Rank(std::bit_cast<std::int32_t>(total));
                    const auto report=PrepareChapterCombatReport(system,report_stats,start,skill_system);
                    Check(report.Word(0u)==std::bit_cast<std::uint32_t>(expected_money) && report.Word(4u)==total && report.Word(8u)==rank && report.Word(12u)==std::bit_cast<std::uint32_t>(expected_exp) && report.items[0]==expected_items && random.Index()==expected_rng.Index(),"M01 actual Monster report, drops and RNG");
                }
                {
                    struct StateServices final:ICombatMonsterStateServices {
                        ICombatSystemState& system;explicit StateServices(ICombatSystemState& s):system(s){}
                        ICombatSystemState& CanonicalState()override{return system;}
                        void MirrorLevel(CombatMonsterModel&,std::int32_t)override{throw std::logic_error("unexpected Monster mirror");}
                        void BecomeAlive(CombatMonsterModel&,std::uint32_t)override{throw std::logic_error("unexpected Monster alive");}
                    } state_services(scheduling);
                    CombatMonsterStateEvents monster_events(start.Registry(),router,scheduling,state_services);
                    CombatDeathStateReset property_reset(start.Registry(),skills,skill_system,monster_events);
                    const auto previous_action=skills.Property(player).QueryActionState();
                    property_reset.SetTurnProperty(player,1u);
                    Check(skills.Property(player).QueryActionState()==1u,
                          "Defend turn property did not set the real action state");
                    CombatActorTurnState turn_state(start.Registry(),start.ManagerEvents(),motion,skills,property_reset);
                    const auto before=start.ManagerEvents().TurnCount(player);
                    turn_state.Begin(player,motion.ActorImage(player));
                    bool queue_rejected{};
                    try{(void)pal4::ActorManagerCombatEvent::Handle(motion.ActorImage(player)+716u,turn_state,
                        static_cast<pal4::IActorManagerTurnAlphaRuntime&>(turn_state));}
                    catch(const std::logic_error& error){queue_rejected=std::string_view(error.what()).find("alpha reset requires")!=std::string_view::npos;}
                    turn_state.End();
                    Check(queue_rejected && skills.Property(player).QueryActionState()==0u && start.ManagerEvents().TurnCount(player)==before+1u &&
                          roster.Players()[0].model->TurnValue(0u)==0u && roster.Players()[0].model->TurnValue(1u)==0u,
                          "M01 real turn must write state before rejecting missing alpha queue");
                    start.ManagerEvents().SetTurnCount(player,before);
                    property_reset.SetTurnProperty(player,previous_action);
                }
                if(std::getenv("PAL4_TEST_COMBAT_GROWTH")){
                    const auto growth_database=ReadOriginalDatabasePackage(game_data);
                    ChapterCombatGrowth growth(start,skills,growth_database,player_data.upgrades,[player]{return player;});
                    CheckChapterCombatGrowthContract(growth,start,player,growth_database,player_data.upgrades);
                    std::cout<<"original M01 Player growth contract passed\n";
                }
                tutorial.Cancel();skills.RetireActor(player);
                joint_decoder=nullptr;
            }
            skill_system.Destroy();
        }
        const auto payload=system.Memory().Allocate(4u);
        system.Memory().WriteDword(payload,monster+pal4::ActorFacetEventRecord::kActorFacetOffset);
        start.ManagerEvents().SetProgress(monster,16.f);
        (void)router.Dispatch("me_moved_at_action_sequence",payload);
        Check(std::abs(monster_icon.getXPosition(CEGUI::Absolute)-(left+(right-left)*.25f))<=1.f,"M01 Monster movement event position");
        system.Memory().WriteDword(payload,player+pal4::ActorFacetEventRecord::kActorFacetOffset);
        start.ManagerEvents().SetProgress(player,48.f);
        (void)router.Dispatch("re_moved_at_action_sequence",payload);
        Check(std::abs(player_icon.getXPosition(CEGUI::Absolute)-(left+(right-left)*.75f))<=1.f,"M01 Player movement event position");
        player_icon.setAlpha(.25f);
        (void)router.Dispatch("ae_ui_select",payload);
        (void)router.Dispatch("ae_ui_unselect",0u);
        Check(std::abs(player_icon.getAlpha()-1.f)<.001f,"M01 Player selection alpha reset");
        bool wrongDomain=false;try{(void)router.Dispatch("me_moved_at_action_sequence",payload);}catch(const std::invalid_argument&){wrongDomain=true;}
        Check(wrongDomain,"M01 movement event accepted wrong actor domain");
        (void)system.Memory().Free(payload);
        (void)router.Dispatch("me_leave_stage",monster);
        Check(!monster_icon.isVisible(false) && stage->Stage().size()==1u,"M01 leave did not refresh UI");
        (void)router.Dispatch("me_join_stage",monster);
        Check(monster_icon.isVisible(false) && stage->Stage().size()==2u,"M01 rejoin did not refresh UI");
        glViewport(0,0,800,600);glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);session.render();
        std::vector<unsigned char> pixels(800u*600u*4u);glReadPixels(0,0,800,600,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
        bool drawn=false;for(std::size_t i=0;i<pixels.size();i+=4u)if(pixels[i]||pixels[i+1]||pixels[i+2]){drawn=true;break;}
        Check(glGetError()==GL_NO_ERROR && drawn,"M01 stage Combat UI did not render");
        ui.ShowTemplate(ChapterCombatUi::Page::Main,false);
        Check(ui.SequenceEventCount()==0u && ui.SelectionEventCount()==0u && router.SubscriptionCount()==baseline,"M01 UI stage subscription cleanup");
    }
    Check(egl.Restore(),"M01 UI SDL context restore");
    std::cout<<"original M01 stage Combat UI sequence and event lifecycle passed\n";
}
#endif

void StartActualM01Request(const std::filesystem::path& game_data,
                           const std::filesystem::path& request_path,
                           std::optional<std::uint32_t> seed) {
    (void)seed;
    SDL_setenv("SDL_VIDEODRIVER", "offscreen", 1);
    pal4::NativeScriptEventRouter router;
    System system;
    ChapterCombatSystemOwner combat_system;
    std::string graphics_error;
#ifdef PAL4_COMBAT_END_HOST_TEST
    EndFramePhases phases(combat_system);
    CombatEndOriginalGraphics graphics(game_data,combat_system,router,phases);
    auto* backend=&graphics.Backend();
#elif defined(PAL4_COMBAT_UI_STAGE_HOST)
    pal4::graphics::test::Host host_context(true);
    auto owned_backend=pal4::graphics::CreateLibrwHostBackend(pal4::graphics::test::Descriptor(host_context),graphics_error);
    auto* backend=owned_backend.get();
#else
    auto owned_backend = pal4::graphics::CreateOffscreenLibrwBackend(graphics_error);
    auto* backend=owned_backend.get();
#endif
    Check(backend!=nullptr, graphics_error.empty() ?
          "offscreen librw backend unavailable for original Player hands" :
          graphics_error);

    const auto database = ReadOriginalDatabasePackage(game_data);
    const auto combat_data = ReadOriginalCombatData(database);
    const auto player_data = ReadOriginalPlayerData(database);

    CombatWorldResources world_resources(game_data);
    world_resources.Load("M01");
    auto world_lease = world_resources.Borrow();
    const auto source = world_lease.Source();
    PlayerRoster players;
    players.Prepare(player_data.roles, player_data.upgrades, [&](std::string_view name) {
        return source->ReadOriginalActorResource(
            "gamedata\\PALActor\\" + std::string(name) + "\\", name, {}, true);
    });
    PlayerEquipment inventory(players, player_data.equipment);
#ifdef PAL4_COMBAT_END_HOST_TEST
    std::unique_ptr<Inventory> saved_inventory;
    std::unique_ptr<GameDataEntries> saved_game;
    if(std::getenv("PAL4_TEST_PRODUCTION_BATTLE")){
        const auto* save_root=std::getenv("PAL4_TEST_SAVE_ROOT");
        if(!save_root || !*save_root)throw std::invalid_argument("production Combat requires PAL4_TEST_SAVE_ROOT with an original save");
        std::int32_t slot{};
        if(const auto* text=std::getenv("PAL4_TEST_SAVE_SLOT")){
            const auto end=text+std::char_traits<char>::length(text);
            const auto parsed=std::from_chars(text,end,slot);
            if(parsed.ec!=std::errc{} || parsed.ptr!=end || slot<0)throw std::invalid_argument("invalid PAL4_TEST_SAVE_SLOT");
        }
        const auto snapshot=ReadGameSaveSnapshot(save_root,slot,database.properties,player_data.equipment);
        saved_inventory=std::make_unique<Inventory>(database.properties);
        saved_inventory->RestoreSaveState(snapshot.inventory);
        inventory.Stock().RestoreSaveState(snapshot.equipment);
        RestorePlayerManagerEquipmentState(snapshot.after_inventory.player_manager,players,inventory);
        saved_game=std::make_unique<GameDataEntries>();saved_game->InitializeCoreDefaults();
        for(std::uint32_t index=0;index<snapshot.game_data.entries.size();++index)
            saved_game->Set(index,snapshot.game_data.entries[index]);
        std::cout<<"production Combat original save slot="<<slot<<" restored inventory and game data\n";
    }
#endif

    ChapterCombatRuntime* active{};
    ChapterCombatRuntime requests(
        [] { return std::optional<std::int32_t>{1}; },
        [](std::string_view value) { return std::string(value); },
        [](std::uint32_t) {},
        [&](std::uint32_t state, std::uint32_t handle) {
            Check(state == 3u, "request did not enter PALIV_COMBAT");
            active->AssignRequest(handle);
        });
    active = &requests;
    TiXmlDocument document(request_path.string().c_str());
    Check(document.LoadFile(), "captured M01 combat request did not parse");
    const auto* request = document.RootElement();
    Check(request && request->Attribute("CombatScene") &&
          std::string(request->Attribute("CombatScene")) == "combatWorld" &&
          request->Attribute("CombatArea") &&
          std::string(request->Attribute("CombatArea")) == "M01",
          "captured request does not target combatWorld/M01");
    std::uint32_t controlled_magic{};
#ifdef PAL4_COMBAT_END_HOST_TEST
    if(std::getenv("PAL4_TEST_ORIGINAL_MAGIC"))if(const auto* text=std::getenv("PAL4_TEST_ORIGINAL_MAGIC_ID")){
        const std::string value(text);Check(value=="5702" || value=="5701","unsupported controlled chapter Magic");controlled_magic=value=="5702"?5702u:5701u;
    }
#endif
    const std::vector<std::pair<int,int>> expected_monsters=controlled_magic?
        std::vector<std::pair<int,int>>{{controlled_magic==5702u?2579:2602,1},{2580,0},{2580,2}}:
        std::vector<std::pair<int,int>>{{2501,1},{2501,1}};
    std::size_t request_index{};
    for (const auto* child = request->FirstChildElement("CbMonster"); child;
         child = child->NextSiblingElement("CbMonster")) {
        int id{}, position{}, state{};
        Check(request_index<expected_monsters.size() &&
              child->QueryIntAttribute("MonsterId", &id) == TIXML_SUCCESS && id == expected_monsters[request_index].first &&
              child->QueryIntAttribute("CombatPosition", &position) == TIXML_SUCCESS && position == expected_monsters[request_index].second &&
              child->QueryIntAttribute("MonsterAbState", &state) == TIXML_SUCCESS && state == 0,
              "captured M01 Monster fields differ");
        ++request_index;
    }
    Check(request_index==expected_monsters.size(),"M01 request monster count differs");
    requests.DispatchCombat(3u, *request);

    StatEvents stats;
#if defined(PAL4_COMBAT_UI_STAGE_TEST) || defined(PAL4_COMBAT_END_HOST_TEST)
    CombatPlayerStateEvents player_state_events(router);
#endif
    CombatPlayerHandModels hands(*backend, source);
    CombatPlayerEquipment player_activation(hands, []{return 120300;});
    std::array<CombatRoster::PlayerBinding, 4> bindings{};
    for (std::size_t i = 0; i < players.Slots().size(); ++i) {
        if (!players.Slots()[i].inventory_enabled) continue;
        bindings[i] = {players.Slots()[i].role.Text("RA_MODEL"),
#if defined(PAL4_COMBAT_UI_STAGE_TEST) || defined(PAL4_COMBAT_END_HOST_TEST)
                       &player_state_events.Receiver(static_cast<std::uint32_t>(i),stats),
#else
                       &stats,
#endif
                       &player_activation};
    }
    Platform platform;
#ifdef PAL4_COMBAT_END_HOST_TEST
    platform.system=&combat_system;system.frame=&combat_system.Frame();system.owner=&combat_system;
#endif
    platform.frame.phase = 7u; // 574FD0 constructs the System in phase 7.
    ModelLifecycle model_lifecycle;
    RenderBindings render_bindings;
#ifdef PAL4_COMBAT_PHYSICAL_TEST
    render_bindings.backend=backend;
#ifdef PAL4_COMBAT_END_HOST_TEST
    render_bindings.actual_scene=&graphics.Renderer();
    model_lifecycle.actual_scene=&graphics.Renderer();
#endif
#endif
    WorldModels world_models(render_bindings);
#ifdef PAL4_COMBAT_END_HOST_TEST
    world_models.actual_scene=&graphics.Renderer();
#endif
#ifdef PAL4_COMBAT_PHYSICAL_TEST
    std::ifstream effect_stream(ResolveOriginalPath(game_data/"effect.cpk"),std::ios::binary);
    PackageReader effect_package(effect_stream);
    EffectMemberReader effect_read=[&](auto name)->std::optional<std::vector<std::uint8_t>>{
        if(!effect_package.Find(name))return {};
        return effect_package.Read(name);
    };
    EffectDocuments effect_documents(effect_read);EffectTextures effect_textures(effect_read);
    GameplayCrtRandom particle_random;EffectRangeRandom effect_ranges(1u);ParticleCounts particles;EffectObjectCounts objects;
    PhysicalSoundFallback sound_fallback;
    SoundServices physical_sound(sound_fallback,1,[&](auto name){return ReadOriginalSound(game_data,name);});
    EffectAudio effect_audio(physical_sound);
#ifdef PAL4_COMBAT_END_HOST_TEST
    std::unique_ptr<pal4::graphics::LibrwEffectCameraObjectHostFactory> camera_hosts;
#endif
    EffectPlayback effect_playback([&](auto name){return ReadEffectPlan(*effect_documents.Load(name));},
        effect_textures,particle_random,particles,objects,&effect_audio,&effect_ranges);
    CombatActorManagerIdentity physical_manager(combat_system,effect_playback);
    auto* physical_device=dynamic_cast<pal4::graphics::LibrwDevice*>(&backend->device());
    Check(physical_device!=nullptr,"Physical fixture requires the live librw device");
#ifdef PAL4_COMBAT_END_HOST_TEST
    camera_hosts=std::make_unique<pal4::graphics::LibrwEffectCameraObjectHostFactory>(
        pal4::graphics::LibrwEffectCameraObjectBindings{*physical_device,0u,effect_playback.GroupToken(),objects.cylinders,nullptr});
    effect_playback.BindCameraHosts(*camera_hosts);
#endif
    pal4::graphics::LibrwCombatScreenCatalog physical_catalog(combat_system,physical_manager,*physical_device);
    physical_catalog.Initialize();
    pal4::RandomNumberGenerator physical_random;
    CombatSkillSystemOwner::TimeSource time_source;
    if(seed)time_source=[value=*seed]{return value;};
    CombatSkillSystemOwner physical_skills(combat_data,physical_random,std::filesystem::temp_directory_path(),std::move(time_source));
    (void)physical_skills.Construct();system.touch_skill=[&]{(void)physical_skills.SkillSystemAddress();};
    std::cout<<"Physical SkillSystem initial seed="<<physical_skills.Seed()<<" rng_index="<<physical_random.Index()<<'\n';
    PhysicalStartHost physical_host;
    CombatActorStartFactory actor_start_factory(physical_skills,physical_random,players,physical_host);
#else
    ActorStartFactory actor_start_factory(stats);
#endif
#ifdef PAL4_COMBAT_END_HOST_TEST
    Sound3dServices spatial_sound(1u,[&](auto name){return ReadOriginalSound(game_data,name);});
    OpenAlSound3d openal(OpenAlDistanceModel::inverse_clamped,[&](auto generation,auto handle,auto event){(void)spatial_sound.Event(generation,handle,event);});
    OpenAlCombatListener listener(openal);
    CombatStartOriginalInput input(combat_system,graphics,router);
    auto prepare_formulas=CombatFormulaCatalog::ReadFromGameData(game_data);
    CombatStartOriginalPrepare payload(combat_system,physical_manager,effect_playback,particle_random,prepare_formulas,physical_random,router);
    CombatStartReadyOwner ready(platform,combat_system.Frame(),router,input,payload,listener);
#else
    ReadyInput input;
    ReadyListener listener;
    ReadyPayload payload(router);
    bool prepare_received{};
    payload.subscription=router.Subscribe(router.Key("combat_prepare"),1u,[&](std::uint32_t token) {
        Check(token==1u && payload.value==0 && platform.frame.phase==1u &&
              input.Installed() && !listener.reset, "Ready order or Prepare payload mismatch");
        prepare_received=true;
    });
    CombatStartReadyOwner ready(platform, platform.frame, router, input, payload, listener);
#endif
    CombatStartOwner start(requests, ready, combat_data, players,
        inventory.Instances(), bindings,
        [&](const Actor& actor) { return render_bindings.Create(actor); },
        model_lifecycle, world_models, world_models,
        router, system, actor_start_factory, &combat_system);
#ifdef PAL4_COMBAT_END_HOST_TEST
    graphics.BindStart(start);bool graphics_bound=true;
    input.BindStart(start);payload.BindStart(start);
#endif
    const auto manager_token=start.ManagerEvents().Address();
    Check(manager_token && manager_token!=combat_system.Token() &&
          combat_system.ReadWord(combat_system.Token()+396u)==manager_token,
          "System member396 did not publish the early actual manager");
    ready.BindStartOwner(start);
    {
        unsigned rollbacks{};
        ready.BindStagedRoster([]{throw std::runtime_error("original ready failure");},
            [&]{++rollbacks;throw std::runtime_error("secondary rollback failure");});
        bool original_seen{};
        try { (void)ready.CommitReady(0); }
        catch(const std::runtime_error& error) { original_seen=std::string_view(error.what())=="original ready failure"; }
        Check(original_seen && rollbacks==1u,"Ready rollback did not preserve original failure");
        ready.UnbindStagedRoster();
    }
#ifdef PAL4_COMBAT_PHYSICAL_TEST
    CombatActorEffectOwner physical_actor_effects(start.Registry(),effect_playback,router,combat_system.Memory());
    physical_host.effects=&physical_actor_effects;
#else
    actor_start_factory.owner = &start;
#endif
    start.BindWorldResources(world_lease);

#ifdef PAL4_COMBAT_END_HOST_TEST
    std::unique_ptr<pal4::graphics::LibrwCombatMatFxServices> early_matfx;
    std::unique_ptr<ChapterCombatColdOwner> early_cold;
    std::unique_ptr<ChapterCombatActorVisualEvents> early_visuals;
    pal4::CeguiSystemState early_coordinates;
    unsigned early_hp_events{},early_hp_activities{};
    if(std::getenv("PAL4_TEST_EARLY_CONSOLE")){
        pal4::CeguiSystemInitializer::ConfigureCoordinateTransform(early_coordinates,800,600);
        early_matfx=std::make_unique<pal4::graphics::LibrwCombatMatFxServices>(graphics.Backend(),graphics.Camera(),combat_system.Memory(),combat_system.Token());
        early_cold=std::make_unique<ChapterCombatColdOwner>(combat_system,physical_skills,router,*early_matfx,game_data,
            [&](std::uint32_t console,std::uint32_t callback,std::uint32_t payload){
                if(console!=early_cold->GetConsole() || !early_visuals)throw std::logic_error("early Combat console visual is unavailable");
                const bool hp=callback==0x5404b0u && actor_start_factory.MonsterEvents().OwnsCurrentPayload(payload) &&
                    actor_start_factory.MonsterEvents().Record(payload).index==7u;
                const auto actor=hp?actor_start_factory.MonsterEvents().Record(payload).actor:0u;
                if(hp)++early_hp_events;
                early_visuals->DispatchConsole(callback,payload);
                if(hp && early_visuals->ActivityCount(actor)>0u)++early_hp_activities;
            });
        early_cold->SubscribeConsoleEvents(early_cold->GetConsole());
        start.BindPreActorUi([&]{
            early_visuals=std::make_unique<ChapterCombatActorVisualEvents>(combat_system,start,actor_start_factory.MonsterEvents(),
                router,graphics.Camera(),graphics.Backend().device(),graphics.UiSession(),
                [&](const auto& point){return early_coordinates.TransformMouseCoordinates(point);});
            early_visuals->BindPlayerEvents(player_state_events);
        },[&]{early_visuals.reset();});
    }
#endif

    auto cleanup = [&] {
#ifdef PAL4_COMBAT_PHYSICAL_TEST
#ifdef PAL4_COMBAT_END_HOST_TEST
        input.Close();payload.Close();
#endif
        effect_playback.Clear();
        physical_actor_effects.ClearOwnedEffects();
        if(start.StageEntry()){
            ChapterCombatRosterRetirement retirement(start,actor_start_factory,physical_actor_effects);
            retirement.Run();
        }
        physical_actor_effects.RetireAll();
        start.ClearWorldResources();
#ifdef PAL4_COMBAT_END_HOST_TEST
        if(graphics_bound){graphics.UnbindStart();graphics_bound=false;}
#endif
        world_lease={};world_resources.Reset();
        if(requests.AssignedRequest())requests.ClearAssignedRequest();
#else
        if (auto* stage = start.StageEntry()) {
            const auto player_stage = stage->PlayerStage();
            for (const auto actor : player_stage) {
                if (!start.Registry().Contains(actor)) continue;
                auto& player = start.Registry().Player(actor);
                if (player.Cache().Active()) stage->LeavePlayer(actor);
                if (std::find(stage->PlayerStage().begin(),
                              stage->PlayerStage().end(), actor) !=
                    stage->PlayerStage().end())
                    (void)router.Dispatch("re_leave_stage", actor);
            }
            while (!stage->Stage().empty()) {
                const auto actor = stage->Stage().back();
                if (start.Registry().Contains(actor) &&
                    start.Registry().Kind(actor) == CombatActorKind::monster) {
                    auto& model = start.Registry().Monster(actor);
                    if (model.ModelBinding().Attached())
                        model.ModelBinding().Detach();
                }
                (void)router.Dispatch("me_leave_stage", actor);
            }
        }
        model_lifecycle.inactive = true;
        start.RetireAfterLeave();
        start.ClearWorldResources();
        world_lease = {};
        world_resources.Reset();
        if (requests.AssignedRequest()) requests.ClearAssignedRequest();
#endif
    };
    std::exception_ptr original_failure;
    try {

#ifdef PAL4_COMBAT_END_HOST_TEST
    auto active_prepare_camera=graphics.Camera().Activate();
    std::string prepare_camera_error;
    Check(graphics.Backend().device().setCamera(graphics.Camera().RenderPose(800.f/600.f),prepare_camera_error),
          "Combat prepare camera setup: "+prepare_camera_error);
#endif
    Check(pal4::CombatSystemStart::StartWithServices(requests.AssignedRequest(), 0u, start),
          "original M01 request did not finish portable Ready");
#ifdef PAL4_COMBAT_END_HOST_TEST
    if(early_cold){
        Check(early_hp_events && early_hp_activities,"original JoinStage HP event did not create an actor visual activity");
        early_visuals->SynchronizeRoster();
        ChapterCombatGameStats game_stats(combat_system,combat_data,router);
        CombatActorStateQueries queries(actor_start_factory.Skills());
        struct MotionFields final:ICombatStatsMotionFields {
            CombatActorStateQueries& queries;CombatSystemManagerEvents& manager;
            MotionFields(CombatActorStateQueries& q,CombatSystemManagerEvents& m):queries(q),manager(m){}
            std::uint32_t SecondaryMotionState(std::uint32_t actor)override{return queries.SecondaryState(actor);}
            std::uint32_t Metric832(std::uint32_t actor)override{return manager.TurnCount(actor);}
        } motion_fields(queries,start.ManagerEvents());
        ChapterCombatStatsActors stats(start,combat_system,game_stats,actor_start_factory.Skills(),router,motion_fields);
        early_visuals->BindStats(stats);
        const auto player=start.StageEntry()->PlayerStage().front();const auto monster=start.StageEntry()->Stage().front();
        const auto before=early_visuals->ActivityCount(monster);
        (void)stats.DispatchActorEvent("ae_attack_missed",player,monster);
        Check(early_visuals->ActivityCount(monster)>before,"same visual owner did not process a later typed battle event");
        auto& player_model=start.Registry().Player(player);
        const auto hp=player_model.CurrentStat(7u);Check(hp>1,"early Player visual contract requires living HP");
        const auto player_before=early_visuals->ActivityCount(player);
        (void)player_model.SetCurrentStat(7u,hp-1);
        Check(early_visuals->ActivityCount(player)>player_before,"same visual owner did not process typed Player HP loss");
        (void)player_model.SetCurrentStat(7u,hp);
        early_visuals->UnbindStats(stats);stats.Close();
        early_cold->UnsubscribeConsoleEvents();start.UnbindPreActorUi();early_visuals->Close();early_visuals.reset();early_cold.reset();early_matfx.reset();
        std::cout<<"original JoinStage early HP and bound battle visual contract passed\n";
    }
#endif
#ifndef PAL4_COMBAT_END_HOST_TEST
    Check(prepare_received && listener.reset && !payload.value,
          "Ready did not dispatch, retire its payload, and reset the listener");
#else
    for(unsigned i=0;combat_system.Frame().phase==1u && i<3600u;++i){
        effect_playback.Advance(1.f/60.f);
        camera_hosts->ApplyPendingCameraOverrides(graphics.Backend().device());
    }
    Check(combat_system.Frame().phase==2u,"original Combat preparation did not complete");
#endif
#ifndef PAL4_COMBAT_PHYSICAL_TEST
    Check(actor_start_factory.manager_seen &&
          actor_start_factory.manager_seen == &start.ManagerEvents() &&
          start.StageEntry() != nullptr,
          "factory manager/stage owners were not published after initialization");
#else
    Check(start.StageEntry()!=nullptr,"production factory did not create Combat stage");
    VerifyCombatActorStartFactoryActive(actor_start_factory,start,players);
#endif

#ifdef PAL4_COMBAT_UI_STAGE_TEST
    VerifyOriginalCombatUiStage(game_data,start,combat_system,router,combat_data,player_data,system,players,player_state_events);
#endif

    auto& roster = start.Roster();
    for (const auto& monster : roster.Monsters()) monster->Playback().Advance(0.016f);
    roster.Players()[0].model->Playback().Advance(0.016f);
    Check(render_bindings.animation_events > 0u,
          "Combat ActorPlayback bypassed its pre-bound animation consumer");
    const auto original_monster_model = [](const CombatMonsterModel& monster) {
        const auto* value = monster.BaseProperties().Find("MA_MODEL");
        if (!value) return std::string("<missing>");
        const auto* text = std::get_if<std::string>(value);
        return text ? *text : std::string("<non-string>");
    };
    std::ostringstream monster_diagnostic;
    bool original_monsters_match = roster.Monsters().size() == expected_monsters.size()
#ifndef PAL4_COMBAT_PHYSICAL_TEST
        &&
        actor_start_factory.services &&
        actor_start_factory.services->requested_slots ==
            std::vector<std::uint32_t>{1u, 6u}
#endif
        ;
    if(roster.Monsters().size()==expected_monsters.size())for(std::size_t i=0;i<expected_monsters.size();++i)
        original_monsters_match=original_monsters_match && roster.Monsters()[i]->Id()==expected_monsters[i].first &&
            roster.Monsters()[i]->Slot()==static_cast<std::uint32_t>(!controlled_magic && i==1u?0:expected_monsters[i].second);
    if (!original_monsters_match) {
        monster_diagnostic << "captured M01 request did not create its two original Monster entries"
            << "; count=" << roster.Monsters().size() << "; requested_slots=";
#ifndef PAL4_COMBAT_PHYSICAL_TEST
        if (!actor_start_factory.services) {
            monster_diagnostic << "<no actor-start services>";
        } else {
            for (const auto slot : actor_start_factory.services->requested_slots)
                monster_diagnostic << slot << ',';
        }
#endif
        for (std::size_t index = 0; index < roster.Monsters().size(); ++index) {
            auto& monster = *roster.Monsters()[index];
            const auto token = start.Registry().Find(monster);
            monster_diagnostic << "; monster[" << index << "] id=" << monster.Id()
                << " slot=" << monster.Slot() << " ma_model="
                << original_monster_model(monster) << " playback_model="
                << monster.Playback().ModelName() << " token=";
            if (token) {
                monster_diagnostic << *token << " registry_kind="
                    << static_cast<unsigned>(start.Registry().Kind(*token))
                    << " registry_model_id="
                    << start.Registry().Monster(*token).Id() << " staged="
                    << (std::find(start.StageEntry()->Stage().begin(),
                                 start.StageEntry()->Stage().end(), *token) !=
                       start.StageEntry()->Stage().end());
            } else {
                monster_diagnostic << "<unregistered>";
            }
        }
        throw std::runtime_error(monster_diagnostic.str());
    }
    for (std::size_t index = 0; index < roster.Monsters().size(); ++index) {
        auto& monster = *roster.Monsters()[index];
        const auto token = start.Registry().Find(monster);
        const auto expected_model = original_monster_model(monster);
        const bool is_staged = token &&
            std::find(start.StageEntry()->Stage().begin(),
                      start.StageEntry()->Stage().end(), *token) !=
            start.StageEntry()->Stage().end();
        if (!token || start.Registry().Kind(*token) != CombatActorKind::monster ||
            &start.Registry().Monster(*token) != &monster || !is_staged ||
            expected_model == "<missing>" || expected_model == "<non-string>" ||
            monster.Playback().ModelName() != expected_model) {
            std::ostringstream detail;
            detail << "MonsterId 2501 actor token/model mismatch at index " << index
                   << ": id=" << monster.Id() << " token=";
            if (token) detail << *token; else detail << "<unregistered>";
            detail << " ma_model=" << expected_model << " playback_model="
                   << monster.Playback().ModelName() << " staged=" << is_staged;
            throw std::runtime_error(detail.str());
        }
    }
    const auto expected_players=static_cast<std::size_t>(std::count_if(players.Slots().begin(),players.Slots().end(),
        [](const auto& slot){return slot.inventory_enabled;}));
    Check(!roster.Players().empty() && roster.Players().size()==expected_players && roster.Players()[0].model->RoleId() ==
          players.Slots()[roster.Players()[0].source_index].role.Number("ROLE_ID"),
          "original PlayerRoster did not produce the live Combat Player owner");
    Check(roster.Players()[0].model->Cache().Current().resources != nullptr,
          "M01 Player cache did not own its actual weapon renderer child");
    std::ostringstream world_diagnostic;
    world_diagnostic<<"shared Start world ownership: scene="<<(start.WorldScene()!=nullptr)
        <<" leased_world="<<(start.WorldScene() && &start.WorldScene()->World()==&world_lease.World())
        <<" models="<<(start.WorldScene()?start.WorldScene()->ModelCount():0u)
        <<" members="<<world_models.members.size()<<" created="<<render_bindings.created
        <<" root_events="<<render_bindings.root_events<<" transform_events="<<render_bindings.transform_events
        <<" collection_resets="<<platform.collection_resets<<" roster_clears="<<platform.roster_clears
        <<" manager_inits="<<platform.manager_inits;
#ifndef PAL4_COMBAT_PHYSICAL_TEST
    world_diagnostic<<" prepared_monsters="<<actor_start_factory.services->prepared_monsters.size()
        <<" player_sources="<<actor_start_factory.services->player_sources;
#endif
    Check(start.WorldScene() && &start.WorldScene()->World() == &world_lease.World() &&
          start.WorldScene()->ModelCount() == expected_monsters.size()+expected_players && world_models.members.size() == expected_monsters.size()+expected_players &&
          render_bindings.created == expected_monsters.size()+expected_players && (render_bindings.root_events + render_bindings.transform_events) > 0u &&
#ifndef PAL4_COMBAT_PHYSICAL_TEST
          actor_start_factory.services->prepared_monsters.size() == 2u &&
          actor_start_factory.services->player_sources == 1u &&
#endif
          platform.collection_resets == 1u && platform.roster_clears == 1u &&
          platform.manager_inits == 1u,
          world_diagnostic.str());

    auto* stage = start.StageEntry();
    Check(stage != nullptr, "Combat Start did not construct its stage owner");
#ifdef PAL4_COMBAT_PHYSICAL_TEST
    TestPhysicalFromOriginalStart(start,combat_system,actor_start_factory,physical_skills,physical_random,
        router,combat_data,game_data,effect_playback,physical_sound,physical_actor_effects,physical_manager,physical_catalog
#ifdef PAL4_COMBAT_END_HOST_TEST
        ,graphics,input,payload,players,inventory,player_state_events,database,player_data.upgrades,saved_game.get(),saved_inventory.get()
#endif
        );
#ifndef PAL4_COMBAT_END_HOST_TEST
    VerifyActorEffectOwnerOriginal(physical_actor_effects,start.Registry(),effect_playback,router,
        combat_system.Memory(),stage->Stage().front(),actor_start_factory.Motion().ActorImage(stage->Stage().front()));
#endif
    model_lifecycle.inactive=true;
    cleanup();
    VerifyCombatActorStartFactoryRetired(actor_start_factory,start);
#else
    const auto player_actor = roster.Players()[0].actor;
    {
        auto& manager=start.ManagerEvents();
        auto formulas=CombatFormulaCatalog::ReadFromGameData(game_data);
        pal4::RandomNumberGenerator rng;
        const auto token=payload.Publish(1);
        CombatSystemManagerAoERuntime aoe(start.Registry(),manager,formulas,rng,[&](std::uint32_t word){
            Check(word==token && payload.value.has_value(),"AoE read a foreign StartType token");
            return *payload.value;
        });
        CombatSystemManagerAoEEventOwner events(manager.Address(),router,aoe);
        // Drive only this mode-3 callback after Ready so the earlier test
        // subscriber's fixture ordering remains independent of this slice.
        aoe.BeginPreparePayload(token);
        (void)pal4::SystemManagerAoE::Distribute(manager.Address(),token,aoe);
        aoe.EndPreparePayload();
        payload.Release(token);
        Check(rng.Index()==4u && manager.Progress(player_actor)==64.f,
              "M01 AoE did not use one base draw, three actor draws and the player group override");
        for(const auto& monster:roster.Monsters()) {
            const auto actor=start.Registry().Find(*monster);
            Check(actor && std::isfinite(manager.Progress(*actor)) && manager.Progress(*actor)!=64.f,
                  "M01 monster action progress was not distributed");
        }
        (void)router.Dispatch("combat_start",0u);
        events.Close();
        std::cout<<"original M01 AoE rates, RNG draws and combat_start passed\n";
    }
    Check(start.ManagerEvents().Count()>0u,"scheduler reset fixture has no objects");
#ifdef PAL4_COMBAT_UI_STAGE_TEST
    if(std::getenv("PAL4_TEST_PLAYER_WRITEBACK")) {
        TestOriginalPlayerWriteback(start.Roster(),players,inventory.Instances());
        std::cout<<"original M01 Player writeback slice passed\n";
    }
    if(std::getenv("PAL4_TEST_SCENE_PASSIVE_WRITEBACK")) {
        pal4::RandomNumberGenerator passive_random;
        CombatSkillSystemOwner passive_system(combat_data,passive_random,std::filesystem::temp_directory_path(),[]{return 123u;});
        (void)passive_system.Construct();
        {
            CombatSkillExecution passive_execution(passive_system,start.Registry(),router,passive_random);
            TestOriginalPassivePlayerWriteback(start.Roster(),players,inventory,combat_data,passive_system);
        }
        passive_system.Destroy();
        std::cout<<"original M01 nonempty Player passive writeback slice passed\n";
    }
#endif
    model_lifecycle.inactive = true;
    EmptyEffectCleanup effect_cleanup;
    std::vector<std::uint32_t> expected_retirement;
    for(const auto& entry:start.Roster().Players())expected_retirement.push_back(entry.actor);
    for(std::size_t i=0;i<start.Roster().Monsters().size();++i)expected_retirement.push_back(start.Roster().MonsterActor(i));
    ChapterCombatRosterRetirement retirement(start,[&](std::uint32_t actor){return effect_cleanup.Resolve(actor);});
    const auto early=start.Roster().MonsterActor(0u);
    retirement.ReleaseActor(early);
    retirement.ReleaseActor(early);
    Check(effect_cleanup.completed==std::vector<std::uint32_t>{early} &&
          std::find(start.StageEntry()->Stage().begin(),start.StageEntry()->Stage().end(),early)==start.StageEntry()->Stage().end(),
          "individual Combat actor retirement repeated or remained staged");
    expected_retirement.erase(std::find(expected_retirement.begin(),expected_retirement.end(),early));
    expected_retirement.insert(expected_retirement.begin(),early);
    retirement.Run();retirement.Run();
    Check(effect_cleanup.completed==expected_retirement && start.ManagerEvents().Count()==0u &&
          start.ManagerEvents().Address()==manager_token && combat_system.ReadWord(combat_system.Token()+396u)==manager_token,
          "52DE40 roster retirement order or scheduler cleanup failed");
    start.ClearWorldResources();
    Check(start.ManagerEvents().Address()==manager_token, "first stage retirement changed manager identity");
    start.BindWorldResources(world_lease);
    start.LoadWorld("combatWorld", "M01");
    start.InitializeGameManager();
    Check(start.StageEntry() && start.ManagerEvents().Address()==manager_token &&
          actor_start_factory.manager_seen==&start.ManagerEvents(),
          "new stage did not rebind the existing manager");
    cleanup();
    Check(start.ManagerEvents().Address()==manager_token &&
          combat_system.ReadWord(combat_system.Token()+396u)==manager_token,
          "stage retirement destroyed the persistent SystemManager");
    Check(start.Registry().Size() == 0u && world_models.members.empty() &&
          actor_start_factory.retired_monsters == 2u &&
          actor_start_factory.retired_players == 1u &&
          actor_start_factory.created == 2u && actor_start_factory.destroyed == 2u &&
          !start.WorldScene() &&
          world_models.prepares == 2u && world_models.releases == 2u &&
          render_bindings.LiveCount() == 0u,
          "real M01 actor/model owners did not retire before world lease release");
#endif
    } catch (...) {
        original_failure = std::current_exception();
        try { std::rethrow_exception(original_failure); }
        catch (const std::exception& error) { std::cerr<<"M01 failure before cleanup: "<<error.what()<<std::endl; }
        catch (...) { std::cerr<<"M01 failure before cleanup: non-standard exception"<<std::endl; }
    }
    if (original_failure) {
        try {
            cleanup();
        } catch (...) {
            std::string cleanup_message = "non-standard exception";
            try {
                throw;
            } catch (const std::exception& cleanup_error) {
                cleanup_message = cleanup_error.what();
            } catch (...) {
            }
            std::string original_message = "non-standard exception";
            try {
                std::rethrow_exception(original_failure);
            } catch (const std::exception& original_error) {
                original_message = original_error.what();
            } catch (...) {
            }
            std::throw_with_nested(std::runtime_error(
                "M01 Start fixture cleanup failed after original failure '" +
                original_message + "': " + cleanup_message));
        }
        std::rethrow_exception(original_failure);
    }
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc != 3 && argc != 4)
            throw std::invalid_argument("expected <original-gamedata> <captured-request.xml> [seed]");
        std::optional<std::uint32_t> seed;
        if(argc==4){
            std::uint32_t value{};const std::string_view text(argv[3]);
            const auto result=std::from_chars(text.data(),text.data()+text.size(),value);
            if(result.ec!=std::errc{} || result.ptr!=text.data()+text.size())throw std::invalid_argument("invalid unsigned seed");
            seed=value;
        }
        StartActualM01Request(argv[1], argv[2],seed);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
