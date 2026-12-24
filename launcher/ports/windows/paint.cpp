#include "paint.h"
#include "jobs.h"
#include "launcher/ui/theme_icon.h"
#include <gdiplus.h>
#include <stdexcept>

namespace pal4::sdl_game::windows {
namespace gd = Gdiplus;
namespace {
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
    } else if (id == Browse) {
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
} // namespace

PaintSession::PaintSession() {
    gd::GdiplusStartupInput input;
    if (gd::GdiplusStartup(&token, &input, nullptr) != gd::Ok)
        throw std::runtime_error("Cannot initialize launcher graphics");
}
PaintSession::~PaintSession() { gd::GdiplusShutdown(token); }

ui::Rect Bounds(Action id) {
    if (id >= Play && id <= Import)
        return ui::card(id - Play);
    if (id >= About && id <= Exit)
        return ui::footer(id - About);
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
    case Gitee:
        return {306, 608, 218, 76};
    case QQ:
        return {540, 608, 284, 76};
    case Back:
        return ui::footer(2);
    case Download:
        return ui::footer(0);
    default:
        return {};
    }
}
std::wstring Label(Action id, const View &view) {
    if (id >= Play && id <= Import)
        return Wide(ui::cardTitle(id - Play, true));
    if (id >= About && id <= Exit)
        return Wide(ui::footerLabels[id - About]);
    switch (id) {
    case Version:
        return view.version;
    case Theme:
        return Wide(ui::themeLabel(view.theme));
    case Update:
        return L"查看更新";
    case Crash:
        return view.report;
    case Github:
        return L"GitHub ↗";
    case Gitee:
        return L"Gitee ↗";
    case QQ:
        return L"复制 QQ 群号 " + Wide(ui::qq);
    case Back:
        return L"返回";
    case Download:
        return L"下载更新";
    default:
        return {};
    }
}
void PaintBackground(HDC dc, const View &view) {
    const auto &palette = view.Colors();
    gd::Graphics g(dc);
    g.ScaleTransform(view.scale, view.scale);
    g.SetSmoothingMode(gd::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(gd::TextRenderingHintClearTypeGridFit);
    g.Clear(Color(palette.background));
    Text(g, Wide(ui::title), ui::titleBox, 43, palette.text, true);
    Text(g, Wide(ui::disclaimer), ui::disclaimerBox, 21, palette.muted);
    if (view.page == Page::Home) {
        auto r = ui::statusBox;
        Text(g, view.status, {r.x, r.y, r.w, 36}, 22, view.ready ? palette.accent : palette.warning, true);
        Text(g, view.path, {r.x, r.y + 36, r.w, 32}, 19, palette.muted, false, gd::StringAlignmentNear, true);
        if (view.uploaded)
            Text(g, view.report, ui::crashBox, 22, palette.accent, false, gd::StringAlignmentCenter);
    } else {
        Box(g, {72, 150, 1136, 442}, palette.panel, palette.border);
        Text(g, view.heading, {100, 166, 1080, 46}, view.page == Page::About ? 23 : 28, palette.accent, true);
        if (view.percent >= 0) {
            gd::SolidBrush track(Color(palette.border)), fill(Color(palette.accent));
            g.FillRectangle(&track, 105, 549, 880, 8);
            g.FillRectangle(&fill, 105, 549, 880 * view.percent / 100, 8);
            Text(g, view.percent == 100 ? L"正在校验…" : L"下载中 " + std::to_wstring(view.percent) + L"%",
                 {994, 525, 180, 54}, 22, palette.accent, false, gd::StringAlignmentFar);
        }
    }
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
        Text(g, label, box, 23, hot ? palette.accent : palette.muted, false, gd::StringAlignmentFar);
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
    if (id >= Play && id <= Import) {
        Text(g, label, {104, 15, 420, 46}, 29, ink, true);
        Text(g, Wide(ui::cardHint(id - Play, true)), {104, 59, 420, 36}, 20,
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
    const HDC buffer = CreateCompatibleDC(dc);
    const HBITMAP bitmap = CreateCompatibleBitmap(dc, width, height);
    if (bitmap && buffer) {
        const auto previous = SelectObject(buffer, bitmap);
        RenderButton(buffer, view, id, state, hover);
        BitBlt(dc, 0, 0, width, height, buffer, 0, 0, SRCCOPY);
        SelectObject(buffer, previous);
    } else
        RenderButton(dc, view, id, state, hover);
    if (bitmap)
        DeleteObject(bitmap);
    if (buffer)
        DeleteDC(buffer);
}
} // namespace pal4::sdl_game::windows
