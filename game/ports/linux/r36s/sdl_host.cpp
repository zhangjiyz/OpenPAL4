#include "sdl_vulkan_host.h"

namespace pal4::vulkan {
std::unique_ptr<Host> CreateR36sHost(RenderPreferences preferences = {});
std::unique_ptr<Host> CreateSdlHost(SDL_Window*, RenderPreferences preferences) {
    return CreateR36sHost(preferences);
}
void HandleSdlWindowEvent(Host&, SDL_Window*, const SDL_Event&) {}
bool SdlHostSurfaceReady(const Host&) noexcept { return true; }
}
