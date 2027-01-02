#include "paint.h"
#include "lan_page.h"
#include "jobs.h"
#include "launcher/ui/theme_icon.h"
#include <gdiplus.h>
#include <stdexcept>

namespace pal4::sdl_game::windows {
namespace gd = Gdiplus;
namespace {
constexpr ui::Rect progressTrack{105, 549, 880, 8}, progressLabel{994, 525, 180, 54};

// Draw only the dirty rectangle off-screen. The destination DC keeps the
// window's child exclusions; no intermediate background clear reaches it.
template <typename Draw> void Buffered(HDC dc, const RECT &area, Draw draw) {
    const int width = area.right - area.left, height = area.bottom - area.top;
    if (width <= 0 || height <= 0)
        return;
    struct Surface {
        HDC buffer;
        HBITMAP bitmap;
        ~Surface() {
            if (buffer)
                DeleteDC(buffer);
            if (bitmap)
                DeleteObject(bitmap);
        }
    } surface{CreateCompatibleDC(dc), CreateCompatibleBitmap(dc, width, height)};
    if (surface.buffer && surface.bitmap && SelectObject(surface.buffer, surface.bitmap)) {
        draw(surface.buffer, area.left, area.top);
        if (BitBlt(dc, area.left, area.top, width, height, surface.buffer, 0, 0, SRCCOPY))
            return;
    }
    draw(dc, 0, 0);
}

gd::Color Color(unsigned rgb) { return gd::Color(0xff000000u | rgb); }

void Box(gd::Graphics &g, ui::Rect box, unsigned fill, unsigned stroke, int radius = 16) {
    const int x = box.x + 2, y = box.y + 2, w = box.w - 4, h = box.h - 4, d = radius * 2;
    gd::GraphicsPath path;
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(x + w - d, y, d, d, 270, 90);
    path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    path.AddArc(x, y + h - d, d, d, 90, 90);
    path.CloseFigure();
    gd::SolidBrush brush(Color(fill));
    gd::Pen pen(Color(stroke), 2);
    g.FillPath(&brush, &path);
    g.DrawPath(&pen, &path);
}

void Text(gd::Graphics &g, const std::wstring &text, ui::Rect box, int size, unsigned color,
          bool bold = false, gd::StringAlignment align = gd::StringAlignmentNear, bool path = false) {
    gd::Font font(L"Microsoft YaHei UI", float(size), bold ? gd::FontStyleBold : gd::FontStyleRegular,
                  gd::UnitPixel);
    gd::StringFormat format;
    format.SetAlignment(align);
    format.SetLineAlignment(gd::StringAlignmentCenter);
    format.SetFormatFlags(gd::StringFormatFlagsNoWrap);
    format.SetTrimming(path ? gd::StringTrimmingEllipsisPath : gd::StringTrimmingEllipsisCharacter);
    gd::SolidBrush brush(Color(color));
    g.DrawString(text.c_str(), -1, &font, gd::RectF(float(box.x), float(box.y), float(box.w), float(box.h)),
                 &format, &brush);
}

void Icon(gd::Graphics &g, Action id, unsigned ink) {
    gd::Pen pen(Color(ink), 3.3f);
    pen.SetLineJoin(gd::LineJoinRound);
    pen.SetStartCap(gd::LineCapRound);
    pen.SetEndCap(gd::LineCapRound);
    if (id == Play) {
        gd::Point triangle[]{{10, 4}, {42, 24}, {10, 44}};
        gd::SolidBrush brush(Color(ink));
        g.FillPolygon(&brush, triangle, 3);
    } else if (id == Settings) {
        for (int i = 0; i < 3; ++i) {
            int y = 9 + i * 15, x = i == 1 ? 32 : 16;
            g.DrawLine(&pen, 3, y, x - 5, y);
            g.DrawEllipse(&pen, x - 5, y - 5, 10, 10);
            g.DrawLine(&pen, x + 5, y, 45, y);
        }
    } else if (id == Data) {
        gd::Point folder[]{{3, 40}, {3, 8}, {18, 8}, {23, 14}, {42, 14}, {42, 21}, {45, 21}, {40, 40}};
        g.DrawPolygon(&pen, folder, 8);
        g.DrawLine(&pen, 4, 39, 9, 21);
        g.DrawLine(&pen, 9, 21, 42, 21);
    } else {
        g.DrawLine(&pen, 24, 4, 24, 31);
        g.DrawLine(&pen, 13, 20, 24, 31);
        g.DrawLine(&pen, 35, 20, 24, 31);
        gd::Point tray[]{{5, 30}, {5, 41}, {43, 41}, {43, 30}};
        g.DrawLines(&pen, tray, 4);
    }
}
const ui::HomeItem *HomeEntry(Action id) {
    for (const auto &item : ui::homeItems)
        if (HomeCommand(item.action) == id)
            return &item;
    return nullptr;
}
} // namespace

PaintSession::PaintSession() {
    gd::GdiplusStartupInput input;
    if (gd::GdiplusStartup(&token, &input, nullptr) != gd::Ok)
        throw std::runtime_error("Cannot initialize launcher graphics");
}
PaintSession::~PaintSession() { gd::GdiplusShutdown(token); }

ui::Rect Bounds(Action id) {
    if (const auto *item = HomeEntry(id))
        return item->box;
    switch (id) {
    case Version:
        return ui::versionBox;
    case Theme:
        return ui::themeBox;
    case Update:
        return ui::updateBox;
    case Crash:
        return ui::crashBox;
    case Github:
        return {72, 608, 218, 76};
    case Cnb:
        return {306, 608, 218, 76};
    case QQ:
        return {540, 608, 284, 76};
    case Back:
        return ui::homeItem(ui::HomeAction::Exit).box;
    case Download:
        return ui::homeItem(ui::HomeAction::About).box;
    default:
        return {};
    }
}
std::wstring Label(Action id, const View &view) {
    if (id == Exit && view.exporting) return L"取消导出";
    if (const auto *item = HomeEntry(id))
        return Wide(item->title);
    switch (id) {
    case Version:
        return view.versions[0] + L"\r\n" + view.versions[1];
    case Theme:
        return Wide(ui::themeLabel(view.theme));
    case Update:
        return L"查看更新";
    case Crash:
        return view.report;
    case Github:
        return L"GitHub ↗";
    case Cnb:
        return L"CNB ↗";
    case QQ:
        return L"复制 QQ 群号 " + Wide(ui::qq);
    case Back:
        return L"返回";
    case Download:
        return L"下载并安装（自动重启启动器）";
    default:
        return {};
    }
}
RECT ProgressBounds(const View &view) {
    // Include the antialiased track edges and both the percent and verification text.
    return {LONG(progressTrack.x * view.scale) - 2, LONG(progressLabel.y * view.scale) - 2,
            LONG((progressLabel.x + progressLabel.w) * view.scale) + 3,
            LONG((progressLabel.y + progressLabel.h) * view.scale) + 3};
}

static void DrawProgress(gd::Graphics &g, const View &view) {
    const auto &palette = view.Colors();
    gd::SolidBrush track(Color(palette.border)), fill(Color(palette.accent));
    const auto [x, y, w, h] = progressTrack;
    g.FillRectangle(&track, x, y, w, h);
    g.FillRectangle(&fill, x, y, w * view.percent / 100, h);
    Text(g, view.percent == 100 ? L"正在校验…" : L"下载中 " + std::to_wstring(view.percent) + L"%",
         progressLabel, 22, palette.accent, false, gd::StringAlignmentFar);
}

static void DrawLan(gd::Graphics &g, const ui::Palette &p, const LanDisplay &d) {
    const auto center = gd::StringAlignmentCenter;
    if (!d.code.empty()) {
        Box(g, {174, 149, 932, 442}, p.panel, p.border, 24);
        Text(g, L"确认配对", {194, 178, 892, 45}, 31, p.text, true, center);
        Text(g, d.name, {224, 235, 832, 38}, 23, p.accent, true, center);
        for (int i = 0; i < 6 && i < int(d.code.size()); ++i) {
            const ui::Rect digit{347 + i * 96 + (i >= 3 ? 24 : 0), 294, 82, 96};
            Box(g, digit, p.background, p.border, 14);
            Text(g, d.code.substr(i, 1), digit, 48, p.text, true, center);
        }
        Text(g, L"请核对另一台设备的六位号码。号码相同且信任对方时，在两台设备上分别确认。",
             {188, 407, 904, 50}, 20, p.muted, false, center);
        return;
    }
    Text(g, L"局域网共享", {72, 138, 340, 50}, 30, p.text, true);
    Text(g, L"本机    " + d.local, {415, 141, 790, 46}, 20, p.muted, false, gd::StringAlignmentFar);
    Box(g, {72, 201, 396, 274}, p.panel, p.border);
    Box(g, {486, 201, 722, 274}, p.panel, p.border);
    Text(g, L"本机设置", {100, 213, 210, 36}, 21, p.accent, true);
    Text(g, L"附近设备", {512, 213, 260, 36}, 21, p.accent, true);
    Text(g, d.enabled ? L"已发现 " + std::to_wstring(d.count) + L" 台" : L"共享已关闭", {838, 213, 344, 36},
         18, p.muted, false, gd::StringAlignmentFar);
    Box(g, {508, 256, 473, 52}, p.panel, p.border, 10);
    Box(g, {72, 490, 1136, 104}, p.panel, p.border);
    const int width = d.busy ? 875 : 1080;
    Text(g, d.status, {100, 502, width, 37}, 21, d.failed ? p.warning : p.text, true);
    if (d.percent >= 0) {
        gd::SolidBrush track(Color(p.border)), fill(Color(p.accent));
        g.FillRectangle(&track, 100, 556, 770, 9);
        if (d.percent)
            g.FillRectangle(&fill, 100, 556, 770 * d.percent / 100, 9);
        Text(g, std::to_wstring(d.percent) + L"%", {881, 543, 90, 34}, 21, p.accent, true, center);
    } else {
        Text(g, L"游戏数据    " + d.destination, {100, 542, width, 34}, 18, p.muted, false,
             gd::StringAlignmentNear, true);
    }
    Text(g, L"自动同步仅在双方都停留于启动器时运行。", {75, 615, 740, 54}, 19, p.muted);
}

void PaintLanControl(const DRAWITEMSTRUCT &item, const View &view, const LanDisplay &d, bool hover) {
    using L = LanPage;
    const auto &p = view.Colors();
    const auto id = item.CtlID;
    const bool toggle = id <= L::Automatic;
    const bool on = id == L::Enabled ? d.enabled : id == L::Share ? d.share : d.automatic;
    const bool primary = id == L::Accept || (id == L::Discover && !d.count) || (id == L::Pair && d.count) ||
                         (id == L::Sync && d.paired);
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const bool hot = !disabled && (hover || pressed || (item.itemState & ODS_FOCUS));
    const unsigned fill = hot                    ? (pressed ? p.pressed : p.hover)
                          : primary && !disabled ? p.primary
                                                 : p.background;
    const unsigned ink = disabled                             ? p.muted
                         : hot                                ? p.onHover
                         : primary                            ? p.onPrimary
                         : id == L::Forget || id == L::Cancel ? p.warning
                                                              : p.text;
    const ui::Rect b{0, 0, int(item.rcItem.right / view.scale + .5f),
                     int(item.rcItem.bottom / view.scale + .5f)};
    wchar_t label[64]{};
    GetWindowTextW(item.hwndItem, label, 64);
    Buffered(item.hDC, item.rcItem, [&](HDC dc, int, int) {
        gd::Graphics g(dc);
        g.ScaleTransform(view.scale, view.scale);
        g.SetSmoothingMode(gd::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(gd::TextRenderingHintClearTypeGridFit);
        g.Clear(Color(p.panel));
        Box(g, b, fill, hot ? p.accent : primary && !disabled ? p.primary : p.border, 12);
        if (!toggle) {
            Text(g, label, b, 20, ink, primary, gd::StringAlignmentCenter);
            return;
        }
        const std::wstring title(label);
        Text(g, title.substr(0, title.find(L'：')), {18, 0, b.w - 106, b.h}, 20, ink, true);
        const int x = b.w - 76, y = b.h / 2 - 15;
        const unsigned track = disabled ? p.border : hot ? p.onHover : on ? p.primary : p.border;
        Box(g, {x, y, 58, 30}, track, track, 13);
        gd::SolidBrush thumb(Color(hot ? p.hover : on && !disabled ? p.onPrimary : p.panel));
        g.FillEllipse(&thumb, x + (on ? 32 : 6), y + 5, 20, 20);
    });
}

static void RenderBackground(HDC dc, const View &view, int x, int y, bool progressOnly,
                             const LanDisplay *sharing) {
    const auto &palette = view.Colors();
    gd::Graphics g(dc);
    g.TranslateTransform(float(-x), float(-y));
    g.ScaleTransform(view.scale, view.scale);
    g.SetSmoothingMode(gd::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(gd::TextRenderingHintClearTypeGridFit);
    if (progressOnly) {
        g.Clear(Color(palette.panel));
        DrawProgress(g, view);
        return;
    }
    g.Clear(Color(palette.background));
    Text(g, Wide(ui::title), ui::titleBox, 43, palette.text, true);
    Text(g, Wide(ui::disclaimer), ui::disclaimerBox, 21, palette.muted);
    if (view.page == Page::Lan && sharing) {
        DrawLan(g,palette,*sharing);
    } else if (view.page == Page::Home) {
        auto r = ui::statusBox;
        Text(g, view.checking ? L"正在检查更新…" : view.status, {r.x, r.y, r.w, 36}, 22,
             view.checking || view.ready ? palette.accent : palette.warning, true);
        Text(g, view.path, {r.x, r.y + 36, r.w, 32}, 19, palette.muted, false, gd::StringAlignmentNear, true);
        if (view.uploaded)
            Text(g, view.report, ui::crashBox, 22, palette.accent, false, gd::StringAlignmentCenter);
    } else {
        Box(g, {72, 150, 1136, 442}, palette.panel, palette.border);
        Text(g, view.heading, {100, 166, 1080, 46}, view.page == Page::About ? 23 : 28, palette.accent, true);
        if (view.percent >= 0)
            DrawProgress(g, view);
    }
}

void PaintBackground(HDC dc, const View &view, const RECT &dirty, const LanDisplay *sharing) {
    const auto progress = ProgressBounds(view);
    const bool progressOnly = view.page == Page::Update && view.percent >= 0 && EqualRect(&dirty, &progress);
    Buffered(dc, dirty, [&](HDC buffer, int x, int y) {
        RenderBackground(buffer, view, x, y, progressOnly, sharing);
    });
}

static void RenderButton(HDC dc, const View &view, Action id, unsigned state, bool hover) {
    auto box = Bounds(id);
    box.x = box.y = 0;
    const auto &palette = view.Colors();
    gd::Graphics g(dc);
    g.ScaleTransform(view.scale, view.scale);
    g.SetSmoothingMode(gd::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(gd::TextRenderingHintClearTypeGridFit);
    g.Clear(Color(palette.background));
    const bool hot = hover || (state & ODS_FOCUS);
    const auto label = Label(id, view);
    if (id == Version) {
        const int split = box.h / 2;
        const auto ink = hot ? palette.accent : palette.muted;
        Text(g, view.versions[0], {0, 0, box.w, split}, 19, ink, false, gd::StringAlignmentFar);
        Text(g, view.versions[1], {0, split, box.w, box.h-split}, 19, ink, false, gd::StringAlignmentFar);
        return;
    }
    const bool primary = id == Play || id == Download || id == Update;
    const bool selected = (state & ODS_SELECTED) != 0;
    const bool warning = id == Crash && !view.uploading;
    unsigned fill = primary ? palette.primary : palette.panel;
    unsigned border = primary ? palette.primary : palette.border;
    unsigned ink = primary ? palette.onPrimary : palette.text;
    if (hot || selected) {
        fill = selected ? palette.pressed : palette.hover;
        border = palette.accent;
        ink = selected ? palette.onPrimary : palette.onHover;
    }
    if (warning) {
        fill = hot || selected ? palette.warningPulse : ui::warningFill(palette, GetTickCount64());
        border = ink = palette.warning;
    }
    if (state & ODS_DISABLED) {
        fill = palette.panel;
        ink = palette.muted;
    }
    Box(g, box, fill, border);
    const auto icon = primary || hot || selected ? ink : palette.accent;
    if (const auto *item = HomeEntry(id); item && !item->footer) {
        Text(g, label, {104, 15, box.w-136, 46}, 29, ink, true);
        Text(g, id == Data ? L"选择目录、导出数据包、导入存档或局域网共享" : Wide(item->hint), {104, 59, box.w-136, 36}, 20,
             primary || hot || selected ? ink : palette.muted);
        g.TranslateTransform(30, 32);
        Icon(g, id, icon);
    } else if (id == Theme) {
        if (ui::themeIcon(view.theme).empty()) {
            Text(g, Wide(ui::themeAuto), box, 21, ink, true, gd::StringAlignmentCenter);
            return;
        }
        const float scale = 30.f / 24;
        gd::SolidBrush brush(Color(icon));
        std::array<gd::PointF, ui::maxIconPoints> points;
        ui::themeContours(view.theme, [&](std::span<const float> xy) {
            for (std::size_t i = 0; i < xy.size(); i += 2)
                points[i / 2] = gd::PointF(box.w * .5f + (xy[i] - 12) * scale,
                                           box.h * .5f + (xy[i + 1] - 12) * scale);
            g.FillPolygon(&brush, points.data(), static_cast<int>(xy.size() / 2));
        });
    } else if (id == Update) {
        g.TranslateTransform(12, 12);
        g.ScaleTransform(0.84f, 0.84f);
        Icon(g, id, icon);
    } else {
        Text(g, label, box, id == QQ ? 20 : 24, ink, true, gd::StringAlignmentCenter);
    }
}
void PaintButton(HDC dc, const View &view, Action id, unsigned state, bool hover) {
    // The breathing indicator repaints frequently. Publish only complete frames.
    if (id != Crash)
        return RenderButton(dc, view, id, state, hover);
    const int width = int(ui::crashBox.w * view.scale + .5f), height = int(ui::crashBox.h * view.scale + .5f);
    Buffered(dc, {0, 0, width, height}, [&](HDC buffer, int, int) {
        RenderButton(buffer, view, id, state, hover);
    });
}
} // namespace pal4::sdl_game::windows
