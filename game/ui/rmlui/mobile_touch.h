#pragma once
#include "ui/game/touch_controls_layout.h"
#include <optional>

namespace Rml { class Context; }
namespace pal4::rmlui {
// Called on a new physical finger contact, never on simulated gamepad/mouse input.
// All input/output points are in the touch surface's coordinate system.
std::optional<sdl_game::TouchControlPoint> MobileButtonTarget(
    Rml::Context&,const sdl_game::TouchControlsLayout&,sdl_game::TouchControlPoint);
}
