#include "launcher/ports/switch/launch_policy.h"
#include "launcher/ports/switch/launcher_tap.h"
#include "launcher/ports/switch/lan_navigation.h"
#include "launcher/ports/switch/package_selection.h"
#include "launcher/ports/switch/pending_crash.h"
#include "launcher/ports/switch/theme.h"
#include <filesystem>
#include <chrono>
#include <cassert>

using namespace pal4::switch_game;

int main() {
    static_assert(static_cast<int>(Item::none) < 0);
    static_assert(static_cast<int>(Item::manageSaves) > ui::resumeIndex);
    constexpr auto id = "--pal4-dev-build=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    const char *args[] = {playerPath, id, "--load-slot", "90"};
    assert(ShowLauncher(0, nullptr));
    assert(ShowLauncher(1, args));
    assert(ShowLauncher(2, args)); // old P4Dev Play
    assert(!ShowLauncher(4, args));
    const char *direct[] = {playerPath, "--no-shadows"};
    assert(!ShowLauncher(2, direct));

    for (int scenario = 0; scenario < 6; ++scenario) {
        pal4::launcher::Flow flow;
        StartupUpdate startup(scenario != 1, scenario == 2 ? homePath : playerPath);
        assert(flow.BeginCheck());
        if (scenario == 3) startup.active = false; // player interacted
        const bool newer = scenario != 4;
        assert(flow.FinishCheck({"0.1.7", "test", 1024}, newer));
        assert(startup.Begin(flow, newer, scenario != 5) == (scenario == 0));
        assert(flow.BeginDownload() == (scenario == 0));
        if (!scenario) {
            assert(flow.FinishDownload("cancelled"));
            assert(flow.BeginImport(false));
        } else if (newer) {
            assert(flow.ShowUpdateDetails() && flow.BeginDownload());
        }
    }

    PackageSelection packages;
    const auto first = "sdmc:/same.pal4save", second = "sdmc:/switch/same.pal4save";
    packages.Reset({first, second});
    assert(packages.Label() == first && !packages.OptedIn());
    packages.Toggle();
    assert(packages.OptedIn() && !packages.Step(0) && packages.OptedIn());
    assert(packages.Step(-1) && packages.Label() == second && !packages.OptedIn());
    packages.Toggle();
    assert(packages.Current() == second && packages.OptedIn());
    assert(packages.Step(1) && packages.Label() == first && !packages.OptedIn());
    packages.Toggle();
    packages.Reset({first});
    assert(!packages.OptedIn() && !packages.Step(1) && packages.Label() == first);
    packages.Toggle();
    packages.Reset({});
    packages.Toggle();
    assert(packages.Empty() && packages.Label().empty() && !packages.OptedIn());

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

    for (int i = 0; i < int(ui::homeItems.size()); ++i) {
        const auto box = ui::homeItems[i].box;
        const auto hit = LauncherTap({box.x+2, box.y+30}, Page::home, false, false);
        assert(hit.action == TapAction::confirm && hit.item == Item(i));
        assert(LauncherTap({box.x, box.y+box.h}, Page::home, false, false).action == TapAction::none);
        assert(LauncherTap({box.x, box.y}, Page::home, true, false).action == TapAction::none);
    }
    constexpr auto dataBox = ui::homeItem(ui::HomeAction::Data).box;
    for (int x : {dataBox.x, dataBox.x + dataBox.w/2, dataBox.x + dataBox.w - 1}) {
        const auto data = LauncherTap({x,dataBox.y},Page::home,false,false);
        assert(data.action == TapAction::confirm && data.item == Item::data);
    }
    assert(LauncherTap({ui::statusBox.x,ui::statusBox.y},Page::home,false,false).item == Item::help);
    assert(!Files(Page::manage) && !Scrollable(Page::manage));
    static_assert(ManageStep(0,-1)==2 && ManageStep(2,1)==0 && ManageItem(2)==Item::lan);
    static_assert(LanStep(0,0,-1)==6 && LanStep(0,-1,0)==2 && LanStep(8,1,0)==6);
    const auto lanBox = ImportChoice(2);
    assert(LauncherTap({lanBox.x,lanBox.y},Page::manage,false,false).item==Item::lan);
    assert(LauncherTap({lanBox.x,lanBox.y},Page::manage,true,false).action==TapAction::none);
    assert(!LanAvailable(LanAction::fetch,true,nullptr));
    lan::State network;
    network.peers={{"1","One","10.0.0.1",false},{"2","Two","10.0.0.2",true}};
    assert(LanAvailable(LanAction::pair,true,&network.peers[0]));
    assert(!LanAvailable(LanAction::sync,true,&network.peers[0]));
    assert(LanAvailable(LanAction::fetch,true,&network.peers[1]));
    assert(!LanAvailable(LanAction::fetch,false,&network.peers[1]));
    assert(LanPeerIndex(network,"2")==1);
    std::swap(network.peers[0],network.peers[1]);
    assert(LanPeerIndex(network,"2")==0);
    static_assert(LanPercent(0,0)==-1 && LanPercent(5,20)==25 && LanPercent(21,20)==100);
    static_assert(LanPercent(UINT64_MAX,UINT64_MAX)==100);
    static_assert(LanWaitingSegment(0).x == LanTrack.x && LanWaitingSegment(3600).x == LanTrack.x);
    static_assert(LanWaitingSegment(1800).x + LanWaitingSegment(1800).w == LanTrack.x + LanTrack.w);
    static_assert(LanWaitingSegment(900).x == LanWaitingSegment(2700).x);
    static_assert(LanWaitingSegment(33).x > LanTrack.x && LanTrack.y + LanTrack.h < Back.y);
    static_assert(LanDigit(0).x + LanDigit(5).x + LanDigit(5).w == touchWidth);
    static_assert(LanDigit(3).x - LanDigit(2).x > LanDigit(2).x - LanDigit(1).x);
    for (int i=0;i<9;++i) {
        const auto b=LanBox(i);
        assert(b.x>=212 && b.x+b.w<=1208 && b.y>=289 && b.y+b.h<526);
        for(int j=0;j<9;++j)
            assert(Contains(LanBox(j),{b.x+b.w-1,b.y+b.h-1})==(i==j));
        assert(LauncherTap({b.x,b.y},Page::lan,false,false).action==TapAction::none);
    }
    for (int i = 0; i < 2; ++i) {
        const auto b = ImportChoice(i);
        assert(b.x==72 && b.y==214+i*126 && b.w==1136 && b.h==106);
        for (bool hasFiles : {false,true}) {
            const auto choice = LauncherTap({b.x,b.y},Page::manage,false,hasFiles);
            assert(choice.action==TapAction::confirm && choice.item==(ui::dataChoices[i].saves?Item::manageSaves:Item::data));
            assert(LauncherTap({b.x+b.w-1,b.y+b.h-1},Page::manage,false,hasFiles).item==choice.item);
            assert(LauncherTap({b.x+b.w,b.y},Page::manage,false,hasFiles).action==TapAction::none);
            assert(LauncherTap({b.x,b.y+b.h},Page::manage,false,hasFiles).action==TapAction::none);
            assert(LauncherTap({b.x,b.y},Page::manage,true,hasFiles).action==TapAction::none);
        }
    }
    assert(LauncherTap({Accept.x,Accept.y},Page::manage,false,true).action==TapAction::none);
    const Extras all{true, true};
    for (auto box : {ui::crashBox, ui::updateBox}) {
        Tap p{box.x+2,box.y+4};
        assert(LauncherTap(p,Page::home,false,false).action == TapAction::none);
        auto hit = LauncherTap(p, Page::home,false,false,all);
        assert(hit.item == (box.y == ui::crashBox.y ? Item::crash : Item::update));
        assert(LauncherTap(p,Page::crash,false,false,all).action == TapAction::none);
    }
    assert(Move(Item::play,1,0,{}) == Item::settings);
    for (auto item : {Item::play,Item::settings}) {
        assert(Move(item,0,1,{}) == Item::data);
        assert(Move(item,0,1,all) == Item::data);
    }
    assert(Move(Item::data,0,-1,{}) == Item::play);
    assert(Move(Item::data,1,0,{}) == Item::data);
    assert(Move(Item::data,-1,0,all) == Item::data);
    assert(Move(Item::data,0,1,{}) == Item::help);
    for (auto item : {Item::about,Item::help,Item::exit}) {
        assert(Move(item,0,-1,{}) == Item::data);
        assert(Move(item,0,-1,all) == Item::crash);
    }
    assert(Move(Item::about,-1,0,{}) == Item::exit);
    assert(Move(Item::exit,1,0,{}) == Item::about);
    assert(Move(Item::exit,-1,0,{}) == Item::help);
    assert(Move(Item::data,0,1,all) == Item::crash);
    assert(Move(Item::crash,0,-1,all) == Item::data);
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
    assert(LauncherTap({115,220}, Page::settings, false, false).action == TapAction::none);
    for (auto page : {Page::install,Page::details,Page::crash})
        assert(LauncherTap({115,670}, page, false, false).action == TapAction::confirm);
    assert(LauncherTap({1000,670}, Page::home, true, false).action == TapAction::back);
    for (auto page : {Page::home,Page::manage,Page::data,Page::saves,Page::settings,Page::details,Page::install,
                      Page::replace,Page::about,Page::help,Page::crash,Page::lan}) {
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
    for (auto kind : {dev::RecoveryKind::terminate,dev::RecoveryKind::abort_signal,dev::RecoveryKind::cpu_exception,
                      dev::RecoveryKind::runtime_failure}) {
        record.kind = kind;
        write();
        const auto crash = pending();
        assert(crash && crash->body.find("\"platform\":\"switch\"") != std::string::npos);
        assert(crash->body.find(kind == dev::RecoveryKind::runtime_failure
                                ? "\"reason\":\"process\"" : "\"reason\":\"native\"") != std::string::npos);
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
