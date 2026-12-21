#pragma once

namespace pal4::portable { struct ChapterHost; struct ModernGamepadPlan; }
namespace pal4::vulkan { class SdlPlayerPlatform; class RmlCombatFactory; }
namespace pal4::sdl_game {
constexpr int kSecondaryTouchDevice = 0x50414c34;
bool SecondaryMenuVisible() noexcept;
bool SecondaryActive() noexcept;
int TakeSecondaryAction() noexcept;
void AdvanceSecondaryMovement(portable::ChapterHost&);
void LimitSecondaryMovement(portable::ModernGamepadPlan&) noexcept;
bool BeginSecondaryMenu(vulkan::SdlPlayerPlatform&);
void ProcessBattleTap(vulkan::RmlCombatFactory*);
void PublishSecondaryScreen(const portable::ChapterHost*, unsigned actions, vulkan::RmlCombatFactory*) noexcept;
}
