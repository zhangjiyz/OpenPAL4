#pragma once

#include <array>

namespace pal4::sdl_game {

struct TouchControlPoint {
    float x{}, y{};
    bool operator==(const TouchControlPoint&) const = default;
};
struct TouchControlsLayout {
    int width{}, height{};
    float stickRadius{}, buttonRadius{};
    std::array<TouchControlPoint, 4> buttonCenters{};
    bool operator==(const TouchControlsLayout&) const = default;
};
struct TouchControlsVisual {
    bool visible{}, stickActive{};
    TouchControlPoint stickCenter{}, stickKnob{};
    std::array<bool, 4> buttons{};
    bool combat{}, fieldJumpVisible{};
    bool operator==(const TouchControlsVisual&) const = default;
};

} // namespace pal4::sdl_game
