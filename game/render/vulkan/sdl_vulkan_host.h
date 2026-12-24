#pragma once
#include "vulkan_host.h"
#include "render_preferences.h"
#include <SDL.h>
#include <memory>

namespace pal4::vulkan {
// The caller owns SDL initialization, the SDL_WINDOW_VULKAN window and event
// loop, and destroys Host before SDL_DestroyWindow.
std::unique_ptr<Host> CreateSdlHost(SDL_Window* window,RenderPreferences preferences={});
void HandleSdlWindowEvent(Host&, SDL_Window*, const SDL_Event&);
bool SdlHostSurfaceReady(const Host&) noexcept;
}
