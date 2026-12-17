#pragma once

#include "vulkan_host.h"

#include <memory>
#include <span>

namespace pal4::vulkan {

struct HostPolicy {
    std::uint32_t apiVersion;
    bool recoverSurfaceLoss{};
    bool compositorHandlesOrientation{};
};

// A compositor rotating an identity swapchain may report SUBOPTIMAL on
// every frame. Recreating an identical swapchain cannot change that.
constexpr bool NeedsSurfaceResize(VkResult status, bool compositorRotating) noexcept {
    return status == VK_ERROR_OUT_OF_DATE_KHR ||
           (status == VK_SUBOPTIMAL_KHR && !compositorRotating);
}

// The supplied window and its callbacks must outlive the host. This shared
// SDL surface implementation permits only one frame in flight.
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
#ifdef __ANDROID__
    bool CanRestoreScene() const noexcept override;
#endif
    VkExtent2D extent() const noexcept override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace pal4::vulkan
