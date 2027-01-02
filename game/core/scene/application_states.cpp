#include "core/scene/application_states.h"
#include "core/effects/frame_deferred.h"
#include "core/combat/combat_scene_update.h"

#include "core/session/game_session.h"
#include "core/combat/configuration_binding.h"
#include "core/combat/runtime.h"
#include "core/session/render_frame.h"
#include "core/resources/original_database.h"
#include "core/session/scene_music.h"
#include "core/scripting/native_script_combat_config.h"
#include "core/characters/pal_actor_control.h"

#include <chrono>
#include <cmath>
#include <exception>
#include <stdexcept>
#include <utility>

namespace pal4::portable {
namespace {
constexpr std::uint32_t kSceneState = 1u;
constexpr std::uint32_t kCombatState = 3u;
constexpr std::uint32_t kTradeState = 4u;
constexpr std::uint32_t kModalFrameState = 10u;
constexpr std::uint32_t kWorldMapState = 11u;
constexpr std::uint32_t kStateLabelCleanup = 0x5b67a0u;
constexpr std::uint32_t kStateTimestampStart = 0x574u;
constexpr std::uint32_t kStateTimestampPrevious = 0x56cu;

class ChapterApplicationStateHost final : public IChapterStateHost {
public:
    explicit ChapterApplicationStateHost(ChapterHost& host) : host_(host) {}

    void RegisterStateLabelCleanup(std::uint32_t callback) override {
        if (callback != kStateLabelCleanup || label_cleanup_pending_)
            throw std::logic_error("invalid or duplicate PALGameIV label cleanup registration");
        label_cleanup_pending_ = true;
    }

    void SetDefaultCursor() override {
        host_.scene_ui.cursor = "default.cur";
    }

    void LogStateExchange(std::string_view from, std::string_view to,
                          std::uint32_t line) override {
        if (line != 0x1a1u)
            throw std::invalid_argument("unexpected PALGameIV state exchange line");
        host_.trace << "state exchange " << from << " -> " << to
                    << " line=" << line << '\n';
        if (!host_.trace)
            throw std::runtime_error("cannot write PALGameIV state exchange trace");
    }

    std::uint32_t TimeGetTime() override {
        const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(
            ChapterClock::now().time_since_epoch()).count();
        return static_cast<std::uint32_t>(milliseconds);
    }

    void WriteGameStateWord(std::uint32_t offset, std::uint32_t value) override {
        if (offset == kStateTimestampStart) {
            timestamp_start_ = value;
            return;
        }
        if (offset == kStateTimestampPrevious) {
            timestamp_previous_ = value;
            return;
        }
        throw std::out_of_range("PALGameIV state timestamp offset is not owned");
    }

    void ValidateCombatServices() const override {
        if (!host_.combat_scripts ||
            !dynamic_cast<NativeScriptCombatConfig*>(&host_.combat_scripts->Configuration()))
            throw std::logic_error("Combat property 110 has no original script configuration owner");
        if (!host_.validate_combat_services)
            throw std::logic_error("Combat platform providers have no readiness verifier");
        host_.validate_combat_services();
    }

    void ValidateCombatCleanup() const override {
        if (!host_.validate_combat_cleanup)
            throw std::logic_error("Combat platform providers have no cleanup verifier");
        host_.validate_combat_cleanup();
    }

    void ConsumeStateLabelCleanup() {
        label_cleanup_pending_ = false;
    }

