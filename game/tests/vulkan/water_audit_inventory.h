#pragma once
#include "core/resources/package.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace pal4::vulkan::test {
struct WaterAuditEntry {
    std::string world,scene;
    bool static_layer{},sequence{};
};

inline std::string UpperAscii(std::string text) {
    for(char& c:text)if(c>='a' && c<='z')c=char(c-'a'+'A');
    return text;
}

// The field loader selects a physical scene directory, so don't collapse
// day/night alternatives. Work from CPK indexes, not a saved list of maps.
inline std::vector<WaterAuditEntry> DiscoverWaterAuditEntries(const std::filesystem::path& data) {
    std::vector<std::filesystem::path> archives;
    for(const auto& item:std::filesystem::directory_iterator(data/"PALWorld"))
        if(item.is_regular_file() && UpperAscii(item.path().extension().string())==".CPK")
            archives.push_back(item.path());
    std::sort(archives.begin(),archives.end());
    std::vector<WaterAuditEntry> result;
    std::size_t scene_count{};
    for(const auto& archive:archives){
        std::ifstream file(archive,std::ios::binary);
        try{
            portable::PackageReader package(file);
            const auto index=package.ListEntries();
            std::map<std::uint32_t,std::set<std::string>> directories;
            std::map<std::string,WaterAuditEntry> scenes;
            std::set<std::string> standalone;
            const auto world=UpperAscii(archive.stem().string());
            for(const auto& entry:index){
                const auto leaf=UpperAscii(entry.name);
                if(entry.directory && !leaf.empty())directories[entry.hash].insert(leaf);
                // Some archives omit the directory name. A scene BSP is named
                // exactly like its containing directory; confirm with Find.
                if(!entry.directory && leaf.ends_with(".BSP")){
                    const auto scene=leaf.substr(0,leaf.size()-4);
                    if(!package.Find(scene+"\\"+entry.name))continue;
                    directories[entry.parent_hash].insert(scene);
                    scenes.try_emplace(scene,WaterAuditEntry{world,scene});
                }
            }
            for(const auto& entry:index){
                if(entry.directory)continue;
                const auto leaf=UpperAscii(entry.name);
                const bool descriptor=leaf=="SEQUENCE.XML";
                if(!descriptor && !leaf.ends_with("_WATER.DFF") && !leaf.ends_with("_SHUI.DFF"))continue;
                const auto parent=directories.find(entry.parent_hash);
                if(parent==directories.end())throw std::runtime_error("cannot locate "+entry.name);
                bool found=false;
                for(const auto& scene:parent->second){
                    const auto member=scene+"\\"+entry.name;
                    if(!package.Find(member))continue;
                    found=true;
                    auto& audit=scenes.try_emplace(scene,WaterAuditEntry{world,scene}).first->second;
                    if(leaf==scene+"_WATER.DFF")audit.static_layer=true;
                    if(leaf==scene+"_SHUI.DFF")standalone.insert(scene);
                    if(descriptor){
                        const auto bytes=package.Read(member,1024*1024);
                        const std::string_view xml(reinterpret_cast<const char*>(bytes.data()),bytes.size());
                        audit.sequence=xml.find("Water0001")!=xml.npos;
                    }
                }
                if(!found)throw std::runtime_error("cannot locate "+entry.name);
            }
            for(const auto& scene:standalone)
                if(!scenes.at(scene).sequence)throw std::runtime_error(scene+" standalone water has no sequence descriptor");
            scene_count+=scenes.size();
            for(auto& [scene,entry]:scenes)
                if(entry.static_layer || entry.sequence)result.push_back(std::move(entry));
        }catch(const std::exception& error){
            throw std::runtime_error(archive.filename().string()+": "+error.what());
        }
    }
    if(archives.empty() || result.empty())throw std::runtime_error("no original field water assets indexed");
    std::clog<<"water inventory: "<<archives.size()<<" field archives, "<<scene_count
             <<" scene directories, "<<result.size()<<" with water\n";
    return result;
}
}
