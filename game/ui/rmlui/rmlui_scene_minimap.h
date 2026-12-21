#pragma once
#include "ui/game/hud_layout.h"

#include <array>
#include <memory>
#include <string>

namespace Rml { class Context; }
namespace pal4::portable { struct ChapterHost; }
namespace pal4::sdl_game {

class RmlSceneMinimap final {
public:
    RmlSceneMinimap(portable::ChapterHost&, Rml::Context&, std::string asset_root);
    ~RmlSceneMinimap();

    HudCorner SyncLayout(HudLayoutMode);
    void Sync(bool scene_hud_visible);
    bool Presented() const noexcept;
    bool MapVisible() const noexcept;
    bool Toggle();
    std::array<float,4> ToggleButtonRectangle();
    std::array<float,4> TouchMapRectangle();
    bool ContainsPoint(float x,float y);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