    [[nodiscard]] std::uint32_t Timestamp(std::uint32_t offset) const {
        if (offset == kStateTimestampStart) return timestamp_start_;
        if (offset == kStateTimestampPrevious) return timestamp_previous_;
        throw std::out_of_range("PALGameIV state timestamp offset is not owned");
    }
    [[nodiscard]] bool LabelCleanupPending() const noexcept {
        return label_cleanup_pending_;
    }

private:
    ChapterHost& host_;
    std::uint32_t timestamp_start_{}, timestamp_previous_{};
    bool label_cleanup_pending_{};
};

class ChapterWorldMapState final : public IChapterState {
public:
    explicit ChapterWorldMapState(ChapterHost& host) : host_(host) {}
    std::uint32_t Id() const noexcept override { return kWorldMapState; }
    bool Enter(std::uint32_t previous, std::uint32_t) override {
        if (previous!=kSceneState || entered_ || !host_.world_map.View().visible || !host_.game_media)
            throw std::logic_error("WorldMap state requires its prepared Scene modal");
        host_.game_media->PlaySpecialMusic("P01-1.mp3",3.f,false);
        entered_=true;
        return true;
    }
    void Leave(std::uint32_t) override {
        host_.world_map.Reset();
        entered_=false;
    }
    std::uint32_t Update(float elapsed) override {
        if(!entered_)throw std::logic_error("inactive WorldMap update");
        AdvanceChapterWorldMap(host_,elapsed);
        return 0u;
    }
    void Render(std::uint32_t) override {
        if(!entered_ || !host_.draw_world_map)throw std::logic_error("WorldMap renderer is not bound");
        host_.draw_world_map();
    }
    bool NeedsLeave() const noexcept override { return entered_; }
    bool CanRetire() const noexcept override { return true; }
private:
    ChapterHost& host_;
    bool entered_{};
};

class ChapterTradeState final : public IChapterState {
public:
    explicit ChapterTradeState(ChapterHost& host) : host_(host) {}
    std::uint32_t Id() const noexcept override { return kTradeState; }
    bool Enter(std::uint32_t previous, std::uint32_t) override {
        constexpr std::uint32_t foundry_state=5u;
        if ((previous != kSceneState && previous != foundry_state) || entered_ ||
            !host_.trade.View().visible || host_.trade.FoundryActive() || !host_.game_media)
            throw std::logic_error("Trade requires the active shop and media owner");
        entered_ = true;
        return true;
    }
    void Leave(std::uint32_t next) override {
        if (next == kSceneState) RestoreChapterSceneMusic(host_);
        entered_ = false;
        merchandise_ = false;
    }
    std::uint32_t Update(float) override {
        if (!entered_)
            throw std::logic_error("inactive Trade update");
        const bool merchandise = host_.trade.View().list_visible;
        if (merchandise && !merchandise_)
            host_.game_media->PlaySpecialMusic("p37.mp3", 3.f, false);
        merchandise_ = merchandise;
        return 0u;
    }
    void Render(std::uint32_t) override {
        if (!entered_ || !host_.draw_trade)
            throw std::logic_error("Trade renderer is not bound");
        host_.draw_trade();
    }
    bool NeedsLeave() const noexcept override { return entered_; }
    bool CanRetire() const noexcept override { return true; }
private:
    ChapterHost& host_;
    bool entered_{}, merchandise_{};
};

class ChapterModalFrameState final : public IChapterState {
public:
    explicit ChapterModalFrameState(ChapterHost& host) : host_(host) {}
    std::uint32_t Id() const noexcept override { return kModalFrameState; }

    void Stage(ChapterModalFrame frame) {
        if (frame_.owner || !frame.owner || !frame.visible || !frame.close || !frame.draw ||
            !frame.visible())
            throw std::logic_error("modal frame requires a visible, owned presentation");
        frame_ = std::move(frame);
    }
    void ClearStaged() noexcept {
        if (!entered_)
            frame_ = {};
    }
    bool Active(const void* owner) const noexcept {
        return entered_ && frame_.owner == owner;
    }
    bool Dismissed() const { return entered_ && !frame_.visible(); }

    bool Enter(std::uint32_t previous, std::uint32_t) override {
        if (previous != kSceneState || entered_ || !frame_.owner)
            throw std::logic_error("modal frame requires the active Scene");
        host_.console.SetVisibilityWord(0);
        host_.scene_ui.game_state = kModalFrameState;
        host_.scene_ui.HideInteraction();
        ResetInput();
        paused_ = ChapterClock::now();
        entered_ = true;
        return true;
    }
    void Leave(std::uint32_t next) override {
        frame_.close();
        host_.animation_start += ChapterClock::now() - paused_;
        host_.scene_ui.game_state = kSceneState;
        if (next == kSceneState && host_.controller.State().enabled)
            host_.scene_ui.OnWorldActorEvent(true);
        ResetInput();
        entered_ = false;
        frame_ = {};
    }
    std::uint32_t Update(float elapsed) override {
        elapsed_ = elapsed;
        return 0u;
    }
    void Render(std::uint32_t) override { frame_.draw(elapsed_); }
    bool NeedsLeave() const noexcept override { return entered_; }
    bool CanRetire() const noexcept override { return !entered_; }

private:
    void ResetInput() {
        host_.movement_input_gate.Arm(host_.input_x, host_.input_y);
        host_.input_x = host_.input_y = 0;
        host_.camera_yaw_input = host_.camera_pitch_input = 0;
        host_.direction_input.Reset();
        host_.confirm_pending = false;
        host_.confirm_suppressed = host_.input_confirm;
        host_.free_control_active = false;
    }

