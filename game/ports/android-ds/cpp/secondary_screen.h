#pragma once
#include <functional>

union SDL_Event;
struct SDL_Window;
namespace Rml { class Context; }

namespace pal4::portable { struct ChapterHost; struct ModernGamepadPlan; }
namespace pal4::vulkan { class SdlPlayerPlatform; class RmlCombatFactory; }
namespace pal4::sdl_game {
class RmlChapterUi;
class RmlChapterSystemPresentation;
bool RouteSecondaryTouch(SDL_Event&, SDL_Window*);
unsigned DispatchFieldAction(portable::ChapterHost&, RmlChapterUi&, RmlChapterSystemPresentation&,
                             int action, const std::function<void()>& openHelp);
constexpr int kSecondaryTouchDevice = 0x50414c34;
bool SecondaryMenuVisible() noexcept;
bool SecondaryActive() noexcept;
// SDL thread only. Input and drawing share one visibility decision per frame.
struct SecondaryFrame {
    bool active;
    int action;
    unsigned allowed{};
};
SecondaryFrame BeginSecondaryFrame(const portable::ChapterHost&, bool controllerAttached,
                                   vulkan::RmlCombatFactory*);
bool SecondaryFieldHudHidden() noexcept;
void RouteSecondaryFieldHud(Rml::Context&);
void AdvanceSecondaryMovement(portable::ChapterHost&);
void LimitSecondaryMovement(portable::ModernGamepadPlan&) noexcept;
bool BeginSecondaryMenu(vulkan::SdlPlayerPlatform&);
void PublishSecondaryScreen(const portable::ChapterHost*, unsigned actions, vulkan::RmlCombatFactory*) noexcept;
}
