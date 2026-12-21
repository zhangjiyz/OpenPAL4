#pragma once

#include "core/inventory/portable_forge.h"
#include "core/inventory/portable_strengthening.h"
#include "core/inventory/portable_enchantment.h"
#include "ui/game/dialog_assets.h"
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Rml { class Context; }
namespace pal4::portable { struct ChapterHost; struct EquipmentCatalog; }
namespace pal4::sdl_game {

// Sequence is the original inventory instance identity, not an equipment ID.
struct ForgeMaterialChoice {
    std::uint32_t sequence{};
    std::string name;
    bool equipped{};
    std::string level;
};
struct ForgePresentationCallbacks {
    // The owning session supplies inventory instance choices and display names.
    std::function<std::vector<ForgeMaterialChoice>(const portable::ForgeRecipe&)> material_choices;
    std::function<std::string(std::uint32_t)> material_name;
    std::function<std::uint32_t(std::uint32_t)> material_count;
    std::function<std::vector<ForgeMaterialChoice>(const portable::StrengthenRecipe&)> strengthen_choices;
    std::function<std::vector<ForgeMaterialChoice>(const portable::EnchantRecipe&)> enchant_choices;
    std::function<void(bool)> strengthen_sound;
    // Shop foundry mode is independently gated by signed GameData16.
    std::function<bool(portable::ForgeOrigin)> foundry_enabled;
    // The owner restores the shop selector or system menu after this callback.
    std::function<void(portable::ForgeOrigin)> closed;
    const portable::EquipmentCatalog* products{};
};

// Foundry, strengthening and enchantment. The host calls Update at frame boundaries, never from
// inside Rml input dispatch. No transaction or inventory authority lives here.
class RmlForgePresentation final {
public:
    RmlForgePresentation(Rml::Context&,std::string,portable::UiReader,
                         portable::PortableForge&,portable::PortableStrengthening&,
                         portable::PortableEnchantment&,ForgePresentationCallbacks);
    ~RmlForgePresentation();
    RmlForgePresentation(const RmlForgePresentation&)=delete;
    RmlForgePresentation& operator=(const RmlForgePresentation&)=delete;
    void Open(portable::ForgeOrigin);
    void Close();
    bool IsActive() const noexcept;
    bool ModalActive() const noexcept;
    bool Hit(float,float) const;
    void Update(float elapsed=0.0f);
    void Draw(float);
    bool Key(std::uint32_t);
    void PointerMove(float,float);
    void PointerDown();
    void PointerUp();
    void PointerCancel();
    void Scroll(float);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
// Shared, lazily bound factory for shop and system foundry entry points.
std::unique_ptr<RmlForgePresentation> CreateRmlChapterForgePresentation(
    portable::ChapterHost&,Rml::Context&,std::string,portable::UiReader,
    std::function<void(portable::ForgeOrigin)> closed);
}
