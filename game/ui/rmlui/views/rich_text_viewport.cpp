#include "original_font_source.h"
#include "ui/rmlui/views/rich_text_viewport.h"
#include "ui/rmlui/views/session.h"
#include "ui/rmlui/views/font_metrics.h"
#include "ui/rmlui/views/original_image.h"
#include "ui/game/rich_text_layout.h"
#include "ui/game/source_font_metrics.h"
#include "mobile_scroll_controls.h"
#include <RmlUi/Core.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <tuple>
#include <limits>
#include <cctype>
namespace pal4::rmlui {
namespace {
using namespace portable;
std::string Colour(std::uint32_t argb){char v[10]{};std::snprintf(v,sizeof(v),"#%08x",(argb<<8)|(argb>>24));return v;}
std::string Box(float x,float y,float w,float h){return "position:absolute;left:"+std::to_string(x)+"dp;top:"+std::to_string(y)+"dp;width:"+std::to_string(w)+"dp;height:"+std::to_string(h)+"dp;";}
}
struct RichTextViewport::Impl {
    Session& session_;DialogAssets& assets_;std::string page_,control_,family_;
    TutorialPresentation p_;std::string metrics_font_;int metrics_size_{};DialogFontMetrics normal_,bold_;TextWindowSnapshot snapshot_;
    std::map<std::string,std::pair<DialogFontMetrics,int>> named_fonts_;int bold_size_{};
    std::map<std::string,std::shared_ptr<const SourceFontMetrics>> source_fonts_;
    DialogFontMetrics Metrics(std::string_view name,int size){
        const std::string key(name);auto family="pal4-"+key;std::transform(family.begin(),family.end(),family.begin(),[](unsigned char c){return char(std::tolower(c));});
        auto metrics=FontMetrics(family,size,*OriginalFontSource(assets_,name));
        if(auto source=session_.SourceMetrics(name,size)){
            if(source->size!=size)throw std::runtime_error("source font metrics size mismatch");
            metrics.extent=[source](auto text){return source->TextExtent(text);};
            metrics.character_at_pixel=[source](auto text,float pixel){return source->CharacterAtPixel(text,pixel);};
            metrics.line_spacing=source->line_spacing;source_fonts_[key]=std::move(source);
        }else source_fonts_.erase(key);
        return metrics;
    }
    const DialogFontMetrics& Named(std::string_view name){
        const std::string key(name);if(!named_fonts_.contains(key)){
            const int size=int(std::lround(ReadTutorialFontSize(assets_,name)));
            auto metrics=Metrics(name,size);
            named_fonts_.emplace(key,std::pair{std::move(metrics),size});
        }return named_fonts_.at(key).first;
    }
    std::vector<RichTextLine> lines_;Rml::Element* body_{};std::map<std::string,Rml::Element*> skin_;
    enum class Part {none,content,up,down,thumb,track};Part hot_{},pressed_{};
    float x_{},y_{},drag_offset_{},text_width_{};bool wrapping_{true};bool down_{},drag_thumb_{},drag_content_{};
    Impl(Session& s,DialogAssets& a,std::string page,std::string control):session_(s),assets_(a),page_(std::move(page)),control_(std::move(control)){}
    struct Bar {float button,thumb,range,top;};
    Bar Geometry() const{
        const float height=snapshot_.viewport_height,button=std::min(23.f,height/3),track=std::max(0.f,height-2*button);
        const auto found=p_.scroll_images.find("olxVertScrollbarxThumbNormalImage");
        const float natural=found!=p_.scroll_images.end()&&found->second.logical_width>0?32*found->second.logical_height/found->second.logical_width:17.333334f;
        const float thumb=detail::ScrollThumbLength(track,natural),range=track-thumb;
        return {button,thumb,range,button+(snapshot_.maximum>0?range*snapshot_.scroll/snapshot_.maximum:0)};
    }
    Part Hit() const{
        const auto& r=p_.text_rect;if(snapshot_.hint||x_<r[0]||x_>=r[2]||y_<r[1]||y_>=r[3])return Part::none;
        if(!p_.vertical_scroll||x_<r[2]-32)return Part::content;
        const auto g=Geometry();const float y=y_-r[1];
        if(y<g.button)return Part::up;
        if(y>=snapshot_.viewport_height-g.button)return Part::down;
        if(detail::ScrollThumbHit(y,g.top,g.thumb))return Part::thumb;
        return Part::track;
    }
    std::string Skin(const std::string& key) const{
        const auto found=p_.scroll_images.find(key);if(found==p_.scroll_images.end())throw std::runtime_error("missing original tutorial scrollbar skin: "+key);
        return OriginalImageUri(found->second);
    }
    void UpdateBar(){
        if(snapshot_.hint||skin_.empty())return;
        const auto g=Geometry();const float height=snapshot_.viewport_height;
        auto state=[&](Part part,const std::string& name){
            const bool pushed=pressed_==part,highlight=hot_==part||pushed;
            const auto suffix=pushed&&part!=Part::thumb?"PushedImage":highlight?"HighlightImage":"NormalImage";
            return Skin("olxVertScrollbarx"+name+suffix);
        };
        skin_.at("up")->SetAttribute("src",state(Part::up,"UpButton"));skin_.at("down")->SetAttribute("src",state(Part::down,"DownButton"));
        const bool highlight=hot_==Part::thumb||pressed_==Part::thumb;
        const std::string prefix="olxVertScrollbarxThumb"+std::string(highlight?"Highlight":"Normal");
        const auto& top=p_.scroll_images.at(prefix+"TopImage");const auto& bottom=p_.scroll_images.at(prefix+"BottomImage");
        const float cap=std::min({top.logical_height,bottom.logical_height,g.thumb*.5f});
        const float left=snapshot_.viewport_width-32;
        const std::array<std::pair<const char*,std::array<float,2>>,3> pieces{{{"top",{g.top,cap}},{"middle",{g.top+cap,std::max(0.f,g.thumb-2*cap)}},{"bottom",{g.top+g.thumb-cap,cap}}}};
        const char* suffixes[]{"TopImage","MiddleImage","BottomImage"};unsigned index{};
        for(const auto& [name,rect]:pieces){auto* image=skin_.at(name);image->SetAttribute("src",Skin(prefix+suffixes[index++]));image->SetAttribute("style",Box(left,rect[0],32,rect[1])+"pointer-events:none;");}
        skin_.at("body")->SetAttribute("style",Box(left,std::floor(g.button*.5f+.5f),32,height)+"pointer-events:none;");
    }
    void Build(std::string_view source){
        auto& edit=session_.Element(page_,control_);edit.SetInnerRML("");edit.SetProperty("overflow","hidden");edit.SetProperty("pointer-events","auto");
        const float width=p_.text_rect[2]-p_.text_rect[0],height=p_.text_rect[3]-p_.text_rect[1];
        snapshot_.viewport_width=width;snapshot_.viewport_height=height;
        auto resolve=[&](const std::string& set,const std::string& name){auto image=ResolveTutorialImage(assets_,set,name);return RichTextImage{set,name,image.logical_width,image.logical_height};};
        const float text_width=std::max(1.f,width-(p_.vertical_scroll?37.f:5.f));
        // Authored RML owns replacement artwork and literal words. The source
        // rich image still supplies its original layout dimensions; unknown
        // illustrations retain the ordinary image path.
        std::map<std::pair<std::string,std::string>,Rml::String> inline_art;
        Rml::ElementList definitions;
        session_.Document(page_).QuerySelectorAll(definitions,"#rich-image-definitions > [data-rich-image-set]");
        for(auto* definition:definitions){
            const auto key=std::pair{definition->GetAttribute<Rml::String>("data-rich-image-set",""),
                definition->GetAttribute<Rml::String>("data-rich-image-name","")};
            if(key.first.empty()||key.second.empty()||!inline_art.emplace(key,definition->GetInnerRML()).second)
                throw std::runtime_error("invalid or duplicate authored rich image replacement");
        }
        lines_=LayoutRichText(DecodeDialogUtf8(source),normal_,bold_,wrapping_?text_width:std::numeric_limits<float>::max(),p_.format_for_sc,resolve,p_.color,[this](std::string_view name)->const DialogFontMetrics&{return Named(name);});
        float y=p_.line_space;snapshot_.content_height=0;text_width_=0;std::string markup;
        for(const auto& line:lines_){float x=0;std::string plain;
            for(const auto& run:line.runs){
                if(run.image){const auto image=ResolveTutorialImage(assets_,run.image->set,run.image->name);const float w=run.width*line.height/run.height;
                    if(const auto replacement=inline_art.find({run.image->set,run.image->name});replacement!=inline_art.end()){
                        const float sx=w/image.logical_width,sy=line.height/image.logical_height;
                        markup+="<div class=\"rich-inline-instance\" data-source-sprite=\""+EscapeText("set:"+run.image->set+" image:"+run.image->name)+
                            "\" style=\""+Box(x,y,image.logical_width,image.logical_height)+"pointer-events:none;transform-origin:0dp 0dp;transform:scale("+
                            std::to_string(sx)+","+std::to_string(sy)+");\">"+replacement->second+"</div>";
                    }else markup+="<img src=\""+OriginalImageUri(image)+"\" style=\""+Box(x,y,w,line.height)+"pointer-events:none;\"/>";
                    x+=w;plain+="\xef\xbf\xbc";
                }else{
                    const auto& metrics=run.font.empty()?(run.bold?bold_:normal_):Named(run.font);const auto text=EncodeDialogUtf8(run.text);plain+=text;
                    auto family=run.font.empty()?(run.bold?std::string("pal4-systembold"):family_):"pal4-"+run.font;std::transform(family.begin(),family.end(),family.begin(),[](unsigned char c){return char(std::tolower(c));});
                    const auto size=run.font.empty()?(run.bold?bold_size_:int(std::lround(p_.font_size))):named_fonts_.at(run.font).second;
                    const auto span=[&](float left,std::string_view value){return "<span style=\"position:absolute;display:block;white-space:pre;left:"+std::to_string(left)+"dp;top:"+std::to_string(y+line.height-metrics.line_spacing-1)+"dp;line-height:"+std::to_string(metrics.line_spacing)+"dp;font-size:"+std::to_string(size)+"dp;font-family:"+family+";color:"+Colour(run.color.value_or(p_.color))+";\">"+EscapeText(value)+"</span>";};
                    const auto source_name=run.font.empty()?(run.bold?std::string("systemBold"):metrics_font_):run.font;
                    if(const auto source=source_fonts_.find(source_name);source!=source_fonts_.end()){
                        float advance{};for(const auto code:run.text){
                            if(source->second->glyphs.contains(code))markup+=span(x+advance,EncodeDialogUtf8(std::u32string(1,code)));
                            advance+=source->second->Advance(code);
                        }
                    }else markup+=span(x,text);
                    x+=run.width;
                }
            }
            text_width_=std::max(text_width_,x);snapshot_.lines.push_back(std::move(plain));snapshot_.content_height+=line.height+p_.line_space;y+=line.height+p_.line_space;
        }
        snapshot_.maximum=std::max(0.f,snapshot_.content_height-height);
        // Absolute glyph runs do not contribute to RmlUi's scroll overflow.
        // Force the viewport clip even when its flow content reports no overflow.
        auto clip=session_.Document(page_).CreateElement("div");clip->SetAttribute("style",Box(0,0,text_width,height)+"overflow:hidden;clip:always;pointer-events:none;");
        auto body=session_.Document(page_).CreateElement("div");body->SetAttribute("style",Box(0,0,text_width,std::max(height,snapshot_.content_height))+"font-kerning:none;");body->SetInnerRML(markup);
        body_=clip->AppendChild(std::move(body));edit.AppendChild(std::move(clip));
        if(!p_.vertical_scroll)return;
        const float button=Geometry().button;
        for(const auto& [name,key,top,h]:std::vector<std::tuple<std::string,std::string,float,float>>{
            {"body","olxVertScrollbarBodyImage",0.f,height},{"up","olxVertScrollbarxUpButtonNormalImage",0.f,button},{"down","olxVertScrollbarxDownButtonNormalImage",height-button,button},
            {"top","olxVertScrollbarxThumbNormalTopImage",button,1.f},{"middle","olxVertScrollbarxThumbNormalMiddleImage",button,1.f},{"bottom","olxVertScrollbarxThumbNormalBottomImage",button,1.f}}){
            auto image=session_.Document(page_).CreateElement("img");image->SetAttribute("src",Skin(key));image->SetAttribute("style",Box(width-32,top,32,h)+"pointer-events:none;");skin_[name]=edit.AppendChild(std::move(image));
        }
        UpdateBar();
    }
    void Scroll(float pixels){
        if(!std::isfinite(pixels))throw std::invalid_argument("invalid text window scroll");
        if(!snapshot_.visible||snapshot_.hint)return;
        snapshot_.scroll=std::clamp(snapshot_.scroll+pixels,0.f,snapshot_.maximum);if(body_)body_->SetProperty("top",std::to_string(-snapshot_.scroll)+"dp");UpdateBar();
    }
    void PointerMove(float x,float y){
        if(!snapshot_.visible)return;
        if(!std::isfinite(x)||!std::isfinite(y))throw std::invalid_argument("invalid text window pointer");
        x_=x;y_=y;hot_=Hit();
        if(drag_thumb_){const auto g=Geometry();const float next=g.range>0?(y_-p_.text_rect[1]-drag_offset_-g.button)/g.range*snapshot_.maximum:0;Scroll(next-snapshot_.scroll);}
        else if(drag_content_){Scroll(drag_offset_-y_);drag_offset_=y_;}
        UpdateBar();
    }
    void PointerDown(){
        if(!snapshot_.visible||down_)return;
        down_=true;pressed_=Hit();
        const auto g=Geometry();if(pressed_==Part::up)Scroll(-std::max(1.f,snapshot_.viewport_height/10));else if(pressed_==Part::down)Scroll(std::max(1.f,snapshot_.viewport_height/10));
        else if(pressed_==Part::track)Scroll(y_-p_.text_rect[1]<g.top?-snapshot_.viewport_height:snapshot_.viewport_height);
        else if(pressed_==Part::thumb){drag_thumb_=true;drag_offset_=y_-p_.text_rect[1]-g.top;}
        else if(pressed_==Part::content){drag_content_=true;drag_offset_=y_;}
        UpdateBar();
    }
    void PointerUp(){down_=drag_thumb_=drag_content_=false;pressed_=Part::none;UpdateBar();}
    void PointerCancel(){PointerUp();}
    void Prepare(const TutorialPresentation& p,std::string_view source,bool wrapping){
        wrapping_=wrapping;
        p_=p;snapshot_={};snapshot_.visible=true;skin_.clear();body_=nullptr;lines_.clear();hot_=pressed_=Part::none;down_=drag_thumb_=drag_content_=false;
        const auto font=session_.Element(page_,control_).GetAttribute<Rml::String>("data-font","system");family_="pal4-"+font;
        const int size=int(std::lround(p_.font_size));
        if(font!=metrics_font_||size!=metrics_size_){
            auto normal=Metrics(font,size);
            bold_size_=int(std::lround(ReadTutorialFontSize(assets_,"systemBold")));
            auto bold=Metrics("systemBold",bold_size_);
            normal_=std::move(normal);bold_=std::move(bold);metrics_font_=font;metrics_size_=size;
        }
        Build(source);
    }
};
RichTextViewport::RichTextViewport(Session& s,portable::DialogAssets& a,std::string page,std::string control):impl_(std::make_unique<Impl>(s,a,std::move(page),std::move(control))){}
RichTextViewport::~RichTextViewport()=default;
void RichTextViewport::Prepare(const portable::TutorialPresentation& p,std::string_view source,bool wrapping){impl_->Prepare(p,source,wrapping);}
std::array<float,2> RichTextViewport::TextExtent()const{return {impl_->text_width_,impl_->snapshot_.content_height};}
void RichTextViewport::Scroll(float v){impl_->Scroll(v);}
void RichTextViewport::PointerMove(float x,float y){impl_->PointerMove(x,y);}
void RichTextViewport::PointerDown(){impl_->PointerDown();}
void RichTextViewport::PointerUp(){impl_->PointerUp();}
void RichTextViewport::PointerCancel(){impl_->PointerCancel();}
portable::TextWindowSnapshot RichTextViewport::Snapshot() const{return impl_->snapshot_;}
}
