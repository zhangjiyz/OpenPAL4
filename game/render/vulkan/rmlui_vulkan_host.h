#pragma once
#include "ui/game/dialog_assets.h"
#include "vulkan_render_device.h"
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <span>
#include <cstdint>
namespace Rml { class Context; }
namespace pal4::vulkan {
// Backend/librw engine and Vulkan host must outlive this object.
class RmlVulkanHost final {
public:
    RmlVulkanHost(Host&,portable::RenderDevice&,const std::filesystem::path& vertex,
                  const std::filesystem::path& fragment,std::string assets,const std::string& log,portable::UiReader reader={});
    ~RmlVulkanHost();
    Rml::Context& Context();
    // Pass (0,0) to resume sizing from the swapchain.
    void SetLogicalSize(int width,int height);
    void Draw(const std::function<void()>& draw);
    // Draws one top-down opaque RGBA frame over the current viewport.
    void DrawVideoFrame(std::span<const std::uint8_t>,int width,int height,bool preserveAspect=true);
private:
    struct Impl;std::unique_ptr<Impl> impl_;
};
}
