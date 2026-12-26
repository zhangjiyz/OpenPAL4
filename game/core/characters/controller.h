#pragma once
#include "core/characters/actor.h"
#include <functional>
#include <memory>
#include <optional>

namespace pal4 { struct PalActorControlState; struct BinaryXmlNode; class IActorControlDispatchRuntime; class IActorControlInvincibilityRuntime; class IPalActorControlFrameRuntime; class IActorControlStatusLifecycleRuntime; class IActorControlStatusModeRuntime; class IActorControlPlayerStatusRuntime; class IActorControlFloorSoundRuntime; }
namespace pal4::portable {
class IActorControlSaveRestoreRuntime;
class IControllerResetServices {
public:
    virtual ~IControllerResetServices()=default;
    virtual void SetDefaultCursor()=0;
    virtual void ClearPlatformInput()=0;
    virtual void HideInteractionUi()=0;
    virtual void SetMonsterPursuitStopped(bool stopped)=0;
    virtual void UpdateFlashEffect(std::uint32_t actor,std::uint32_t mode)=0;
    virtual bool FlashEffectActive() const=0;
    virtual void StopFlashEffect()=0;
    virtual bool InvincibilityEffectActive(std::uint32_t* handle);
    virtual void StopInvincibilityEffect(std::uint32_t* handle);
    virtual void RefreshInvincibility(float seconds);
    virtual void RequireMovementFrame();
    virtual void UpdateMovementFrame();
    virtual std::uint32_t PetIdentity() const;
    virtual bool PetEnabled(std::uint32_t pet) const;
    virtual void ResetPetScene();
};
struct ControllerInput {
    float speed{}, secondary_speed{}, turn_scale{}, multiplier{1};
    std::uint32_t result{}, event_mode{1}, mode{1};
    std::array<std::uint32_t,4> pending{};
};
// 平台只提交按键状态和可选世界点击点；方向选择仍由原428630执行。
struct FreeControlInput {
    bool forward{},backward{},left{},right{};
    std::optional<std::array<float,3>> mouse_world;
};
struct ControlCameraBasis {std::array<float,3> right{},forward{};};
struct ControllerMotion {
    bool active{}, pending{}, reached{true};
    std::uint32_t mode{};
    float speed{40};
    std::array<float,3> target{}, direction{};
};
struct ControllerDatabase {
    std::array<std::uint32_t,7> flags{0,0,0,1,1,0,1};
    std::optional<std::uint32_t> actor;
};
struct ControllerState {
    ControllerInput input;
    ControllerMotion motion;
    ControllerDatabase database;
    bool enabled{};
    std::optional<std::uint32_t> actor;
    float interaction_distance{150}, collision_radius{18}, vertical_scale{}, horizontal_scale{}, floor_elapsed{};
    std::array<float,3> input_vector{};
    std::array<std::uint32_t,8> transient{};
    float animation_scale{1};
    std::uint32_t reset_count{};
};
class ActorController {
public:
    using Loader=std::function<Actor()>;
    ActorController();
    ~ActorController();
    ActorController(const ActorController&)=delete;
    ActorController& operator=(const ActorController&)=delete;
    void Initialize(std::int32_t logical_width, std::int32_t logical_height, const Loader& load_dummy);
    // Restores the saved trailing Actor-Controller node into this live
    // controller through the shared original initializer and required scene owners.
    std::uint8_t RestoreSavedConfig(const pal4::BinaryXmlNode&,
                                   IActorControlSaveRestoreRuntime&);
    void Shutdown() noexcept;
    void SelectActor(std::uint32_t index,std::uint32_t scene_type);
    // Original4265E0 used by scene loading before the separate actor bind.
    void SetSceneMode(bool enabled);
    void ResetAndSync(bool enabled,IControllerResetServices& services);
    void SetOriginalModeConditional(std::uint32_t mode,IControllerResetServices& services);
    std::uint32_t SetMovementMode(std::uint32_t mode);
    // Optional platform analog adapter. Stock dispatch never calls this.
    void SetAnalogMovementTuning(std::uint32_t mode,float speed_multiplier);
    void SetAnalogMovementResult(bool moved);
    bool UpdateFreeInput(const FreeControlInput& input,const ControlCameraBasis& camera,
        std::array<float,3> position,float elapsed,
        const std::function<void(std::array<float,3>,float)>& dispatch);
    bool UpdateEventInput(const FreeControlInput& input,float elapsed,
        const std::function<void(std::uint32_t,float)>& dispatch);
    void ProcessInput(bool clear_vector,IControllerResetServices& services);
    bool Initialized() const noexcept { return bool(dummy_); }
    const Actor* Dummy() const noexcept { return dummy_.get(); }
    const ControllerState& State() const noexcept { return state_; }
    // The game control image is shared with consumers of original control words.
    const pal4::PalActorControlState& OriginalState() const noexcept;
    bool UpdateLocalFloatDisplayGate(bool entering) noexcept;
    void SetAlwaysJump(bool enabled) noexcept;
#if defined(__ANDROID__) || defined(PAL4_IOS)
    bool AlwaysJump() const noexcept;
#endif
    bool SelectOriginalDispatch(float elapsed,std::uint32_t camera_internal,pal4::IActorControlDispatchRuntime& runtime);
    std::uint32_t EnableOriginalInvincibility(float seconds,pal4::IActorControlInvincibilityRuntime& runtime);
    void AdvanceOriginalFrame(float elapsed,pal4::IPalActorControlFrameRuntime& runtime);
    void TickOriginalFloorSound(float elapsed,pal4::IActorControlFloorSoundRuntime& runtime);
    void AdvanceOriginalStatus(float elapsed,pal4::IActorControlStatusLifecycleRuntime& runtime);
    void StartOriginalTimedDamage(float duration,float interval,float percentage,pal4::IActorControlPlayerStatusRuntime& runtime);
    void BeginOriginalMovementStatus(float seconds,pal4::IActorControlStatusLifecycleRuntime& runtime);
    void ClearOriginalStatus(pal4::IActorControlStatusLifecycleRuntime& runtime);
    bool PollOriginalStatusMode(pal4::IActorControlStatusModeRuntime& runtime);
    std::uint32_t ActivateOriginalStatusMode(std::uint32_t mode,pal4::IActorControlStatusModeRuntime& runtime);
    bool FloorCallbacksRegistered() const noexcept { return bool(floor_callbacks_[0]) && bool(floor_callbacks_[1]); }
    // 返回地面特效类别；并非音频播放。AMF事件与特效提交将在场景层接入。
    unsigned ClassifyFloor(unsigned foot, std::string_view path) const;
    void DispatchFootEffect(unsigned foot,std::string_view path,pal4::IActorControlFloorSoundRuntime&);
private:
    friend class ControllerInvincibility;
    friend class ChapterControllerMotion;
    friend class ChapterJump;
    friend class SceneInteraction;
    ControllerState state_;
    std::unique_ptr<pal4::PalActorControlState> original_;
    void SyncOriginalInput() noexcept;
    std::unique_ptr<Actor> dummy_;
    std::array<std::function<unsigned(std::string_view)>,2> floor_callbacks_;
};
void WriteControllerReport(std::ostream& output, const ActorController& controller);
} // namespace pal4::portable
