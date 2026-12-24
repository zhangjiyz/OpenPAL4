#pragma once

#include <vulkan/vulkan.h>
#include <algorithm>
#include <cstdint>

namespace pal4::vulkan {

constexpr float ResolveSceneAnisotropy(std::uint32_t requested, VkBool32 supported,
                                        float deviceLimit) noexcept {
    if (!supported || !(deviceLimit > 1.f)) return 1.f;
    switch (requested) {
    case 2: case 4: case 8: case 16:
        return std::min(static_cast<float>(requested), deviceLimit);
    default:
        return 1.f;
    }
}

// Only uploaded scene materials use this path. Keep pixel filtering and
// the source texture's mip range intact, including single-level rasters.
constexpr void ApplySceneAnisotropy(VkSamplerCreateInfo& sampler, float enabled,
                                    bool ui, bool effect) noexcept {
    if (ui || effect || enabled <= 1.f || sampler.minFilter != VK_FILTER_LINEAR ||
        sampler.magFilter != VK_FILTER_LINEAR) return;
    sampler.anisotropyEnable = VK_TRUE;
    sampler.maxAnisotropy = enabled;
}

} // namespace pal4::vulkan
