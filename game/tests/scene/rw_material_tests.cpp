#include "core/effects/rw_binary.h"
#include <iostream>
#include <string_view>

namespace {
using namespace pal4::portable::rw;
using Bytes=std::vector<std::uint8_t>;

void Word(Bytes& bytes,std::uint32_t value){
    for(unsigned shift=0;shift<32;shift+=8)bytes.push_back(static_cast<std::uint8_t>(value>>shift));
}
void Append(Bytes& parent,unsigned id,const Bytes& payload){
    Word(parent,id);Word(parent,static_cast<unsigned>(payload.size()));Word(parent,0x1c020065);
    parent.insert(parent.end(),payload.begin(),payload.end());
}
Bytes Dual(std::string_view name,bool uv){
    Bytes plugin,texture;
    Word(plugin,uv?6:4);
    if(uv)Word(plugin,5);
    for(unsigned word:{4,1,3,1})Word(plugin,word);
    Append(texture,1,Bytes(4));
    Bytes text(name.begin(),name.end());
    text.resize((text.size()+4)&~std::size_t(3));
    Append(texture,2,text);
    Append(texture,2,{'L','i','g','h','t','i','n','g','M','a','p',0}); // mask, not the name
    Append(plugin,6,texture);
    if(!uv)Word(plugin,0);
    return plugin;
}
std::string Read(const Bytes& plugin){
    Bytes extension,material;
    Append(extension,0x120,plugin);
    Append(material,1,Bytes(28));Append(material,3,extension);
    return ReadMaterial(Input(material),{7,0,material.size()}).lightmap;
}
}

int main() try {
    for(const auto name:{"01LightingMap","luo ban 01LightingMap","zhu  zi 01LightingMap","guei tai01LightingMap"})
        Need(Read(Dual(name,false))==name,"MatFX texture name truncated");
    Need(Read(Dual("Cylinder128LightingMap",true))=="Cylinder128LightingMap","dual UV pass");
    Need(Read(Dual("other",false)).empty(),"mask mistaken for lightmap");
    auto broken=Dual("sampleLightingMap",false);
    broken.resize(34);
    try{(void)Read(broken);}catch(const std::runtime_error&){
        std::cout<<"MatFX texture name contracts passed\n";return 0;
    }
    throw std::runtime_error("truncated dual texture accepted");
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
