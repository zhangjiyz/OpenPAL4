#pragma once
#include "core/effects/render_device.h"
#include "vulkan_host.h"
#include <memory>
#include <functional>

namespace pal4::vulkan {
class VulkanRenderTexture;
// The returned device borrows Host. Unsupported auxiliary passes fail
// explicitly until they have actual Vulkan implementations.
std::unique_ptr<portable::RenderDevice> CreateRenderDevice(Host&);
// Set once before drawing. The callback receives the supported 2x/4x bitmask
// and actual sample count (1 when off) whenever the main target is rebuilt.
void ConfigureMainSamples(portable::RenderDevice&,unsigned requested,
                          std::function<void(unsigned,unsigned)> report);
VkSampleCountFlagBits ActiveSampleCount(portable::RenderDevice&);
// Borrowed, frame-scoped render pass. Throws for foreign/inactive devices.
VkRenderPass ActiveRenderPass(portable::RenderDevice&);
std::array<VkFormat,2> ActiveAttachmentFormats(portable::RenderDevice&);
VkExtent2D ActiveExtent(portable::RenderDevice&);
VkRect2D ActiveViewport(portable::RenderDevice&);
// CPU projection metadata is available between frames; GPU frame accessors
// above remain strictly active-frame-only.
VkRect2D ProjectionViewport(portable::RenderDevice&);
// maxUnits limits a centered 4:3 viewport to 4*maxUnits by 3*maxUnits pixels.
// Zero uses the largest fitting 4:3 rectangle.
void SetMainAspect4x3(portable::RenderDevice&,bool enabled,unsigned maxUnits=0);
bool IsFrameActive(portable::RenderDevice&);
// Read-only snapshot of the ambient light already installed for this frame.
std::array<float,4> CurrentAmbientLight(portable::RenderDevice&);
bool CurrentCameraPerspective(portable::RenderDevice&);
portable::RenderTexture* SelectedRenderTarget(portable::RenderDevice&);
bool IsShadowMaskPass(portable::RenderDevice&);
bool IsActiveTarget(portable::RenderDevice&,const VulkanRenderTexture&);
using ShadowProjectionDraw=std::function<portable::ShadowProjectionStats(
    const VulkanRenderTexture&,const portable::ShadowProjectionInput&,const portable::ShadowProjectionQuery&)>;
void SetShadowProjectionDraw(portable::RenderDevice&,ShadowProjectionDraw);
// Column-major world-to-Vulkan-clip transform for the selected game camera.
std::array<float,16> CurrentViewProjection(portable::RenderDevice&);
// Optional librw camera owner, installed by the backend before game use.
void SetCameraCallbacks(portable::RenderDevice&, std::function<void(const portable::RenderCamera&)>,
                        std::function<void()>, std::function<void()>);
void SetAmbientCallback(portable::RenderDevice&,std::function<void(const std::optional<std::array<float,4>>&)>);
void SetFrameCaptureHooks(portable::RenderDevice&,std::function<void()> record,std::function<void()> complete);
// Invoked after world/UI composition, while the main color attachment is still writable.
void SetMainFrameOverlay(portable::RenderDevice&,std::function<void()> draw);
void SplitFrameForSceneCapture(portable::RenderDevice&,std::function<void()> record,std::function<void()> complete);
}
