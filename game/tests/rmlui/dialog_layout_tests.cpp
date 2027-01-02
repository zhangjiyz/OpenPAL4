#include "ui/game/dialog_layout.h"
#include "ui/game/rich_text_layout.h"
#include "ui/game/source_font_metrics.h"
#include "ui/rmlui/views/original_image.h"
#include "ui/rmlui/views/original_atlas_reader.h"
#include <algorithm>
#include <iostream>
#include <stdexcept>
using namespace pal4::portable;
void Check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
template<class Action> void Reject(Action action){bool rejected=false;try{action();}catch(const std::exception&){rejected=true;}Check(rejected,"invalid input was accepted");}
int main(){try{
    const auto source_metrics=ParseSourceFontMetrics("<SourceFontMetrics Version='1' Size='20' LineSpacing='21.71875'><Glyph Codepoint='49' Advance='11' Right='11'/><Glyph Codepoint='48' Advance='10' Right='12'/></SourceFontMetrics>");
    Check(source_metrics.TextExtent(U"10")==23&&source_metrics.TextExtent(U"00")==22&&source_metrics.TextExtent(U"1?0")==23,"source font right ink extent versus advance/absent glyph");
    Check(source_metrics.CharacterAtPixel(U"10",10)==0&&source_metrics.CharacterAtPixel(U"10",11)==1&&source_metrics.CharacterAtPixel(U"10",21)==2,"source font pixel hit must use advances, not padded ink bounds");
    Check(!source_metrics.has_baseline,"older source metrics must retain baseline fallback");
    const auto baseline_metrics=ParseSourceFontMetrics("<SourceFontMetrics Version='1' Size='12' LineSpacing='14.828125' Baseline='11.1386719'><Glyph Codepoint='49' Advance='6' Right='6'/></SourceFontMetrics>");
    Check(baseline_metrics.has_baseline&&baseline_metrics.baseline==11.1386719f&&baseline_metrics.line_spacing==14.828125f,"converted source baseline and line spacing must round-trip independently");
    Reject([]{(void)ParseSourceFontMetrics("<SourceFontMetrics Version='1' Size='12' LineSpacing='14' Baseline='-1'><Glyph Codepoint='49' Advance='6' Right='6'/></SourceFontMetrics>");});
    Reject([]{(void)ParseSourceFontMetrics("<SourceFontMetrics Version='1' Size='20' LineSpacing='nan'><Glyph Codepoint='49' Advance='11' Right='11'/></SourceFontMetrics>");});
    Reject([]{(void)ParseSourceFontMetrics("<SourceFontMetrics Version='1' Size='20' LineSpacing='20'><Glyph Codepoint='55296' Advance='11' Right='11'/></SourceFontMetrics>");});
    Reject([]{(void)ParseSourceFontMetrics("<SourceFontMetrics Version='1' Size='20' LineSpacing='20'><Glyph Codepoint='49' Advance='11' Right='11'/><Glyph Codepoint='49' Advance='11' Right='11'/></SourceFontMetrics>");});
    DialogFontMetrics font{
        [](std::u32string_view text){return float(text.size()*10);},
        [](std::u32string_view text,float pixel){return std::min(text.size(),std::size_t(std::max(0.f,pixel)/10));},10};
    const auto text=DecodeDialogUtf8("A\xef\xbc\x9a" "BC\nDE");
    Check(EncodeDialogUtf8(text)=="A\xef\xbc\x9a" "BC\nDE","Unicode roundtrip failed");
    const auto parts=LayoutDialogNodes(font,text,{},30,true);
    const auto page=MakeDialogPage(parts,unsigned(text.size()));
    Check(page.nodes.size()>=5,"scenario nodes were lost");
    Check(std::any_of(page.nodes.begin(),page.nodes.end(),[](const auto& node){return node.line_break&&node.begin==2&&node.end==2;}),"fullwidth colon must retain a zero-character break");
    Check(std::any_of(page.nodes.begin(),page.nodes.end(),[](const auto& node){return node.line_break&&node.begin==4&&node.end==5;}),"LF must consume one character");
    const auto pages=PaginateDialogNodes(10,parts,unsigned(text.size()),22);
    Check(pages.size()==2&&pages.front().end==5&&pages.back().end==7,"pagination lost original node boundaries");
    const std::vector<DialogTextNode> nodes{{0,1},{1,3}};
    const auto split=LayoutDialogNodes(font,U"ABC",nodes,20,false);
    Check(split.size()==3&&split[0].end==1&&split[1].begin==1&&split[1].end==2&&split[2].line==1,"XML node boundaries or wrap were merged");
    const auto oversized=LayoutDialogNodes(font,U"AB",{},1,false);
    Check(oversized.size()==1&&oversized[0].end==2,"oversized first glyph must retain the clipped node");
    Reject([&]{(void)LayoutDialogNodes(font,U"ABC",std::vector<DialogTextNode>{{1,3}},20);});
    Reject([&]{(void)PaginateDialogNodes(10,parts,7,9);});
    Reject([]{(void)DecodeDialogUtf8("\xc0\x80");});Reject([]{(void)DecodeDialogUtf8("\xed\xa0\x80");});Reject([]{(void)DecodeDialogUtf8("\xf0\x9f");});
    Check(DecodeDialogUtf8("\xf0\x9f\x98\x80").size()==1,"non-BMP character must occupy one reveal position");
    auto rich_images=[](const std::string& set,const std::string& name){return RichTextImage{set,name,8,30};};
    for(const auto source:{U"A<br/>B",U"A<br />B",U"A<br></br>B"}){
        const auto breaks=LayoutRichText(source,font,font,100,false,rich_images);
        Check(breaks.size()==2&&breaks[0].runs.size()==1&&breaks[0].runs[0].text==U"A"&&breaks[1].runs.size()==1&&breaks[1].runs[0].text==U"B","original br element must create a line break, not visible markup");
    }
    const auto styled_break=LayoutRichText(U"<font name=systemBold><dc1>A<br/><br/>B</dc1></font>",font,font,100,false,rich_images,0xffffffffu);
    Check(styled_break.size()==3&&styled_break[1].runs.empty()&&styled_break[2].runs[0].bold&&styled_break[2].runs[0].color==0xffff0000u,"consecutive br elements must preserve empty lines and surrounding style");
    Reject([&]{(void)LayoutRichText(U"A<br ",font,font,100,false,rich_images);});
    const auto punctuation=LayoutRichText(U"AB\uff0cC",font,font,20,true,rich_images);
    Check(punctuation.size()==3&&punctuation[0].runs[0].text==U"A"&&punctuation[0].width==20,"punctuation backtracking lost the original stable prefix width");
    auto large=font;large.line_spacing=20;
    const auto rich=LayoutRichText(U"A<font name= systemBold>B</font><image set='test' name='icon'/>",font,large,100,false,rich_images);
    Check(rich.size()==1&&rich[0].runs.size()==3&&rich[0].runs[1].bold&&rich[0].runs[2].image&&rich[0].runs[2].height==15&&rich[0].height==20,"bold or inline-image layout changed");
    const auto comparison=LayoutRichText(U"<font name=systemBold><colour red=20 green=84 blue=208 alpha=255>+10</colour></font>",font,large,100,false,rich_images,0xff000000u);
    Check(comparison.size()==1&&comparison[0].runs.size()==1&&comparison[0].runs[0].text==U"+10"&&comparison[0].runs[0].bold&&comparison[0].runs[0].color==0xff1454d0u,"source Trade comparison markup must display bold coloured numbers");
    const RichFontResolver named=[&](std::string_view name)->const DialogFontMetrics&{Check(name=="dialog_simsun","unexpected named source font");return large;};
    const auto hp=LayoutRichText(U"<colour red=255 green=248 blue=192><font name=dialog_simsun>37/100</font></colour>",font,font,100,false,rich_images,0xffffffffu,named);
    Check(hp.size()==1&&hp[0].height==20&&hp[0].runs.size()==1&&hp[0].runs[0].font=="dialog_simsun"&&hp[0].runs[0].text==U"37/100"&&hp[0].runs[0].color==0xfffff8c0u,"original HP markup must select its own font metrics and default opaque alpha");
    const auto nested_font=LayoutRichText(U"A<font name=dialog_simsun>B<font name=systemBold>C</font>D</font>E",font,font,100,false,rich_images,0xffffffffu,named);
    Check(nested_font[0].runs.size()==5&&nested_font[0].runs[1].font=="dialog_simsun"&&nested_font[0].runs[2].bold&&nested_font[0].runs[3].font=="dialog_simsun"&&nested_font[0].runs[4].font.empty()&&!nested_font[0].runs[4].bold,"nested source fonts must restore their parent and root");
    Reject([&]{(void)LayoutRichText(U"<image set='test'",font,font,20,false,rich_images);});
    const auto colored=LayoutRichText(U"A<colour red=255 green=187 blue=0 alpha=255>B<dc1>C</dc1>D</colour>E",font,font,30,false,rich_images,0xffffffffu);
    Check(colored.size()==2 && colored[0].runs[0].color==0xffffffffu && colored[0].runs[1].color==0xffffbb00u &&
        colored[0].runs[2].color==0xffff0000u && colored[1].runs[0].color==0xffffbb00u && colored[1].runs[1].color==0xffffffffu,
        "nested prompt colours must survive wrapping and restore their parent");
    for(const auto bad:{U"<dc1>x",U"</dc1>",U"<dc1>x</dc2>",U"<dc1>x</dc",U"<colour red=999 green=0 blue=0 alpha=255>x</colour>"})
        Reject([&]{(void)LayoutRichText(bad,font,font,20,false,rich_images,0xffffffffu);});
    const std::vector<std::uint8_t> png{137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,3,0,0,0,1,8,6,0,0,0,27,224,20,180,0,0,0,21,73,68,65,84,120,156,99,248,207,192,240,159,225,4,67,3,3,195,127,7,0,31,46,4,134,52,225,175,233,0,0,0,0,73,69,78,68,174,66,96,130};
    unsigned reads{};UiReader reader=[&](std::string_view member)->std::optional<std::vector<std::uint8_t>>{Check(member=="imagesets/test.png","original image source was changed");++reads;return png;};
    const UiImage image{"imagesets/test.png",1,0,2,1,2,1};
    auto normal=pal4::rmlui::ReadOriginalImage(reader,pal4::rmlui::OriginalImageUri(image));
    auto mirrored=pal4::rmlui::ReadOriginalImage(reader,pal4::rmlui::OriginalImageUri(image,true));
    Check(normal.width==2&&normal.height==1&&normal.rgba==std::vector<std::uint8_t>({0,100,0,128,0,0,64,64}),"portrait crop or premultiplication failed");
    Check(mirrored.rgba==std::vector<std::uint8_t>({0,0,64,64,0,100,0,128})&&reads==2,"mirroring or on-demand image reads failed");
    const UiImage panel{"imagesets/test.png",0,0,3,1,3,1};
    const auto panel_normal=pal4::rmlui::ReadOriginalImage(reader,pal4::rmlui::DialogueBackgroundUri(panel));
    const auto panel_mirrored=pal4::rmlui::ReadOriginalImage(reader,pal4::rmlui::DialogueBackgroundUri(panel,true));
    Check(panel_normal.rgba==std::vector<std::uint8_t>({0,0,0,0,0,100,0,128,0,0,0,0}),"dialogue edges or center alpha changed");
    Check(panel_mirrored.rgba==panel_normal.rgba,"dialogue mask must follow both mirror directions");
    // A complete signature + IHDR passes the save list's size check, but
    // deferring the rest of decoding until first draw used to abort the menu.
    std::optional<std::vector<std::uint8_t>> preview=png;
    preview->resize(33);
    pal4::rmlui::OriginalAtlasReader atlas([&](std::string_view){return preview;});
    constexpr auto slot="pal4-ui:save/0.png?0,0,3,1,0";
    const auto placeholder=atlas.Read(slot);
    Check(placeholder.width==1 && placeholder.height==1 &&
          placeholder.rgba==std::vector<std::uint8_t>({0,0,0,0}),"corrupt save preview must be transparent");
    bool mandatoryRejected=false;
    try{(void)atlas.Read(pal4::rmlui::OriginalImageUri(panel));}
    catch(const std::runtime_error& error){
        const std::string_view why=error.what();
        mandatoryRejected=why.find("chunk length too large, chunk broken off at end of file")!=why.npos;
    }
    Check(mandatoryRejected,"required atlas must still report truncated PNG chunks");
    preview.reset();
    Check(atlas.Read(slot).rgba==placeholder.rgba,"missing thumbnail on deferred read");
    preview=png;
    Check(atlas.Read(slot).width==3,"valid replacement must not reuse failed thumbnail");
    Reject([&]{(void)pal4::rmlui::ReadOriginalImage(reader,"pal4-ui:imagesets/test.png?2,0,2,1,0");});
    Reject([&]{(void)pal4::rmlui::ReadOriginalImage(reader,"pal4-ui:../test.png?0,0,1,1,0");});
    Reject([&]{(void)pal4::rmlui::ReadOriginalImage(reader,"pal4-ui:imagesets/test.png?0,0,1,1,0,2");});
    std::cout<<"PASS shared dialogue node wrapping/paging, Unicode indexing, original portrait crop/mirror/alpha and invalid inputs\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
