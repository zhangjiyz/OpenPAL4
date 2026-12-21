#pragma once
#include "ui/game/dialog_assets.h"
#include "vulkan_render_device.h"
#include <filesystem>
#include <memory>
namespace Rml { class RenderInterface; }
namespace pal4::vulkan {
// Requires a running librw Vulkan engine, an active RenderDevice frame during
// Rml rendering, and destruction before the engine/backend is shut down.
std::unique_ptr<Rml::RenderInterface> CreateRmlVulkanRenderer(
    Host&, portable::RenderDevice&, const std::filesystem::path&, const std::filesystem::path&, portable::UiReader);
#ifdef __ANDROID__
// Map a cropped region of a live Rml document to a small offscreen attachment.
void SetRmlVulkanOrigin(Rml::RenderInterface&,int x,int y);
#endif
void SetRmlVulkanLogicalSize(Rml::RenderInterface&,int width,int height);
}
