#pragma once
#include "core/resources/game_path.h"
#include <array>
#include <cmath>
#include <bit>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

namespace pal4::portable {
struct ClumpEnvironment {
    std::string member;
    float coefficient;
};
// GameResourceManager::LoadEffectData (6676B0): words 78 and 83 and the
// second counted string select the reflection-only LoadTexture2 branch.
inline std::optional<ClumpEnvironment> ReadClumpEnvironment(
    std::span<const std::uint8_t> bytes,bool skip_other_pipelines=false) {
    std::size_t offset{};
    const auto word=[&] {
        if(bytes.size()-offset<4)throw std::runtime_error("truncated clump material configuration");
        std::uint32_t value{};
        for(unsigned i=0;i<4;++i)value|=std::uint32_t(bytes[offset++])<<(8*i);
        return value;
    };
    std::array<std::uint32_t,8> flags{};
    for(auto& item:flags)item=word();
    if(skip_other_pipelines && (flags[0] || flags[2] || flags[3] || !flags[4]))return {};
    const auto text=[&] {
        const auto length=word();
        if(!length)return std::string{};
        if(length>257 || length>bytes.size()-offset || bytes[offset+length-1]!=0)
            throw std::runtime_error("invalid clump material texture name");
        std::string value(reinterpret_cast<const char*>(bytes.data()+offset),length-1);
        offset+=length;
        if(value.find('\0')!=value.npos)throw std::runtime_error("invalid clump material texture name");
        return value;
    };
    const auto other_map=text();
    const auto environment=text();
    const auto alternate=text();
    if(offset!=bytes.size())throw std::runtime_error("trailing clump material data");
    if(flags[0] || flags[2] || flags[3] || !other_map.empty() || !alternate.empty()){
        if(skip_other_pipelines)return {};
        throw std::runtime_error("unsupported clump material pipeline combination");
    }
    if(!flags[4])return {};
    constexpr std::string_view prefix="gamedata\\MatFX\\";
    if(!environment.starts_with(prefix) || environment.size()==prefix.size())
        throw std::runtime_error("invalid original clump environment path");
    const auto member=std::string_view(environment).substr(prefix.size());
    const auto coefficient=std::bit_cast<float>(flags[6]);
    if(!std::isfinite(coefficient) || coefficient<0.f)
        throw std::runtime_error("invalid clump environment coefficient");
    return ClumpEnvironment{NormalizeOriginalArenaMember(member),coefficient};
}
}
