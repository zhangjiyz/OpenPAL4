#pragma once
#include "sdl_vulkan_host.h"
#include "vulkan_surface_host.h"

namespace pal4::vulkan {
std::unique_ptr<Host> CreateSdlSurfaceHost(SDL_Window*, HostPolicy,
                                           SurfaceHost::CreateSurface createSurface = {},
                                           SurfaceHost::DrawableExtent drawable = {});
void HandleSdlSurfaceResize(Host&, SDL_Window*, const SDL_Event&);
}
