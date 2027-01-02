#include "player_host.h"
#include "launcher/ports/windows/launcher.h"
#include "launcher/ports/windows/crash.h"
#include "launcher/ports/windows/jobs.h"

#include <SDL.h>
#include <SDL_syswm.h>
#include "launcher/ports/windows/window_icon.h"
#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <utility>

namespace pal4::sdl_game {
namespace {
class WindowsVulkanPlayerHost final : public PlayerHost {
public:
    std::optional<LauncherChoice> selection;
    std::optional<windows::CrashCapture> capture;
    std::string failure;
    bool presented{};
    void PresentedTitle(std::ostream&) override { presented=true; }
    void PresentedScene(std::string_view, std::string_view, int, bool, std::ostream&) override { presented=true; }
    void ReportRuntimeFailure(const char* message) noexcept override {
        if (!capture) return;
        capture->RuntimeFailure(message,presented);
        try { failure=message; } catch (...) {}
    }
    bool OpenTitleSettingsAtStartup() const override { return selection && selection->settings; }
    void SetWindowIcon(SDL_Window* window) const override {
        SDL_SysWMinfo info{};
        SDL_VERSION(&info.version);
        if (!SDL_GetWindowWMInfo(window, &info) || info.subsystem != SDL_SYSWM_WINDOWS) return;
        for (bool isSmall : {false, true}) {
            if (auto icon = windows::WindowIcon(isSmall))
                SendMessageW(info.info.win.window, WM_SETICON, isSmall ? ICON_SMALL : ICON_BIG,
                             reinterpret_cast<LPARAM>(icon));
        }
    }
    PlayerStartupDefaults Defaults() const override {
        auto defaults=PlayerHost::Defaults();
        if(selection){
            defaults.data=selection->data;
            defaults.ui=selection->ui;
        }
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
        // SDL always returns UTF-8, not the Windows ANSI code page.
        return std::filesystem::path(windows::Wide(base.get())) / name;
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
    int result=1;
    try {
        if(!BypassWindowsLauncher(argc)) {
            host.selection=ShowWindowsLauncher(host.Defaults().data);
            if(!host.selection)return 0;
            // Only interactive sessions feed the launcher's pending-report queue.
            host.capture.emplace(true,PAL4_LAUNCHER_VERSION);
        }
        // The launcher uses Win32 coordinates. Request physical pixels only
        // for the subsequent SDL video session, before it enumerates displays.
        // Otherwise 2560x1600 at 150% is saved as 1707x1067 in desktop mode.
        SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS,"permonitorv2");
        SDL_SetHint(SDL_HINT_WINDOWS_DPI_SCALING,"0");
        result=run(argc,argv,host);
        if(result!=4 || !host.capture)return result;
        host.capture->RuntimeFailure(nullptr,host.presented);
    } catch (const std::exception& error) {
        std::cerr << "PAL4: " << error.what() << '\n';
        if(!host.capture)return 1;
        host.capture->RuntimeFailure(error.what(),host.presented,1);
        host.failure=error.what();
    }
    std::wstring detail;
    try { detail=windows::Wide(host.failure); } catch (...) {}
    MessageBoxW(nullptr,(detail+L"\n\n可在下次打开启动器时提交错误报告。").c_str(),
                host.presented ? L"游戏运行出错" : L"游戏未能启动",MB_OK | MB_ICONERROR);
    return result;
}

} // namespace pal4::sdl_game
