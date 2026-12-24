#pragma once
#include "../../app/sdl/ui_frame_service.h"
#include "../../app/sdl/frame_platform.h"
#include "ui/game/dialog_assets.h"
#include <SDL.h>
#include <filesystem>
#include <memory>
#include <string>
#include "vulkan_host.h"
#include "render_preferences.h"
namespace Rml {class Context;}
namespace pal4::portable {struct ChapterHost;class RenderBackend;struct ScreenFadeState;}
namespace pal4::vulkan {
// SDL and window are caller-owned. Retire chapter and UI consumers before this
// platform. The player owns input, media and the event/game-state loop.
class SdlPlayerPlatform final {
public:
    SdlPlayerPlatform(SDL_Window*,const std::filesystem::path& vertex,const std::filesystem::path& fragment,
                      std::string uiAssets,const std::string& uiLog,portable::UiReader reader={},RenderPreferences preferences={});
    ~SdlPlayerPlatform();
    void BindChapter(portable::ChapterHost&,bool disableShadows=false);
    portable::RenderBackend& Backend();
    Host& NativeHost();
    Rml::Context& UiContext();
    sdl_game::UiFrameService& UiFrames();
    sdl_game::FramePlatform& Frames();
    void DrawVideoFrame(std::span<const std::uint8_t>,int width,int height);
    void DrawSceneBackground(std::span<const std::uint8_t>);
#ifdef PAL4_ANDROID_DUAL_SCREEN
    bool BeginSecondaryMenu(VkExtent2D size, const std::function<void()>& prepare,
                            std::function<void(std::vector<std::uint8_t>,int,int)> deliver, bool& routed);
#endif
    void DrawScreenFade(const portable::ScreenFadeState&);
private:
    struct Impl;std::unique_ptr<Impl> impl_;
};
}
