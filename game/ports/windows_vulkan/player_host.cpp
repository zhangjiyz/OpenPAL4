#include "player_host.h"
#include "launcher/ports/windows/launcher.h"
#include "launcher/ports/windows/crash.h"

#include <SDL.h>
#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <utility>

namespace pal4::sdl_game {
namespace {
class WindowsVulkanPlayerHost final : public PlayerHost {
public:
    std::optional<std::filesystem::path> selectedData;
    bool openSettings{};
    bool OpenTitleSettingsAtStartup() const override { return openSettings; }
    PlayerStartupDefaults Defaults() const override {
        auto defaults=PlayerHost::Defaults();
        if(selectedData)defaults.data=*selectedData;
        return defaults;
    }
    std::optional<PlayerTestDisplay> SelectTestDisplay() const override {
        const char* flag=SDL_getenv("PAL4_TEST_DISPLAY");
        if (!flag || std::string_view(flag)!="1") return {};

        const int displays=SDL_GetNumVideoDisplays();
        if (displays<=0) throw std::runtime_error("cannot enumerate SDL test displays: "+std::string(SDL_GetError()));
        const auto is4k=[](const SDL_DisplayMode& mode){ return mode.w==3840 && mode.h==2160; };
        std::optional<PlayerTestDisplay> selected;
        for (int index=0;index<displays;++index) {
            SDL_DisplayMode desktop{};
            const bool desktop4k=SDL_GetDesktopDisplayMode(index,&desktop)==0 && is4k(desktop);
            if (!desktop4k && !selected) {
                const int modes=SDL_GetNumDisplayModes(index);
                for (int mode=0;mode<modes;++mode) {
                    SDL_DisplayMode available{};
                    if (SDL_GetDisplayMode(index,mode,&available)==0 && is4k(available)) {
                        const char* name=SDL_GetDisplayName(index);
                        selected=PlayerTestDisplay{index,name?name:"",desktop.w,desktop.h};
                        break;
                    }
                }
            }
            if (desktop4k) {
                const char* name=SDL_GetDisplayName(index);
                return PlayerTestDisplay{index,name?name:"",desktop.w,desktop.h};
            }
        }
        if (!selected) throw std::runtime_error("PAL4_TEST_DISPLAY=1 requires an SDL display supporting 3840x2160");
        return selected;
    }

    std::filesystem::path ShaderPath(std::string_view name) const override {
        const std::unique_ptr<char, decltype(&SDL_free)> base(SDL_GetBasePath(), SDL_free);
        if (!base) throw std::runtime_error("cannot locate Vulkan player shaders");
        return std::filesystem::path(base.get()) / name;
    }

    void PrepareSaveRoot(const std::filesystem::path& root, const std::filesystem::path& installed) const override {
        PlayerHost::PrepareSaveRoot(root, installed);
        for (const auto* name : {"config.cfg", "pal4.set"}) {
            if (!std::filesystem::exists(root / name) && std::filesystem::exists(installed / name))
                std::filesystem::copy_file(installed / name, root / name, std::filesystem::copy_options::skip_existing);
        }
    }
};
} // namespace

int RunPlayerHost(int argc, char** argv, RunPlayer run) {
    WindowsVulkanPlayerHost host;
    try {
        if(!BypassWindowsLauncher(argc)) {
            auto selected=ShowWindowsLauncher(host.Defaults().data);
            if(!selected)return 0;
            host.openSettings=selected->settings;
            host.selectedData=std::move(selected->data);
        }
        // Only interactive sessions feed the launcher's pending-report queue.
        windows::CrashCapture capture(host.selectedData.has_value(), PAL4_LAUNCHER_VERSION);
        const int result = run(argc, argv, host);
        if (result == 4) // SDL Run caught a fatal runtime exception.
            capture.RuntimeFailure();
        return result;
    } catch (const std::exception& error) {
        std::cerr << "PAL4: " << error.what() << '\n';
        return 1;
    }
}

} // namespace pal4::sdl_game
