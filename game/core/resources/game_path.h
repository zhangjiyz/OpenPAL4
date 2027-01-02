#pragma once
#include "core/base/gbk.h"
#include <algorithm>
#include <filesystem>
#include <string_view>
#include <stdexcept>
#include <string>
#include <system_error>

namespace pal4::portable {
// Validate original CP936 package names before preserving their bytes for package lookup.
// Separator checks use decoded text so a CP936 trail byte 0x5c is not a slash.
inline std::string NormalizeOriginalArenaMember(std::string_view value){
    if(value.empty() || value.size()>256)throw std::invalid_argument("invalid original arena member length");
    std::string decoded;
    try{decoded=DecodeGbk(value);}catch(const std::exception&){throw std::invalid_argument("invalid CP936 arena member");}
    if(decoded.find("..")!=std::string::npos)throw std::invalid_argument("invalid original arena member traversal");
    for(unsigned char c:decoded)if(c<128 && std::string_view("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-/\\. ()").find(char(c))==std::string_view::npos)
        throw std::invalid_argument("invalid original arena member character");
    std::replace(decoded.begin(),decoded.end(),'/','\\');
    if(decoded.front()=='\\' || decoded.find("\\\\")!=std::string::npos)throw std::invalid_argument("invalid original member separator");
    std::string result(value);std::replace(result.begin(),result.end(),'/','\\');return result;
}
// DFF texture names are a single archive filename, not a relative path.
// Some original PALActor textures contain '#'; keep that exception out of
// the shared package-path validator and preserve CP936 bytes for lookup.
inline std::string NormalizeOriginalTextureName(std::string_view value){
    if(value.empty() || value.size()>251)throw std::invalid_argument("invalid original texture name length");
    const auto decoded=DecodeGbk(value);
    if(decoded.find_first_of("\\/:")!=std::string::npos)
        throw std::invalid_argument("original texture name must be a basename");
    std::string checked(value);
    std::replace(checked.begin(),checked.end(),'#','_');
    (void)NormalizeOriginalArenaMember(checked);
    return std::string(value);
}
inline std::filesystem::path GameDeviceRoot(const std::filesystem::path& path){
#ifdef __SWITCH__
    const auto text=path.generic_string();
    if(text.starts_with("sdmc:/"))return "sdmc:/";
    if(text.starts_with("romfs:/"))return "romfs:/";
#else
    (void)path;
#endif
    return {};
}

inline std::filesystem::path AbsoluteGamePath(const std::filesystem::path& path){
    return GameDeviceRoot(path).empty()?std::filesystem::absolute(path):path;
}

// Original Windows data contains mixed-case paths. Resolve filesystem spelling
// without renaming assets; package-member lookup remains PackageReader's job.
inline std::filesystem::path ResolveOriginalPath(const std::filesystem::path& path) try {
    namespace fs=std::filesystem;
    if(fs::exists(path))return path;
    const auto lower=[](std::string text){for(auto& c:text)if(c>='A' && c<='Z')c=static_cast<char>(c-'A'+'a');return text;};
    const auto device=GameDeviceRoot(path);
    auto result=device.empty()?(path.is_absolute()?path.root_path():fs::current_path()):device;
    const auto relative=device.empty()?path.relative_path():fs::path(path.generic_string().substr(device.generic_string().size()));
    // Android may allow the full app directory but not stat/list its ancestors
    // (e.g. /storage/emulated). Only repair the suffix below a known directory.
    auto first=relative.end();
    auto prefix=relative;
    while(first!=relative.begin()){
        --first;
        prefix=prefix.parent_path();
        if(prefix.empty())break;
        if(fs::is_directory(result/prefix)){
            result/=prefix;
            break;
        }
    }
    for(auto it=first;it!=relative.end();++it){
        const auto& component=*it;
        const auto direct=result/component;
        if(fs::exists(direct)){result=direct;continue;}
        if(!fs::is_directory(result))return path;
        const auto key=lower(component.string());fs::path matched;
        for(const auto& entry:fs::directory_iterator(result))if(lower(entry.path().filename().string())==key){
            if(!matched.empty())throw std::runtime_error("ambiguous original game path: "+path.string());
            matched=entry.path();
        }
        if(matched.empty())return path;
        result=std::move(matched);
    }
    return result;
} catch(const std::filesystem::filesystem_error& error) {
    // Case recovery is optional. Leave the actual read (and its diagnostics)
    // to the caller when a parent is traverse-only. Never guess a match.
    if(error.code()==std::errc::permission_denied)return path;
    throw;
}
}
