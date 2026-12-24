#pragma once
#ifndef VK_USE_PLATFORM_VI_NN
#define VK_USE_PLATFORM_VI_NN
#endif
#include "../../render/vulkan/vulkan_host.h"
#include "../../render/vulkan/render_preferences.h"
#include <memory>
namespace pal4::switch_game {
// Borrows libnx's default NWindow, which must remain alive until destruction.
// The host owns its instance, device, surface, swapchain and synchronization.
class VulkanHost final : public vulkan::Host {
public:
    explicit VulkanHost(vulkan::RenderPreferences preferences = {});
    ~VulkanHost() override;
    bool BeginFrame() override;
    void SubmitAndPresent() override;
    void BeginOffscreen() override;
    void SubmitOffscreen() override;
    void DiscardFrame() override;
    void Resize() override;
    void WaitIdle() override;
    void WaitFrameSubmission() override;
    void SetUncappedPresentation(bool) override;
    VkPresentModeKHR presentationMode() const noexcept override;
    float sceneAnisotropy() const noexcept override;
    // Current (or most recently selected) scene slot.
    std::uint32_t frameSlot() const noexcept override;
    std::uint32_t frameSlotCount() const noexcept override { return kFrameSlotCount; }
    GpuTiming LastGpuTiming() const noexcept override;
    ResourceLimitsWriter CreateResourceLimitsWriter() const override;
    void BindSwapchainRetirement(std::function<void()>) override;
    void UnbindSwapchainRetirement() noexcept override;
    VkInstance instance()const noexcept;
    VkPhysicalDevice physicalDevice() const noexcept override;
    VkDevice device() const noexcept override;
    VkQueue queue() const override;
    std::uint32_t queueFamily() const noexcept override;
    VkCommandBuffer commandBuffer() const noexcept override;
    VkImage currentImage() const noexcept override;
    VkImageView currentImageView() const noexcept override;
    VkFormat format() const noexcept override;
    VkExtent2D extent() const noexcept override;
    PFN_vkGetDeviceProcAddr deviceProcAddr()const noexcept;
    std::filesystem::path ResolveShaderPath(const std::filesystem::path&,
                                          std::string_view filename) const override;

private:
    static constexpr std::uint32_t kFrameSlotCount = 2;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
