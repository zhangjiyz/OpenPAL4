#pragma once
#include <memory>
#include <ostream>
#include <functional>

class ChapterCombatPlayerReady;
namespace pal4 { class NativeScriptEventRouter; class RandomNumberGenerator; class NativeDialogSettingsSnapshot; class IAnimationEventQueueActivityRuntime; }
namespace pal4::portable {
class ChapterCombatSystemOwner; class ChapterCombatGameStats; class CombatStartOwner;
class CombatActorStartFactory; class CombatSkillSystemOwner; class CombatPlayerStateEvents;
class CombatActorEffectOwner; class CombatActorManagerIdentity; class CombatTaskQueue;
class CombatSceneRender; class CombatCameraProvider; class RenderDevice; class EffectPlayback;
class SoundServices; class CombatFormulaCatalog; struct OriginalDatabaseCatalogs; struct OriginalCombatData;
class ChapterCombatBattleSession; class ChapterCombatRosterRetirement;
class ChapterCombatQuickEnd;
class Inventory;
}
namespace pal4::sdl_game {
class ChapterCombatPlatform;
class ICombatActorVisualServices;
struct ChapterCombatLiveBattleInputs {
    portable::ChapterCombatSystemOwner& system;portable::ChapterCombatGameStats& stats;
    portable::CombatStartOwner& start;portable::CombatActorStartFactory& actors;
    portable::CombatSkillSystemOwner& skills;portable::CombatPlayerStateEvents& player_events;
    portable::CombatActorEffectOwner& actor_effects;portable::CombatActorManagerIdentity& effect_manager;
    portable::CombatTaskQueue& queue;portable::CombatSceneRender& renderer;
    portable::CombatCameraProvider& camera;portable::RenderDevice& device;ICombatActorVisualServices& visuals;
    portable::EffectPlayback& effects;portable::SoundServices& sound;
    NativeScriptEventRouter& router;RandomNumberGenerator& random;
    const portable::CombatFormulaCatalog& formulas;const portable::OriginalDatabaseCatalogs& database;
    const portable::OriginalCombatData& data;NativeDialogSettingsSnapshot& settings;
    unsigned width,height;std::ostream& log;
    std::function<void(pal4::IAnimationEventQueueActivityRuntime&)> bindConsoleActivity,unbindConsoleActivity;
    std::function<void()> resetConsoleAnimations;
    portable::Inventory* inventory{};
    bool target_effects{};
};

// Construct after roster creation and before combat_prepare. All inputs outlive
// this owner. Close after the actual End has retired its borrowed actor owners.
class ChapterCombatLiveBattle final {
public:
    explicit ChapterCombatLiveBattle(ChapterCombatLiveBattleInputs);
    ~ChapterCombatLiveBattle();
    ChapterCombatLiveBattle(const ChapterCombatLiveBattle&)=delete;
    ChapterCombatLiveBattle& operator=(const ChapterCombatLiveBattle&)=delete;
    portable::ChapterCombatBattleSession& Battle() noexcept;
    portable::ChapterCombatRosterRetirement& Retirement() noexcept;
    ChapterCombatPlayerReady& PlayerReady() noexcept;
    portable::ChapterCombatQuickEnd& QuickEnd() noexcept;
    [[nodiscard]] bool OwnsStuntRecord(std::uint32_t) const;
    [[nodiscard]] bool OwnsMagicRecord(std::uint32_t) const;
    [[nodiscard]] bool OwnsPropertyRecord(std::uint32_t) const;
    void SyncAttachments();
    void AdvanceActors(float);
    void ReleaseConsoleActivity();
    void CloseFlow();
    void BindPrepare(std::function<void(std::uint32_t)> callback);
    void Close();
private:struct Impl;std::unique_ptr<Impl> impl_;
};
}
