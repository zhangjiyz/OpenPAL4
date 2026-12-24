#pragma once
#include "render_hooks.h"
#include "app/sdl/frame_platform.h"
#include "render/vulkan/rmlui_vulkan_host.h"
#include "render/vulkan/vulkan_frame_capture.h"
#include <utility>

namespace pal4::vulkan {
class MenuFrame {
    Host& host_;
    portable::RenderDevice& device_;
    sdl_game::FramePlatform& frames_;
    std::shared_ptr<PendingFrameCapture> secondary_;
public:
    using Deliver = std::function<void(std::vector<std::uint8_t>,int,int)>;

    MenuFrame(Host& host, portable::RenderDevice& device, sdl_game::FramePlatform& frames)
        : host_(host), device_(device), frames_(frames) {}

    bool Begin(RmlVulkanHost& ui, std::shared_ptr<PendingFrameCapture> scene,
               VkExtent2D size, const std::function<void()>& prepare,
               Deliver deliver, bool& routed) {
        routed = false;
        if (!scene || !scene->CanRestore() || IsFrameActive(device_)) return false;
        // Use the physical menu size for both glyph rasterization and Vulkan.
        // Query the actual viewport after acquisition in case the surface resized.
        SetMenuViewport(device_,size);
        // Background and equipment cameras read ProjectionViewport before BeginFrame.
        if (prepare) prepare();
        frames_.BeginFrame();
        if (!IsFrameActive(device_)) {
            SetMenuViewport(device_,{});
            return true;
        }
        const auto area = ActiveViewport(device_);
        const int width = int(area.extent.width), height = int(area.extent.height);
        ui.SetLogicalSize(width,height);
        std::shared_ptr<PendingFrameCapture> capture;
        // Acquisition can resize the surface. If the scene no longer fits or
        // readback allocation fails, leave a usable centered menu on primary.
        if (!scene->CanRestore()) scene.reset();
        if (scene && deliver) {
            try {
                if (!secondary_ || !secondary_->PrepareReuse(device_)) {
                    secondary_.reset();
                    secondary_ = std::make_shared<PendingFrameCapture>(host_,device_,width,height);
                }
                capture = secondary_;
            } catch (const FrameCaptureAllocationError&) { scene.reset(); }
        }
        routed = bool(scene);
        SetFrameCaptureHooks(device_, [scene,capture] {
            if (capture) capture->Record();
            if (scene) scene->Restore();
        }, [this,&ui,capture,width,height,deliver=std::move(deliver)] {
            SetMenuViewport(device_,{});
            ui.SetLogicalSize(0,0);
            if (capture) deliver(capture->ReadViewport(),width,height);
        });
        return true;
    }
};
}
