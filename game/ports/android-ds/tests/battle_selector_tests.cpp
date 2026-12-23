#include "../cpp/battle_selector.h"
#include <cassert>
#include <string>

namespace {
using pal4::rmlui::BattleSelector;
using pal4::sdl_game::BattleHud;
using pal4::sdl_game::BattleTap;

struct View {
    std::string_view selected;
    float x{}, y{};
    std::string events;
    bool IsSelected(std::string_view name) const { return name == selected; }
    std::array<float, 4> Rectangle(std::string_view name) const {
        assert(name == "WinSelect");
        return {10, 20, 200, 400};
    }
    void PointerMove(float px, float py) { x = px; y = py; events += 'm'; }
    void PointerDown() { events += 'd'; }
    void PointerUp() { events += 'u'; }
};

struct Controller {
    std::vector<unsigned> keys;
    void Key(unsigned key) { keys.push_back(key); }
};

void CheckTabs(std::string_view layout, BattleHud::Mode mode,
               std::initializer_list<std::string_view> tabs) {
    BattleSelector selector;
    View view;
    int index = 0;
    for (auto tab : tabs) {
        view.selected = tab;
        selector.image = std::make_shared<BattleHud::Window>();
        selector.OnHover(view, layout, 2);
        BattleHud hud;
        selector.Read(hud);
        assert(hud.mode == mode && hud.tab == index++ && hud.selected == 2);
        assert(!hud.window);
        selector.image = std::make_shared<BattleHud::Window>();
        selector.Read(hud);
        assert(hud.window && hud.window == selector.image);
        selector.OnHover(view, layout, -1);
        assert(selector.row == -1 && !selector.image);
    }
}
}

int main() {
    CheckTabs("CombatMagicSelectWindow", BattleHud::magic,
              {"BtnWater", "BtnFire", "BtnThunder", "BtnAir", "BtnEarth"});
    CheckTabs("CombatPropertySelectWindow", BattleHud::item,
              {"BtnCure", "BtnAuxiliary", "BtnAttackable"});
    CheckTabs("CombatStuntSelectWindow", BattleHud::stunt, {""});
    View view;
    Controller controller;
    BattleSelector selector;
    selector.OnHover(view, "TradeWindow", 2);
    assert(selector.mode == BattleHud::waiting);
    selector.Handle(controller, view, {BattleTap::scroll, -2});
    selector.Handle(controller, view, {BattleTap::scroll, 10});
    assert(controller.keys == std::vector<unsigned>({200,200,208,208,208,208,208}));
    selector.image = std::make_shared<BattleHud::Window>();
    selector.Handle(controller, view, {BattleTap::pointer, -1, 0});
    selector.Handle(controller, view, {BattleTap::pointer, 5000, 10000});
    assert(view.events.empty() && selector.image);
    selector.Handle(controller, view, {BattleTap::pointer, 2500, 7500});
    assert(view.x == 60 && view.y == 320 && view.events == "mdu" && !selector.image);
}
