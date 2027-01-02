#pragma once
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace pal4::portable::rw {
inline void Need(bool ok,const char* error){if(!ok)throw std::runtime_error(error);}
struct Chunk {std::uint32_t id;std::size_t begin,end;};
class Input {
    std::span<const std::uint8_t> data_;
public:
    explicit Input(std::span<const std::uint8_t> data):data_(data){}
    std::size_t Size()const{return data_.size();}
    std::uint8_t U8(std::size_t p)const{Need(p<data_.size(),"truncated RenderWare byte");return data_[p];}
    std::uint32_t U32(std::size_t p)const{Need(p<=data_.size() && data_.size()-p>=4,"truncated RenderWare word");return data_[p]|(std::uint32_t(data_[p+1])<<8)|(std::uint32_t(data_[p+2])<<16)|(std::uint32_t(data_[p+3])<<24);}
    std::uint16_t U16(std::size_t p)const{Need(p<=data_.size() && data_.size()-p>=2,"truncated RenderWare halfword");return data_[p]|(std::uint16_t(data_[p+1])<<8);}
    double Float(std::size_t p)const{const auto bits=U32(p);const auto f=std::bit_cast<float>(bits);if(!std::isfinite(f))throw std::runtime_error("non-finite RenderWare value at byte "+std::to_string(p)+" bits="+std::to_string(bits));return f;}
    std::string Text(std::size_t p,std::size_t end)const{Need(p<=end && end<=data_.size(),"invalid RenderWare string range");std::string s;while(p<end && data_[p])s.push_back(static_cast<char>(data_[p++]));return s;}
    std::string Raw(std::size_t p,std::size_t end)const{Need(p<=end && end<=data_.size(),"invalid RenderWare data range");return std::string(reinterpret_cast<const char*>(data_.data()+p),end-p);}
    Chunk ReadChunk(std::size_t p,std::size_t limit)const{Need(p<=limit && limit-p>=12,"truncated RenderWare chunk");const auto size=U32(p+4);Need(size<=limit-p-12,"RenderWare chunk outside parent");return {U32(p),p+12,p+12+size};}
    std::vector<Chunk> Children(Chunk parent)const{std::vector<Chunk> result;for(auto p=parent.begin;p<parent.end;){auto c=ReadChunk(p,parent.end);result.push_back(c);p=c.end;}return result;}
};
inline Chunk First(const std::vector<Chunk>& chunks,unsigned id){for(auto c:chunks)if(c.id==id)return c;throw std::runtime_error("required RenderWare chunk missing");}
inline void Range(std::size_t p,std::size_t n,std::size_t end){Need(p<=end && n<=end-p,"truncated RenderWare structure");}
struct Material {std::uint32_t texture_sampler{};std::string texture,texture_mask,lightmap;std::array<std::uint8_t,4> color{255,255,255,255};std::array<std::string,8> uv_animations{};std::array<float,3> surface_properties{1,1,1};};
// MatFX DUAL stores the second texture as a nested rwID_TEXTURE. Its
// first STRING is a complete name, not a whitespace-delimited identifier.
// In Q09/N01 both "luo ban 01LightingMap" and "01LightingMap" exist.
inline std::string ReadMatFxLightmap(const Input& in,Chunk plugin){
    constexpr unsigned dual=4,uvTransform=5,dualUvTransform=6;
    Range(plugin.begin,4,plugin.end);
    const auto effect=in.U32(plugin.begin);
    if(effect!=dual && effect!=dualUvTransform)return {};
    auto p=plugin.begin+4;
    if(effect==dualUvTransform){
        Range(p,4,plugin.end);
        Need(in.U32(p)==uvTransform,"invalid MatFX UV transform pass");
        p+=4;
    }
    // Pass type, source blend, destination blend, texture present.
    Range(p,16,plugin.end);
    Need(in.U32(p)==dual,"invalid MatFX dual pass");
    if(!in.U32(p+12))return {};
    const auto texture=in.ReadChunk(p+16,plugin.end);
    Need(texture.id==6,"missing MatFX dual texture");
    const auto name=First(in.Children(texture),2);
    auto value=in.Text(name.begin,name.end);
    if(value.find("LightingMap")==std::string::npos)return {};
    return value;
}
inline Material ReadMaterial(const Input& in,Chunk material){
    const auto parts=in.Children(material);const auto s=First(parts,1);Range(s.begin,28,s.end);Material result;const auto color=in.U32(s.begin+4);for(unsigned i=0;i<4;++i)result.color[i]=static_cast<std::uint8_t>(color>>(i*8));
    for(unsigned i=0;i<3;++i)result.surface_properties[i]=static_cast<float>(in.Float(s.begin+16+i*4));
    for(auto part:parts){if(part.id==6 && in.U32(s.begin+12)){const auto texture_parts=in.Children(part);const auto sampler=First(texture_parts,1);Range(sampler.begin,4,sampler.end);result.texture_sampler=in.U32(sampler.begin);unsigned strings=0;for(auto child:texture_parts)if(child.id==2){if(strings==0)result.texture=in.Text(child.begin,child.end);else if(strings==1)result.texture_mask=in.Text(child.begin,child.end);++strings;}}
        if(part.id==3)for(auto ext:in.Children(part))if(ext.id==0x120)result.lightmap=ReadMatFxLightmap(in,ext);
    }
    // RpMaterial UV animation plugin: nested STRUCT, slot mask, then one
    // fixed 32-byte dictionary name for each occupied slot (librw readUVAnim).
    for(auto part:parts)if(part.id==3)for(auto ext:in.Children(part))if(ext.id==0x135){
        const auto data=First(in.Children(ext),1);Range(data.begin,4,data.end);
        const auto mask=in.U32(data.begin);Need((mask&~255u)==0,"invalid material UV slot mask");
        auto p=data.begin+4;
        for(unsigned i=0;i<8;++i)if(mask&(1u<<i)){
            Range(p,32,data.end);auto name=in.Text(p,p+32);Need(!name.empty()&&name.size()<32,"invalid material UV animation name");
            result.uv_animations[i]=std::move(name);p+=32;
        }
        Need(p==data.end,"extra material UV animation data");
    }
    return result;
}
inline std::vector<Material> ReadMaterials(const Input& in,Chunk chunk){
    const auto children=in.Children(chunk);const auto header=First(children,1);Range(header.begin,4,header.end);const auto count=in.U32(header.begin);Need(count<=65536 && header.end-header.begin==4+std::size_t(count)*4,"invalid RenderWare material table");
    std::vector<Material> result;result.reserve(count);std::size_t next=0;
    for(unsigned i=0;i<count;++i){const auto ref=std::bit_cast<std::int32_t>(in.U32(header.begin+4+i*4));if(ref>=0){Need(std::size_t(ref)<result.size(),"invalid RenderWare material reference");result.push_back(result[ref]);}else{Need(ref==-1,"invalid RenderWare material reference");while(next<children.size() && children[next].id!=7)++next;Need(next<children.size(),"missing RenderWare material");result.push_back(ReadMaterial(in,children[next++]));}}
    while(next<children.size()){Need(children[next].id!=7,"extra RenderWare material");++next;}return result;
}
template<class Bindings>
inline std::vector<std::uint32_t> ReadUvMaterialIds(const Input& in,Chunk chunk,const std::vector<Material>& materials,Bindings& bindings,std::uint64_t& retained){
    const auto header=First(in.Children(chunk),1);Range(header.begin,4+materials.size()*4,header.end);
    std::vector<std::uint32_t> ids;ids.reserve(materials.size());
    for(std::size_t i=0;i<materials.size();++i){const auto ref=std::bit_cast<std::int32_t>(in.U32(header.begin+4+i*4));
        if(ref>=0){Need(std::size_t(ref)<ids.size(),"invalid UV material alias");ids.push_back(ids[ref]);}
        else {Need(ref==-1&&bindings.materials.size()<65536,"invalid UV material identity");
            std::uint64_t size=sizeof(materials[i].uv_animations);for(const auto& name:materials[i].uv_animations)size+=name.size();
            Need(size<=16ull*1024*1024-retained,"UV source metadata exceeds budget");retained+=size;
            ids.push_back(static_cast<std::uint32_t>(bindings.materials.size()));bindings.materials.push_back(materials[i].uv_animations);
        }
    }
    return ids;
}
}
