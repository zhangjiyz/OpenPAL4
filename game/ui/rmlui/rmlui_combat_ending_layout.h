#pragma once

#include "ui/game/native_control_page_binding.h"
#include <cstdint>
#include <map>

namespace pal4::sdl_game {

// The page outlives one result sequence. Capture the original geometry during
// element setup, not when a partially animated card is next made visible.
class RmlCombatEndingLayout final {
    NativeControlPageBinding& view_;
    std::map<std::uint32_t,float> panel_y_,bar_widths_;
public:
    explicit RmlCombatEndingLayout(NativeControlPageBinding& view):view_(view){}
    float PanelY(std::uint32_t id){
        return panel_y_.try_emplace(id,view_.RelativeY(id)).first->second;
    }
    float BarWidth(std::uint32_t id){
        return bar_widths_.try_emplace(id,view_.RelativeWidth(id)).first->second;
    }
    void Restore(){
        for(const auto& [id,y]:panel_y_)view_.RelativeY(id,y);
        for(const auto& [id,width]:bar_widths_)view_.RelativeWidth(id,width);
        panel_y_.clear();
        bar_widths_.clear();
    }
};

} // namespace pal4::sdl_game
