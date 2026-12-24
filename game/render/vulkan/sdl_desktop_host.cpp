#include "sdl_vulkan_surface.h"

namespace pal4::vulkan {
std::unique_ptr<Host> CreateSdlHost(SDL_Window* window,RenderPreferences preferences) {
    // Match the SPIR-V target environment used by the desktop build.
#ifdef _WIN32
    constexpr auto version = VK_API_VERSION_1_2;
#else
    constexpr auto version = VK_API_VERSION_1_1;
#endif
    HostPolicy policy{.apiVersion=version};
    policy.frameRateLimit=preferences.frameRateLimit;
    policy.sceneAnisotropy=preferences.anisotropy;
#ifdef __APPLE__
    // UIKit/AppKit can change the Metal drawable independently of window
    // events. Compare its pixel size at frame boundaries, keeping input in points.
    policy.followDrawableSize=true;
#endif
    return CreateSdlSurfaceHost(window, policy);
}
void HandleSdlWindowEvent(Host& host, SDL_Window* window, const SDL_Event& event) {
    HandleSdlSurfaceResize(host, window, event);
}
}
