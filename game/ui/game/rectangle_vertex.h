#pragma once

#include <cstdint>

namespace pal4 {

struct CeguiRenderVertex {
    float x = 0.0f;
    float y = 0.0f;
    float depth = 0.0f;
    float reciprocal_camera_depth = 0.0f;
    std::uint32_t colour = 0u;
    float u = 0.0f;
    float v = 0.0f;
};
static_assert(sizeof(CeguiRenderVertex) == 28u);

}  // namespace pal4
