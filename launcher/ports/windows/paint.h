#pragma once
#include "launcher/ui/home.h"
#include <windows.h>
#include <array>
#include <string>

namespace pal4::sdl_game::windows {
namespace ui = pal4::launcher::ui;
enum Action {
    Play = 101,
    Settings,
    Data,
    About,
    Help,
    Exit,
    Version,
    Theme,
    Update,
    Crash,
    Github,
    Cnb,
    QQ,
    Back,
    Download,
    End
};
enum class Page { Home, About, Help, Update, Lan };

// The model determines display and tab order. Control IDs remain tied to
// commands, not to their current position in the shared layout.
constexpr Action HomeCommand(ui::HomeAction action) {
    switch (action) {
    case ui::HomeAction::Play: return Play;
    case ui::HomeAction::Settings: return Settings;
    case ui::HomeAction::Data: return Data;
    case ui::HomeAction::About: return About;
    case ui::HomeAction::Help: return Help;
    case ui::HomeAction::Exit: return Exit;
    }
    return End;
}

inline std::string PlatformVersion(const std::string &port) { return "Windows(" + port + ")"; }
inline std::string AboutHeading(const std::string &core, const std::string &port,
                                const std::string &day, const std::string &revision) {
    return std::string(ui::aboutLabel) + " · 核心 " + core + " · " + PlatformVersion(port) +
           " · 构建日期 " + day + " · Git " + revision;
}

struct View {
    Page page{Page::Home};
    std::wstring status, path, report, heading;
    std::array<std::wstring,2> versions;
    bool ready{}, uploading{}, uploaded{}, checking{}, exporting{};
    int theme{};
    bool systemLight{true};
    const ui::Palette &Colors() const { return ui::palette(theme, systemLight); }
    int percent{-1};
    float scale{1};
};
class PaintSession {
    ULONG_PTR token{};

  public:
    PaintSession();
    ~PaintSession();
};
ui::Rect Bounds(Action id);
std::wstring Label(Action id, const View &view);
RECT ProgressBounds(const View &view);
struct LanDisplay;
void PaintBackground(HDC dc, const View &view, const RECT &dirty, const LanDisplay *lan = nullptr);
void PaintLanControl(const DRAWITEMSTRUCT &item, const View &view, const LanDisplay &lan, bool hover);
void PaintButton(HDC dc, const View &view, Action id, unsigned state, bool hover);
} // namespace pal4::sdl_game::windows
