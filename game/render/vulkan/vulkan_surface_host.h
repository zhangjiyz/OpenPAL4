#pragma once

#include "vulkan_host.h"

#include <algorithm>
#include <limits>
#include <memory>
#include <span>

namespace pal4::vulkan {

struct HostPolicy {
    std::uint32_t apiVersion;
    bool recoverSurfaceLoss{};
    bool compositorHandlesOrientation{};
    bool followDrawableSize{};
    bool pipelineSceneSubmissions{};
};

// Android's compositor may keep presenting an old buffer scaled to a newly
// laid-out SurfaceView. Request the measured size within the WSI limits.
// Preserve fixed desktop extents and never turn a suspended surface into 1x1.
constexpr VkExtent2D SwapchainSize(const VkSurfaceCapabilitiesKHR& caps,VkExtent2D drawable,
                                   bool followDrawableSize) noexcept {
    const auto current=caps.currentExtent;
    if(!current.width || !current.height)return {};
    if(!followDrawableSize && current.width!=std::numeric_limits<std::uint32_t>::max())return current;
    if(!drawable.width || !drawable.height || caps.minImageExtent.width>caps.maxImageExtent.width ||
       caps.minImageExtent.height>caps.maxImageExtent.height)return {};
    return {std::clamp(drawable.width,caps.minImageExtent.width,caps.maxImageExtent.width),
            std::clamp(drawable.height,caps.minImageExtent.height,caps.maxImageExtent.height)};
}
constexpr bool DrawableChanged(VkExtent2D previous,VkExtent2D next) noexcept {
    return previous.width!=next.width || previous.height!=next.height;
}

// A compositor rotating an identity swapchain may report SUBOPTIMAL on
// every frame. Recreating an identical swapchain cannot change that.
constexpr bool NeedsSurfaceResize(VkResult status, bool compositorRotating) noexcept {
    return status == VK_ERROR_OUT_OF_DATE_KHR ||
           (status == VK_SUBOPTIMAL_KHR && !compositorRotating);
}

// The supplied window and its callbacks must outlive the host. This shared
// Desktop uses one slot. Pipelined hosts rotate command slots for both
// auxiliary camera passes and scene frames, with at most two scenes in flight.
class SurfaceHost final : public Host {
public:
    using CreateSurface = std::function<VkSurfaceKHR(VkInstance)>;
    using DrawableExtent = std::function<VkExtent2D()>;
    SurfaceHost(std::span<const char* const> instanceExtensions,
                CreateSurface createSurface, DrawableExtent drawableExtent,
                HostPolicy policy);
    ~SurfaceHost() override;

    bool BeginFrame() override;
    void SubmitAndPresent() override;
    void DiscardFrame() override;
    void BeginOffscreen() override;
    void SubmitOffscreen() override;
    void Resize() override;
    void SetSurfaceAvailable(bool available) override;
    bool HasSurface() const noexcept override;
    bool ReadyToPresent() const noexcept;
    void SetUncappedPresentation(bool enabled) override;
    VkPresentModeKHR presentationMode() const noexcept override;
    void WaitIdle() override;
    void WaitFrameSubmission() override;
    std::uint32_t frameSlotCount() const noexcept override;
    std::uint32_t frameSlot() const noexcept override;
    bool queuedShadowPasses() const noexcept override { return frameSlotCount()>1; }
    void BindSwapchainRetirement(std::function<void()> callback) override;
    void UnbindSwapchainRetirement() noexcept override;
    VkDevice device() const noexcept override;
    VkPhysicalDevice physicalDevice() const noexcept override;
    VkQueue queue() const noexcept override;
    std::uint32_t queueFamily() const noexcept override;
    VkCommandBuffer commandBuffer() const noexcept override;
    VkImage currentImage() const noexcept override;
    VkImageView currentImageView() const noexcept override;
    VkFormat format() const noexcept override;
#ifdef PAL4_ANDROID_DUAL_SCREEN
    bool CanRestoreScene() const noexcept;
#endif
    VkExtent2D extent() const noexcept override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace pal4::vulkan
