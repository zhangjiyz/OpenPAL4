#pragma once
#include "launcher/core/flow/launcher_flow.h"
#include "screen.h"
#include "gitee_qr.h"
#include <string>

namespace pal4::switch_game {
inline void Header(Screen &s, std::string_view version, int themeMode, bool themeFocused) {
    s.rect(0, 0, W, H, s.colors.background);
    s.text(ui::titleBox.x, ui::titleBox.y, ui::title, 42, s.colors.text);
    s.text(ui::disclaimerBox.x, ui::disclaimerBox.y, ui::disclaimer, 21, s.colors.muted);
    auto v = ui::versionBox;
    s.text(v.x + v.w - s.measure(version, 24), v.y + 10, version, 24, s.colors.accent, v.w);
    s.themeButton(themeMode, themeFocused);
}

inline void Home(Screen &s, Item focus, Extras extras, const std::string &missing, std::string_view status) {
    if (extras.update) {
        auto b = ui::updateBox;
        s.box(b, focus == Item::update ? s.colors.hover : s.colors.primary, s.colors.accent, focus == Item::update ? 4 : 1);
        const auto arrow = focus == Item::update ? s.colors.onHover : s.colors.onPrimary;
        int x = b.x + b.w / 2, y = b.y + b.h / 2;
        s.rect(x-2,y-18,4,26,arrow);
        for (int i = 0; i < 12; ++i) {
            s.rect(x-i-2,y+6-i,4,4,arrow);
            s.rect(x+i-2,y+6-i,4,4,arrow);
        }
        s.rect(x-16,y+15,32,4,arrow);
    }
    for (int i = 0; i < 4; ++i) {
        auto b = ui::card(i);
        const bool selected = focus == Item(i);
        s.box(b, selected ? s.colors.primary : s.colors.panel, selected ? s.colors.accent : s.colors.border, selected ? 3 : 2);
        s.text(b.x+28, b.y+16, ui::cardTitle(i), 30, selected ? s.colors.onPrimary : s.colors.text);
        s.text(b.x+29, b.y+63, ui::cardHint(i), 20, selected ? s.colors.onPrimary : s.colors.muted);
        if (selected) s.text(b.x+b.w-60, b.y+37, "A", 25, s.colors.onPrimary);
    }
    const auto data = ui::statusBox;
    s.text(data.x, data.y, missing.empty() ? "游戏数据已就绪" : missing, 20,
           missing.empty() ? s.colors.accent : s.colors.warning, data.w);
    if (!missing.empty() && s.measure(missing, 20) < data.w - 280)
        s.text(data.x+data.w-255, data.y, "首次使用？点此查看帮助", 20, s.colors.accent);
    s.text(data.x, data.y+34, status.empty() ? "A 确认     B 返回     X 检查更新" : status,
           18, s.colors.muted, data.w);
    if (extras.crash) {
        const auto c = ui::crashBox;
        const auto tint = ui::warningFill(s.colors, armTicksToNs(armGetSystemTick()) / 1000000);
        s.box(c, tint, s.colors.warning, focus == Item::crash ? 4 : 1);
        s.text(c.x+28, c.y+23, ui::upload, 25, s.colors.warning);
        s.text(c.x+265, c.y+27, "有一条待提交的崩溃记录，确认后才会上传", 20, s.colors.text);
        if (focus == Item::crash) s.text(c.x+c.w-58,c.y+22,"A",25,s.colors.warning);
    }
    for (int i = 0; i < 3; ++i)
        s.button(ui::footer(i), ui::footerLabels[i], focus == Item(i+4));
}

inline void Progress(Screen &s, const launcher::View &view, std::string_view status) {
    const auto pct = view.total ? std::min<std::uint64_t>(100, view.done*100/view.total) : 0;
    s.text(72, 206, view.phase == launcher::Phase::Importing ? "正在导入" : "正在下载更新", 30, s.colors.text);
    s.text(72, 287, std::to_string(pct) + "%     " + std::to_string(view.done/1024) + " / " +
           std::to_string(view.total/1024) + " KiB", 23, s.colors.accent);
    s.rect(72, 348, 1136, 12, s.colors.border);
    s.rect(72, 348, int(1136*pct/100), 12, s.colors.accent);
    s.text(72, 400, status, 21, s.colors.muted);
    s.button(Back,"B 取消");
}

inline bool InfoPage(Screen &s, Page page, const launcher::Update &update, int scroll) {
    const bool details = page == Page::details;
    const bool help = page == Page::help;
    s.text(72, 150, details ? "发现新版本 " + update.version + "   ·   " +
        std::to_string(update.size/1024) + " KiB" : help ? ui::helpLabel : ui::aboutLabel, 27, s.colors.accent);
    std::string_view copy = help ? ui::help : ui::about;
    if (details) copy = update.notes.empty() ? "暂无更新说明" : std::string_view(update.notes);
    const bool about = page == Page::about;
    if (about) {
        s.text(180, 155, "核心版本  " PAL4_CORE_VERSION "   ·   Switch 版本  " PAL4_SWITCH_VERSION
               "   ·   构建日期  " PAL4_BUILD_DAY "   ·   Git  " PAL4_BUILD_REV, 20, s.colors.muted, 1028);
        constexpr int x = 968, y = 221, scale = 6, margin = 4;
        constexpr int side = (29 + 2 * margin) * scale;
        s.rect(x, y, side, side, 0xffffff);
        for (int row = 0; row < 29; ++row)
            for (int col = 0; col < 29; ++col)
                if ((giteeQr[row] >> col) & 1u)
                    s.rect(x + (margin + col) * scale, y + (margin + row) * scale, scale, scale, 0);
        s.text(x + 30, y + side + 18, "Gitee 项目主页", 22, s.colors.accent);
    }
    const bool more = s.text(72, 207, copy, 22, s.colors.text, about ? 864 : 1136, 12, scroll);
    if (help && !scroll) s.text(72, 504, "Switch：将数据包复制到 SD 卡根目录，重新进入导入页面即可选择。", 21, s.colors.accent);
    if (details) s.button(Accept, "A 下载更新", true);
    if (scroll) s.button(Prev, "上翻");
    if (more) s.button(Next, "下翻");
    s.button(Back, "B 返回");
    return more;
}

inline void Options(Screen &s, Page page, std::string_view filename, bool option, bool performance,
                    bool multiple, bool uploading) {
    if (Files(page)) {
        const bool saves = page == Page::saves;
        s.text(72, 150, saves ? ui::importSaves : ui::importData, 27, s.colors.accent);
        if (filename.empty()) {
            s.text(72, 215, saves ? "SD 卡未发现 .pal4save" : "SD 卡未发现 .pal4data", 22, s.colors.text);
            s.text(72, 280, "请将文件放在 SD 卡根目录或 switch 目录，再重新进入此页面。", 21, s.colors.muted);
        } else {
            s.text(72, 211, filename, 21, s.colors.text, 1136, 2);
            s.button(Option, std::string(option ? "[已选] " : "[未选] ") +
                (saves ? "覆盖已有存档（会备份）" : "同时导入存档") + "   X 切换");
            if (multiple) {
                s.button(Prev, "上一个文件");
                s.button(Next, "下一个文件");
            }
            s.button(Accept, "A 导入", true);
        }
    } else if (page == Page::settings) {
        s.text(72, 150, "画质预设", 27, s.colors.accent);
        s.button(Quality, performance ? "性能优先：关闭阴影" : "原画质：保留阴影", true);
        s.text(72, 310, "点按画质或按左右键切换并保存，其他设置请在游戏内调整。", 20, s.colors.muted);
    } else if (page == Page::install) {
        s.text(72, 150, "更新已下载并验证", 27, s.colors.accent);
        s.button(Accept, "A 安装更新并重启", true);
    } else if (page == Page::replace) {
        s.text(72, 150, "确认覆盖已有存档？", 27, s.colors.warning);
        s.text(72, 215, "同槽旧存档及预览会先备份，再导入新存档。请确认存档包：", 21, s.colors.text);
        s.text(72, 285, filename, 20, s.colors.text, 1136, 3);
        s.button(Replace, "A 确认覆盖并备份", true);
    } else if (page == Page::crash) {
        s.text(72, 150, ui::upload, 27, s.colors.warning);
        s.text(72, 215, "将向项目服务器发送版本、异常时间、错误信息、构建标识和寄存器记录。", 22, s.colors.text);
        s.text(72, 264, "不包含游戏资源、截图或存档。返回不会上传。", 21, s.colors.muted);
        if (uploading) {
            s.text(72, 330, "正在上传崩溃记录…", 22, s.colors.accent);
            return;
        }
        s.button(Accept, "A 确认上传", true);
    }
    s.button(Back, "B 返回");
}
} // namespace pal4::switch_game
