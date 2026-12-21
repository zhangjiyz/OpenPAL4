#pragma once
#include "atomic_mesh.h"
#include <algorithm>
#include <cmath>
#include <span>

namespace pal4::vulkan {
// Prelight is additive under RW LIGHT. Some rigid PALObject parts have
// only the black additive term and rely entirely on ambient light. Never
// replace individual dark vertices in a painted gradient or alpha mask.
template<class Color>
bool NeedsObjectAmbient(std::span<const Color> colors){
    return !colors.empty() && std::all_of(colors.begin(),colors.end(),[](const auto& c){
        return c.red==0 && c.green==0 && c.blue==0 && c.alpha==255;
    });
}

// Like a scoped lightmap, this affects synchronous submissions on the
// render thread only. Never rewrite the DFF or its shared vertex colours.
class ScopedAtomicAmbient final {
    inline static thread_local unsigned depth{};
public:
    ScopedAtomicAmbient(){++depth;}
    ~ScopedAtomicAmbient(){--depth;}
    ScopedAtomicAmbient(const ScopedAtomicAmbient&)=delete;
    ScopedAtomicAmbient& operator=(const ScopedAtomicAmbient&)=delete;
    static bool Active(){return depth!=0;}
};

template<class Coefficient>
void ApplyAtomicAmbient(AtomicMesh& mesh,const std::array<float,4>& light,Coefficient coefficient){
    if(mesh.batches.empty())return;
    // A shared vertex can be referenced by multiple batches. Only bake a
    // common coefficient; adding per index would over-light shared corners.
    const float ambient=coefficient(0);
    if(!std::isfinite(ambient) || ambient<=0.f)return;
    for(std::size_t i=0;i<mesh.batches.size();++i)
        if(mesh.batches[i].environment || coefficient(i)!=ambient)return;
    for(auto& vertex:mesh.vertices)
        for(unsigned c=0;c<3;++c)
            vertex.color[c]=std::clamp(vertex.color[c]+light[c]*ambient,0.f,1.f);
}
}
