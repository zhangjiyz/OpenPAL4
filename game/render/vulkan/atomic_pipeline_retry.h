#pragma once
#include <vulkan/vulkan.h>

namespace pal4::vulkan {

struct PipelineAttempt {
    VkResult result;
    bool retried;
};

// Keep the original shader, layout and render state. Only ask the driver to
// skip optimization for a single rejected pipeline, not its siblings.
template<class Create>
PipelineAttempt CreateAtomicPipeline(const VkGraphicsPipelineCreateInfo& info, Create&& create) {
    const auto first = create(info);
    if (first != VK_ERROR_UNKNOWN || (info.flags & VK_PIPELINE_CREATE_DISABLE_OPTIMIZATION_BIT))
        return {first, false};
    auto retry = info;
    retry.flags |= VK_PIPELINE_CREATE_DISABLE_OPTIMIZATION_BIT;
    return {create(retry), true};
}

} // namespace pal4::vulkan
