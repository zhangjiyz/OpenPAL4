#pragma once

#include "atomic_mesh.h"
#include <vulkan/vulkan.h>
#include <stdexcept>

namespace pal4::vulkan {

// Each depth/blend combination has the three original winding modes.
// Share this index between the preflight and the draw, including the
// potential second pass for soft edges of otherwise solid textures.
struct AtomicPipelineVariants {
    enum Pass : unsigned { blend, opaque, fringe, readOnlyOpaque, environment, count };
    static constexpr unsigned Index(Pass pass,unsigned cull){return 3u*pass+cull;}
    static unsigned Index(const AtomicBatch& batch,bool softEdge){
        const bool solid=batch.blend==0;
        return Index(batch.environment?environment:(batch.sky || softEdge)?
            (solid?readOnlyOpaque:fringe):(solid?opaque:blend),batch.culling);
    }
    static bool MaySplit(const AtomicBatch& batch,bool shadow){
        return batch.blend!=0 && batch.alphaCutoff==0.f && batch.color[3]>=1.f &&
               !batch.sky && !batch.environment && !shadow;
    }
    static unsigned SkinMask(const AtomicMesh& mesh,bool shadow){
        unsigned mask=0;
        for(const auto& batch:mesh.batches){
            if(!batch.indexCount)continue;
            if(batch.culling<0 || batch.culling>2)throw std::invalid_argument("invalid skin culling state");
            mask|=1u<<Index(batch,false);
            if(MaySplit(batch,shadow))mask|=1u<<Index(batch,true);
        }
        return mask;
    }
    VkPipeline handles[3u*count]{};
};

} // namespace pal4::vulkan
