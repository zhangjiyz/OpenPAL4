#include "display.h"
#include "../../../render/vulkan/presentation_pacer.h"
#include "../../../render/vulkan/render_preferences.h"
#include "../../../render/vulkan/scene_sampling.h"
#include "../../../render/vulkan/vulkan_host.h"
#include "../../../render/vulkan/vulkan_host_memory.h"

#include <chrono>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace pal4::vulkan {
namespace {
using Clock = std::chrono::steady_clock;
constexpr VkExtent2D size{640, 480};
constexpr VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;

void Check(VkResult result, const char* what) {
    if (result != VK_SUCCESS)
        throw std::runtime_error(std::string("R36S Vulkan ") + what + ": VkResult " + std::to_string(result));
}

VkFormat OutputFormat(VkPhysicalDevice gpu) {
    // Vulkan 1.0 lacks the transfer feature bits; query the combined usage instead.
    for (auto format : {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM}) {
        VkFormatProperties caps{};
        vkGetPhysicalDeviceFormatProperties(gpu, format, &caps);
        if (!(caps.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT)) continue;
        VkImageFormatProperties image{};
        const auto result = vkGetPhysicalDeviceImageFormatProperties(gpu, format, VK_IMAGE_TYPE_2D,
            VK_IMAGE_TILING_OPTIMAL, usage, 0, &image);
        if (result == VK_ERROR_FORMAT_NOT_SUPPORTED) continue;
        Check(result, "query output format");
        if (image.maxExtent.width >= size.width && image.maxExtent.height >= size.height &&
            (image.sampleCounts & VK_SAMPLE_COUNT_1_BIT)) return format;
    }
    return VK_FORMAT_UNDEFINED;
}

// ArkOS r13p0 provides Vulkan rendering without a usable presentation surface.
// A single persistent color attachment and readback buffer serve every frame.
class R36sHost final : public Host {
public:
    void Initialize(RenderPreferences preferences);
    ~R36sHost() override;
    bool BeginFrame() override { Begin(Frame::Main); return true; }
    void SubmitAndPresent() override;
    void DiscardFrame() override;
    void BeginOffscreen() override { Begin(Frame::Auxiliary); }
    void SubmitOffscreen() override {
        if (frame_ != Frame::Auxiliary) throw std::logic_error("no active auxiliary frame");
        Submit();
    }
    void Resize() override {}
    void SetUncappedPresentation(bool) override {}
    VkPresentModeKHR presentationMode() const noexcept override { return VK_PRESENT_MODE_FIFO_KHR; }
    float sceneAnisotropy() const noexcept override { return sceneAnisotropy_; }
    void WaitIdle() override { Check(vkDeviceWaitIdle(device_), "wait idle"); pending_ = false; }
    void WaitFrameSubmission() override;
    void BindSwapchainRetirement(std::function<void()> callback) override {
        if (!callback || frame_ != Frame::Idle || retire_) throw std::logic_error("invalid retirement binding");
        retire_ = std::move(callback);
    }
    void UnbindSwapchainRetirement() noexcept override { retire_ = {}; }
    VkDevice device() const noexcept override { return device_; }
    VkPhysicalDevice physicalDevice() const noexcept override { return gpu_; }
    VkQueue queue() const override { return queue_; }
    std::uint32_t queueFamily() const noexcept override { return family_; }
    VkCommandBuffer commandBuffer() const noexcept override { return frame_ == Frame::Idle ? VK_NULL_HANDLE : cmd_; }
    VkImage currentImage() const noexcept override { return frame_ == Frame::Main ? image_ : VK_NULL_HANDLE; }
    VkImageView currentImageView() const noexcept override { return frame_ == Frame::Main ? view_ : VK_NULL_HANDLE; }
    VkFormat format() const noexcept override { return format_; }
    VkExtent2D extent() const noexcept override { return size; }

private:
    enum class Frame { Idle, Main, Auxiliary };
    void SelectGpu(std::uint32_t requestedAnisotropy);
    void CreateTarget();
    void Begin(Frame frame);
    void Submit();
    void RecordReadback();
    std::unique_ptr<Display> display_;
    PresentationPacer pacer_;
    float sceneAnisotropy_{1.f};
    VkInstance instance_{};
    VkPhysicalDevice gpu_{};
    VkDevice device_{};
    VkQueue queue_{};
    std::uint32_t family_{};
    VkFormat format_{};
    VkImage image_{};
    VkImageView view_{};
    VkBuffer buffer_{};
    VkDeviceMemory colorMemory_{}, readMemory_{};
    void* pixels_{};
    bool coherent_{}, pending_{};
    VkCommandPool pool_{};
    VkCommandBuffer cmd_{};
    VkFence fence_{};
    Frame frame_{};
    std::function<void()> retire_;
    Clock::time_point interval_{};
    Clock::duration submitTime_{}, displayTime_{};
    unsigned frames_{};
};

R36sHost::~R36sHost() {
    if (device_) vkDeviceWaitIdle(device_);
    if (retire_) retire_();
    if (pool_) vkDestroyCommandPool(device_, pool_, nullptr);
    if (fence_) vkDestroyFence(device_, fence_, nullptr);
    if (pixels_) vkUnmapMemory(device_, readMemory_);
    if (buffer_) vkDestroyBuffer(device_, buffer_, nullptr);
    if (readMemory_) vkFreeMemory(device_, readMemory_, nullptr);
    if (view_) vkDestroyImageView(device_, view_, nullptr);
    if (image_) vkDestroyImage(device_, image_, nullptr);
    if (colorMemory_) vkFreeMemory(device_, colorMemory_, nullptr);
    if (device_) vkDestroyDevice(device_, nullptr);
    if (instance_) vkDestroyInstance(instance_, nullptr);
}

void R36sHost::SelectGpu(std::uint32_t requestedAnisotropy) {
    std::uint32_t count{};
    Check(vkEnumeratePhysicalDevices(instance_, &count, nullptr), "count GPUs");
    std::vector<VkPhysicalDevice> devices(count);
    Check(vkEnumeratePhysicalDevices(instance_, &count, devices.data()), "enumerate GPUs");
    for (auto gpu : devices) {
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(gpu, &props);
        std::fprintf(stderr, "R36S Vulkan: %s API %u.%u.%u driver 0x%x type %d\n", props.deviceName,
            VK_VERSION_MAJOR(props.apiVersion), VK_VERSION_MINOR(props.apiVersion),
            VK_VERSION_PATCH(props.apiVersion), props.driverVersion, int(props.deviceType));
        if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU) continue;
        const auto format = OutputFormat(gpu);
        if (format == VK_FORMAT_UNDEFINED) continue;
        std::uint32_t n{};
        vkGetPhysicalDeviceQueueFamilyProperties(gpu, &n, nullptr);
        std::vector<VkQueueFamilyProperties> families(n);
        vkGetPhysicalDeviceQueueFamilyProperties(gpu, &n, families.data());
        constexpr auto required = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
        for (std::uint32_t i = 0; i < n; ++i) {
            if (!families[i].queueCount || (families[i].queueFlags & required) != required) continue;
            gpu_ = gpu;
            family_ = i;
            format_ = format;
            if (requestedAnisotropy > 1) {
                VkPhysicalDeviceFeatures supported{};
                vkGetPhysicalDeviceFeatures(gpu, &supported);
                sceneAnisotropy_ = ResolveSceneAnisotropy(requestedAnisotropy,
                    supported.samplerAnisotropy, props.limits.maxSamplerAnisotropy);
            }
            return;
        }
    }
    throw std::runtime_error("R36S: no Vulkan hardware with graphics, compute and readable color output");
}

