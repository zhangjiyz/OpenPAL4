#pragma once
#include "launcher/ui/home.h"
#include <cstdint>
#include <fstream>

namespace pal4::switch_game {
// The game preset and the launcher theme have independent lifetimes.
class LauncherTheme {
    const char *file_;
    int mode_{};
    bool light_{};
    std::uint64_t nextRead_{};
public:
    explicit LauncherTheme(const char *path = "sdmc:/switch/pal4-vulkan/launcher-theme.txt") : file_(path) {
        std::ifstream file(file_);
        int mode{};
        if (file >> mode && (file >> std::ws).eof()) mode_ = launcher::ui::themeMode(mode);
    }
    int mode() const { return mode_; }
    void invalidate() { nextRead_ = 0; }
    bool cycle() {
        mode_ = launcher::ui::nextTheme(mode_);
        invalidate();
        std::ofstream file(file_, std::ios::trunc);
        file << mode_ << '\n';
        file.close();
        return bool(file);
    }
    // Applet focus/resume forces a refresh; otherwise poll at most every
    // two seconds, and never issue a settings IPC for explicit light/dark.
    template<class Read>
    const launcher::ui::Palette &colors(std::uint64_t nowMs, Read read) {
        if (!mode_ && nowMs >= nextRead_) {
            if (auto light = read()) light_ = *light;
            nextRead_ = nowMs + 2000;
        }
        return launcher::ui::palette(mode_, light_);
    }
};
} // namespace pal4::switch_game
