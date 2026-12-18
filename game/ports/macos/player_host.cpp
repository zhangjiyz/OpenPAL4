#include "player_host.h"
#include <SDL.h>
#include <iostream>
#include <memory>
#include <stdexcept>

namespace pal4::sdl_game {
bool PrepareMacResources(const std::filesystem::path& root);

namespace {
namespace fs = std::filesystem;
fs::path SdlPath(char* path) {
    std::unique_ptr<char, decltype(&SDL_free)> owner(path, SDL_free);
    if (!owner) throw std::runtime_error(SDL_GetError());
    return owner.get();
}

class MacPlayerHost final : public PlayerHost {
public:
    bool AcceptArgument(std::string_view arg) const override { return arg == "--play"; }

    PlayerStartupDefaults Defaults() const override {
        PlayerStartupDefaults defaults;
        defaults.saves = SdlPath(SDL_GetPrefPath("", "OpenPAL4"));
        defaults.logs = defaults.saves / "logs";
        defaults.data = defaults.saves / "resources" / "gamedata";
        defaults.width = 1280;
        defaults.height = 720;
        return defaults;
    }

    fs::path ShaderPath(std::string_view name) const override {
        return SdlPath(SDL_GetBasePath()) / name;
    }
};
}

int RunPlayerHost(int argc, char** argv, RunPlayer run) {
    MacPlayerHost host;
    try {
        // The distributable app carries its own loader and MoltenVK driver.
        // Make SDL use the same loader as the renderer, even with Homebrew installed.
        const auto resources = SdlPath(SDL_GetBasePath());
        const auto driver = resources / "vulkan/icd.d/MoltenVK_icd.json";
        if (fs::is_regular_file(driver)) {
            const auto loader = (resources / "../Frameworks/libvulkan.1.dylib").lexically_normal();
            SDL_setenv("SDL_VULKAN_LIBRARY", loader.c_str(), 1);
            SDL_setenv("VK_DRIVER_FILES", driver.c_str(), 1);
        }
        // Keep explicit data paths, self-tests and automated routes non-interactive.
        const bool interactive = argc == 1 || (argc == 2 && std::string_view(argv[1]) == "--play");
        if (interactive && !PrepareMacResources(host.Defaults().saves)) return 0;
        return run(argc, argv, host);
    } catch (const std::exception& error) {
        std::cerr << "OpenPAL4: " << error.what() << '\n';
        if (argc == 1) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "OpenPAL4", error.what(), nullptr);
        return 1;
    }
}
}
