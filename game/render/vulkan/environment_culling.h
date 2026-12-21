#pragma once
#include "core/scene/scene_renderer.h"
#include <string_view>

namespace pal4::vulkan {
inline constexpr bool PreservesLayeredWaterWinding(
    std::string_view world,std::string_view scene) noexcept {
    // These clumps layer opposite-facing surfaces. A two-sided submission
    // barely increases top-view coverage but composites over the water that
    // already rendered, changing most of its pixels. Keep their winding.
    return (world=="Q01" && (scene=="Q01" || scene=="Q01Y")) ||
           (world=="Q11" && scene=="Q11Z");
}
inline constexpr portable::SceneCulling EnvironmentLayerCulling(
    std::string_view world,std::string_view scene,std::string_view layer) noexcept {
    // *_clipNA.dff is a separate environment pass, not part of *_clip.dff.
    // Single sheets (Q01 curtain) and open shells (M08 altar) can expose
    // either winding. Keep the original topology and alpha/depth state.
    if(layer=="clipNA")
        return portable::SceneCulling::none;
    // Use the dedicated water layer, not texture-name hints. These clumps
    // routinely include sheets with reversed or mixed windings. Do not
    // extend the policy to BSP, sky, or arbitrary transparent props.
    if(layer=="water" && !PreservesLayeredWaterWinding(world,scene))
        return portable::SceneCulling::none;
    return portable::SceneCulling::clockwise;
}
}
