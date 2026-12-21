#include "sdl_vulkan_surface.h"

namespace pal4::vulkan {
std::unique_ptr<Host> CreateSdlHost(SDL_Window* window) {
    // Match the SPIR-V target environment used by the desktop build.
#ifdef _WIN32
    constexpr auto version = VK_API_VERSION_1_2;
#else
    constexpr auto version = VK_API_VERSION_1_1;
#endif
#ifdef __APPLE__
    // UIKit/AppKit can change the Metal drawable independently of window
    // events. Compare its pixel size at frame boundaries, keeping input in points.
    HostPolicy policy{.apiVersion=version};
    policy.followDrawableSize=true;
    return CreateSdlSurfaceHost(window, policy);
#else
    return CreateSdlSurfaceHost(window, HostPolicy{.apiVersion=version});
#endif
}
void HandleSdlWindowEvent(Host& host, SDL_Window* window, const SDL_Event& event) {
    HandleSdlSurfaceResize(host, window, event);
}
}
