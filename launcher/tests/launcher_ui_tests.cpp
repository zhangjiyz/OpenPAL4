#include "launcher/core/crash/crash_report.h"
#include "launcher/ui/home_navigation.h"
#include <vector>
#include "launcher/ui/theme_icon.h"
#include <array>
#include <cassert>
#include <cmath>

using namespace pal4::launcher;
using namespace pal4::launcher::ui;

static double luminance(unsigned rgb) {
    auto linear = [](unsigned component) {
        const auto c = (component & 255) / 255.0;
        return c <= .04045 ? c / 12.92 : std::pow((c + .055) / 1.055, 2.4);
    };
    return .2126 * linear(rgb >> 16) + .7152 * linear(rgb >> 8) + .0722 * linear(rgb);
}

static void TestThemes() {
    static_assert(std::string_view(themeAuto) == "Auto");
    static_assert(themeIcon(0).empty() && themeIcon(42).empty());
    for (int mode : {1, 2}) {
        int count = 0;
        themeContours(mode, [&](std::span<const float> points) {
            ++count;
            assert(points.size() >= 6 && points.size() % 2 == 0);
            assert(points.size() / 2 <= maxIconPoints);
            for (float coordinate : points)
                assert(coordinate >= 0 && coordinate <= 24);
        });
        assert(count == (mode == 1 ? 9 : 1)); // Sun disk and eight rays, or one crescent.
    }
    static_assert(nextTheme(0) == 1 && nextTheme(1) == 2 && nextTheme(2) == 0);
    static_assert(std::string_view(themeLabel(0)) == "跟随系统");
    static_assert(std::string_view(themeLabel(1)) == "浅色");
    static_assert(std::string_view(themeLabel(2)) == "深色");
    static_assert(std::string_view(disclaimer) == "开源免费，玩家共创，请使用正版游戏数据游玩儿");
    for (bool systemLight : {false, true}) {
        const auto &system = systemLight ? lightPalette : darkPalette;
        for (int mode : {-1, 0, 3, 42})
            assert(&palette(mode, systemLight) == &system);
        assert(&palette(1, systemLight) == &lightPalette);
        assert(&palette(2, systemLight) == &darkPalette);
    }
    assert(luminance(lightPalette.background) > luminance(darkPalette.background));
    // Normal-size captions, interactive states and both ends of the crash pulse.
    auto legible = [](unsigned ink, unsigned fill) {
        const auto ratio = (luminance(ink) + .05) / (luminance(fill) + .05);
        return ratio >= 4.5 || ratio <= 1.0 / 4.5;
    };
    for (const auto &p : {lightPalette, darkPalette}) {
        for (auto bg : {p.background, p.panel})
            for (auto ink : {p.text, p.muted, p.accent, p.warning})
                assert(legible(ink, bg));
        assert(legible(p.onPrimary, p.primary) && legible(p.onAccent, p.accent));
        assert(legible(p.onHover, p.hover) && legible(p.onHover, p.pressed));
        assert(p.warningPanel != p.warningPulse);
        assert(warningFill(p, 0) == p.warningPanel && warningFill(p, 1250) == p.warningPulse);
        assert(legible(p.warning, p.warningPanel) && legible(p.warning, p.warningPulse));
    }
}

int main() {
    TestThemes();
    for (const auto *name : {"Switch", "Android", "Windows", "Linux", "iOS", "macOS"}) {
        const auto versions = homeVersions("1.2.3", name, "4.5.6");
        assert(versions[0] == "Core  1.2.3" && versions[1] == std::string(name) + "  4.5.6");
    }
    static_assert(homeItems.size() == 6);
    static_assert(homeItem(HomeAction::Exit, false).box.w == 0);
    static_assert(homeItem(HomeAction::Data).box.w == width - 2 * margin);
    static_assert(homeItem(HomeAction::About, false).box.w + footerGap +
                  homeItem(HomeAction::Help, false).box.w == width - 2 * margin);
    std::vector<Rect> blocks{titleBox, disclaimerBox, versionBox, themeBox, updateBox, statusBox, crashBox};
    for (const auto &item : homeItems) {
        assert(&homeItems[homeIndex(item.action)] == &item);
        assert(item.title[0] && (item.footer || item.hint[0]));
        blocks.push_back(item.box);
    }
    for (int bits = 0; bits < 16; ++bits) {
        const HomeVisibility v{bool(bits&1), bool(bits&2), bool(bits&4), bool(bits&8)};
        auto visible = [=](int n) {
            if (n == crashIndex) return v.crash;
            if (n == versionIndex) return v.version;
            if (n == updateIndex) return v.update;
            return n != homeIndex(HomeAction::Exit) || v.canExit;
        };
        for (int i = 0; i <= updateIndex; ++i) {
            if (!visible(i)) continue;
            for (int d : {-1,1}) {
                assert(visible(moveHome(i, 0, d, v)));
                const int side = moveHome(i, d, 0, v);
                assert(visible(side) && moveHome(side, -d, 0, v) == i);
            }
        }
    }
    for (const auto &a : blocks) {
        assert(a.w > 0 && a.h > 0 && a.x >= 0 && a.y >= 0 && a.x + a.w <= width && a.y + a.h <= height);
        for (const auto &b : blocks)
            if (&a != &b)
                assert(a.x + a.w <= b.x || b.x + b.w <= a.x || a.y + a.h <= b.y || b.y + b.h <= a.y);
    }
    assert(std::string_view(homeItem(HomeAction::Data).title) == dataManager);
    assert(std::string_view(cnb) == "https://cnb.cool/OpenPAL4/OpenPAL4");
    for (auto field : {qq, github, cnb, "杨东", "我的意中人是个盖世英雄"})
        assert(std::string_view(about).find(field) != std::string_view::npos);
    const auto team = std::string_view(about);
    const auto ios = team.find("iOS / macOS 移植作者");
    const auto harmony = team.find("鸿蒙原生移植作者：朝闻朝先森  https://space.bilibili.com/38493460");
    assert(ios < harmony && harmony < team.find("主要测试人员"));
    assert(team.find("招募鸿蒙") == std::string_view::npos);
    assert(pulse(0) == 0 && pulse(1250) == 255 && pulse(2500) == 0);
    for (unsigned n = 0; n <= 1250; ++n)
        assert(pulse(n) == pulse(2500 - n) && pulse(n) <= 255);
    const std::string id = "0123456789abcdef0123456789abcdef";
    assert(CrashAccepted(" { \"reportId\": \"" + id + "\" }\n", id));
    assert(!CrashAccepted("{\"reportId\":\"" + id + "\",\"error\":1}", id));
    assert(!CrashAccepted("{\"reportId\":\"" + id + "\"}", std::string(32, '0')));
    const auto body = CrashPayload("switch", "0.1.3", id, 42, "native", "崩溃\n\"test\"");
    assert(body.find(R"(崩溃\u000a\"test\")") != std::string::npos);
    assert(CrashPayload("windows", "1", "../", 42, "native", "failure").empty());
}
