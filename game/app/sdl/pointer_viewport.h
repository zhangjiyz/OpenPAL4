#pragma once
#include <SDL.h>
#ifdef __ANDROID__
#include "../../ports/android/android_surface_size.h"
#ifdef PAL4_ANDROID_DUAL_SCREEN
#include "../../ports/android-ds/cpp/secondary_screen.h"
#endif
#elif defined(__SWITCH__)
#include "../../ports/switch/tap.h"
#endif

namespace pal4::sdl_game {
// VI owns the Switch surface. Its native touch coordinates remain 1280x720
// even when there is no SDL video subsystem or window.
inline void PointerSize(SDL_Window *window, int *width, int *height) {
#ifdef __SWITCH__
    (void)window;
    *width = switch_game::touchWidth;
    *height = switch_game::touchHeight;
#elif defined(__ANDROID__)
#ifdef PAL4_ANDROID_DUAL_SCREEN
    // Use the exact RmlUi viewport for normalized touch and pointer dispatch.
    if(SecondaryMenuSize(*width,*height))return;
#endif
    if(!android::surfaceSize.Read(*width,*height))SDL_GetWindowSize(window,width,height);
#else
    SDL_GetWindowSize(window, width, height);
#endif
}
} // namespace pal4::sdl_game
