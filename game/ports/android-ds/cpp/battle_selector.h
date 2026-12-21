#pragma once
#include "secondary_combat.h"
#include <algorithm>
#include <array>
#include <string_view>
#include <cstdlib>

namespace pal4::rmlui {
// A selector document owns its cached image. Closing or replacing it also
// retires the cache, even when the next selector has the same highlighted row.
struct BattleSelector {
    using Hud = sdl_game::BattleHud;
    Hud::Mode mode{Hud::waiting};
    int row{-1}, tab{};
    std::shared_ptr<const Hud::Window> image;

    template<class View>
    void OnHover(const View& view, std::string_view layout, int selected) {
        // Refresh sets the selected category before publishing the list hover.
        // Match the live controls without reaching into the selector controller.
        static constexpr std::array magic{"BtnWater","BtnFire","BtnThunder","BtnAir","BtnEarth"};
        static constexpr std::array items{"BtnCure","BtnAuxiliary","BtnAttackable"};
        const auto category = [&](const auto& buttons) {
            for (int i = 0; i < int(buttons.size()); ++i)
                if (view.IsSelected(buttons[i])) return i;
            return 0;
        };
        if (layout == "CombatMagicSelectWindow") {
            mode = Hud::magic;
            tab = category(magic);
        } else if (layout == "CombatPropertySelectWindow") {
            mode = Hud::item;
            tab = category(items);
        } else if (layout == "CombatStuntSelectWindow") {
            mode = Hud::stunt;
            tab = 0;
        } else return;
        row = selected;
        image.reset();
    }

    void Read(Hud& hud) const {
        hud.mode = mode;
        hud.selected = row;
        hud.tab = tab;
        hud.window = image;
    }

    template<class Controller, class View>
    void Handle(Controller& selector, View& view, const sdl_game::BattleTap& tap) {
        using Tap = sdl_game::BattleTap;
        if (tap.kind == Tap::scroll) {
            // Use the original Up/Down path so descriptions, scrolling and
            // disabled entries stay in sync with physical gamepad navigation.
            constexpr unsigned up = 200, down = 208;
            const int steps = std::clamp(tap.value, -5, 5);
            for (int i = 0; i < std::abs(steps); ++i)
                selector.Key(steps < 0 ? up : down);
        } else if (tap.kind == Tap::pointer && tap.value >= 0 && tap.value < 10000 && tap.actor < 10000) {
            const auto [x,y,w,h] = view.Rectangle("WinSelect");
            image.reset();
            view.PointerMove(x + w * tap.value / 10000.f, y + h * tap.actor / 10000.f);
            view.PointerDown();
            view.PointerUp();
        }
    }
};
}
