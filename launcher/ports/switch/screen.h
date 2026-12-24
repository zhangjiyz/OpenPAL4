#pragma once
#include "launcher_tap.h"
#include "launcher/ui/theme_icon.h"
#include <switch.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H
#include <algorithm>
#include <cstring>
#include <fstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace pal4::switch_game {
constexpr int W = touchWidth, H = touchHeight;
inline void BootLog(const char *message) {
    std::ofstream("sdmc:/switch/pal4-vulkan/boot.log", std::ios::app) << message << '\n';
}
struct Screen {
    ui::Palette colors = ui::palette(0, false);
    Framebuffer fb{};
    FT_Library library{};
    FT_Face font{}, fallback{};
    bool pl{};
    std::vector<std::uint32_t> pixels = std::vector<std::uint32_t>(W * H);
    Screen() {
        if (R_FAILED(plInitialize(PlServiceType_User)))
            return;
        pl = true;
        PlFontData face{}, standard{};
        if (R_FAILED(plGetSharedFontByType(&face, PlSharedFontType_ChineseSimplified)) ||
            R_FAILED(plGetSharedFontByType(&standard, PlSharedFontType_Standard)) ||
            FT_Init_FreeType(&library) ||
            FT_New_Memory_Face(library, static_cast<const FT_Byte *>(face.address), face.size, 0, &font) ||
            FT_New_Memory_Face(library, static_cast<const FT_Byte *>(standard.address), standard.size, 0,
                               &fallback))
            return;
        BootLog("fonts ready");
        if (R_FAILED(framebufferCreate(&fb, nwindowGetDefault(), W, H, PIXEL_FORMAT_RGBA_8888, 2)))
            return;
        if (R_FAILED(framebufferMakeLinear(&fb))) {
            framebufferClose(&fb);
            return;
        }
    }
    ~Screen() {
        if (fb.has_init)
            framebufferClose(&fb);
        if (font)
            FT_Done_Face(font);
        if (fallback)
            FT_Done_Face(fallback);
        if (library)
            FT_Done_FreeType(library);
        if (pl)
            plExit();
    }
    bool ready() const { return fb.has_init && font && fallback; }
    // Little-endian framebuffer uses RGBA bytes; palette is RGB.
    static unsigned rgba(unsigned rgb) {
        return 0xff000000 | (rgb >> 16) | (rgb & 0xff00) | ((rgb & 255) << 16);
    }
    void rect(int x, int y, int w, int h, std::uint32_t color) {
        color = rgba(color);
        for (int yy = std::max(y, 0); yy < std::min(y + h, H); ++yy)
            for (int xx = std::max(x, 0); xx < std::min(x + w, W); ++xx)
                pixels[yy * W + xx] = color;
    }
    void blend(int x, int y, unsigned color, unsigned alpha) {
        if (x < 0 || x >= W || y < 0 || y >= H || !alpha) return;
        auto &dst = pixels[y * W + x];
        std::uint32_t v = 0xff000000;
        for (int shift : {0, 8, 16})
            v |= (((dst >> shift & 255) * (255 - alpha) + (color >> shift & 255) * alpha) / 255) << shift;
        dst = v;
    }
    // Reuse FreeType's antialiased outline rasterizer only when the symbol changes.
    static constexpr int symbolSize = 30;
    std::array<unsigned char, symbolSize * symbolSize> symbol{};
    int symbolMode{};
    bool rasterTheme(int mode) {
        if (ui::themeIcon(mode).empty()) return false;
        if (symbolMode == mode) return true;
        FT_Outline shape{};
        std::array<FT_Vector, ui::maxIconPoints> points{};
        // FreeType 2.13.3 changed signedness of the tags and contour indices.
        std::array<std::remove_pointer_t<decltype(shape.tags)>, ui::maxIconPoints> tags{};
        std::array<std::remove_pointer_t<decltype(shape.contours)>, ui::maxIconPoints> ends{};
        shape.points = points.data();
        shape.tags = tags.data();
        shape.contours = ends.data();
        constexpr float scale = symbolSize * 64.f / 24.f;
        ui::themeContours(mode, [&](std::span<const float> xy) {
            for (std::size_t i = 0; i < xy.size(); i += 2) {
                points[shape.n_points] = {FT_Pos(xy[i] * scale + .5f), FT_Pos((24 - xy[i+1]) * scale + .5f)};
                tags[shape.n_points++] = FT_CURVE_TAG_ON;
            }
            ends[shape.n_contours++] = shape.n_points - 1;
        });
        symbolMode = 0;
        symbol.fill(0);
        FT_Bitmap bitmap{};
        bitmap.rows = bitmap.width = bitmap.pitch = symbolSize;
        bitmap.buffer = symbol.data();
        bitmap.pixel_mode = FT_PIXEL_MODE_GRAY;
        bitmap.num_grays = 256;
        if (FT_Outline_Get_Bitmap(library, &shape, &bitmap)) return false;
        symbolMode = mode;
        return true;
    }
    static std::uint32_t codepoint(std::string_view s, std::size_t &i) {
        unsigned c = static_cast<unsigned char>(s[i++]);
        if (c < 128)
            return c;
        int n = (c & 0xe0) == 0xc0 ? 1 : (c & 0xf0) == 0xe0 ? 2 : (c & 0xf8) == 0xf0 ? 3 : 0;
        c &= n == 1 ? 31 : n == 2 ? 15 : n == 3 ? 7 : 127;
        while (n-- && i < s.size()) {
            unsigned b = static_cast<unsigned char>(s[i]);
            if ((b & 0xc0) != 0x80)
                break;
            ++i;
            c = (c << 6) | (b & 63);
        }
        return c;
    }
    bool text(int x, int y, std::string_view s, int size, std::uint32_t color, int maxWidth = 1100, int maxLines = 1,
              int skip = 0) {
        color = rgba(color);
        FT_Set_Pixel_Sizes(font, 0, size);
        FT_Set_Pixel_Sizes(fallback, 0, size);
        const int left = x;
        int line = 0;
        for (std::size_t i = 0; i < s.size();) {
            auto c = codepoint(s, i);
            if (c == '\r')
                continue;
            if (c == '\n') {
                x = left;
                ++line;
                continue;
            }
            FT_Face f = FT_Get_Char_Index(font, c) ? font : fallback;
            if (FT_Load_Char(f, c, FT_LOAD_RENDER))
                continue;
            auto *g = f->glyph;
            const int advance = static_cast<int>(g->advance.x >> 6);
            if (x + advance > left + maxWidth) {
                x = left;
                ++line;
            }
            if (line >= skip + maxLines)
                return true;
            if (line >= skip) {
                int px = x + g->bitmap_left, py = y + (line - skip) * (size + 9) + size - g->bitmap_top;
                for (unsigned a = 0; a < g->bitmap.rows; ++a)
                    for (unsigned b = 0; b < g->bitmap.width; ++b) {
                        int xx = px + static_cast<int>(b), yy = py + static_cast<int>(a);
                        blend(xx, yy, color, g->bitmap.buffer[a * g->bitmap.pitch + b]);
                    }
            }
            x += advance;
        }
        return false;
    }
    int measure(std::string_view s, int size) {
        FT_Set_Pixel_Sizes(font, 0, size);
        FT_Set_Pixel_Sizes(fallback, 0, size);
        int width = 0;
        for (std::size_t i = 0; i < s.size();) {
            auto c = codepoint(s, i);
            auto f = FT_Get_Char_Index(font, c) ? font : fallback;
            if (!FT_Load_Char(f, c, FT_LOAD_DEFAULT)) width += int(f->glyph->advance.x >> 6);
        }
        return width;
    }
    void box(HitBox b, unsigned fill, unsigned edge, int stroke = 2) {
        rect(b.x, b.y, b.w, b.h, edge);
        rect(b.x+stroke, b.y+stroke, b.w-2*stroke, b.h-2*stroke, fill);
    }
    void button(HitBox b, std::string_view label, bool selected = false) {
        box(b, selected ? colors.primary : colors.panel, selected ? colors.accent : colors.border, selected ? 3 : 2);
        text(b.x+(b.w-measure(label,22))/2, b.y+(b.h-24)/2, label, 22, selected ? colors.onPrimary : colors.text, b.w);
    }
    void themeButton(int mode, bool focused) {
        const auto b = ui::themeBox;
        if (!rasterTheme(mode)) {
            const char *label = ui::themeMode(mode) ? ui::themeLabel(mode) : ui::themeAuto;
            button(b, std::string("Y  ") + label, focused);
            return;
        }
        box(b, focused ? colors.primary : colors.panel, focused ? colors.accent : colors.border, focused ? 3 : 2);
        const int x = b.x + (b.w - symbolSize - 30) / 2;
        text(x, b.y + (b.h - 24) / 2, "Y", 22, focused ? colors.onPrimary : colors.muted);
        const auto ink = rgba(focused ? colors.onPrimary : colors.accent);
        for (int row = 0; row < symbolSize; ++row)
            for (int col = 0; col < symbolSize; ++col)
                blend(x + 30 + col, b.y + (b.h - symbolSize) / 2 + row, ink, symbol[row * symbolSize + col]);
    }
    bool present() {
        u32 stride{};
        auto *dst = static_cast<unsigned char *>(framebufferBegin(&fb, &stride));
        if (!dst)
            return false;
        for (int y = 0; y < H; ++y)
            std::memcpy(dst + y * stride, pixels.data() + y * W, W * 4);
        framebufferEnd(&fb);
        return true;
    }
};
} // namespace pal4::switch_game
