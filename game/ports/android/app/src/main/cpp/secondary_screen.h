#pragma once

namespace pal4::portable { struct ChapterHost; }
namespace pal4::vulkan { class SdlPlayerPlatform; }
namespace pal4::sdl_game {
constexpr int kSecondaryTouchDevice = 0x50414c34;
bool SecondaryMenuVisible() noexcept;
bool SecondaryActive() noexcept;
int TakeSecondaryAction() noexcept;
bool BeginSecondaryMenu(vulkan::SdlPlayerPlatform&);
void PublishSecondaryScreen(const portable::ChapterHost*, unsigned actions) noexcept;
}
