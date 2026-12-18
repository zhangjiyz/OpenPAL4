#pragma once

#include "touch_controls.h"

namespace pal4::sdl_game {
void AttachIosWindow(SDL_Window* window);
TouchInsets IosTouchInsets(SDL_Window* window);
}
