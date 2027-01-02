#pragma once
#include <filesystem>
#include <optional>
#include <string>
namespace pal4::sdl_game {
// A cancelled launcher returns no path. Paths name the original gamedata directory.
struct LauncherChoice {
    std::filesystem::path data;
    bool settings{};
    std::filesystem::path ui;
};
std::optional<LauncherChoice> ShowWindowsLauncher(const std::filesystem::path &initial);
inline bool BypassWindowsLauncher(int argc) noexcept { return argc != 1; }

inline std::wstring MissingWindowsData(const std::filesystem::path &directory) {
    std::wstring missing;
    for (auto file : {L"PALActor.cpk", L"script.cpk", L"ui.cpk", L"database.cpk", L"2d.cpk"}) {
        std::error_code ec;
        if (directory.empty() || !std::filesystem::is_regular_file(directory / file, ec)) {
            if (!missing.empty())
                missing += L"、";
            missing += file;
        }
    }
    return missing;
}
} // namespace pal4::sdl_game
