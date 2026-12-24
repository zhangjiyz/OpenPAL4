#include "launcher/ports/switch/launch_policy.h"
#include "launcher/ports/switch/launcher_tap.h"
#include "launcher/ports/switch/pending_crash.h"
#include "launcher/ports/switch/theme.h"
#include <filesystem>
#include <chrono>
#include <cassert>

using namespace pal4::switch_game;

int main() {
    constexpr auto id = "--pal4-dev-build=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    const char *args[] = {playerPath, id, "--load-slot", "90"};
    assert(ShowLauncher(0, nullptr));
    assert(ShowLauncher(1, args));
    assert(ShowLauncher(2, args)); // old P4Dev Play
    assert(!ShowLauncher(4, args));
    const char *direct[] = {playerPath, "--no-shadows"};
    assert(!ShowLauncher(2, direct));

    TapGesture g;
    assert(!g.sample(1, 1, 500, 145)); // held across transition
    assert(!g.sample(0));
    assert(!g.sample(1, 1, 700, 190));
    assert(!g.sample(1, 1, 708, 189));
    const auto once = g.sample(0);
    assert(once && once->x == 700 && once->y == 190);
    assert(!g.sample(0));
    for (const auto p : {Tap{-1, 0}, Tap{1280, 1}, Tap{0, 720}}) {
        assert(!g.sample(1, 2, p.x, p.y));
        assert(!g.sample(0));
    }
    assert(!g.sample(1, 2, 200, 200));
    assert(!g.sample(1, 2, 260, 200)); // swipe
    assert(!g.sample(1, 2, 200, 200));
    assert(!g.sample(0));
    assert(!g.sample(1, 2, 200, 200));
    assert(!g.sample(2));
    assert(!g.sample(1, 2, 200, 200));
    assert(!g.sample(0));
    assert(!g.sample(1, 2, 200, 200));
    assert(!g.sample(1, 3, 200, 200));
    assert(!g.sample(0));

    for (int i = 0; i < 7; ++i) {
        const auto box = i < 4 ? ui::card(i) : ui::footer(i-4);
        const auto hit = LauncherTap({box.x+2, box.y+30}, Page::home, false, false);
        assert(hit.action == TapAction::confirm && hit.item == Item(i));
        assert(LauncherTap({box.x, box.y+box.h}, Page::home, false, false).action == TapAction::none);
        assert(LauncherTap({box.x, box.y}, Page::home, true, false).action == TapAction::none);
    }
    const Extras all{true, true};
    for (auto box : {ui::crashBox, ui::updateBox}) {
        Tap p{box.x+2,box.y+4};
        assert(LauncherTap(p,Page::home,false,false).action == TapAction::none);
        auto hit = LauncherTap(p, Page::home,false,false,all);
        assert(hit.item == (box.y == ui::crashBox.y ? Item::crash : Item::update));
        assert(LauncherTap(p,Page::crash,false,false,all).action == TapAction::none);
    }
    assert(Move(Item::play,1,0,{}) == Item::settings);
    assert(Move(Item::settings,0,1,{}) == Item::saves);
    assert(Move(Item::saves,0,1,{}) == Item::exit);
    assert(Move(Item::exit,-1,0,{}) == Item::help);
    assert(Move(Item::saves,0,1,all) == Item::crash);
    assert(Move(Item::crash,0,1,all) == Item::help);
    assert(Move(Item::play,0,-1,all) == Item::theme);
    assert(Move(Item::settings,0,-1,all) == Item::update);
    assert(Move(Item::settings,0,-1,{}) == Item::theme);
    assert(Move(Item::theme,1,0,{}) == Item::theme);
    assert(Move(Item::theme,1,0,all) == Item::update);
    assert(Move(Item::update,-1,0,all) == Item::theme);
    assert(Move(Item::update,0,1,all) == Item::settings);
    for (auto page : {Page::about,Page::help,Page::details}) {
        assert(Scrollable(page));
        assert(LauncherTap({415,670}, page, false, false).action == TapAction::previous);
        assert(LauncherTap({715,670}, page, false, false).action == TapAction::next);
    }
    for (auto page : {Page::data,Page::saves}) {
        assert(LauncherTap({115,275}, page, false, true).action == TapAction::toggle);
        assert(LauncherTap({115,275}, page, false, false).action == TapAction::none);
        assert(LauncherTap({115,670}, page, false, false).action == TapAction::none);
        assert(LauncherTap({115,670}, page, false, true).action == TapAction::confirm);
        assert(LauncherTap({415,670}, page, false, true).action == TapAction::previous);
        assert(LauncherTap({715,670}, page, false, true).action == TapAction::next);
    }
    // A double tap on Import cannot confirm destructive overwrite.
    assert(LauncherTap({115,670}, Page::replace, false, true).action == TapAction::none);
    assert(LauncherTap({425,670}, Page::replace, false, true).action == TapAction::confirm);
    assert(LauncherTap({115,220}, Page::settings, false, false).action == TapAction::quality);
    for (auto page : {Page::install,Page::details,Page::crash})
        assert(LauncherTap({115,670}, page, false, false).action == TapAction::confirm);
    assert(LauncherTap({1000,670}, Page::home, true, false).action == TapAction::back);
    for (auto page : {Page::home,Page::data,Page::saves,Page::settings,Page::details,Page::install,
                      Page::replace,Page::about,Page::help,Page::crash}) {
        const Tap theme{ui::themeBox.x+1,ui::themeBox.y+1};
        assert(LauncherTap(theme,page,false,false).action == TapAction::theme);
        assert(LauncherTap(theme,page,true,false).action == TapAction::theme);
        if (page != Page::home)
            assert(LauncherTap({1000,670}, page, false, false).action == TapAction::back);
    }

    namespace fs = std::filesystem;
    namespace dev = pal4::dev;
    const auto file = (fs::temp_directory_path() / ("pal4-switch-test-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))).string();
    const auto themeFile = file + ".theme";
    LauncherTheme theme(themeFile.c_str());
    int reads = 0;
    std::optional<bool> systemLight = true;
    auto system = [&] { ++reads; return systemLight; };
    assert(theme.mode() == 0);
    assert(theme.colors(0, system).background == ui::palette(1,false).background && reads == 1);
    systemLight = false;
    assert(theme.colors(1999, system).background == ui::palette(1,false).background && reads == 1);
    assert(theme.colors(2000, system).background == ui::palette(2,false).background && reads == 2);
    systemLight = true;
    theme.invalidate(); // focus/resume
    assert(theme.colors(2010, system).background == ui::palette(1,false).background && reads == 3);
    systemLight.reset();
    assert(theme.colors(4050, system).background == ui::palette(1,false).background && reads == 4);
    for (int n : {1, 2, 0}) {
        assert(theme.cycle() && theme.mode() == n);
        assert(LauncherTheme(themeFile.c_str()).mode() == n);
        assert(theme.colors(7000, system).background == ui::palette(n,true).background);
        assert(reads == (n ? 4 : 5));
    }
    for (const char *invalid : {"3", "1oops", "", "-1"}) {
        std::ofstream(themeFile) << invalid;
        assert(LauncherTheme(themeFile.c_str()).mode() == 0);
    }
    fs::remove(themeFile);
    dev::RecoveryRecord record{};
    auto write = [&] {
        std::ofstream stream(file, std::ios::binary);
        stream.write(reinterpret_cast<char *>(&record), sizeof(record));
    };
    auto pending = [&] { return PendingCrash::Read(file.c_str()); };
    assert(!pending());
    write();
    assert(!pending()); // preallocated file or clean exit
    record.tick = 1;
    std::strcpy(record.build, "0.1.3");
    for (auto kind : {dev::RecoveryKind::application,dev::RecoveryKind::startup}) {
        record.kind = kind;
        write();
        assert(!pending());
    }
    for (auto kind : {dev::RecoveryKind::terminate,dev::RecoveryKind::abort_signal,dev::RecoveryKind::cpu_exception}) {
        record.kind = kind;
        write();
        const auto crash = pending();
        assert(crash && crash->body.find("\"platform\":\"switch\"") != std::string::npos);
        assert(crash->body == pending()->body);
        const auto reply = "{\"reportId\":\"" + crash->id + "\"}";
        assert(!crash->accept(503,reply).empty() && pending());
        assert(!crash->accept(200,"{}").empty() && pending());
        assert(crash->accept(200,reply).empty() && !pending());
        assert(fs::exists(file)); // leave developer diagnostic intact
    }
    std::strcpy(record.build,"recovery-probe-1");
    write();
    assert(!pending());
    fs::remove(file);
    fs::remove(file + ".sent");
}
