#pragma once

namespace pal4::sdl_game {
// Input capability, not the transient visibility of the stick during dialogs.
enum class HudLayoutMode { Classic, VirtualPad };

// Fraction of the viewport occupied at the top left, for native overlays.
struct HudCorner {
    float width{}, height{};
    bool operator==(const HudCorner&) const = default;
};
}
