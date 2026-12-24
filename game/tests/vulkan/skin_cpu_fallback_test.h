#pragma once

#include "../../render/vulkan/skin_cpu_fallback.h"

inline void CheckCpuSkinFallback() {
    using namespace pal4::vulkan;
    using Row=std::array<float,4>;
    constexpr std::array<Row,6> palette{{
        {1,0,0,0},{0,1,0,0},{0,0,1,0},
        {0,1,0,4},{-2,0,0,0},{0,0,1,4}
    }};
    const auto packed=[](std::uint32_t bits){return std::bit_cast<float>(bits);};
    const AtomicVertex weighted{{1,2,3},{.25f,.75f},{.125f,.5f,1,.75f},
        {packed(0x00010000u),packed(0x00000001u)},{.125f,.25f,.5f,.125f}};
    auto sparse=weighted;
    sparse.lightUv={packed(0xffffffffu),packed(0x0001ffffu)};
    sparse.environmentColor={0,-0.f,0,1};
    auto zero=sparse;
    zero.environmentColor={};
    std::array vertices{weighted,sparse,zero};
    std::vector<AtomicVertex> scratch;
    BuildCpuSkinVertices(vertices,palette,scratch);
    if(scratch.size()!=3 || scratch[0].position!=std::array{4.75f,-1.f,6.f} ||
       scratch[1].position!=std::array{6.f,-2.f,7.f} || scratch[2].position!=std::array<float,3>{})
        throw std::runtime_error("CPU skin packed influence or affine position mismatch");
    for(const auto& v:scratch)
        if(v.uv!=weighted.uv || v.color!=weighted.color || v.lightUv!=std::array<float,2>{} ||
           v.environmentColor!=Row{})
            throw std::runtime_error("CPU skin did not preserve ordinary shader attributes");
    if(vertices[0].position!=weighted.position || vertices[0].environmentColor!=weighted.environmentColor)
        throw std::runtime_error("CPU skin changed the bind mesh");
    const auto reject=[&](std::span<const Row> rows){
        try{BuildCpuSkinVertices(vertices,rows,scratch);}
        catch(const std::invalid_argument&){return;}
        throw std::runtime_error("CPU skin accepted an invalid palette or live bone");
    };
    reject({});
    reject(std::span{palette}.first(5));
    vertices[1].environmentColor[1]=1.f;
    reject(palette);
}
