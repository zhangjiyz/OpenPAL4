#pragma once

#include <string_view>

namespace pal4::switch_game {
inline constexpr char playerPath[] = "sdmc:/switch/pal4-vulkan/pal4_vulkan.nro";
inline constexpr char homePath[] = "sdmc:/switch/pal4-dev/pal4_dev_launcher.nro";
inline constexpr std::string_view buildPrefix = "--pal4-dev-build=";

// The old P4Dev Play button always supplied a digest. It identifies the
// binary; it is not a request to skip the launcher. Keep explicit test
// commands (e.g. --load-slot 90) on the direct player path.
inline bool ShowLauncher(int argc, const char *const *argv) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (!arg.empty() && !arg.starts_with(buildPrefix))
            return false;
    }
    return true;
}
} // namespace pal4::switch_game
