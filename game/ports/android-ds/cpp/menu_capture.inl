// Included after PendingFrameCapture::Impl to reuse its mapping and synchronization.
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
    const auto* surface = dynamic_cast<const SurfaceHost*>(&s.host);
    return s.recorded && surface && surface->CanRestoreScene() && surface->format() == s.format;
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
