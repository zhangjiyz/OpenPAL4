#pragma once

#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>

namespace pal4::sdl_game {

struct PlayerStartupDefaults {
    std::filesystem::path data = "PAL4/gamedata";
    std::filesystem::path logs = "logs";
    std::filesystem::path saves;
    std::filesystem::path ui;
    int width = 640;
    int height = 480;
    bool noShadows = false;
    std::string audioBackend;
};

struct PlayerTestDisplay {
    int index;
    std::string name;
    int desktop_width, desktop_height;
};

class PlayerHost {
public:
    virtual ~PlayerHost() = default;
    virtual PlayerStartupDefaults Defaults() const { return {}; }
    virtual bool AcceptArgument(std::string_view) const { return false; }
    virtual std::filesystem::path ResolvePath(const std::filesystem::path& path) const {
        return std::filesystem::absolute(path);
    }
    virtual std::filesystem::path ShaderPath(std::string_view name) const {
        return std::filesystem::path(name);
    }
    virtual void PrepareSaveRoot(const std::filesystem::path& root, const std::filesystem::path&) const {
        std::filesystem::create_directories(root);
    }
    virtual bool Poll(std::ostream&) { return true; }
    virtual bool NeedsSdlVideo() const { return true; }
    virtual bool OpenTitleSettingsAtStartup() const { return false; }
    virtual bool ConsumeBackgroundSaveRequest() { return false; }
#if defined(__ANDROID__) || defined(PAL4_IOS)
    virtual bool ForceVirtualPad() const { return false; }
    virtual void SaveForceVirtualPad(bool) {}
#endif
#if defined(__ANDROID__) || defined(__APPLE__)
    virtual void PresentMovieSkip(std::uint64_t) {}
    virtual bool ConsumeMovieSkip(std::uint64_t) { return false; }
    virtual void ReserveHudCorner(float,float) {}
    virtual int PollCombatTilt(bool) { return 0; }
    virtual void PresentStorySpeed(bool) {}
    virtual void ReportSceneSampleMask(unsigned) {}
    virtual bool StorySpeedHeld() const { return false; }
#endif
    // Called after SDL video initialization and before window creation.
    virtual std::optional<PlayerTestDisplay> SelectTestDisplay() const { return {}; }
    virtual void PresentedTitle(std::ostream&) {}
#ifdef __APPLE__
    // Explicit title menu exit only. Window close and SDL_QUIT exit the app.
    virtual void OnTitleExit() {}
#endif
    virtual void PresentedScene(std::string_view, std::string_view, int, bool, std::ostream&) {}
};

using RunPlayer = int (*)(int, char**, PlayerHost&);
int RunPlayerHost(int argc, char** argv, RunPlayer run);

} // namespace pal4::sdl_game
