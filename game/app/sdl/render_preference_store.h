#pragma once
#include "../../render/vulkan/render_preferences.h"
#include <filesystem>
#ifndef __ANDROID__
#include <fstream>
#include <stdexcept>
#include <string>
#endif

namespace pal4::vulkan {
// These options are local to the device, not carried in game saves. Read
// before device creation; changing them does not rebuild in-flight samplers.
#ifdef __ANDROID__
// Android's launcher and the game share one SharedPreferences file.
RenderPreferences LoadRenderPreferences(const std::filesystem::path&);
void SaveRenderPreferences(const std::filesystem::path&,RenderPreferences);
#else
inline RenderPreferences LoadRenderPreferences(const std::filesystem::path& root) {
    if(root.empty())return {};
    std::ifstream file(root/"pal4-render.cfg");
    RenderPreferences value;
    std::string format;
    if(!(file>>format>>value.frameRateLimit>>value.anisotropy) || format!="PAL4Render1")return {};
    // Older PAL4Render1 files stop after anisotropy. Ignore a malformed
    // optional multiplier without losing the two existing preferences.
    std::string distance;
    if(file>>distance && distance.size()==1 && distance[0]>='0' && distance[0]<='9')
        value.renderDistance=static_cast<std::uint32_t>(distance[0]-'0');
    return value.Normalized();
}
inline void SaveRenderPreferences(const std::filesystem::path& root,RenderPreferences value) {
    if(root.empty())throw std::runtime_error("missing render settings directory");
    std::filesystem::create_directories(root);
    const auto path=root/"pal4-render.cfg";
    auto temp=path;temp+=".tmp";
    value=value.Normalized();
    std::ofstream file(temp,std::ios::trunc);
    file<<"PAL4Render1 "<<value.frameRateLimit<<' '<<value.anisotropy<<' '<<value.renderDistance<<'\n';
    file.close();
    if(!file)throw std::runtime_error("cannot write render settings");
    std::filesystem::rename(temp,path);
}
#endif
} // namespace pal4::vulkan
