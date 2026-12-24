#pragma once

#include "skin_cutout_group.h"

namespace pal4::vulkan {

// SkinRun::Append flushes when palette presence changes. A whole nonempty
// palette run therefore uses lightUv for packed indices and environmentColor
// for weights, even on vertices with no live influences. Rigid, lightmapped
// and environment-mapped runs must keep their original vertex attributes.
inline void BuildCpuSkinVertices(std::span<const AtomicVertex> source,
        std::span<const std::array<float,4>> rows,std::vector<AtomicVertex>& scratch) {
    if(rows.empty() || rows.size()%3 || rows.size()>3u*65536u)
        throw std::invalid_argument("invalid CPU skin palette");
    scratch.resize(source.size());
    for(std::size_t i=0;i<source.size();++i){
        const auto& vertex=source[i];
        scratch[i]={SkinCoveragePosition(vertex,rows),vertex.uv,vertex.color,{},{}};
    }
}

} // namespace pal4::vulkan
