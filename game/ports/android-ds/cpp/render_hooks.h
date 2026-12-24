#pragma once

struct VkExtent2D;
namespace Rml { class RenderInterface; }
namespace pal4::portable { class RenderDevice; class ControlPageView; }

namespace pal4::vulkan {
// Defined alongside the private Vulkan types. No change to the public
// aspect-ratio API or the standard Rml renderer's coordinate system.
void SetMenuViewport(portable::RenderDevice&, VkExtent2D size);
void SetRmlVulkanOrigin(Rml::RenderInterface&, int x, int y);
}

namespace pal4::rmlui {
struct BattleSelector;
BattleSelector& SelectorFor(portable::ControlPageView&);
void DrawSecondarySelector(portable::ControlPageView&);
}
