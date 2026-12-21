#include "../../ui/rmlui/views/font_effects.h"
#include "../../ui/rmlui/host/mobile_font.h"
#include "../../ui/rmlui/mobile_ui.h"
#include <array>
#include <iostream>
#include <stdexcept>
namespace {void Check(bool v,const char* m){if(!v)throw std::runtime_error(m);}}
int main()try{
    Check(!pal4::rmlui::MobileUiEnabled(),"mobile weight must be opt-in");
    Rml::FontGlyph stroke;
    stroke.bitmap_dimensions={4,2};
    stroke.advance=6;
    stroke.bearing={1,3};
    stroke.bitmap_owned_data.reset(new Rml::byte[8]{255,0,255,128,0,255,0,128});
    stroke.bitmap_data=stroke.bitmap_owned_data.get();
    const auto borrowed=stroke.WeakCopy();
    pal4::rmlui::detail::StrengthenGlyph(borrowed,16);
    Check(stroke.bitmap_data[1]==0 && stroke.bitmap_data[7]==128,"borrowed font mask was changed");
    pal4::rmlui::detail::StrengthenGlyph(stroke,16);
    const auto* inkMask=stroke.bitmap_data;
    Check(inkMask[0]==255 && inkMask[3]>128 && inkMask[3]==inkMask[7],
          "mobile weight must strengthen equal coverage equally, regardless of neighbouring ink");
    Check(!inkMask[1] && !inkMask[4] && !inkMask[6],"mobile weight closed a one-pixel gap");
    Check(stroke.advance==6 && stroke.bearing==Rml::Vector2i{1,3} && stroke.bitmap_dimensions==Rml::Vector2i{4,2},
          "mobile weight changed glyph layout");
    stroke.color_format=Rml::ColorFormat::RGBA8;
    const auto edge=inkMask[3];
    pal4::rmlui::detail::StrengthenGlyph(stroke,16);
    Check(inkMask[3]==edge,"colour glyphs must retain authored pixels");
    Rml::FontGlyph ramp;
    ramp.bitmap_dimensions={256,1};
    ramp.bitmap_owned_data.reset(new Rml::byte[256]);
    ramp.bitmap_data=ramp.bitmap_owned_data.get();
    for(int size:{12,25,36}){
        for(int i=0;i<256;++i)ramp.bitmap_owned_data[i]=static_cast<Rml::byte>(i);
        pal4::rmlui::detail::StrengthenGlyph(ramp,size);
        Check(!ramp.bitmap_data[0] && ramp.bitmap_data[255]==255,"mobile coverage endpoints changed");
        for(int i=1;i<256;++i)
            Check(ramp.bitmap_data[i]>=i && ramp.bitmap_data[i]>=ramp.bitmap_data[i-1],
                  "mobile antialiasing coverage must remain monotone");
    }
    const std::array<Rml::byte,6> mask{255,128,255,0,255,128};
    Rml::FontGlyph glyph;glyph.bitmap_data=mask.data();glyph.bitmap_dimensions={2,3};
    auto effect=pal4::rmlui::detail::MakeVerticalGradientFontEffect({240,60,30,255},{80,10,20,255});
    Check(effect->HasUniqueTexture()&&effect->GetLayer()==Rml::FontEffect::Layer::Front,"gradient must overlay shaped text");
    Rml::Vector2i origin{},size{2,3};Check(effect->GetGlyphMetrics(origin,size,glyph)&&size==Rml::Vector2i{2,3}&&origin==Rml::Vector2i{},"gradient changed glyph placement");
    std::array<Rml::byte,36> pixels;pixels.fill(77);effect->GenerateGlyphTexture(pixels.data(),size,12,glyph);
    Check(pixels[0]==240&&pixels[1]==60&&pixels[2]==30&&pixels[3]==255,"top color lost");
    Check(pixels[24]==80&&pixels[25]==10&&pixels[26]==20&&pixels[27]==255,"bottom color lost");
    Check(pixels[7]==128&&pixels[4]<=128&&pixels[5]<=128&&pixels[6]<=128,"antialias coverage is not premultiplied");
    Check(pixels[16]==0&&pixels[17]==0&&pixels[18]==0&&pixels[19]==0,"transparent glyph pixels contain color");
    for(unsigned row=0;row<3;++row)for(unsigned i=8;i<12;++i)Check(pixels[row*12+i]==77,"effect overwrote adjacent atlas space");
    // A highlight occupies each glyph's upper half; the lower ink remains dark.
    const std::array<Rml::byte,5> opaque{255,255,255,255,255};
    glyph.bitmap_data=opaque.data();glyph.bitmap_dimensions={1,5};
    auto highlighted=pal4::rmlui::detail::MakeVerticalGradientFontEffect({255,200,40,255},{5,0,0,255},{240,60,0,255},.25f,.5f);
    std::array<Rml::byte,20> ink{};highlighted->GenerateGlyphTexture(ink.data(),{1,5},4,glyph);
    Check(ink[0]==255&&ink[1]==200&&ink[4]==240&&ink[5]==60,"upper glyph highlight colours lost");
    for(unsigned row=2;row<5;++row)Check(ink[row*4]==5&&ink[row*4+1]==0&&ink[row*4+3]==255,"highlight leaked into lower ink");
    bool rejected=false;try{(void)pal4::rmlui::detail::MakeVerticalGradientFontEffect({},{},{},.7f,.3f);}catch(const std::invalid_argument&){rejected=true;}
    Check(rejected,"unordered gradient stops accepted");
    std::cout<<"PASS font gradient placement, endpoint colors, premultiplied alpha and atlas stride\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
