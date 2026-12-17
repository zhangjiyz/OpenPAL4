#pragma once

#include <vulkan/vulkan.h>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <string_view>

namespace pal4::vulkan {

// GPU resources borrowing these handles must retire before the host.
class Host {
public:
    using ResourceLimitsWriter = std::function<void(std::ostream&)>;
    struct GpuTiming {
        double sceneMs{}, blitMs{};
        bool supported{}, sceneValid{}, blitValid{};
    };

    virtual ~Host() = default;
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;

    // A minimized or out-of-date surface may decline the frame. The current
    // command buffer belongs to the host; the renderer records into it.
    virtual bool BeginFrame() = 0;
    virtual void SubmitAndPresent() = 0;
    virtual void DiscardFrame() = 0;
    // Offscreen work does not acquire or present any swapchain image.
    virtual void BeginOffscreen() = 0;
    virtual void SubmitOffscreen() = 0;
    virtual void Resize() = 0;
    virtual void SetSurfaceAvailable(bool) {}
    virtual bool HasSurface() const noexcept { return true; }
    virtual void SetUncappedPresentation(bool enabled) = 0;
    virtual VkPresentModeKHR presentationMode() const noexcept = 0;
    virtual void WaitIdle() = 0;
    virtual void WaitFrameSubmission() = 0;

    // Slot count is stable for the host lifetime. After a successful begin,
    // frameSlot identifies the frame resources safe for the renderer to reuse.
    virtual std::uint32_t frameSlotCount() const noexcept { return 1; }
    virtual std::uint32_t frameSlot() const noexcept { return 0; }
    virtual GpuTiming LastGpuTiming() const noexcept { return {}; }
    // Optional diagnostics. The writer borrows this host and samples live
    // platform resource usage on each call.
    virtual ResourceLimitsWriter CreateResourceLimitsWriter() const { return {}; }

    // The renderer retires framebuffers before the swapchain attachments.
    virtual void BindSwapchainRetirement(std::function<void()> callback) = 0;
    virtual void UnbindSwapchainRetirement() noexcept = 0;
    virtual VkDevice device() const noexcept = 0;
    virtual VkPhysicalDevice physicalDevice() const noexcept = 0;
    virtual VkQueue queue() const = 0;
    virtual std::uint32_t queueFamily() const noexcept = 0;
    virtual VkCommandBuffer commandBuffer() const noexcept = 0;
    virtual VkImage currentImage() const noexcept = 0;
    virtual VkImageView currentImageView() const noexcept = 0;
    virtual VkFormat format() const noexcept = 0;
#ifdef __ANDROID__
    virtual bool CanRestoreScene() const noexcept { return false; }
#endif
    virtual VkExtent2D extent() const noexcept = 0;

    virtual std::filesystem::path ResolveShaderPath(
        const std::filesystem::path& primaryShader, std::string_view filename) const {
        return primaryShader.parent_path() / filename;
    }

protected:
    Host() = default;
};

}  // namespace pal4::vulkan
