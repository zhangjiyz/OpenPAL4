#ifdef PAL4_COMBAT_SCENE_HOST
#include "../../../tools/portable/librw_host_probe/native_host_fixture.h"
#else
#include "render/librw/librw_backend.h"
#endif
#include "core/combat/request_config.h"
#include "core/combat/runtime.h"
#include "core/combat/model_lifecycle.h"
#include "core/combat/system_owner.h"
#include "core/combat/combat_actor_start.h"
#include "core/combat/combat_actor_renderables.h"
#include "core/characters/native_animation_event_queue_runtime.h"
#include "core/combat/combat_frame_owner.h"
#include "core/combat/combat_scene_render.h"
#include "core/combat/combat_target_input_owner.h"
#include "core/combat/combat_monster_model.h"
#include "core/characters/actor_dff_source.h"
#include "core/compat/rw_math_compat.h"
#include "core/combat/combat_system_start_render.h"
#include "core/combat/combat_player_equipment.h"
#include "core/combat/combat_system_manager_events.h"
#include "core/combat/combat_world_resources.h"
#include "core/combat/original_combat_data.h"
#include "core/characters/original_player_data.h"

#include <tinyxml.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace pal4::portable;
namespace pal4::portable {void TestCombatHookOriginalLtm(RenderBackend&,ArenaSource&);}
namespace {
void Check(bool value, const std::string& message) {
    if (!value) throw std::runtime_error(message);
}

std::string CurrentExceptionText() {
    try {
        throw;
    } catch (const std::exception& error) {
        return error.what();
    } catch (...) {
        return "unknown cleanup failure";
    }
}

class CleanupGuard final {
public:
    explicit CleanupGuard(std::function<void()> cleanup)
        : cleanup_(std::move(cleanup)) {}
    CleanupGuard(const CleanupGuard&) = delete;
    CleanupGuard& operator=(const CleanupGuard&) = delete;
    ~CleanupGuard() {
        if (!active_) return;
        try {
            cleanup_();
        } catch (...) {
            std::cerr << "Combat fixture cleanup after primary failure also failed: "
                      << CurrentExceptionText() << '\n';
        }
    }
    void Run() {
        try {
            cleanup_();
        } catch (...) {
            active_ = false;
            throw;
        }
        active_ = false;
    }

private:
    std::function<void()> cleanup_;
    bool active_{true};
};

struct StatEvents final : ICombatLiveStatEvents {
    void MirrorCurrentStat4(std::int32_t) override {}
    void HealthStateChanged(std::int32_t, std::int32_t) override {}
    void BecameAlive() override {}
    void CurrentStatChanged(std::uint32_t, std::int32_t, std::int32_t) override {}
};
struct NoActivities final : pal4::IAnimationEventQueueActivityRuntime {
    void DeleteAnimation(std::uint32_t) override{throw std::logic_error("unexpected Combat activity");}
    void AdvanceAnimation(std::uint32_t,float) override{throw std::logic_error("unexpected Combat activity");}
    void CallAnimationEvent(std::uint32_t,std::uint32_t) override{throw std::logic_error("unexpected Combat activity");}
    std::uint32_t AnimationFinished(std::uint32_t) override{throw std::logic_error("unexpected Combat activity");}
};
struct Skills final : ICombatSkillRemovalEvents {
    void SkillRemoved(const CombatOwnedSkill&) override {
        throw std::logic_error("unexpected passive skill during render fixture setup");
    }
};
struct Equipment final : IPlayerCacheActivation {
    ICombatPlayerHandModels& hands;
    explicit Equipment(ICombatPlayerHandModels& value) : hands(value) {}
    void RefreshEquipment(CombatPlayerModel& player,
                          ICombatSceneModel& model) override {
        CombatPlayerEquipment refresh(hands, []{return 120300;});
        refresh.RefreshEquipment(player, model);
    }
};
struct System final : ICombatSchedulingContext {
    std::uint32_t target{2501u}, state{1u};
    std::uint32_t TargetId() const override { return target; }
    void SetState(std::uint32_t value) override { state = value; }
    std::uint32_t CombatState() const override { return state; }
    void TouchSkillSystem() override {}
    void TouchGlobalSystem() override {}
};
struct TargetInputState final : ICombatTargetInputState {
    bool enabled{true};
    bool InputEnabled() const override { return enabled; }
};
struct RenderCallbackSlot final : pal4::ICombatSystemStartRenderRuntime {
    std::uint32_t callback{0x13572468u}, saved_address{}, saved_value{};
    void WriteWord(std::uint32_t address, std::uint32_t value) override {
        Check(address == 0x7000u + 428u && value == callback,
              "Combat input saved a foreign render callback");
        saved_address = address;
        saved_value = value;
    }
    std::uint32_t GetRenderCallback() override { return callback; }
    void SetRenderCallback(std::uint32_t value) override { callback = value; }
};
struct ActorEntry final : ICombatActorStartServices {
    CombatWorldScene& world;
    StatEvents& stats;
    CombatSystemManagerEvents& manager;
    Skills skills;
    ActorEntry(CombatWorldScene& scene, StatEvents& events,
               CombatSystemManagerEvents& action_manager)
        : world(scene), stats(events), manager(action_manager) {}
    void ValidateReady() override {
        Check(world.World().vertices.size() > 3u,
              "Combat actor start ran without the actual M01 BSP");
    }
    void PreparePlayerSource(std::uint32_t) override {}
    void PrepareMonster(CombatMonsterModel& model, std::uint32_t) override {
        (void)model.BindStats(stats);
        model.CleanupSkills(skills);
        (void)model.RebuildStats();
    }
    void PreparePlayer(CombatPlayerModel&, std::uint32_t) override {}
    void InitializeMonster(CombatMonsterModel&, std::uint32_t actor,
                           std::uint32_t, CombatStageEntry& stage) override {
        manager.SetActionState(actor, 1u);
        stage.Join(actor);
    }
    void InitializePlayer(CombatPlayerModel&, std::uint32_t actor,
                          std::uint32_t, CombatStageEntry& stage) override {
        manager.SetActionState(actor, 1u);
        stage.JoinPlayer(actor);
    }
};
// This integration intentionally renders only the slice's World/Actors
// methods. Reaching any non-owned full Combat phase is an explicit failure.
struct UnboundOtherPhases final : pal4::ICombatSystemFrameServices {
    bool Inactive() override { throw std::logic_error("inactive phase owner omitted"); }
    void World(std::uint32_t) override { throw std::logic_error("unexpected delegated World"); }
    void GameObject(std::uint32_t) override { throw std::logic_error("effects owner omitted"); }
    void Actors(std::uint32_t) override { throw std::logic_error("unexpected delegated Actors"); }
    void Ui(std::uint32_t) override { throw std::logic_error("UI owner omitted"); }
    void Console(std::uint32_t) override { throw std::logic_error("Console owner omitted"); }
    void Debug(std::uint32_t) override { throw std::logic_error("Debug owner omitted"); }
};

void WritePpm(const std::filesystem::path& path,
              const std::vector<std::uint8_t>& rgba, unsigned width,
              unsigned height, bool absolute_difference = false,
              const std::vector<std::uint8_t>* other = nullptr) {
    Check(rgba.size() == std::size_t(width) * height * 4u,
          "Combat offscreen readback extent differs");
    if (absolute_difference)
        Check(other && other->size() == rgba.size(), "Combat diff has no image pair");
    std::ofstream out(path, std::ios::binary);
    Check(bool(out), "cannot create Combat image evidence");
    out << "P6\n" << width << ' ' << height << "\n255\n";
    for (std::size_t i = 0; i < rgba.size(); i += 4) {
        char pixel[3];
        for (unsigned c = 0; c < 3; ++c) {
            const unsigned value = absolute_difference
                ? static_cast<unsigned>(std::abs(int(rgba[i + c]) - int((*other)[i + c])))
                : rgba[i + c];
            pixel[c] = static_cast<char>(value);
        }
        out.write(pixel, 3);
    }
    Check(bool(out), "Combat image evidence write failed");
}

struct SliceFrameRenderer final : pal4::ICombatSystemFrameRenderer {
    CombatSceneRender& scene;
    bool actors{};
    std::function<void()> after_actor_submit;
    explicit SliceFrameRenderer(CombatSceneRender& value) : scene(value) {}
    void Render(std::uint32_t frame) override {
        scene.World(frame);
        if (actors) {
            scene.Actors(frame);
            if(after_actor_submit)after_actor_submit();
        }
    }
};

std::vector<std::uint8_t> Capture(CombatRenderFrameOwner& owner,
    SliceFrameRenderer& frame_renderer, RenderDevice& device,
    std::string& error, bool with_actors) {
    std::vector<std::uint8_t> pixels;
    frame_renderer.scene.UpdateActorResources(0.f);
    frame_renderer.actors = with_actors;
    owner.SetReadback([&](RenderDevice& active) {
        Check(&active == &device, "Combat readback received a foreign device");
        Check(active.captureRgba(pixels, error), error);
    });
    try {
        owner.Render(1u);
    } catch (...) {
        std::cerr << "Combat frame primary failure: " << CurrentExceptionText() << '\n';
        owner.SetReadback({});
        throw;
    }
    owner.SetReadback({});
    Check(device.present(error), error);
    return pixels;
}

std::array<float, 3> CurrentActorVisualCenter(const CombatBoundModelView& view) {
    std::vector<Matrix> pose;
    view.playback.SampleFrames(pose);
    std::vector<Vertex> skinned;
    SkinActorFrames(view.actor, pose, skinned);
    Check(!skinned.empty(), "Combat actor has no skinned vertices for its camera target");

    std::array<float, 3> minimum{
        std::numeric_limits<float>::infinity(),
        std::numeric_limits<float>::infinity(),
        std::numeric_limits<float>::infinity()};
    std::array<float, 3> maximum{
        -std::numeric_limits<float>::infinity(),
        -std::numeric_limits<float>::infinity(),
        -std::numeric_limits<float>::infinity()};
    for (const auto& vertex : skinned) {
        const auto world = rw_math::TransformPoint(view.instance_transform,
            {vertex.position[0], vertex.position[1], vertex.position[2]});
        for (std::size_t axis = 0; axis < world.size(); ++axis) {
            minimum[axis] = std::min(minimum[axis], world[axis]);
            maximum[axis] = std::max(maximum[axis], world[axis]);
        }
    }
    std::array<float, 3> center{};
    for (std::size_t axis = 0; axis < center.size(); ++axis)
        center[axis] = (minimum[axis] + maximum[axis]) * 0.5f;
    return center;
}

void Run(const std::filesystem::path& game_data,
         const std::filesystem::path& output) {
    std::filesystem::create_directories(output);
    std::string error;
#ifdef PAL4_COMBAT_SCENE_HOST
    pal4::graphics::test::Host host(true);
    auto backend = pal4::graphics::CreateLibrwHostBackend(pal4::graphics::test::Descriptor(host),error);
#else
    auto backend = pal4::graphics::CreateOffscreenLibrwBackend(error);
#endif
    Check(bool(backend), error.empty() ? "offscreen librw backend unavailable" : error);
    auto& device = backend->device();
    Check(device.info().width == 800 && device.info().height == 600,
          "Combat integration target must be the offscreen 800x600 surface");
    Check(device.setAmbientLight({1, 1, 1, 1}, error), error);

    GameCameraSystem cameras;
    CombatCameraProvider camera(cameras);
    Check(camera.Setup() == CombatCameraProvider::kCameraToken,
          "named CombatCamera setup failed");
    UnboundOtherPhases other_phases;
    CombatWorldScene* active_scene{};
    bool camera_override{};
    CombatSceneRender renderer(*backend, camera, other_phases,
        [&] { return active_scene; }, [] { return 1u; }, [&](RenderDevice& frame_device) {
            Check(&frame_device==&device && camera.Active() && frame_device.resourceChangesAllowed(),
                  "effect override did not receive the idle Combat frame");
            if (!camera_override) return;
            auto pose=camera.RenderPose(800.f/600.f);
            for (std::size_t i=0;i<pose.eye.size();++i) pose.eye[i]+=400.f*pose.right[i];
            Check(frame_device.setCamera(pose,error),error);
        });
    SliceFrameRenderer slice_renderer(renderer);
    CombatRenderFrameOwner frame_owner(*backend, camera, slice_renderer,
        [&] { renderer.PrepareFrameCamera(); },
        [&] { return active_scene ? &active_scene->World() : nullptr; },
        [] { return 0.0f; });

    const auto database = ReadOriginalDatabasePackage(game_data);
    const auto combat_data = ReadOriginalCombatData(database);
    const auto player_data = ReadOriginalPlayerData(database);
    CombatWorldResources resources(game_data);
    resources.Load("M01");
    auto lease = resources.Borrow();
    auto source = lease.Source();
    if(const auto* enabled=std::getenv("PAL4_TEST_HOOK_LTM");enabled && std::string_view(enabled)=="1")
        TestCombatHookOriginalLtm(*backend,*source);
    Check(lease.World().vertices.size() > 3u,
          "original CPK2x2501 fixture M01 BSP is empty");

    PlayerRoster players;
    players.Prepare(player_data.roles, player_data.upgrades,
        [&](std::string_view name) {
            return source->ReadOriginalActorResource(
                "gamedata\\PALActor\\" + std::string(name) + "\\", name, {}, true);
        });
    PlayerEquipment inventory(players, player_data.equipment);
    StatEvents stats;
    CombatPlayerHandModels hands(*backend, source);
    Equipment equipment(hands);
    std::array<CombatRoster::PlayerBinding, 4> bindings{};
    for (std::size_t i = 0; i < players.Slots().size(); ++i)
        if (players.Slots()[i].inventory_enabled)
            bindings[i] = {players.Slots()[i].role.Text("RA_MODEL"), &stats, &equipment};

    pal4::NativeScriptEventRouter router;
    CombatActorRegistry registry;
    ChapterCombatSystemOwner combat_system;
    ChapterCombatModelLifecycle lifecycle(combat_system,renderer);
    Check(!lifecycle.CombatInactive(),"active Combat system rejected model loading");
    combat_system.Frame().inactive=1;
    Check(lifecycle.CombatInactive(),"model lifecycle ignored actual Combat system state");
    combat_system.Frame().inactive=0;
    unsigned animation_events{}, position_events{}, rotation_events{};
    CombatModelPool pool(source, lifecycle, [&](const Actor& actor) {
        auto consumers = renderer.CreateActorRenderConsumers(actor);
        auto animation = std::move(consumers.animation);
        auto position = std::move(consumers.position);
        auto rotation = std::move(consumers.rotation);
        Check(bool(position) && bool(rotation),"Combat canonical transform consumers are absent");
        return CombatActorRenderConsumers{
            [&, animation = std::move(animation)](const ActorPoseEvent& event) {
                ++animation_events;
                return animation(event);
            },
            std::move(consumers.root), std::move(consumers.material), std::move(consumers.refresh_alpha),
            [&, position = std::move(position)](std::array<float,3> value) {
                const auto result=position(value);++position_events;return result;
            },
            [&, rotation = std::move(rotation)](std::array<float,3> value) {
                const auto result=rotation(value);++rotation_events;return result;
            }};
    });
    CombatRoster roster(combat_data, registry, pool);
    CombatWorldScene world(source, "M01", lease.World(), registry, router, renderer);
    world.BindRoster(roster);
    active_scene = &world;
    renderer.PrepareWorld(world);
    System system;
    CombatSystemManagerEvents manager(registry, router, system);
    CombatStageEntry stage(roster, router, world);
    manager.BindStage(stage);

    ChapterCombatRuntime* request_owner{};
    ChapterCombatRuntime requests(
        [] { return std::optional<std::int32_t>{1}; },
        [](std::string_view name) { return std::string(name); },
        [](std::uint32_t) {},
        [&](std::uint32_t state, std::uint32_t handle) {
            Check(state == 3u, "M01 fixture did not enter Combat state");
            request_owner->AssignRequest(handle);
        });
    request_owner = &requests;
    TiXmlElement request("CombatParam");
    for (unsigned i = 0; i < 2; ++i) {
        auto* monster = new TiXmlElement("CbMonster");
        monster->SetAttribute("MonsterId", 2501);
        monster->SetAttribute("CombatPosition", 1);
        monster->SetAttribute("MonsterAbState", 0);
        request.LinkEndChild(monster);
    }
    requests.DispatchCombat(3u, request);
    ChapterCombatRequestConfig config(requests);

    std::unique_ptr<CombatActorStart> actor_start;
    std::unique_ptr<CombatTargetInputOwner> target_input;
    TargetInputState target_state;
    RenderCallbackSlot callback_slot;
    std::vector<std::uint32_t> shown_tips;
    std::uint32_t tips_subscription{};
    NoActivities activity_runtime;
    std::unique_ptr<CombatActorRenderables> activities;
    bool activities_bound{},shadow_bound{};
    ShadowGroundSettings shadow_settings{true,1,69,0};
    CleanupGuard cleanup([&] {
        std::vector<std::string> failures;
        const auto attempt = [&](std::string_view name, const auto& operation) {
            try {
                operation();
            } catch (...) {
                failures.push_back(std::string(name) + ": " + CurrentExceptionText());
            }
        };

        if (target_input && target_input->Installed())
            attempt("close target input", [&] { target_input->Close(); });
        if (tips_subscription) {
            attempt("unsubscribe target tips", [&] {
                Check(router.Unsubscribe(tips_subscription),
                      "target tips subscription disappeared before cleanup");
                tips_subscription = 0;
            });
        }
        if(activities_bound)attempt("unbind actor activities",[&]{renderer.UnbindActorActivities();activities_bound=false;});
        if(activities)attempt("close actor activities",[&]{activities->Close();activities.reset();});
        if(shadow_bound)attempt("unbind shadow settings",[&]{renderer.UnbindShadowSettings();shadow_bound=false;});
        actor_start.reset();

        const auto player_ids = stage.PlayerStage();
        for (const auto actor : player_ids) {
            attempt("leave Player stage", [&] { stage.LeavePlayer(actor); });
            for (unsigned retry = 0;
                 retry < 8u && std::find(stage.PlayerStage().begin(),
                                         stage.PlayerStage().end(), actor) !=
                                   stage.PlayerStage().end(); ++retry) {
                attempt("dispatch Player stage leave", [&] {
                    (void)router.Dispatch("re_leave_stage", actor);
                });
            }
        }

        const auto monster_ids = stage.Stage();
        for (const auto actor : monster_ids) {
            attempt("detach Monster model", [&] {
                registry.Monster(actor).ModelBinding().Detach();
            });
            for (unsigned retry = 0;
                 retry < 8u && std::find(stage.Stage().begin(), stage.Stage().end(),
                                         actor) != stage.Stage().end(); ++retry) {
                attempt("dispatch Monster stage leave", [&] {
                    (void)router.Dispatch("me_leave_stage", actor);
                });
            }
        }
        for (const auto& monster : roster.Monsters())
            attempt("detach remaining Monster model", [&] {
                monster->ModelBinding().Detach();
            });

        attempt("close world scene", [&] { world.Close(); });
        attempt("close stage owner", [&] { stage.Close(); });
        for (const auto& player : roster.Players()) {
            try {
                (void)manager.ActionState(player.actor);
                attempt("retire Player action owner", [&] {
                    manager.RetireActor(player.actor);
                });
            } catch (const std::out_of_range&) {}
        }
        for (std::size_t i = 0; i < roster.Monsters().size(); ++i) {
            const auto actor = roster.MonsterActor(i);
            try {
                (void)manager.ActionState(actor);
                attempt("retire Monster action owner", [&] {
                    manager.RetireActor(actor);
                });
            } catch (const std::out_of_range&) {}
        }
        attempt("close action manager", [&] { manager.Close(); });
        attempt("clear Combat roster", [&] { roster.Clear(); });
        attempt("release Combat GPU world", [&] { renderer.ReleaseWorld(world); });
        active_scene = nullptr;
        attempt("clear Combat model pool", [&] { pool.Clear(); });
        if (requests.AssignedRequest())
            attempt("clear assigned request", [&] { requests.ClearAssignedRequest(); });
        attempt("verify Combat fixture owners retired", [&] {
            Check(!registry.Size() && !router.SubscriptionCount(),
                  "Combat fixture retained registry or event owners");
        });
        if (!failures.empty()) {
            std::string message = "Combat fixture cleanup failures";
            for (const auto& failure : failures) message += "\n  " + failure;
            throw std::runtime_error(message);
        }
    });

    ActorEntry actor_entry(world, stats, manager);
    CombatSchedulingStartServices scheduled_start(manager, actor_entry);
    actor_start = std::make_unique<CombatActorStart>(roster, registry,
        stage, router, config, players, inventory.Instances(), bindings,
        scheduled_start);
    actor_start->CreateMonsters(requests.AssignedRequest(), 2);
    actor_start->CreatePlayers();
    activities=std::make_unique<CombatActorRenderables>(combat_system.Memory(),registry,roster,activity_runtime);
    renderer.BindActorActivities([&](std::uint32_t frame){activities->Render(frame);});activities_bound=true;
    renderer.BindShadowSettings([&]{return shadow_settings;});shadow_bound=true;

    Check(actor_start->HasPlayers() && roster.Monsters().size() == 2u &&
          roster.Players().size() == 1u &&
          world.ModelCount() == 3u,
          "actual Combat roster did not publish Player + 2 Monsters");
    {
        auto& model=roster.Monsters().front()->ModelBinding().SceneModel();
        const auto initial=model.View();
        model.SetScale({2.f,3.f,4.f});
        model.SetRotationDegrees({0.f,-90.f,0.f});
        const auto rotated=model.View().instance_transform;
        Check(model.RotationDegrees()==std::array<float,3>{0.f,270.f,0.f} &&
              model.Scale()==std::array<float,3>{2.f,3.f,4.f},
              "Combat root did not retain normalized rotation and scale");
        const auto position=initial.position;
        model.SetPosition({position[0]+10.f,position[1]+20.f,position[2]-30.f});
        const auto moved=model.View();
        for(const unsigned i : {0u,1u,2u,4u,5u,6u,8u,9u,10u})
            Check(std::fabs(rotated[i]-moved.instance_transform[i])<0.0001f,
                  "Combat movement changed the real root orientation or scale");
        Check(std::fabs(moved.instance_transform[12]-(position[0]+10.f))<0.001f &&
              std::fabs(moved.instance_transform[13]-(position[1]+20.f))<0.001f &&
              std::fabs(moved.instance_transform[14]-(position[2]-30.f))<0.001f,
              "Combat movement did not update the actual instance transform");
        model.SetRotationDegrees({0.f,0.f,0.f});
        model.SetScale({1.f,1.f,1.f});
        model.SetPosition(position);
        const auto restored=model.View().instance_transform;
        for(std::size_t i=0;i<restored.size();++i)
            Check(std::fabs(restored[i]-initial.instance_transform[i])<0.0001f,
                  "Combat model root did not restore its initial transform");
    }
    std::array<float, 3> target{};
    bool monster_target_ready{};
    unsigned visits{}, monster_views{}, player_views{}, collision_queries{};
    world.VisitModels([&](const CombatBoundModelView& view) {
        ++visits;
        Check(view.actor.dff_source != nullptr,
              "Combat actor did not retain its original DFF resource");
        if (registry.Kind(view.parent) == CombatActorKind::monster) {
            const auto& monster = registry.Monster(view.parent);
            const auto* model = monster.BaseProperties().Find("MA_MODEL");
            Check(monster.Id() == 2501 && model &&
                      std::holds_alternative<std::string>(*model) &&
                      view.playback.ModelName() == std::get<std::string>(*model),
                  "Combat visit did not match original MonsterId 2501 MA_MODEL");
            Check(view.actor.dff_source && view.actor.dff_source->bytes.size() > 12u,
                  "MonsterId 2501 body has no original DFF bytes");
            if (!monster_target_ready) {
                target = CurrentActorVisualCenter(view);
                monster_target_ready = true;
            }
            ++monster_views;
        } else {
            Check(view.parent == roster.Players().front().actor,
                  "Combat visit belongs to a foreign Player actor");
            Check(view.playback.ModelName() ==
                      players.Slots()[roster.Players().front().source_index].role.Text("RA_MODEL"),
                  "active Combat Player did not bind its selected original model");
            ++player_views;
        }
        auto from = view.position;
        auto to = view.position;
        from[1] += 5000.0f;
        to[1] += 5001.0f;
        (void)renderer.IntersectActorLine(view.parent, from, to);
        ++collision_queries;
    });
    Check(visits == 3u && monster_views == 2u && player_views == 1u,
          "CombatWorldScene did not visit the actual Player + 2x2501 models");
    Check(monster_target_ready,
          "M01 camera ray has no original Monster geometry target");
    Check(collision_queries == 3u,
          "actual active Combat parent tokens did not resolve to native clumps");
    bool rejected_foreign_parent{};
    try {
        (void)renderer.IntersectActorLine(0xffffffffu, {}, {});
    } catch (const std::out_of_range&) {
        rejected_foreign_parent = true;
    }
    Check(rejected_foreign_parent,
          "foreign Combat parent token reached an actor collision resource");

    cameras.SetParameters(2, target, {0.0f, 0.45f, 0.0f}, 650.0f);
    tips_subscription = router.Subscribe(router.Key("show_monster_tips"), 1,
        [&](std::uint32_t actor) {
            Check(registry.Contains(actor),
                  "Combat hover dispatched a retired actor token");
            shown_tips.push_back(actor);
        });
    target_input = std::make_unique<CombatTargetInputOwner>(
        0x7000u, registry, stage, renderer, camera, router, target_state);
    target_input->Install(callback_slot);
    Check(callback_slot.callback == pal4::CombatSystemStartRender::kRenderCallback &&
          callback_slot.saved_address == 0x7000u + 428u,
          "Combat hover did not install through the shared ready callback");
    {
        auto camera_activation = camera.Activate();
        bool dispatched_monster{};
        for (const auto actor : stage.Stage()) {
            auto from = camera.Pose().eye;
            const auto to = target;
            const auto hit = renderer.IntersectActorLine(actor, from, to);
            if (!hit) continue;
            Check(target_input->DispatchHover({0.5f, 0.5f}, from, to) == 0u,
                  "Combat hover returned an unexpected iterator result");
            Check(!shown_tips.empty() &&
                  registry.Kind(shown_tips.back()) == CombatActorKind::monster &&
                  target_input->CurrentTipsActor() == shown_tips.back(),
                  "Combat hover failed to prefer the real Monster stage");
            dispatched_monster = true;
            break;
        }
        Check(dispatched_monster,
              "M01 actual Monster renderers did not intersect a camera target ray");
        target_state.enabled = false;
        const auto before_gate = shown_tips.size();
        Check(target_input->DispatchHover({0.5f, 0.5f}, camera.Pose().eye, target) == 2u &&
              shown_tips.size() == before_gate,
              "inactive Combat input reached target selection");
    }
    target_input->Close();
    Check(callback_slot.callback == 0x13572468u && !target_input->Installed(),
          "Combat hover did not restore its actual prior callback");
    Check(router.Unsubscribe(tips_subscription),
          "Combat hover router consumer did not retire");
    tips_subscription = 0;
    bool invalid_world_delta{};
    try{renderer.UpdateWorldParameters(std::numeric_limits<float>::quiet_NaN());}
    catch(const std::logic_error&){invalid_world_delta=true;}
    Check(invalid_world_delta,"Combat world accepted a nonfinite UV update");
    renderer.UpdateWorldParameters(1.f/60.f);
    renderer.UpdateActorResources(0.f);
    renderer.BindStageActors([&](const auto& visit) { stage.VisitPlayers(visit); stage.VisitMonsters(visit); });
    // Replacement can detach and rejoin after this tick's actor update. The
    // new resource generation must be ready before BeginFrame without a
    // second simulation tick for the other actors.
    ICombatSceneModel* rebound_model{};
    std::uint32_t rebound_actor{};
    world.VisitRosterModels([&](ICombatSceneModel& model,const CombatBoundModelView& view){
        if (!rebound_model) { rebound_model=&model; rebound_actor=view.parent; }
    });
    Check(rebound_model && rebound_actor, "Combat replacement fixture has no actor");
    rebound_model->DetachScene();
    (void)router.Dispatch(registry.Kind(rebound_actor)==CombatActorKind::player ?
                          "re_join_scene" : "me_join_scene", rebound_actor);
    slice_renderer.actors=true;
    frame_owner.Render(100u);
    Check(device.present(error), error);
    // Q06 -> M12: after a swap and swap-back, the reserve can re-enter
    // when all front-line players fall, without a scene detach/rebind.
    renderer.UnbindStageActors();
    bool reserve_on_stage=false;
    renderer.BindStageActors([&](const auto& visit){
        world.VisitRosterModels([&](ICombatSceneModel&,const CombatBoundModelView& view){
            if(reserve_on_stage || view.parent!=rebound_actor)visit(view.parent);
        });
    });
    renderer.BeginStageActorUpdate();
    world.VisitRosterModels([&](ICombatSceneModel&,const CombatBoundModelView& view){
        if(view.parent!=rebound_actor)renderer.UpdateActorResource(view.parent,0.f);
    });
    reserve_on_stage=true;
    frame_owner.Render(101u);
    Check(device.present(error), error);
    renderer.BeginStageActorUpdate();
    bool rejected_missing_update{};
    try { frame_owner.Render(102u); }
    catch (const std::logic_error& failure) {
        rejected_missing_update=std::string_view(failure.what()).find(
            "resource was not updated before the frame") != std::string_view::npos;
    }
    Check(rejected_missing_update, "Combat reused an old actor update for another frame");
    renderer.UnbindStageActors();
    renderer.UpdateActorResources(0.f);
    slice_renderer.actors=true;
    slice_renderer.after_actor_submit=[]{throw std::runtime_error("controlled Combat frame failure");};
    bool controlled_failure{};
    try{frame_owner.Render(1u);}
    catch(const std::runtime_error& failure){controlled_failure=std::string_view(failure.what())=="controlled Combat frame failure";}
    slice_renderer.after_actor_submit={};
    Check(controlled_failure && device.resourceChangesAllowed() && !camera.Active(),
          "failed Combat frame did not discard its completed image and restore idle");
    std::vector<std::pair<ICombatSceneModel*,std::uint32_t>> models;
    world.VisitRosterModels([&](ICombatSceneModel& model,const CombatBoundModelView& view){models.emplace_back(&model,view.parent);});
    for(const auto& entry:models)entry.first->DetachScene();
    const auto world_only = Capture(frame_owner, slice_renderer, device, error, false);
    for(const auto& entry:models)
        (void)router.Dispatch(registry.Kind(entry.second)==CombatActorKind::player?"re_join_scene":"me_join_scene",entry.second);
    const auto candidate = Capture(frame_owner, slice_renderer, device, error, true);
    camera_override=true;
    const auto override_frame=Capture(frame_owner,slice_renderer,device,error,true);
    camera_override=false;
    const auto restored_frame=Capture(frame_owner,slice_renderer,device,error,true);
    Check(override_frame!=candidate && restored_frame==candidate,
          "effect override was overwritten by the base camera or remained after removal");

    std::size_t differing_pixels{};
    for (std::size_t i = 0; i < world_only.size(); i += 4)
        differing_pixels += world_only[i] != candidate[i] ||
            world_only[i + 1] != candidate[i + 1] || world_only[i + 2] != candidate[i + 2];
    Check(differing_pixels > 30u,
          "actual Player/2x2501 ActorRenderer draw changed too few GPU pixels");
    Check(animation_events > 0u && position_events > 0u && rotation_events > 0u,
          "actual native animation/canonical transform consumers were not exercised");
    // A later death-fade update must not recolor an already submitted Atomic.
    // The following frame must, however, consume the real new native material.
    slice_renderer.after_actor_submit=[&]{
        for(const auto actor:stage.Stage())registry.Monster(actor).ModelBinding().SceneModel().SetMaterialColor(0u);
    };
    const auto submitted_before_fade=Capture(frame_owner,slice_renderer,device,error,true);
    slice_renderer.after_actor_submit={};
    const auto faded_frame=Capture(frame_owner,slice_renderer,device,error,true);
    Check(submitted_before_fade==candidate,
          "queued Combat Atomic read a later death-fade material update");
    Check(faded_frame!=candidate,"next Combat frame ignored native death-fade material");
    WritePpm(output / "m01-combat-world.ppm", world_only, 800u, 600u);
    WritePpm(output / "m01-combat-world-actors.ppm", candidate, 800u, 600u);
    WritePpm(output / "m01-combat-world-actors-absrgb-diff.ppm",
             candidate, 800u, 600u, true, &world_only);
    WritePpm(output / "m01-combat-camera-override.ppm",override_frame,800u,600u);
    WritePpm(output / "m01-combat-camera-override-absrgb-diff.ppm",
             override_frame,800u,600u,true,&candidate);
    WritePpm(output / "m01-combat-faded.ppm",faded_frame,800u,600u);
    WritePpm(output / "m01-combat-faded-absrgb-diff.ppm",faded_frame,800u,600u,true,&candidate);

    cleanup.Run();
    std::cout << "M01 Combat GPU slice: 800x600, Player + 2x2501, changed_pixels="
              << differing_pixels << " native_pose_events=" << animation_events
              << " canonical_position_events=" << position_events
              << " canonical_rotation_events=" << rotation_events
              << "; saved unscaled world/candidate/absolute-RGB images\n";
}
}

int main(int argc, char** argv) {
    try {
        if (argc != 3)
            throw std::invalid_argument("expected <original-gamedata> <output-directory>");
        Run(argv[1], argv[2]);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
