#include "../../render/vulkan/sdl_vulkan_host.h"
#include "../../render/vulkan/scene_sampling.h"
#include "../../render/vulkan/presentation_pacer.h"
#if defined(_WIN32)
#include "../../render/vulkan/sdl_vulkan_surface.h"
#include "../../ports/android/android_surface_size.h"
#include <SDL_vulkan.h>
#endif

#include <iostream>
#include <stdexcept>
#include <string>

#include "vulkan_host_test_util.h"

static_assert([] {
    using namespace std::chrono;
    using pal4::vulkan::PresentationPacer;
    const auto start=steady_clock::time_point{}+seconds(1);
    PresentationPacer unlimited;
    if (unlimited.Deadline(start)!=start || unlimited.Deadline(start)!=start) return false;
    for (unsigned fps : {30u,60u,90u,120u}) {
        PresentationPacer cap(fps);
        auto tick=start;
        if (cap.Deadline(tick)!=start) return false;
        for (unsigned frame=0;frame<fps;++frame)
            tick=cap.Deadline(tick+milliseconds(2)); // work and wake-up jitter
        if (abs(tick-start-seconds(1))>microseconds(20)) return false;
        const auto resumed=start+seconds(10);
        if (cap.Deadline(resumed)!=resumed || cap.Deadline(resumed)<=resumed) return false;
    }
    return true;
}());

static_assert([] {
    using namespace pal4::vulkan;
    if (ResolveSceneAnisotropy(16,VK_FALSE,16.f)!=1.f ||
        ResolveSceneAnisotropy(16,VK_TRUE,1.f)!=1.f ||
        ResolveSceneAnisotropy(16,VK_TRUE,6.f)!=6.f ||
        ResolveSceneAnisotropy(3,VK_TRUE,16.f)!=1.f) return false;
    for (unsigned level : {1u,2u,4u,8u,16u})
        if (ResolveSceneAnisotropy(level,VK_TRUE,16.f)!=level) return false;
    VkSamplerCreateInfo sampler{};
    sampler.minFilter=sampler.magFilter=VK_FILTER_LINEAR;
    ApplySceneAnisotropy(sampler,1.f,false,false);
    ApplySceneAnisotropy(sampler,8.f,true,false);
    ApplySceneAnisotropy(sampler,8.f,false,true);
    sampler.minFilter=VK_FILTER_NEAREST;
    ApplySceneAnisotropy(sampler,8.f,false,false);
    if (sampler.anisotropyEnable) return false;
    sampler.minFilter=VK_FILTER_LINEAR;
    ApplySceneAnisotropy(sampler,8.f,false,false);
    return sampler.anisotropyEnable && sampler.maxAnisotropy==8.f && sampler.maxLod==0.f;
}());

#if defined(_WIN32)
static_assert(pal4::vulkan::HostPolicy{}.sceneAnisotropy==1);
static_assert(pal4::vulkan::NeedsRobustBufferAccess(0x13b5,"Arm GPU"));
static_assert(pal4::vulkan::NeedsRobustBufferAccess(0,"Mali-G610 MC6"));
static_assert(pal4::vulkan::NeedsRobustBufferAccess(0,"Immortalis-G720"));
static_assert(!pal4::vulkan::NeedsRobustBufferAccess(0x5143,"Adreno (TM) 660"));
static_assert(!pal4::vulkan::NeedsSurfaceResize(VK_SUBOPTIMAL_KHR,true));
static_assert(pal4::vulkan::NeedsSurfaceResize(VK_SUBOPTIMAL_KHR,false));
static_assert(pal4::vulkan::NeedsSurfaceResize(VK_ERROR_OUT_OF_DATE_KHR,true));
static_assert(!pal4::vulkan::NeedsSurfaceResize(VK_ERROR_DEVICE_LOST,true));
static_assert([]{
    using namespace pal4::vulkan;
    VkSurfaceCapabilitiesKHR caps{};
    caps.minImageExtent={1,1};
    caps.maxImageExtent={4096,4096};
    caps.currentExtent={2176,1080};
    constexpr VkExtent2D full{2400,1080};
    if(SwapchainSize(caps,full,false).width!=2176 || SwapchainSize(caps,full,true).width!=2400 ||
       !DrawableChanged(caps.currentExtent,full) || DrawableChanged(full,full))return false;
    caps.maxImageExtent.width=2176;
    if(SwapchainSize(caps,full,true).width!=2176)return false;
    caps.currentExtent={};
    return !SwapchainSize(caps,full,true).width;
}());
#endif

