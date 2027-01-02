#pragma once
#include "../../core/session/status_windows.h"
#include <SDL.h>

namespace pal4::sdl_game {

// The moving pointer is a timing game. Stop on contact, not on release
// after an RmlUi click. The ice meter still counts complete taps separately.
inline bool HandleStatusConfirm(portable::IChapterStatusWindows& status,const SDL_Event& event) {
    if(event.type==SDL_FINGERDOWN) {
        if(!status.Visible(2) && !status.Visible(3))return false;
        status.KeyDown(28);
        return true;
    }
    if(event.type!=SDL_KEYDOWN && event.type!=SDL_KEYUP)return false;
    const auto key=event.key.keysym.scancode;
    if(event.key.repeat || (key!=SDL_SCANCODE_RETURN && key!=SDL_SCANCODE_KP_ENTER &&
                            key!=SDL_SCANCODE_SPACE))return false;
    if(event.type==SDL_KEYDOWN)status.KeyDown(28);
    else status.KeyUp(28);
    return true;
}

} // namespace pal4::sdl_game
