#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace pal4::sdl_game {
inline constexpr char kCommandContext[]="pal4-secondary-commands";
// Value-only handoff. No live actor, controller or Rml object crosses to the UI thread.
struct BattleHud {
    enum Mode { waiting, command, magic, stunt, item, target };
    struct Actor {
        uint32_t token{};
        int role{-1}, hp{}, maxHp{}, rage{}, mp{}, maxMp{}, progress{};
        bool reserve{}, eligible{}, canSwap{}, dead{};
        std::string icon, description;
        bool operator==(const Actor&) const = default;
    };
    struct Window {
        int width{}, height{};
        std::vector<std::uint8_t> pixels;
    };
    std::shared_ptr<const Window> window;
    std::string area;
    Mode mode{waiting};
    uint32_t active{}, selectedTarget{};
    int selected{-1}, enabled{}, tab{};
    std::vector<Actor> actors;
    bool operator==(const BattleHud&) const = default;
};

struct BattleTap {
    enum Kind { none, action, pointer, scroll, select, substitute, back, highlight, press, cancel };
    int kind{}, value{};
    uint32_t actor{};
};
bool SecondaryCombatVisible() noexcept;
}
