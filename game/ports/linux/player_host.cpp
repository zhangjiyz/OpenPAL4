#include "player_host.h"
#include <SDL.h>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <stdexcept>

namespace pal4::sdl_game {
namespace {
namespace fs = std::filesystem;
fs::path UserDir(const char* variable, const char* fallback) {
    if (const char* value = std::getenv(variable); value && *value && fs::path(value).is_absolute()) return value;
    if (const char* home = std::getenv("HOME"); home && *home) return fs::path(home) / fallback;
    throw std::runtime_error("HOME is not set and no absolute XDG directory is available");
}
class LinuxPlayerHost final : public PlayerHost {
public:
    bool OpenTitleSettingsAtStartup() const override {
        const auto* value = std::getenv("PAL4_LAUNCHER_SETTINGS");
        return value && std::string_view(value) == "1";
    }
    bool AcceptArgument(std::string_view arg) const override { return arg == "--play"; }
    PlayerStartupDefaults Defaults() const override {
        PlayerStartupDefaults result;
        result.saves = UserDir("XDG_DATA_HOME", ".local/share") / "pal4";
        result.logs = UserDir("XDG_STATE_HOME", ".local/state") / "pal4" / "logs";
        const auto imported = result.saves / "resources" / "gamedata";
        if (fs::is_directory(imported)) result.data = imported;
        return result;
    }
    fs::path ShaderPath(std::string_view name) const override {
#ifdef PAL4_R36S
        // The bundled ARM loader (not the game) owns /proc/self/exe.
        return fs::current_path() / name;
#endif
        const std::unique_ptr<char, decltype(&SDL_free)> base(SDL_GetBasePath(), SDL_free);
        if (!base) throw std::runtime_error("cannot locate Vulkan player shaders");
        return fs::path(base.get()) / name;
    }
    void PrepareSaveRoot(const fs::path& root, const fs::path& installed) const override {
        PlayerHost::PrepareSaveRoot(root, installed);
        for (const auto* name : {"config.cfg", "pal4.set"})
            if (!fs::exists(root / name) && fs::exists(installed / name))
                fs::copy_file(installed / name, root / name, fs::copy_options::skip_existing);
    }
    std::optional<PlayerTestDisplay> SelectTestDisplay() const override {
        const char* flag = SDL_getenv("PAL4_TEST_DISPLAY");
        if (!flag || std::string_view(flag) != "1") return {};
        const int count = SDL_GetNumVideoDisplays();
        for (int i = 0; i < count; ++i) {
            SDL_DisplayMode mode{};
            if (SDL_GetCurrentDisplayMode(i, &mode) == 0 && mode.w == 3840 && mode.h == 2160) {
                const char* name = SDL_GetDisplayName(i);
                return PlayerTestDisplay{i, name ? name : "", mode.w, mode.h};
            }
        }
        throw std::runtime_error("PAL4_TEST_DISPLAY=1 requires a current 3840x2160 display");
    }
};
}
int RunPlayerHost(int argc, char** argv, RunPlayer run) {
    LinuxPlayerHost host;
    try { return run(argc, argv, host); }
    catch (const std::exception& error) { std::cerr << "PAL4: " << error.what() << '\n'; return 1; }
}
}
