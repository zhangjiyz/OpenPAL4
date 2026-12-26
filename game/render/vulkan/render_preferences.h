#pragma once
#include <algorithm>
#include <array>
#include <cstdint>

namespace pal4::vulkan {
inline constexpr std::array<std::uint32_t,5> FrameRateLimits{0,30,60,90,120};
inline constexpr std::array<std::uint32_t,5> AnisotropyLevels{1,2,4,8,16};
inline constexpr std::array<std::uint32_t,8> RenderDistanceLevels{1,2,3,4,5,6,7,8};

// Requested values, not the current device's effective limits.
struct RenderPreferences {
    std::uint32_t frameRateLimit{},anisotropy{1},renderDistance{1};
    bool operator==(const RenderPreferences&) const=default;

    constexpr RenderPreferences Normalized() const noexcept {
        return {
            std::find(FrameRateLimits.begin(),FrameRateLimits.end(),frameRateLimit)!=FrameRateLimits.end()?frameRateLimit:0u,
            std::find(AnisotropyLevels.begin(),AnisotropyLevels.end(),anisotropy)!=AnisotropyLevels.end()?anisotropy:1u,
            std::find(RenderDistanceLevels.begin(),RenderDistanceLevels.end(),renderDistance)!=RenderDistanceLevels.end()?renderDistance:1u
        };
    }
};
} // namespace pal4::vulkan