    ChapterHost& host_;
    ChapterModalFrame frame_;
    ChapterClock::time_point paused_;
    float elapsed_{};
    bool entered_{};
};

class ChapterSceneState final : public IChapterState {
public:
    ChapterSceneState(ChapterHost& host, std::function<void()> render_scene,
                      std::function<void()> enter_scene)
        : host_(host), render_scene_(std::move(render_scene)),
          enter_scene_(std::move(enter_scene)) {}

    std::uint32_t Id() const noexcept override { return kSceneState; }

    bool Enter(std::uint32_t previous, std::uint32_t) override {
        if (entered_)
            throw std::logic_error("PALIV_SCENE is already active");
        enter_scene_();
        if (previous == kCombatState && host_.controller.OriginalState().words[0] != 0u)
            host_.scene_ui.OnWorldActorEvent(true);
        entered_ = true;
        return true;
    }

    void Leave(std::uint32_t) override {
        host_.scene_ui.OnWorldActorEvent(false);
        entered_ = false;
    }

    std::uint32_t Update(float elapsed) override {
        if (!entered_)
            throw std::logic_error("PALIV_SCENE Update requires the active Scene state");
        last_frame_ = AdvanceChapterScene(host_, elapsed);
        return 0u;
    }

    void Render(std::uint32_t) override {
        if (!entered_)
            throw std::logic_error("PALIV_SCENE Render requires the active Scene state");
        render_scene_();
    }

    [[nodiscard]] bool NeedsLeave() const noexcept override { return entered_; }
    // ChapterHost owns and retires the Scene resources; this state adapter
    // owns only the dispatch edge and can be removed after dispatch stops.
    [[nodiscard]] bool CanRetire() const noexcept override { return true; }
    [[nodiscard]] ChapterFrame LastFrame() const noexcept { return last_frame_; }

private:
    ChapterHost& host_;
    std::function<void()> render_scene_;
    std::function<void()> enter_scene_;
    ChapterFrame last_frame_{};
    bool entered_{};
};
}

struct ChapterApplicationStates::Impl final {
    struct RenderRequest {
        int width{}, height{};
        const Matrix* view_projection{};
        const std::function<void(RenderDevice&)>* readback{};
    };

    ChapterHost& host;
    ChapterApplicationStateHost state_host;
    std::shared_ptr<ChapterSceneState> scene;
    std::shared_ptr<ChapterModalFrameState> modal;
    const RenderRequest* active_render_request{};
    ChapterCombatComposition combat;
    std::unique_ptr<ChapterCombatConfigurationBinding> configuration_binding;
    bool preparing_combat_application{};
    IChapterSceneResultConsumer* bootstrap_result_consumer{};
    struct PendingSceneResult {
        ChapterSceneResultSnapshot value;
    };
    IChapterSceneResultConsumer* scene_result_consumer{};
    std::optional<PendingSceneResult> pending_scene_result;
    std::uint32_t render_frame{};
    bool combat_dispatching{}, updating{}, shutdown{};
    ICombatSceneUpdateServices* combat_update{};

    explicit Impl(ChapterHost& value)
        : host(value), state_host(value),
          scene(std::make_shared<ChapterSceneState>(value,
              [this] { DrawSceneFrame(); },
              [this] { ConsumePendingSceneResult(); })),
          modal(std::make_shared<ChapterModalFrameState>(value)),
          combat(state_host, scene,
              [host_ptr = &value](std::string_view world) {
                  if (!host_ptr->floor_attributes)
                      throw std::logic_error("Combat floor resolution requires the active FloorAttributes owner");
                  const auto area = ResolveCombatArea(host_ptr->combat_areas, world,
                      static_cast<std::int32_t>(host_ptr->floor_attributes->CurrentAlpha()),
                      static_cast<std::int32_t>(host_ptr->floor_attributes->FallbackAlpha()));
                  if (area.empty())
                      throw std::runtime_error("original CombatArea database has no entry for the current floor");
                  return area;
              },
              [this](std::uint32_t property) { SetCombatProperty110(property); }) {
        (void)combat.States().Register(std::make_shared<ChapterWorldMapState>(value));
        (void)combat.States().Register(std::make_shared<ChapterTradeState>(value));
        (void)combat.States().Register(modal);
    }

