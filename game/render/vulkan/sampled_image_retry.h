#pragma once
#include <cstdint>
#include <vulkan/vulkan.h>

namespace pal4::vulkan {

enum class SampledImageUse { prewarm, draw };

// Only a required image justifies draining the queue. Never replay staging,
// command submission or binding, and never retry a failed recovery.
template<class Allocate,class Reclaim>
VkResult AllocateSampledImage(SampledImageUse use,Allocate&& allocate,Reclaim&& reclaim) {
    const auto result=allocate();
    if(use!=SampledImageUse::draw || result!=VK_ERROR_OUT_OF_DEVICE_MEMORY)return result;
    reclaim();
    return allocate();
}

// Called during recording, *after* the pass clock advanced. The current
// placeholder and any earlier bindings in this pass must remain addressable.
// A prewarmed image with no first draw has never supplied a descriptor.
constexpr bool CanReclaimSampledImage(std::uint64_t pass,std::uint64_t last,
                                      unsigned slots,bool neverBound) noexcept {
    return last<pass && (neverBound || pass-last>=(slots<2u?2u:slots));
}

} // namespace pal4::vulkan
