#pragma once
#include "launcher/ui/home.h"
#include "ports/switch/tap.h"

namespace pal4::switch_game {
namespace ui = launcher::ui;
using HitBox = ui::Rect;
static_assert(touchWidth == ui::width && touchHeight == ui::height);
enum class Page { home, details, data, settings, install, saves, replace, about, help, crash };
enum class TapAction { none, confirm, back, toggle, next, previous, quality, theme };
enum class Item { play, settings, data, saves, about, help, exit, update, crash, theme, none };
struct LauncherHit {
    TapAction action = TapAction::none;
    Item item = Item::none;
};
struct Extras {
    bool update{}, crash{};
};
inline constexpr HitBox Accept{72, 626, 260, 62}, Back{980, 626, 228, 62};
inline constexpr HitBox Prev{380, 626, 205, 62}, Next{620, 626, 205, 62};
inline constexpr HitBox Option{72, 270, 650, 58}, Quality{72, 210, 640, 65};
inline constexpr HitBox Replace{380, 626, 360, 62};
constexpr bool Contains(HitBox b, Tap p) {
    return p.x >= b.x && p.x < b.x+b.w && p.y >= b.y && p.y < b.y+b.h;
}
constexpr bool Scrollable(Page page) {
    return page == Page::details || page == Page::about || page == Page::help;
}
constexpr bool Files(Page page) { return page == Page::data || page == Page::saves; }

// Three footer items, two columns of primary actions, and optional rows.
// Skip hidden targets, including if a new network result arrives mid-frame.
constexpr Item Move(Item item, int dx, int dy, Extras extras) {
    const int n = static_cast<int>(item);
    if (item == Item::theme || item == Item::update) {
        if (dx && extras.update) return item == Item::theme ? Item::update : Item::theme;
        return dy > 0 ? Item::settings : dy < 0 ? Item::exit : item;
    }
    if (item == Item::crash) return dy < 0 ? Item::data : dy > 0 ? Item::help : item;
    if (n < 4) {
        if (dx) return Item(n ^ 1);
        if (dy < 0 && n < 2) return extras.update && n == 1 ? Item::update : Item::theme;
        if (dy > 0 && n >= 2) return extras.crash ? Item::crash : (n == 2 ? Item::about : Item::exit);
        return Item(n + 2 * dy);
    }
    if (dx) return Item(4 + (n - 4 + dx + 3) % 3);
    if (dy < 0) return extras.crash ? Item::crash : (item == Item::exit ? Item::saves : Item::data);
    if (dy > 0) return extras.update && item == Item::exit ? Item::update : Item::theme;
    return item;
}
constexpr LauncherHit LauncherTap(Tap p, Page page, bool busy, bool hasFiles, Extras extras = {}) {
    if (Contains(ui::themeBox,p)) return {TapAction::theme};
    if (busy) return {Contains(Back,p) ? TapAction::back : TapAction::none};
    if (page == Page::home) {
        for (int i = 0; i < 4; ++i)
            if (Contains(ui::card(i), p)) return {TapAction::confirm, Item(i)};
        for (int i = 0; i < 3; ++i)
            if (Contains(ui::footer(i), p)) return {TapAction::confirm, Item(4+i)};
        if (extras.update && Contains(ui::updateBox, p)) return {TapAction::confirm, Item::update};
        if (extras.crash && Contains(ui::crashBox, p)) return {TapAction::confirm, Item::crash};
        if (Contains(ui::statusBox, p)) return {TapAction::confirm, Item::help};
        return {};
    }
    if (Contains(Back,p)) return {TapAction::back};
    if (page == Page::replace)
        return {Contains(Replace,p) && hasFiles ? TapAction::confirm : TapAction::none};
    if (page == Page::settings) return {Contains(Quality,p) ? TapAction::quality : TapAction::none};
    if (Files(page) && !hasFiles) return {};
    if (Files(page) && Contains(Option,p)) return {TapAction::toggle};
    if (Files(page) || Scrollable(page)) {
        if (Contains(Prev,p)) return {TapAction::previous};
        if (Contains(Next,p)) return {TapAction::next};
    }
    if (page != Page::about && page != Page::help && Contains(Accept,p)) return {TapAction::confirm};
    return {};
}
} // namespace pal4::switch_game
