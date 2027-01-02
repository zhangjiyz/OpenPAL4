#include "original_atlas_reader.h"
#include <lodepng.h>
#include <array>
#include <algorithm>
#include <charconv>
#include <cmath>
namespace pal4::rmlui {
bool OriginalImageAlphaHit(const OriginalImagePixels& image,float x,float y)noexcept{
    if(!std::isfinite(x)||!std::isfinite(y)||x<0||y<0||x>=1||y>=1||!image.width||!image.height)return false;
    const auto px=static_cast<unsigned>(x*image.width),py=static_cast<unsigned>(y*image.height);
    const auto index=(std::size_t(py)*image.width+px)*4+3;
    return px<image.width&&py<image.height&&index<image.rgba.size()&&image.rgba[index]>=26;
}
OriginalImagePixels ReadOriginalImage(const portable::UiReader& reader,std::string_view uri){
    return OriginalAtlasReader(reader,0).Read(uri);
}
OriginalImagePixels OriginalAtlasReader::Read(std::string_view uri){
    if(!reader_ || !uri.starts_with("pal4-ui:"))throw std::invalid_argument("original image reader is unavailable");
    uri.remove_prefix(8);const auto query=uri.find('?');
    if(query==uri.npos)throw std::invalid_argument("original image crop is missing");
    const std::string member(uri.substr(0,query));auto fields=uri.substr(query+1);
    // Optional sixth field is reserved for the dialogue-panel edge mask.
    const auto fifth=fields.rfind(',');bool dialogue_fade=false;
    if(std::count(fields.begin(),fields.end(),',')==5){
        if(fifth==fields.npos || fields.substr(fifth+1)!="1")throw std::invalid_argument("invalid original image effect");
        dialogue_fade=true;fields=fields.substr(0,fifth);
    }
    std::array<int,5> crop{};
    for(unsigned i=0;i<crop.size();++i){
        const auto end=fields.find(',');const auto part=fields.substr(0,end);
        const auto parsed=std::from_chars(part.data(),part.data()+part.size(),crop[i]);
        if(parsed.ec!=std::errc{} || parsed.ptr!=part.data()+part.size() || (i<4)==(end==fields.npos))throw std::invalid_argument("invalid original image crop fields");
        if(end!=fields.npos)fields.remove_prefix(end+1);
    }
    (void)OriginalImageUri({member,crop[0],crop[1],crop[2],crop[3],0,0},crop[4]!=0);
    if(crop[4]<0 || crop[4]>1)throw std::invalid_argument("invalid original image mirror");
    const auto validate=[&](const OriginalImagePixels& p){
        if(std::uint64_t(crop[0])+crop[2]>p.width || std::uint64_t(crop[1])+crop[3]>p.height)
            throw std::invalid_argument("original image crop exceeds atlas");
    };
    OriginalImagePixels decoded;
    const OriginalImagePixels* src=&decoded;
    const auto it=std::find_if(atlases_.begin(),atlases_.end(),[&](const Entry& e){return e.member==member;});
    if(it!=atlases_.end()){
        validate(it->pixels);
        atlases_.splice(atlases_.begin(),atlases_,it);
        src=&atlases_.front().pixels;
    }else{
        // SlotListView inspected the header when the row was built. RmlUi
        // reads the PNG again on first draw, when it can be truncated or
        // replaced. The row owns its layout; a transparent texel is enough.
        const bool preview=member.starts_with("save/");
        const auto unavailable=[&](const char* reason)->OriginalImagePixels{
            if(preview)return {1,1,{0,0,0,0}};
            throw std::runtime_error(member+": "+reason);
        };
        auto bytes=reader_(member);
        if(!bytes || bytes->empty() || bytes->size()>32u*1024*1024)return unavailable("missing original image");
        lodepng::State state;
        if(lodepng_inspect(&decoded.width,&decoded.height,&state,bytes->data(),bytes->size()) ||
           !decoded.width || !decoded.height || decoded.width>4096 || decoded.height>4096)
            return unavailable("invalid original PNG dimensions");
        if(preview && (decoded.width!=unsigned(crop[2]) || decoded.height!=unsigned(crop[3])))
            return unavailable("save thumbnail dimensions changed");
        validate(decoded);
        const auto error=lodepng::decode(decoded.rgba,decoded.width,decoded.height,state,*bytes);
        if(error)return unavailable(lodepng_error_text(error));
        const auto size=decoded.rgba.size();
        // The same slot URI is reused after an overwrite. Unlike packed UI
        // atlases, its pixels must be read again when Rml releases the texture.
        if(size<=budget_ && !preview){
            while(used_>budget_-size || atlases_.size()>=16){
                used_-=atlases_.back().pixels.rgba.size();
                atlases_.pop_back();
            }
            atlases_.push_front({member,std::move(decoded)});
            used_+=size;
            src=&atlases_.front().pixels;
        }
    }
    const auto& atlas=src->rgba;
    const auto width=src->width;
    OriginalImagePixels result{unsigned(crop[2]),unsigned(crop[3]),{}};result.rgba.resize(std::size_t(result.width)*result.height*4);
    for(unsigned y=0;y<result.height;++y)for(unsigned x=0;x<result.width;++x){
        const auto sx=unsigned(crop[0])+(crop[4]?result.width-1-x:x);
        const auto* pixel=atlas.data()+((std::size_t(crop[1])+y)*width+sx)*4;
        auto* output=result.rgba.data()+(std::size_t(y)*result.width+x)*4;
        // Work in premultiplied alpha. Both ends reach zero; the middle 70%
        // keeps the original alpha and RGB exactly, including the source fade.
        float mask=1.f;
        if(dialogue_fade){
            const float edge=std::min(float(x),float(result.width-1-x));
            const float extent=std::max(1.f,float(result.width-1)*0.15f);
            const float t=std::clamp(edge/extent,0.f,1.f);
            mask=t*t*(3.f-2.f*t);
        }
        const auto alpha=unsigned(std::lround(float(pixel[3])*mask));
        for(unsigned c=0;c<3;++c)output[c]=std::uint8_t((unsigned(pixel[c])*alpha+127)/255);
        output[3]=std::uint8_t(alpha);
    }
    return result;
}
}
