#pragma once

#include "ui/game/dialog_assets.h"
#include "../../app/combat/factory.h"
#include <cstdint>
#include <memory>
#include <string_view>

namespace Rml { class Context; }
namespace pal4::portable {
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
#if defined(__ANDROID__) || defined(PAL4_IOS)
    enum class TouchPhase { down, move, up, cancel };
    bool SelectorOutsideTouch(TouchPhase,float x,float y);
#endif
    sdl_game::CombatSelectorObservation Observe() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