    void ConsumePendingSceneResult() {
        if (!pending_scene_result) return;
        if (!scene_result_consumer)
            throw std::logic_error("Scene Entry has no bound Combat result owner");
        const auto result = pending_scene_result->value;
        pending_scene_result.reset();
        scene_result_consumer->ConsumeCombatResult(result);
    }

    bool CanChangeSceneResultConsumer() {
        return !updating || (preparing_combat_application && !active_render_request &&
            combat.States().CurrentStateId()==kSceneState);
    }

    bool DrainSceneResult() {
        if (!pending_scene_result) return false;
        if (combat.States().CurrentStateId() != 3u) {
            pending_scene_result.reset();
            throw std::logic_error("Combat result handoff lost its active Combat state");
        }
        try {
            if (!combat.States().Transition(kSceneState, 0u))
                throw std::runtime_error("Scene rejected the deferred Combat result transition");
        } catch (...) {
            pending_scene_result.reset();
            throw;
        }
        if (pending_scene_result)
            throw std::logic_error("Scene Entry did not consume the deferred Combat result");
        if (!combat.CombatState().CanRetire())
            throw std::logic_error("Combat request still has active state or world consumers");
        // Scene consumed the copied result and successful Leave retired all
        // world borrowers. Release the dispatch document now, so the next real
        // encounter can assign its own request without overlapping the old one.
        combat.Requests().ClearAssignedRequest();
        return true;
    }

    void DrawSceneFrame() {
        if (!active_render_request || !active_render_request->view_projection ||
            !active_render_request->readback)
            throw std::logic_error("PALIV_SCENE render has no borrowed platform frame");
        DrawChapterSceneModelsBody(host, active_render_request->width,
            active_render_request->height, *active_render_request->view_projection,
            *active_render_request->readback);
    }

    void SetCombatProperty110(std::uint32_t value) {
        if (!host.combat_scripts)
            throw std::logic_error("Combat request requires the persistent script configuration owner");
        auto* config = dynamic_cast<NativeScriptCombatConfig*>(
            &host.combat_scripts->Configuration());
        if (!config)
            throw std::logic_error("Combat request configuration has a foreign owner");
        if(!combat.IsRuntimeBound() && host.prepare_combat_application){
            if(preparing_combat_application)throw std::logic_error("Combat application bootstrap reentered");
            struct Guard {Impl& owner;~Guard(){owner.preparing_combat_application=false;owner.bootstrap_result_consumer=nullptr;}} guard{*this};
            preparing_combat_application=true;
            host.prepare_combat_application();
            if(!combat.IsRuntimeBound())throw std::logic_error("Combat application bootstrap did not publish its runtime");
        }
        config->SetCombatProperty110(value);
    }

