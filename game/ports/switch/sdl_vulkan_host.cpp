#include "sdl_vulkan_host.h"
#include "vulkan_host.h"
namespace pal4::vulkan {
std::unique_ptr<Host> CreateSdlHost(SDL_Window*, RenderPreferences preferences) {
    return std::make_unique<switch_game::VulkanHost>(preferences);
}
void HandleSdlWindowEvent(Host& host, SDL_Window* window, const SDL_Event& event) {
    if (!window || event.type != SDL_WINDOWEVENT || event.window.windowID != SDL_GetWindowID(window)) return;
    if (event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED || event.window.event == SDL_WINDOWEVENT_RESTORED ||
        event.window.event == SDL_WINDOWEVENT_MINIMIZED || event.window.event == SDL_WINDOWEVENT_MAXIMIZED) host.Resize();
}
bool SdlHostSurfaceReady(const Host&) noexcept { return true; }
}
