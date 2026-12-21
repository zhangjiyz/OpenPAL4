#include "sdl_vulkan_surface.h"
#include <SDL_vulkan.h>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace pal4::vulkan {
bool SdlHostSurfaceReady(const Host& host) noexcept {
    const auto* surface = dynamic_cast<const SurfaceHost*>(&host);
    return surface && surface->ReadyToPresent();
}
std::unique_ptr<Host> CreateSdlSurfaceHost(SDL_Window* window, HostPolicy policy,
                                           SurfaceHost::CreateSurface createSurface,
                                           SurfaceHost::DrawableExtent drawable) {
    if (!window || !(SDL_GetWindowFlags(window) & SDL_WINDOW_VULKAN))
        throw std::invalid_argument("SDL Vulkan host requires an SDL_WINDOW_VULKAN window");
    unsigned count{};
    if (!SDL_Vulkan_GetInstanceExtensions(window, &count, nullptr))
        throw std::runtime_error(std::string("SDL Vulkan extensions: ") + SDL_GetError());
    std::vector<const char*> extensions(count);
    if (!SDL_Vulkan_GetInstanceExtensions(window, &count, extensions.data()))
        throw std::runtime_error(std::string("SDL Vulkan extensions: ") + SDL_GetError());
    if (!createSurface) {
        createSurface = [window](VkInstance instance) {
            VkSurfaceKHR surface{};
            if (!SDL_Vulkan_CreateSurface(window, instance, &surface))
                throw std::runtime_error(std::string("SDL Vulkan surface: ") + SDL_GetError());
            return surface;
        };
    }
    if(!drawable) {
        drawable = [window] {
#if defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__))
            if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED)
                return VkExtent2D{};
#endif
            int width{},height{}; SDL_Vulkan_GetDrawableSize(window, &width, &height);
            return VkExtent2D{width>0?static_cast<std::uint32_t>(width):0,
                              height>0?static_cast<std::uint32_t>(height):0};
        };
    }
    return std::make_unique<SurfaceHost>(extensions, std::move(createSurface), std::move(drawable), policy);
}
void HandleSdlSurfaceResize(Host& host, SDL_Window* window, const SDL_Event& event) {
    if (!window || event.type != SDL_WINDOWEVENT || event.window.windowID != SDL_GetWindowID(window)) return;
    if (event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED || event.window.event == SDL_WINDOWEVENT_RESTORED ||
        event.window.event == SDL_WINDOWEVENT_MINIMIZED || event.window.event == SDL_WINDOWEVENT_MAXIMIZED)
        host.Resize();
}
}