void R36sHost::Initialize(RenderPreferences preferences) {
    const auto start = Clock::now();
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "OpenPAL4";
    app.apiVersion = VK_API_VERSION_1_0;
    VkInstanceCreateInfo instance{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    instance.pApplicationInfo = &app;
    Check(vkCreateInstance(&instance, nullptr, &instance_), "create instance");
    pacer_ = PresentationPacer(preferences.frameRateLimit);
    SelectGpu(preferences.anisotropy);
    const float priority = 1;
    VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queue.queueFamilyIndex = family_;
    queue.queueCount = 1;
    queue.pQueuePriorities = &priority;
    VkDeviceCreateInfo device{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    device.queueCreateInfoCount = 1;
    device.pQueueCreateInfos = &queue;
    VkPhysicalDeviceFeatures features{};
    if (sceneAnisotropy_ > 1.f) {
        features.samplerAnisotropy = VK_TRUE;
        device.pEnabledFeatures = &features;
    }
    Check(vkCreateDevice(gpu_, &device, nullptr, &device_), "create device");
    vkGetDeviceQueue(device_, family_, 0, &queue_);
    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool.queueFamilyIndex = family_;
    pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    Check(vkCreateCommandPool(device_, &pool, nullptr, &pool_), "create command pool");
    VkCommandBufferAllocateInfo command{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    command.commandPool = pool_;
    command.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    command.commandBufferCount = 1;
    Check(vkAllocateCommandBuffers(device_, &command, &cmd_), "allocate command buffer");
    VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    Check(vkCreateFence(device_, &fence, nullptr, &fence_), "create fence");
    CreateTarget();
    display_ = std::make_unique<Display>();
    std::fprintf(stderr, "R36S Vulkan: %ux%u %s readback=%s startup=%.1fms\n", size.width, size.height,
        format_ == VK_FORMAT_R8G8B8A8_UNORM ? "RGBA" : "BGRA", coherent_ ? "coherent" : "invalidate",
        std::chrono::duration<double, std::milli>(Clock::now() - start).count());
}

void R36sHost::CreateTarget() {
    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceMemoryProperties(gpu_, &memory);
    VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    image.imageType = VK_IMAGE_TYPE_2D;
    image.format = format_;
    image.extent = {size.width, size.height, 1};
    image.mipLevels = image.arrayLayers = 1;
    image.samples = VK_SAMPLE_COUNT_1_BIT;
    image.tiling = VK_IMAGE_TILING_OPTIMAL;
    image.usage = usage;
    Check(vkCreateImage(device_, &image, nullptr, &image_), "create color attachment");
    VkMemoryRequirements req{};
    vkGetImageMemoryRequirements(device_, image_, &req);
    VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    alloc.allocationSize = req.size;
    for (; alloc.memoryTypeIndex < memory.memoryTypeCount; ++alloc.memoryTypeIndex) {
        if ((req.memoryTypeBits & (1u << alloc.memoryTypeIndex)) &&
            (memory.memoryTypes[alloc.memoryTypeIndex].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) break;
    }
    if (alloc.memoryTypeIndex == memory.memoryTypeCount) throw std::runtime_error("no Vulkan device-local color memory");
    Check(vkAllocateMemory(device_, &alloc, nullptr, &colorMemory_), "allocate color memory");
    Check(vkBindImageMemory(device_, image_, colorMemory_, 0), "bind color memory");
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = image_;
    view.format = format_;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    Check(vkCreateImageView(device_, &view, nullptr, &view_), "create color view");

    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer.size = size.width * size.height * 4;
    buffer.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    Check(vkCreateBuffer(device_, &buffer, nullptr, &buffer_), "create readback buffer");
    vkGetBufferMemoryRequirements(device_, buffer_, &req);
    alloc.allocationSize = req.size;
    alloc.memoryTypeIndex = HostVisibleMemoryType(memory, req.memoryTypeBits);
    // CPU reads every pixel; prefer cached memory even when it needs invalidation.
    constexpr auto cached = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    for (std::uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
        if ((req.memoryTypeBits & (1u << i)) && (memory.memoryTypes[i].propertyFlags & cached) == cached) {
            alloc.memoryTypeIndex = i;
            break;
        }
    }
    coherent_ = memory.memoryTypes[alloc.memoryTypeIndex].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    Check(vkAllocateMemory(device_, &alloc, nullptr, &readMemory_), "allocate readback memory");
    Check(vkBindBufferMemory(device_, buffer_, readMemory_, 0), "bind readback memory");
    Check(vkMapMemory(device_, readMemory_, 0, VK_WHOLE_SIZE, 0, &pixels_), "map readback memory");
}

void R36sHost::WaitFrameSubmission() {
    if (!pending_) return;
    Check(vkWaitForFences(device_, 1, &fence_, VK_TRUE, UINT64_MAX), "wait frame");
    pending_ = false;
}

void R36sHost::Begin(Frame frame) {
    if (frame_ != Frame::Idle) throw std::logic_error("frame already active");
    WaitFrameSubmission();
    Check(vkResetCommandBuffer(cmd_, 0), "reset command buffer");
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    Check(vkBeginCommandBuffer(cmd_, &begin), "begin frame");
    frame_ = frame;
    if (frame == Frame::Main && interval_ == Clock::time_point{}) interval_ = Clock::now();
}

void R36sHost::DiscardFrame() {
    if (frame_ == Frame::Idle) throw std::logic_error("no active frame");
    Check(vkResetCommandBuffer(cmd_, 0), "discard frame");
    frame_ = Frame::Idle;
}

void R36sHost::Submit() {
    Check(vkEndCommandBuffer(cmd_), "end frame");
    Check(vkResetFences(device_, 1, &fence_), "reset fence");
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd_;
    Check(vkQueueSubmit(queue_, 1, &submit, fence_), "submit frame");
    pending_ = true;
    frame_ = Frame::Idle;
}

void R36sHost::RecordReadback() {
    // The main render pass already transitioned the color image to TRANSFER_SRC.
    VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
        0, 1, &barrier, 0, nullptr, 0, nullptr);
    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = {size.width, size.height, 1};
    vkCmdCopyImageToBuffer(cmd_, image_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer_, 1, &copy);
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
        0, 1, &barrier, 0, nullptr, 0, nullptr);
}

void R36sHost::SubmitAndPresent() {
    if (frame_ != Frame::Main) throw std::logic_error("no active main frame");
    const auto start = Clock::now();
    RecordReadback();
    Submit();
    WaitFrameSubmission();
    if (!coherent_) InvalidateHostMemory(device_, readMemory_);
    const auto ready = Clock::now();
    pacer_.Wait();
    const auto present = Clock::now();
    display_->Present(pixels_, format_ == VK_FORMAT_R8G8B8A8_UNORM);
    const auto end = Clock::now();
    submitTime_ += ready - start;
    displayTime_ += end - present;
    ++frames_;
    if (end - interval_ >= std::chrono::seconds(5)) {
        using Millis = std::chrono::duration<double, std::milli>;
        std::fprintf(stderr, "R36S Vulkan: %.2f fps (%u frames), submit+wait+readback %.2fms, display %.2fms\n",
            frames_ * 1000.0 / Millis(end - interval_).count(), frames_,
            Millis(submitTime_).count() / frames_, Millis(displayTime_).count() / frames_);
        interval_ = end;
        submitTime_ = displayTime_ = {};
        frames_ = 0;
    }
}
}  // namespace

std::unique_ptr<Host> CreateR36sHost(RenderPreferences preferences) {
    auto host = std::make_unique<R36sHost>();
    host->Initialize(preferences);
    return host;
}
}  // namespace pal4::vulkan
