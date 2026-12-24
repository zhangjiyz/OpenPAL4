#pragma once

#include "atomic_mesh.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <span>
#include <stdexcept>

namespace pal4::vulkan {
inline bool AdjacentSkinMaterial(const AtomicBatch& a,const AtomicBatch& b){
    return b.firstIndex==a.firstIndex+a.indexCount && b.texture==a.texture &&
           b.color==a.color && b.culling==a.culling && b.blend==a.blend &&
           b.alphaCutoff==a.alphaCutoff && b.sky==a.sky &&
           !a.environment && !a.lightTexture && !b.environment && !b.lightTexture;
}

// Use the same posed position for clip/coverage tests and CPU fallback.
// An empty palette means this vertex already has an ordinary position.
inline std::array<float,3> SkinCoveragePosition(const AtomicVertex& vertex,
        std::span<const std::array<float,4>> rows){
    const auto& p=vertex.position;
    if(rows.empty())return p;
    std::array<float,3> result{};
    for(unsigned j=0;j<4;++j){
        const float weight=vertex.environmentColor[j];
        if(weight==0)continue;
        const auto pair=std::bit_cast<std::uint32_t>(vertex.lightUv[j/2]);
        const auto bone=(pair>>(16*(j%2)))&65535u;
        if(bone>=rows.size()/3)throw std::invalid_argument("Vulkan skin palette bone index out of range");
        for(unsigned axis=0;axis<3;++axis){
            const auto& r=rows[bone*3+axis];
            result[axis]+=weight*(p[0]*r[0]+p[1]*r[1]+p[2]*r[2]+r[3]);
        }
    }
    return result;
}
// Conservative coverage for base-level RGBA8 character atlases. The atlas
// can contain transparent hair even when a particular part samples only cloth.
// Lifetime follows the uploaded raster revision, never a raw texture address.
class SkinOpaqueTiles {
    static constexpr int tile=4;
    int width_{},height_{};
    std::vector<std::uint8_t> opaque_;
public:
    void Build(const std::uint8_t* pixels,int width,int height,int stride){
        if(width<tile || height<tile || width>1024 || height>1024 || width%tile || height%tile)return;
        width_=width;height_=height;
        opaque_.assign((width/tile)*(height/tile),1);
        for(int y=0;y<height;++y)
            for(int x=0;x<width;++x)
                if(pixels[y*stride+x*4+3]<192)opaque_[(y/tile)*(width/tile)+x/tile]=0;
    }
    bool Covers(const AtomicMesh& mesh,const AtomicBatch& part)const{
        if(opaque_.empty() || part.indexCount>384 || part.indexCount%3)return false;
        for(std::size_t i=part.firstIndex;i<std::size_t(part.firstIndex)+part.indexCount;i+=3){
            float lo[2]{8,8},hi[2]{-8,-8};
            for(unsigned j=0;j<3;++j){
                const auto& v=mesh.vertices[mesh.indices[i+j]];
                if(!(v.color[3]>=.9f))return false;
                for(unsigned k=0;k<2;++k){
                    if(!(std::abs(v.uv[k])<8.f))return false;
                    lo[k]=std::min(lo[k],v.uv[k]);hi[k]=std::max(hi[k],v.uv[k]);
                }
            }
            // Repeat addressing only. Leave a texel of margin for linear
            // filtering; a triangle crossing a wrap boundary fails closed.
            const float u=std::floor(lo[0]),v=std::floor(lo[1]);
            const int l=int((lo[0]-u)*width_),r=int((hi[0]-u)*width_);
            const int t=int((lo[1]-v)*height_),b=int((hi[1]-v)*height_);
            if(l<1 || t<1 || r>=width_-1 || b>=height_-1)return false;
            for(int y=(t-1)/tile;y<=(b+1)/tile;++y)
                for(int x=(l-1)/tile;x<=(r+1)/tile;++x)
                    if(!opaque_[y*(width_/tile)+x])return false;
        }
        return true;
    }
};

// Combining solid/fringe pairs changes the order of fringe A and solid B.
// It is safe only if those parts cannot cover the same framebuffer sample.
class SkinCutoutGroup {
    struct Bounds {float left,top,right,bottom;};
    std::array<Bounds,24> parts_;
    std::size_t count_{};
public:
    bool Add(const AtomicMesh& mesh,const AtomicBatch& part,const std::array<float,16>& m,
             float pixelX,float pixelY,std::span<const std::array<float,4>> rows={}){
        if(count_==parts_.size() || !part.indexCount || part.indexCount>384)return false;
        Bounds b{1.f,1.f,-1.f,-1.f};
        // With positive W the projected triangle is inside the projected
        // vertex bounds. Refuse near-eye and numerically ill-conditioned
        // transforms. Expand by a pixel for subpixel rounding and MSAA.
        for(std::size_t i=part.firstIndex;i<std::size_t(part.firstIndex)+part.indexCount;++i){
            const auto p=SkinCoveragePosition(mesh.vertices[mesh.indices[i]],rows);
            const auto dot=[&](unsigned r){
                return m[r]*p[0]+m[r+4]*p[1]+m[r+8]*p[2]+m[r+12];
            };
            const float w=dot(3);
            if(!(w>1e-4f) || !std::isfinite(w))return false;
            const float x=dot(0)/w,y=dot(1)/w;
            if(!(std::abs(x)<=2.f && std::abs(y)<=2.f))return false;
            b.left=std::min(b.left,x);b.right=std::max(b.right,x);
            b.top=std::min(b.top,y);b.bottom=std::max(b.bottom,y);
        }
        b.left-=pixelX;b.right+=pixelX;b.top-=pixelY;b.bottom+=pixelY;
        for(std::size_t i=0;i<count_;++i){
            const auto& a=parts_[i];
            if(a.right>=b.left && a.left<=b.right && a.bottom>=b.top && a.top<=b.bottom)return false;
        }
        parts_[count_++]=b;
        return true;
    }
};
}
