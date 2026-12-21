#pragma once
#ifdef __ANDROID__
#include "ports/android/app/src/main/cpp/secondary_combat.h"
#endif

#include "ui/game/dialog_assets.h"
#include "../../app/combat/factory.h"
#include <cstdint>
#include <memory>
#include <string_view>

namespace Rml { class Context; }
namespace pal4::portable {
class ControlPageView;
class CombatActorRegistry;
class ChapterCombatBattleSession;
class Inventory;
struct OriginalCombatData;
struct OriginalDatabaseCatalogs;
}
namespace pal4::sdl_game { class RmlCombatPages; }

namespace pal4::vulkan {
class RmlCombatSelectors final {
public:
    RmlCombatSelectors(Rml::Context&,const std::string&,portable::UiReader,
                       sdl_game::RmlCombatPages&,const portable::OriginalDatabaseCatalogs&,
                       const portable::OriginalCombatData&,portable::Inventory&);
    ~RmlCombatSelectors();
    bool Open(std::string_view control,std::uint32_t actor,portable::CombatActorRegistry&,
              portable::ChapterCombatBattleSession&);
    bool Key(std::uint32_t);
    void Close();
    bool SelectorVisible() const;
#ifdef __ANDROID__
    portable::ControlPageView& Window() const;
    void CacheWindow(std::shared_ptr<const sdl_game::BattleHud::Window>);
    void ReadHud(sdl_game::BattleHud&) const;
    void HandleTap(const sdl_game::BattleTap&);
    enum class TouchPhase { down, move, up, cancel };
    bool SelectorOutsideTouch(TouchPhase,float x,float y);
#endif
    sdl_game::CombatSelectorObservation Observe() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