int main() {
    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_VIDEO) != 0) { std::cerr << SDL_GetError() << '\n'; return 1; }
    SDL_Window* window=SDL_CreateWindow("PAL4 SDL Vulkan hidden test", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
        800, 600, SDL_WINDOW_VULKAN | SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE);
    if (!window) { std::cerr << SDL_GetError() << '\n'; SDL_Quit(); return 1; }
    int result=0;
    try {
        auto host=pal4::vulkan::CreateSdlHost(window);
        ClearFrame(*host);
        SDL_SetWindowSize(window,640,480);
        SDL_PumpEvents();
        SDL_Event event{};
        while (SDL_PollEvent(&event)) pal4::vulkan::HandleSdlWindowEvent(*host,window,event);
        host->Resize();
        ClearFrame(*host);
        std::cout << "SDL Vulkan hidden window: clear/present and resize/present succeeded; extent="
                  << host->extent().width << 'x' << host->extent().height << '\n';
#if defined(_WIN32)
        pal4::android::SurfaceSize layout;
        int w{},h{};
        for(const auto width:{2176,2400,2176}){
            layout.Set(width,1080);
            if(!layout.Read(w,h) || w!=width || h!=1080)throw std::runtime_error("stale immersive layout");
        }
        layout.Set(0,0);
        if(layout.Read(w,h))throw std::runtime_error("stale activity dimensions");
        if(host->sceneAnisotropy()!=1.f)throw std::runtime_error("filtering enabled by default");
        host.reset();
        host=pal4::vulkan::CreateSdlHost(window,{30,16});
        VkPhysicalDeviceFeatures supported{};
        VkPhysicalDeviceProperties device{};
        vkGetPhysicalDeviceFeatures(host->physicalDevice(),&supported);
        vkGetPhysicalDeviceProperties(host->physicalDevice(),&device);
        const auto expected=pal4::vulkan::ResolveSceneAnisotropy(16,supported.samplerAnisotropy,
                                                                 device.limits.maxSamplerAnisotropy);
        if(host->sceneAnisotropy()!=expected)throw std::runtime_error("device filter limit not applied");
        const auto start=std::chrono::steady_clock::now();
        for(unsigned frame=0;frame<7;++frame)ClearFrame(*host);
        const auto elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start);
        if(elapsed.count()<198)throw std::runtime_error("30 FPS cap not applied");
        std::cout<<"30 FPS: 7 presents in "<<elapsed.count()<<" ms, anisotropy="<<expected<<'\n';
        host.reset();
        // Model a stale Android foreground event, then a fresh native window.
        unsigned attempts{};
        host=pal4::vulkan::CreateSdlSurfaceHost(window, {.apiVersion=VK_API_VERSION_1_1,.recoverSurfaceLoss=true},
            [&](VkInstance instance) -> VkSurfaceKHR {
                if (++attempts==2) return VK_NULL_HANDLE;
                VkSurfaceKHR surface{};
                if (!SDL_Vulkan_CreateSurface(window,instance,&surface))
                    throw std::runtime_error(SDL_GetError());
                return surface;
            });
        ClearFrame(*host);
        host->SetSurfaceAvailable(false);
        host->SetSurfaceAvailable(true);
        if (host->HasSurface() || pal4::vulkan::SdlHostSurfaceReady(*host) || host->BeginFrame())
            throw std::runtime_error("stale resume acquired a frame");
        host->SetSurfaceAvailable(true);
        host->SetSurfaceAvailable(true);
        if (!host->HasSurface() || !pal4::vulkan::SdlHostSurfaceReady(*host) || attempts!=3)
            throw std::runtime_error("surface restore was not idempotent");
        ClearFrame(*host);
        std::cout << "Stale resume, restore and present passed\n";
#endif
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; result=1; }
    SDL_DestroyWindow(window); SDL_Quit(); return result;
}
