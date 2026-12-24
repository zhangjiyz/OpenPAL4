#include "sdl_vulkan_surface.h"
#include "../../../../android_surface_size.h"
#include <SDL_system.h>
#include <android/log.h>
#include <android/native_window_jni.h>
#include <vulkan/vulkan_android.h>
#include <stdexcept>
#include <string>

namespace pal4::vulkan {
namespace {
// SDL 2.32.10 passes driverdata->native_window straight to Vulkan, while
// onNativeSurfaceDestroyed can release it on the UI thread. Get an owned
// reference from the current Java Surface instead of borrowing that pointer.
VkSurfaceKHR CreateAndroidSurface(VkInstance instance) {
    auto* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
    if (!env) throw std::runtime_error("Android surface: missing JNI environment");
    auto activity = static_cast<jobject>(SDL_AndroidGetActivity());
    auto type = activity ? env->GetObjectClass(activity) : nullptr;
    auto getter = type ? env->GetStaticMethodID(type, "getNativeSurface", "()Landroid/view/Surface;") : nullptr;
    auto surface = getter ? env->CallStaticObjectMethod(type, getter) : nullptr;
    const bool failed = env->ExceptionCheck();
    if (failed) env->ExceptionClear();
    std::unique_ptr<ANativeWindow, decltype(&ANativeWindow_release)> window(
        !failed && surface ? ANativeWindow_fromSurface(env, surface) : nullptr, ANativeWindow_release);
    if (surface) env->DeleteLocalRef(surface);
    if (type) env->DeleteLocalRef(type);
    if (activity) env->DeleteLocalRef(activity);
    if (failed || env->ExceptionCheck()) {
        env->ExceptionClear();
        throw std::runtime_error("Android surface: SDL native surface lookup failed");
    }
    if (!window) return VK_NULL_HANDLE;
    VkAndroidSurfaceCreateInfoKHR info{VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
    info.window = window.get();
    VkSurfaceKHR result{};
    const auto status = vkCreateAndroidSurfaceKHR(instance, &info, nullptr, &result);
    if (status == VK_ERROR_SURFACE_LOST_KHR) return VK_NULL_HANDLE;
    if (status != VK_SUCCESS)
        throw std::runtime_error("vkCreateAndroidSurfaceKHR: " + std::to_string(status));
    return result;
}
}
std::unique_ptr<Host> CreateSdlHost(SDL_Window* window,RenderPreferences settings) {
    auto host = CreateSdlSurfaceHost(window, HostPolicy{
        .apiVersion=VK_API_VERSION_1_1,
        .recoverSurfaceLoss=true,
        .compositorHandlesOrientation=true,
        .followDrawableSize=true,
        .pipelineSceneSubmissions=true,
        .sceneAnisotropy=settings.anisotropy,
        .frameRateLimit=settings.frameRateLimit
    }, CreateAndroidSurface, [window] {
        int w{},h{};
        if(!android::surfaceSize.Read(w,h))SDL_GetWindowSize(window,&w,&h);
        return VkExtent2D{w>0?std::uint32_t(w):0,h>0?std::uint32_t(h):0};
    });
    __android_log_print(ANDROID_LOG_INFO, "PAL4", "Display: fps_limit=%u anisotropy=%u active=%.1f",
        settings.frameRateLimit,settings.anisotropy,host->sceneAnisotropy());
    return host;
}
void HandleSdlWindowEvent(Host& host, SDL_Window* window, const SDL_Event& event) {
    if(event.type==SDL_APP_WILLENTERBACKGROUND || event.type==SDL_APP_DIDENTERFOREGROUND){
        host.SetSurfaceAvailable(event.type==SDL_APP_DIDENTERFOREGROUND);
        return;
    }
    if (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_RESTORED &&
        window && event.window.windowID == SDL_GetWindowID(window) && !host.HasSurface())
        host.SetSurfaceAvailable(true);
    HandleSdlSurfaceResize(host, window, event);
}
}
