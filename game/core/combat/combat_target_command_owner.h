#pragma once
#include <cstdint>
#include <memory>
#include <vector>
namespace pal4 { class NativeScriptEventRouter; class ICombatActionDispatchRuntime; }
#ifdef PAL4_ANDROID_DUAL_SCREEN
namespace pal4 { enum class CombatActionKind : std::uint32_t; }
#endif
namespace pal4::portable {
class CombatCommandSelection; class CombatActorRegistry; class CombatStageEntry; class ObjectMemory;class CombatActorStateQueries;
class ChapterCombatSystemOwner;class CombatJointEventOwner;
class ICombatTargetVisuals {
public:
    virtual ~ICombatTargetVisuals()=default;
    virtual void SetSelected(std::uint32_t actor,bool selected)=0;
};
// The action runtime must implement the real 57C4B0 task factory, queue and
// actor-owned child against the same ObjectMemory address domain.
class CombatTargetCommandOwner final {
public:
    CombatTargetCommandOwner(ObjectMemory&,CombatActorRegistry&,CombatStageEntry&,
        NativeScriptEventRouter&,CombatCommandSelection&,ICombatTargetVisuals&,
        std::uint32_t extended_event_owner,pal4::ICombatActionDispatchRuntime&,CombatActorStateQueries&);
    ~CombatTargetCommandOwner();
    void Close();
    CombatTargetCommandOwner(const CombatTargetCommandOwner&)=delete;
    CombatTargetCommandOwner& operator=(const CombatTargetCommandOwner&)=delete;
    [[nodiscard]] bool Active() const noexcept;
#ifdef PAL4_ANDROID_DUAL_SCREEN
    [[nodiscard]] CombatActionKind CurrentAction() const noexcept;
#endif
    [[nodiscard]] std::uint32_t CurrentTarget() const noexcept;
    [[nodiscard]] std::vector<std::uint32_t> Candidates() const;
    [[nodiscard]] bool CanCycleTarget() const;
    [[nodiscard]] bool IsValidTarget(std::uint32_t actor) const;
    // Select accepts only an eligible actor in the opposing real stage.
    void Select(std::uint32_t actor);
    void Confirm();
    void Cancel();
    // Original stop_select_target handler, using the live System state.
    void StopSelection(ChapterCombatSystemOwner&);
    // Original 53C4D0: restart source UI control, then stop selection.
    void RestartUiControl(ChapterCombatSystemOwner&,CombatJointEventOwner&);
    // Original 53BA40 memory reset; caller owns any separate highlight cleanup.
    void ResetCommandState();
private:
    struct Impl;std::unique_ptr<Impl> impl_;
};
}
