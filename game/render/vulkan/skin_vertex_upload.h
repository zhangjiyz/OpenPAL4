#pragma once

#include "atomic_mesh.h"
#include <cstddef>
#include <cstring>

namespace pal4::vulkan {

// Arm SDEN-3735689, 3781554: an indexed draw may run the vertex shader
// for every lane of an aligned group of four. Each binding starts at vertex
// zero. Reserve the last group in the upload, not in the logical mesh.
constexpr std::size_t SkinVertexTailBytes(std::size_t vertices) noexcept {
    return ((4-vertices%4)%4)*sizeof(AtomicVertex);
}

// Zero bone indices AND weights: even a speculative load selects bone zero.
// Copy only the real source bytes; the adjacent page allocation is unrelated.
inline void CopyAtomicUpload(void* destination,const void* source,std::size_t bytes,std::size_t tail) {
    std::memcpy(destination,source,bytes);
    if(tail)std::memset(static_cast<std::byte*>(destination)+bytes,0,tail);
}

} // namespace pal4::vulkan
