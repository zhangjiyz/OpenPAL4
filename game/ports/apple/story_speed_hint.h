#pragma once
#include <algorithm>

namespace pal4::sdl_game {
// Monotonic seconds. Story eligibility may toggle between lines; only a
// direct press should re-arm the hint after its first appearance.
class StorySpeedHint {
    double fadeStart_{};
public:
    constexpr void Reveal(double now) noexcept { fadeStart_=now+1.; }
    constexpr float Opacity(double now) noexcept {
        if(!fadeStart_)Reveal(now);
        return static_cast<float>(std::clamp(1.+(fadeStart_-now)/.6,0.,1.));
    }
};
}