    void Shutdown() {
        if (shutdown) return;
        if (updating || pending_scene_result)
            throw std::logic_error("chapter application cannot shut down during a Combat result handoff");
        if (scene_result_consumer)
            throw std::logic_error("Scene result consumer must unbind before application shutdown");
        if (configuration_binding) configuration_binding->Unbind();
        combat.Shutdown();
        state_host.ConsumeStateLabelCleanup();
        shutdown = true;
    }
};

ChapterApplicationStates::ChapterApplicationStates(ChapterHost& host)
    : impl_(std::make_unique<Impl>(host)) {}

ChapterApplicationStates::~ChapterApplicationStates() {
    if (!impl_ || impl_->shutdown) return;
    try {
        impl_->Shutdown();
    } catch (...) {
        std::terminate();
    }
}

IChapterCombatHost& ChapterApplicationStates::CombatHost() noexcept {
    return impl_->combat.Requests();
}

ChapterCombatComposition& ChapterApplicationStates::CombatComposition() noexcept {
    return impl_->combat;
}

std::optional<std::uint32_t> ChapterApplicationStates::CurrentStateId() const {
    return impl_->combat.States().CurrentStateId();
}

bool ChapterApplicationStates::EnterScene() {
    if (impl_->shutdown)
        throw std::logic_error("chapter application states are shut down");
    if (impl_->combat.States().CurrentStateId() == kSceneState) return false;
    return impl_->combat.States().Transition(kSceneState, 0u);
}

bool ChapterApplicationStates::OpenModalFrame(ChapterModalFrame frame) {
    auto& p = *impl_;
    auto& registry = p.combat.States();
    if (p.shutdown || registry.CurrentStateId() != kSceneState)
        return false;
    p.modal->Stage(std::move(frame));
    try {
        if (registry.Transition(kModalFrameState, 0u))
            return true;
    } catch (...) {
        p.modal->ClearStaged();
        throw;
    }
    p.modal->ClearStaged();
    return false;
}

bool ChapterApplicationStates::ModalFrameActive(const void* owner) const noexcept {
    return impl_->modal->Active(owner);
}

void ChapterApplicationStates::CloseModalFrame(const void* owner) {
    if (!ModalFrameActive(owner))
        return;
    auto& registry = impl_->combat.States();
    if (registry.Faulted())
        registry.LeaveFaulted(kSceneState);
    else if (!registry.Transition(kSceneState, 0u))
        throw std::runtime_error("modal frame return to Scene was rejected");
}

ChapterFrame ChapterApplicationStates::Update(float elapsed) {
    if (impl_->shutdown)
        throw std::logic_error("chapter application states are shut down");
    if (impl_->updating)
        throw std::logic_error("chapter application Update is not reentrant");
    struct ResetUpdating final {
        bool& value;
        explicit ResetUpdating(bool& flag) : value(flag) { value = true; }
        ~ResetUpdating() { value = false; }
    } reset_updating{impl_->updating};

    const auto* const initial_state=impl_->combat.States().CurrentStateIdentity();
    bool render_frame{};
    impl_->combat_dispatching = true;
    try {
        // The retail frame coordinator samples GameState+1404 before Combat
        // update; a task changing it mid-frame therefore affects the next step.
        const float scale = impl_->combat.States().CurrentStateId()==kCombatState && impl_->combat_update
            ? impl_->combat_update->FrameScale() : 1.f;
        if (!std::isfinite(scale) || scale < 0.f)
            throw std::logic_error("invalid Combat frame scale");
        render_frame=impl_->combat.States().UpdateFrame(elapsed*scale).render;
        impl_->combat_dispatching = false;
    } catch (const std::exception& error) {
        impl_->host.trace << "chapter state update failed: " << error.what() << std::endl;
        impl_->combat_dispatching = false;
        impl_->pending_scene_result.reset();
        throw;
    } catch (...) {
        impl_->host.trace << "chapter state update failed with a non-standard exception" << std::endl;
        impl_->combat_dispatching = false;
        impl_->pending_scene_result.reset();
        throw;
    }

    if (impl_->DrainSceneResult()) return {false,false,false};

    auto& registry=impl_->combat.States();
    const auto current=registry.CurrentStateId();
    auto& host=impl_->host;
    if (current==kSceneState && host.quest_dialog.Visible()) {
        if (!OpenModalFrame({&host.quest_dialog, [&host] { return host.quest_dialog.Visible(); },
            [&host] { if (host.quest_dialog.Visible()) host.quest_dialog.Reset(); }, host.draw_quest_dialog}))
            throw std::logic_error("QuestDialog could not open in Scene");
        return {false,false,false};
    }
    if (current==kModalFrameState && impl_->modal->Dismissed()) {
        if (!registry.Transition(kSceneState,0u))
            throw std::logic_error("modal frame could not return to Scene");
        return {false,false,false};
    }
    if (current==kSceneState && impl_->host.trade.View().visible) {
        if(!registry.Transition(kTradeState,0u))throw std::logic_error("Trade state entry failed");
        return {false,false,false};
    }
    if (current==kTradeState && !impl_->host.trade.View().visible) {
        if(!registry.Transition(kSceneState,0u))throw std::logic_error("Trade state retirement failed");
        return {false,false,false};
    }
    if (current==kSceneState && impl_->host.world_map.View().visible) {
        if(!registry.Transition(kWorldMapState,0u))throw std::logic_error("WorldMap state entry failed");
        return {false,false,false};
    }
    if (current==kWorldMapState && !impl_->host.world_map.View().visible) {
        if(!registry.Transition(kSceneState,0u))throw std::logic_error("WorldMap state retirement failed");
        return {false,false,false};
    }

    render_frame=render_frame && initial_state==impl_->combat.States().CurrentStateIdentity();

    if (impl_->combat.States().CurrentStateId() == kSceneState) {
        auto frame=impl_->scene->LastFrame();frame.present_frame=render_frame;return frame;
    }
    return {false,false,render_frame};
}

void ChapterApplicationStates::CompleteCombatFrame() {
    auto& p=*impl_;
    if(p.shutdown || p.updating || p.combat_dispatching || p.pending_scene_result ||
       p.combat.States().CurrentStateId()!=3u || !p.combat_update || p.combat_update->State()!=7u)
        throw std::logic_error("Combat frame completion requires an idle ended Combat state");
    p.updating=true;p.combat_dispatching=true;
    try {
        (void)pal4::CombatSceneUpdate::CompleteFrame(*p.combat_update);
        p.combat_dispatching=false;
        (void)p.DrainSceneResult();
        p.updating=false;
    } catch(...) {p.combat_dispatching=false;p.updating=false;p.pending_scene_result.reset();throw;}
}

void ChapterApplicationStates::TransitionCombatToGameOver() {
    auto& p=*impl_;
    if(p.shutdown || p.updating || p.combat_dispatching || p.pending_scene_result ||
       p.combat.States().CurrentStateId()!=kCombatState)
        throw std::logic_error("GameOver transition requires idle Combat");
    if(!p.combat.States().Transition(7u,0u))
        throw std::runtime_error("registered GameOver rejected Combat transition");
    if(!p.combat.CombatState().CanRetire())
        throw std::logic_error("Combat request still has active state or world consumers");
    p.combat.Requests().ClearAssignedRequest();
}

void ChapterApplicationStates::BindSceneResultConsumer(
    IChapterSceneResultConsumer& consumer) {
    if (impl_->shutdown || !impl_->CanChangeSceneResultConsumer() || impl_->pending_scene_result ||
        impl_->scene_result_consumer)
        throw std::logic_error("chapter Scene result consumer cannot be bound now");
    impl_->scene_result_consumer = &consumer;
    if(impl_->updating)impl_->bootstrap_result_consumer=&consumer;
}

void ChapterApplicationStates::UnbindSceneResultConsumer(
    IChapterSceneResultConsumer& consumer) {
    if (!impl_->CanChangeSceneResultConsumer() || impl_->pending_scene_result ||
        (impl_->updating && impl_->bootstrap_result_consumer!=&consumer) ||
        impl_->scene_result_consumer != &consumer)
        throw std::logic_error("chapter Scene result consumer binding mismatch or active handoff");
    impl_->scene_result_consumer = nullptr;
    if(impl_->bootstrap_result_consumer==&consumer)impl_->bootstrap_result_consumer=nullptr;
}

void ChapterApplicationStates::DeferSceneResult(
    ChapterSceneResultSnapshot result) {
    if (impl_->shutdown || !impl_->combat_dispatching ||
        impl_->combat.States().CurrentStateId() != 3u)
        throw std::logic_error("Combat result handoff requires an active Combat Update");
    if (!impl_->scene_result_consumer)
        throw std::logic_error("Combat result handoff has no bound Scene result owner");
    if (impl_->pending_scene_result)
        throw std::logic_error("Combat Update already requested a Scene result handoff");
    impl_->pending_scene_result.emplace(Impl::PendingSceneResult{result});
}

void ChapterApplicationStates::RenderScene(
    int width, int height, const Matrix& view_projection,
    const std::function<void(RenderDevice&)>& readback) {
    if (impl_->shutdown)
        throw std::logic_error("chapter application states are shut down");
    if (impl_->active_render_request)
        throw std::logic_error("chapter application render is not reentrant");
    const Impl::RenderRequest request{width, height, &view_projection, &readback};
    impl_->active_render_request = &request;
    struct Reset final {
        const Impl::RenderRequest*& slot;
        ~Reset() { slot = nullptr; }
    } reset{impl_->active_render_request};
    if (++impl_->render_frame == 0u) ++impl_->render_frame;
    try{impl_->combat.States().Render(impl_->render_frame);}
    catch(const FrameDeferred&){throw;}
    catch(const std::exception& error){impl_->host.trace<<"chapter state render failed: "<<error.what()<<std::endl;throw;}
    catch(...){impl_->host.trace<<"chapter state render failed with a non-standard exception"<<std::endl;throw;}
}

ChapterRenderRequestView ChapterApplicationStates::ActiveRenderRequest() const {
    const auto* request=impl_->active_render_request;
    if (!request || !request->view_projection || !request->readback)
        throw std::logic_error("chapter render request is not active");
    return {request->width,request->height,*request->view_projection,*request->readback};
}

void ChapterApplicationStates::BindCombatRuntime(
    std::uint32_t logical_system_owner,
    std::filesystem::path game_data,
    ICombatSystemColdRuntime& cold,
    ICombatSystemStartServices& start,
    ICombatSceneServices& scene,
    ICombatSceneFrameRuntime& frame,
    ICombatSystemFrameRenderer& renderer,
    ICombatSceneUpdateServices& update,
    ICombatStartSessionLifecycle* start_lifecycle) {
    if (impl_->shutdown)
        throw std::logic_error("chapter application states are shut down");
    impl_->combat.BindRuntime(logical_system_owner, std::move(game_data), cold,
                              start, scene, frame, renderer, update, start_lifecycle);
    impl_->combat_update=&update;
}

ChapterCombatConfigurationBinding& ChapterApplicationStates::CombatConfigurationBinding() {
    if (impl_->shutdown)
        throw std::logic_error("chapter application states are shut down");
    if (!impl_->host.combat_scripts)
        throw std::logic_error("Combat script configuration owner is unavailable");
    auto* configuration = dynamic_cast<NativeScriptCombatConfig*>(
        &impl_->host.combat_scripts->Configuration());
    if (!configuration)
        throw std::logic_error("Combat script configuration has a foreign owner");
    if (!impl_->configuration_binding)
        impl_->configuration_binding =
            std::make_unique<ChapterCombatConfigurationBinding>(*configuration);
    return *impl_->configuration_binding;
}

void ChapterApplicationStates::BindCombatConfigurationOwner(ICombatConfigurationState& owner) {
    CombatConfigurationBinding().Bind(owner);
}

void ChapterApplicationStates::UnbindCombatConfigurationOwner(
    ICombatConfigurationState& owner) {
    if (!impl_->configuration_binding)
        throw std::logic_error("Combat System configuration tail is not bound");
    impl_->configuration_binding->Unbind(owner);
}

bool ChapterApplicationStates::CombatConfigurationOwnerBound() const noexcept {
    return impl_->configuration_binding && impl_->configuration_binding->IsBound();
}

void ChapterApplicationStates::LeaveCombatForShutdown() {
    auto& state = *impl_;
    if (state.shutdown)
        throw std::logic_error("chapter application states are shut down");
    if (state.updating)
        throw std::logic_error("Combat shutdown cannot run during state update");

    auto& registry = state.combat.States();
    if (registry.Faulted()) {
        registry.LeaveFaulted(kSceneState);
        // PALGameIV publishes the new state only after Enter succeeds. If
        // Combat Start threw, the ID is still Scene but the failed Combat
        // owner must verify its rollback before the registry can retire.
        auto& battle = state.combat.CombatState();
        if (battle.NeedsFaultCleanup())
            battle.AcknowledgeFaultCleanup();
        state.pending_scene_result.reset();
        return;
    }
    if (registry.CurrentStateId() == kCombatState && !registry.Transition(kSceneState, 0u))
        throw std::runtime_error("Combat shutdown transition to Scene was rejected");
}

void ChapterApplicationStates::Shutdown() { impl_->Shutdown(); }
bool ChapterApplicationStates::IsShutdown() const noexcept { return impl_->shutdown; }

std::uint32_t ChapterApplicationStates::StateTimestamp(std::uint32_t offset) const {
    return impl_->state_host.Timestamp(offset);
}

bool ChapterApplicationStates::StateLabelCleanupPending() const noexcept {
    return impl_->state_host.LabelCleanupPending();
}
}
