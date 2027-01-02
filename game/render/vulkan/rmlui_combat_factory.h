#pragma once
#ifdef PAL4_ANDROID_DUAL_SCREEN
namespace pal4::sdl_game { struct BattleHud; struct BattleTap; }
#endif

#include "../../app/combat/factory.h"
#include "core/combat/bootstrap.h"
#include "core/scene/scene_stunt_recovery.h"
#include "ui/game/dialog_assets.h"
#include <array>
#include <iosfwd>
#include <optional>
#include <string>

union SDL_Event;
namespace pal4::sdl_game {class RmlChapterUi;}
namespace pal4::vulkan {
class SdlPlayerPlatform;

// Lazily constructs one application-owned Combat platform. The host, Vulkan
// platform, UI, media and SDL window outlive the factory and bootstrap.
class RmlCombatFactory final {
public:
    RmlCombatFactory(portable::ChapterHost&,sdl_game::RmlChapterUi&,sdl_game::Media&,
        SdlPlayerPlatform&,SDL_Window*,std::string uiAssets,portable::UiReader,
        std::optional<std::uint32_t> seed=std::nullopt);
    ~RmlCombatFactory();
    RmlCombatFactory(const RmlCombatFactory&)=delete;
    RmlCombatFactory& operator=(const RmlCombatFactory&)=delete;
    bool SupportsSceneRecovery(std::int32_t skill) const;
    bool ApplySceneRecovery(std::int32_t skill,unsigned selected,bool whole_party);
    bool SupportsSceneMagic(std::int32_t magic) const;
    bool ApplySceneMagic(std::int32_t magic,unsigned caster,unsigned selected);
    portable::SceneStuntResult SceneStunt(std::uint32_t key,unsigned caster,std::optional<unsigned> target);
    std::unique_ptr<portable::IChapterCombatApplication> Create();
    void Retire(portable::IChapterCombatApplication&);
    void Tick(float elapsed,const std::function<void(std::uint32_t)>& observeEnd={});
    void ObserveEvent(const SDL_Event&) noexcept;
    bool DispatchPointer();
    bool DispatchTargetPointer(const SDL_Event&);
    void ResetTargetPointer() noexcept;
    bool DispatchAttackShortcut();
#if defined(__ANDROID__) || defined(__APPLE__)
    bool CanCycleTarget() const;
#endif
#if defined(__ANDROID__) || defined(PAL4_IOS)
    bool CanUseTouchCommands() const;
#ifdef PAL4_ANDROID_DUAL_SCREEN
    bool ReadBattleHud(sdl_game::BattleHud&) const;
    void CaptureBattleWindow(sdl_game::BattleHud&);
    void HandleBattleTap(const sdl_game::BattleTap&);
#endif
    bool JointAttackPromptVisible() const;
    bool TouchSelectorVisible() const;
#endif
    void PumpAudio();
    sdl_game::CombatInputObservation ObserveInput() const;
    void WriteDebugReport(std::ostream&) const;
    void TestSetMonsterHealth(std::int32_t hp);
    void TestRestoreLivingPlayerHealth();
    void TestLockPartyHealth(std::int32_t value);
    // Applies debug resource pulses and live attack/health toggles to the Combat party.
    // Returns false when no Combat application currently owns the party.
    bool ApplyPartyDebug(unsigned flags,bool lock_hp,bool one_hit_kill=false);
    std::optional<std::array<float,2>> AttackButtonCenter() const;
    bool ChoiceVisible() const;
    bool ChoiceKey(std::uint32_t);
    void ChoicePointerMove(float,float);
    void ChoicePointerDown();
    void ChoicePointerUp();
    void ChoicePointerCancel();
    void DrawChoice(float);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
