#include "core/scene/water_sequence.h"
#include "core/scene/arena_source.h"
#include "core/resources/dff_collision.h"
#include "core/effects/world_material_filtering.h"
#include <tinyxml.h>
#include <algorithm>
#include <string>

namespace pal4::portable {
namespace {
std::string_view Value(const TiXmlElement& node,std::string_view key){
    for(auto* a=node.FirstChildElement("Xnd_Attr");a;a=a->NextSiblingElement("Xnd_Attr"))
        if(a->Attribute("Name") && a->Attribute("Name")==key && a->Attribute("Value"))
            return a->Attribute("Value");
    return {};
}
}
std::shared_ptr<const WaterSequence> ReadWaterSequence(ArenaSource& source,std::string_view world,std::string_view scene){
    // 6607ed / 51f5c0: sequence.xml belongs to the scene, not PALWorld root.
    const auto directory="gamedata\\PALWorld\\"+std::string(world)+"\\"+std::string(scene)+"\\";
    const auto bytes=source.ReadObjectMember(directory,"sequence.xml");
    if(!bytes || bytes->empty() || bytes->size()>1024*1024)return {};
    TiXmlDocument doc;
    doc.Parse(std::string(bytes->begin(),bytes->end()).c_str(),nullptr,TIXML_ENCODING_LEGACY);
    if(doc.Error() || !doc.RootElement())return {};
    for(auto* node=doc.RootElement()->FirstChildElement("Xnd_Node");node;node=node->NextSiblingElement("Xnd_Node")){
        if(!node->Attribute("Name") || std::string_view(node->Attribute("Name"))!="sequence" ||
           Value(*node,"label")!="Water0001")continue;
        // Only the verified uniform water family; other sequences may have
        // script gates, multiple materials or a different resource directory.
        const auto* entry=node->FirstChildElement("Xnd_Node");
        if(!entry || !Value(*entry,"dir").empty() ||
           Value(*entry,"texture")!="w00" || Value(*entry,"count")!="30" || Value(*entry,"fps")!="20.0f")continue;
        const std::string clump(Value(*entry,"clump"));
        if(clump!=std::string(scene)+"_shui" && clump!=std::string(scene)+"_water")continue;
        const auto dff=source.ReadObjectMember(directory,clump+".dff");
        if(!dff)return {};
        auto water=std::make_shared<WaterSequence>();
        water->period=1.f/20;
        auto& mesh=water->mesh;
        const auto frameName=[](int index){return std::string(index<10?"w000":"w00")+std::to_string(index);};
        int initialFrame{};
        mesh=ReadDffEnvironment(*dff,[&](std::string_view name){
            auto suffix=name;
            if(!suffix.empty() && (suffix.front()=='W' || suffix.front()=='w'))suffix.remove_prefix(1);
            else suffix={};
            for(int frame=1;frame<=30;++frame)
                if(suffix==std::string_view(frameName(frame)).substr(1)){initialFrame=frame;break;}
            return source.ReadOriginalTexture(directory,name);
        },true,true,false);
        if(!initialFrame || mesh.textures.size()!=1 || mesh.draws.empty() ||
           !std::all_of(mesh.draws.begin(),mesh.draws.end(),[](const auto& d){return d.diffuse==0;}))return {};
        water->uses_environment_clump=clump.ends_with("_water");
        // 66d990: prefetch one-based %02d frames using original DDS lookup.
        // The native DFF binds its authored frame by name. Keep that binding
        // as the texture at index zero, and rotate the loop around it.
        for(int offset=1;offset<30;++offset){
            auto frame=source.TryReadOriginalTexture(directory,frameName((initialFrame-1+offset)%30+1));
            if(!frame)return {};
            mesh.textures.push_back(std::move(*frame));
        }
        const auto flr=source.ReadObjectMember(directory,"world.flr");
        const auto modes=ReadWorldMaterialModes(flr?std::optional<std::span<const std::uint8_t>>(*flr):std::nullopt);
        PrepareWorldTextureFiltering(mesh,modes[4]);
        return water;
    }
    return {};
}
}
