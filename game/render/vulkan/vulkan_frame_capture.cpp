#include "vulkan_host_memory.h"
#include "vulkan_frame_capture.h"
#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
namespace pal4::vulkan {
#ifdef __SWITCH__
constexpr auto kMainCaptureLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
#else
constexpr auto kMainCaptureLayout=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
#endif
namespace {
void Check(VkResult result,const char* what){if(result!=VK_SUCCESS)throw std::runtime_error(std::string(what)+": "+std::to_string(result));}
struct Buffer {
    Host& host;VkBuffer buffer{};VkDeviceMemory memory{};
    ~Buffer(){if(buffer)vkDestroyBuffer(host.device(),buffer,nullptr);if(memory)vkFreeMemory(host.device(),memory,nullptr);}
};
struct Mapping {
    VkDevice device;
    VkDeviceMemory memory;
    ~Mapping() { vkUnmapMemory(device, memory); }
};
VkDeviceSize CaptureSize(VkExtent2D extent, VkRect2D area, int width, int height) {
    if (!extent.width || !extent.height || width <= 0 || height <= 0 ||
        area.offset.x < 0 || area.offset.y < 0 || !area.extent.width || !area.extent.height ||
        std::uint64_t(area.offset.x) + area.extent.width > extent.width ||
        std::uint64_t(area.offset.y) + area.extent.height > extent.height)
        throw std::logic_error("invalid capture extent or viewport");
    constexpr auto maxDevice = std::numeric_limits<VkDeviceSize>::max();
    if (VkDeviceSize(extent.width) > maxDevice / 4 / extent.height ||
        std::size_t(extent.width) > std::numeric_limits<std::size_t>::max() / 4 / extent.height ||
        std::size_t(width) > std::numeric_limits<std::size_t>::max() / 4 / std::size_t(height))
        throw std::overflow_error("capture dimensions overflow");
    return VkDeviceSize(extent.width) * extent.height * 4;
}

void AllocateReadback(Buffer& readback, VkDeviceSize size, const char* createError,
                      const char* allocateError, const char* bindError) {
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = size;
    info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
#ifdef __ANDROID__
    info.usage |= VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
#endif
    Check(vkCreateBuffer(readback.host.device(), &info, nullptr, &readback.buffer), createError);
    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(readback.host.device(), readback.buffer, &requirements);
    VkPhysicalDeviceMemoryProperties properties{};
    vkGetPhysicalDeviceMemoryProperties(readback.host.physicalDevice(), &properties);
    std::vector<std::uint32_t> candidates;
    for (std::uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
        if ((requirements.memoryTypeBits & (1u << i)) &&
            (properties.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT))
            candidates.push_back(i);
    }
    // Readback benefits from CPU-cached system memory. Prefer it over a
    // device-local BAR heap, even if that heap is also host-visible.
    const auto rank = [&](std::uint32_t i) {
        const auto flags = properties.memoryTypes[i].propertyFlags;
        return ((flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) ? 2 : 0) +
               ((flags & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) ? 0 : 1);
    };
    std::stable_sort(candidates.begin(), candidates.end(),
                     [&](auto a, auto b) { return rank(a) < rank(b); });
    if (candidates.empty()) throw std::runtime_error("no host-visible capture memory type");
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocation.allocationSize = requirements.size;
    VkResult result = VK_ERROR_OUT_OF_DEVICE_MEMORY;
    for (const auto index : candidates) {
        allocation.memoryTypeIndex = index;
        result = vkAllocateMemory(readback.host.device(), &allocation, nullptr, &readback.memory);
        if (result == VK_SUCCESS) break;
        if (result != VK_ERROR_OUT_OF_DEVICE_MEMORY && result != VK_ERROR_OUT_OF_HOST_MEMORY)
            Check(result, allocateError);
    }
    if (result != VK_SUCCESS)
        throw FrameCaptureAllocationError(std::string(allocateError) + ": " + std::to_string(result));
    Check(vkBindBufferMemory(readback.host.device(), readback.buffer, readback.memory, 0), bindError);
}
}
struct PendingFrameCapture::Impl {
    Host& host;VkRect2D area;VkExtent2D extent;VkFormat format;bool bgra;int width,height;Buffer readback;bool recorded{};
    std::vector<std::uint8_t> pixels;
    Impl(Host& h,portable::RenderDevice& device,int w,int hgt):host(h),area(ActiveViewport(device)),extent(h.extent()),
        format(h.format()),
        bgra(h.format()==VK_FORMAT_B8G8R8A8_UNORM||h.format()==VK_FORMAT_B8G8R8A8_SRGB),width(w),height(hgt),readback{h}{
        if(w<=0||hgt<=0||!host.currentImage())throw std::logic_error("capture requires an active swapchain frame");
        if(!bgra&&host.format()!=VK_FORMAT_R8G8B8A8_UNORM&&host.format()!=VK_FORMAT_R8G8B8A8_SRGB)throw std::logic_error("unsupported swapchain capture format");
        AllocateReadback(readback,CaptureSize(extent,area,w,hgt),"create pending capture buffer",
                         "allocate pending capture","bind pending capture");
    }
};
PendingFrameCapture::PendingFrameCapture(Host& host,portable::RenderDevice& device,int width,int height):impl_(std::make_unique<Impl>(host,device,width,height)){}
PendingFrameCapture::~PendingFrameCapture()=default;
bool PendingFrameCapture::PrepareReuse(portable::RenderDevice& device){
    auto& s=*impl_;
    const auto extent=s.host.extent();
    if(extent.width!=s.extent.width || extent.height!=s.extent.height || s.format!=s.host.format())return false;
    s.area=ActiveViewport(device);
    CaptureSize(s.extent,s.area,s.width,s.height);
    s.recorded=false;
    s.pixels.clear();
    return true;
}
#ifdef __ANDROID__
std::vector<std::uint8_t> PendingFrameCapture::ReadViewport() {
    auto& s = *impl_;
    if (!s.recorded) throw std::logic_error("capture was not recorded");
    s.host.WaitIdle();
    void* mapped{};
    Check(vkMapMemory(s.host.device(),s.readback.memory,0,VK_WHOLE_SIZE,0,&mapped),"map menu capture");
    Mapping mapping{s.host.device(),s.readback.memory};
    InvalidateHostMemory(s.host.device(),s.readback.memory);
    const auto stride = std::size_t(s.extent.width)*4;
    const auto row = std::size_t(s.area.extent.width)*4;
    const auto* source = static_cast<const std::uint8_t*>(mapped) +
                         s.area.offset.y*stride + s.area.offset.x*4;
    std::vector<std::uint8_t> result(row*s.area.extent.height);
    for (std::size_t y=0; y<s.area.extent.height; ++y)
        std::memcpy(result.data()+y*row,source+y*stride,row);
    if (s.bgra)
        for (std::size_t i=0; i<result.size(); i+=4) std::swap(result[i],result[i+2]);
    return result;
}

bool PendingFrameCapture::CanRestore() const noexcept {
    const auto& s = *impl_;
    return s.recorded && s.host.CanRestoreScene() && s.host.format() == s.format;
}

// The scene buffer holds the original swapchain pixels, before CPU scaling.
// Keep this copy entirely on the GPU, including while a menu pauses the field.
void PendingFrameCapture::Restore() const {
    const auto& s = *impl_;
    const auto cmd = s.host.commandBuffer();
    VkBufferMemoryBarrier scene{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
    scene.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    scene.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    scene.srcQueueFamilyIndex = scene.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    scene.buffer = s.readback.buffer;
    scene.size = VK_WHOLE_SIZE;
    VkImageMemoryBarrier image{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    image.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT;
    image.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    image.oldLayout = kMainCaptureLayout;
    image.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    image.srcQueueFamilyIndex = image.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    image.image = s.host.currentImage();
    image.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,1,&scene,1,&image);
    // The immersive window can grow by a navigation bar after resume.
    // Center the paused image at 1:1, clearing any newly exposed margins.
    const auto target = s.host.extent();
    if (target.width > s.extent.width || target.height > s.extent.height) {
        const VkClearColorValue black{{0.f,0.f,0.f,1.f}};
        vkCmdClearColorImage(cmd,image.image,image.newLayout,&black,1,&image.subresourceRange);
        image.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        image.oldLayout = image.newLayout;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
            0,0,nullptr,0,nullptr,1,&image);
    }
    const auto w = std::min(target.width,s.extent.width);
    const auto h = std::min(target.height,s.extent.height);
    VkBufferImageCopy copy{};
    copy.bufferRowLength = s.extent.width;
    copy.bufferOffset = 4 * (VkDeviceSize((s.extent.height-h)/2)*s.extent.width + (s.extent.width-w)/2);
    copy.imageOffset = {int((target.width-w)/2),int((target.height-h)/2),0};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
    copy.imageExtent = {w,h,1};
    vkCmdCopyBufferToImage(cmd,s.readback.buffer,image.image,image.newLayout,1,&copy);
    image.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    image.dstAccessMask = 0;
    image.oldLayout = image.newLayout;
    image.newLayout = kMainCaptureLayout;
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
        0,0,nullptr,0,nullptr,1,&image);
}
#endif
void PendingFrameCapture::Record(bool resumeAttachments){
    auto& s=*impl_;if(s.recorded||!s.host.currentImage())throw std::logic_error("invalid pending capture record");const auto command=s.host.commandBuffer();
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
    barrier.oldLayout=kMainCaptureLayout;barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    barrier.image=s.host.currentImage();barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
    VkBufferImageCopy copy{};copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={s.extent.width,s.extent.height,1};
    vkCmdCopyImageToBuffer(command,s.host.currentImage(),VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,s.readback.buffer,1,&copy);
    VkBufferMemoryBarrier cpuRead{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
    cpuRead.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;cpuRead.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
    cpuRead.srcQueueFamilyIndex=cpuRead.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    cpuRead.buffer=s.readback.buffer;cpuRead.size=VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&cpuRead,0,nullptr);
    barrier.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT;barrier.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barrier.newLayout=kMainCaptureLayout;
    barrier.dstAccessMask=resumeAttachments?VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT:0;
    const auto next=resumeAttachments?VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT:VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
    vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,next,0,0,nullptr,0,nullptr,1,&barrier);
    s.recorded=true;
}
std::vector<std::uint8_t> PendingFrameCapture::Complete(){
    auto& s=*impl_;if(!s.recorded)throw std::logic_error("capture was not recorded");
    if(!s.pixels.empty())return s.pixels;
    s.host.WaitIdle();void* mapped{};
    Check(vkMapMemory(s.host.device(),s.readback.memory,0,VK_WHOLE_SIZE,0,&mapped),"map pending capture");
    Mapping mapping{s.host.device(),s.readback.memory};
    InvalidateHostMemory(s.host.device(),s.readback.memory);
    std::vector<std::uint8_t> result(std::size_t(s.width)*s.height*4);const auto* source=static_cast<const std::uint8_t*>(mapped);
    for(int y=0;y<s.height;++y)for(int x=0;x<s.width;++x){const auto sx=std::uint32_t(s.area.offset.x)+std::uint64_t(x)*s.area.extent.width/s.width;
        const auto sy=std::uint32_t(s.area.offset.y)+std::uint64_t(y)*s.area.extent.height/s.height;const auto* in=source+(std::size_t(sy)*s.extent.width+sx)*4;
        auto* out=result.data()+(std::size_t(y)*s.width+x)*4;out[0]=in[s.bgra?2:0];out[1]=in[1];out[2]=in[s.bgra?0:2];out[3]=in[3];}
    s.pixels=std::move(result);return s.pixels;
}
std::vector<std::uint8_t> CaptureAndPresent(Host& host,portable::RenderDevice& device,int width,int height){
    if(width<=0||height<=0||!IsFrameActive(device)||!host.currentImage())throw std::logic_error("capture requires an active swapchain frame");
    const auto area=ActiveViewport(device);const auto extent=host.extent();const auto format=host.format();
    const bool bgra=format==VK_FORMAT_B8G8R8A8_UNORM||format==VK_FORMAT_B8G8R8A8_SRGB;
    const bool rgba=format==VK_FORMAT_R8G8B8A8_UNORM||format==VK_FORMAT_R8G8B8A8_SRGB;
    if(!bgra&&!rgba)throw std::logic_error("unsupported swapchain capture format");
    Buffer readback{host};
    AllocateReadback(readback,CaptureSize(extent,area,width,height),"create capture buffer",
                     "allocate capture memory","bind capture memory");
    std::string error;
    if(!device.endFrame(error))throw std::runtime_error(error);const auto command=host.commandBuffer();
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
    barrier.oldLayout=kMainCaptureLayout;barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    barrier.image=host.currentImage();barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
    VkBufferImageCopy copy{};copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={extent.width,extent.height,1};
    vkCmdCopyImageToBuffer(command,host.currentImage(),VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback.buffer,1,&copy);
    barrier.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT;barrier.dstAccessMask=0;barrier.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;barrier.newLayout=kMainCaptureLayout;
    vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,0,0,nullptr,0,nullptr,1,&barrier);
    if(!device.present(error))throw std::runtime_error(error);host.WaitIdle();void* mapped{};Check(vkMapMemory(host.device(),readback.memory,0,VK_WHOLE_SIZE,0,&mapped),"map capture memory");
    Mapping mapping{host.device(),readback.memory};
    InvalidateHostMemory(host.device(),readback.memory);
    std::vector<std::uint8_t> result(std::size_t(width)*height*4);const auto* source=static_cast<const std::uint8_t*>(mapped);
    for(int y=0;y<height;++y)for(int x=0;x<width;++x){const auto sx=std::uint32_t(area.offset.x)+std::uint64_t(x)*area.extent.width/width;
        const auto sy=std::uint32_t(area.offset.y)+std::uint64_t(y)*area.extent.height/height;const auto* in=source+(std::size_t(sy)*extent.width+sx)*4;auto* out=result.data()+(std::size_t(y)*width+x)*4;
        out[0]=in[bgra?2:0];out[1]=in[1];out[2]=in[bgra?0:2];out[3]=in[3];}
    return result;
}
}
