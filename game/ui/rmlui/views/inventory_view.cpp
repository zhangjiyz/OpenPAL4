#include "original_font_source.h"
#include "ui/rmlui/views/viewport.h"
#include "ui/rmlui/views/property_view.h"
#include "ui/rmlui/views/inventory_view.h"
#include "ui/rmlui/views/bitmap_text.h"
#include "ui/game/tutorial_assets.h"
#include "ui/game/ui_sequence.h"
#include "ui/rmlui/views/session.h"
#include "button_feedback.h"
#include "layout_ownership.h"
#include "ui/rmlui/views/font_metrics.h"
#include "ui/rmlui/views/rich_text_viewport.h"
#include "ui/rmlui/views/original_image.h"
#include "mobile_scroll_controls.h"
#include <RmlUi/Core.h>
#include <tinyxml.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>
#include <exception>

namespace pal4::rmlui {
namespace {
struct PageProfile {
    const char* page; const char* layout; const char* list;
    std::array<const char*,6> categories;
    const char* description; const char* effect;
    std::array<float,2> columns;
};
constexpr PageProfile PropertyProfile{"property","PropertyWindow","PropertyList",
    {"PropCure","Attack","Auxiliary","PropMaterial","PropScenario","NewProp"},
    "PropertyDescription","PropertyProp",{.5f,.40000001f}};
constexpr PageProfile EquipmentProfile{"equipment","EquipmentWindow","List",
    {"BtnEquipmentClass0","BtnEquipmentClass1","BtnEquipmentClass2","BtnEquipmentClass3","BtnEquipmentClass4","BtnEquipmentClass5"},
    "StaticDescription","StaticProperty",{.60000002f,.34999999f}};
std::string Box(float x,float y,float w,float h) {
    return "position:absolute;left:"+std::to_string(x)+"dp;top:"+std::to_string(y)+"dp;width:"+std::to_string(w)+"dp;height:"+std::to_string(h)+"dp;";
}
template<class View> class InventoryPage final:public View,public std::enable_shared_from_this<InventoryPage<View>> {
    const PageProfile& profile_;
    Rml::Context& context_;
    std::string root_;
    Session session_;
    portable::UiReader reader_;portable::DialogAssets assets_;
    struct PreciseButton {std::array<portable::UiImage,4> images;std::array<std::optional<OriginalImagePixels>,4> masks;};
    std::map<std::string,PreciseButton> precise_;
    std::map<std::string,OriginalImagePixels> sequence_masks_;
    std::string precise_hover_,precise_down_;
    std::function<void()> activated_;
    std::function<void(SoundEvent)> feedback_;
    void Feedback(SoundEvent event){const auto callback=feedback_;if(callback)callback(event);}
    std::function<void(const portable::InventoryPointerEvent&)> input_,release_input_;
    unsigned release_revision_{};std::optional<unsigned> pending_release_revision_;
    void Release(const std::string& name){if(name.empty()||!release_input_||!IsEnabled(name)||!IsVisible(name,true))return;const auto callback=release_input_;const auto category=Category(name);callback({category>=0?portable::InventoryPointerEvent::Kind::category:portable::InventoryPointerEvent::Kind::control_activate,category,x_,y_,name});}
    portable::InventoryPageSnapshot state_;
    std::map<std::string,portable::InventoryControl> controls_;
    std::map<std::string,portable::UiImage> skin_;
    std::map<std::string,portable::TutorialPresentation> panels_;
    std::optional<portable::BitmapFont> level_;
    std::optional<portable::UiImage> equipped_;
    std::map<std::string,std::unique_ptr<RichTextViewport>> text_;
    std::string pressed_control_;
    float width_{},height_{},line_spacing_{},baseline_{},extent_{};
    float x_{},y_{},drag_offset_{};
    int hot_bar_{},pressed_bar_{},pressed_row_{-1},pressed_category_{-1};
    bool down_{},drag_{},bar_down_{},dirty_{true};
    std::uint64_t revision_{},pressed_revision_{};
    static float Pixels(Rml::Element& e,const char* key) {
        const auto* p=e.GetLocalProperty(key);
        if(!p||p->unit!=Rml::Unit::DP)throw std::runtime_error("Inventory geometry requires source design pixels");
        return p->Get<float>();
    }
    void Emit(portable::InventoryPointerEvent::Kind kind,int index,std::string control={}) {
        const bool button=state_.document_open&&
            (kind==portable::InventoryPointerEvent::Kind::category||kind==portable::InventoryPointerEvent::Kind::control_activate)&&
            detail::SourceFeedbackButton(session_,profile_.page,kind==portable::InventoryPointerEvent::Kind::category?profile_.categories.at(index):control);
        if(input_){const auto callback=input_;callback({kind,index,x_,y_,std::move(control)});}
        if(button)Feedback(SoundEvent::Clicked);
        else if(kind==portable::InventoryPointerEvent::Kind::activate&&state_.selected>=0)Feedback(SoundEvent::SelectionChanged);
    }
    void ReadSkin() {
        const auto bytes=assets_.Read("layouts/"+std::string(profile_.layout)+".xml");
        TiXmlDocument xml;xml.Parse(std::string(bytes.begin(),bytes.end()).c_str());
        if(xml.Error()||!xml.RootElement())throw std::runtime_error("invalid inventory XML");
        const TiXmlElement* list{};
        std::function<void(const TiXmlElement*)> visit=[&](const TiXmlElement* e){
            for(;e;e=e->NextSiblingElement("Window")) {
                if(const auto* name=e->Attribute("Name");name&&std::string_view(name)==profile_.list)list=e;
                visit(e->FirstChildElement("Window"));
            }
        };
        visit(xml.RootElement()->FirstChildElement("Window"));
        if(!list)throw std::runtime_error("Inventory source list missing");
        for(const auto* p=list->FirstChildElement("Property");p;p=p->NextSiblingElement("Property")) {
            const auto* name=p->Attribute("Name");const auto* value=p->Attribute("Value");
            if(!name||!value)throw std::runtime_error("invalid inventory source property");
            if(std::string_view(name)=="ItemHeightExtent"){extent_=std::stof(value);continue;}
            const std::string image=value;const auto split=image.find(" image:");
            if(image.starts_with("set:")&&split!=image.npos)
                skin_[name]=portable::ResolveTutorialImage(assets_,image.substr(4,split-4),image.substr(split+7));
        }
        std::function<void(const TiXmlElement*)> read_panels=[&](const TiXmlElement* e){
            for(;e;e=e->NextSiblingElement("Window")) {
                const auto* type=e->Attribute("Type");const auto* name=e->Attribute("Name");
                if(name){std::map<std::string,std::string> properties;
                    for(const auto* p=e->FirstChildElement("Property");p;p=p->NextSiblingElement("Property"))if(p->Attribute("Name")&&p->Attribute("Value"))properties[p->Attribute("Name")]=p->Attribute("Value");
                    if(properties["PreciseHitTest"]=="True"){
                        const char* keys[]{"olNormalImage","olHighlightImage","olPushedImage","olDisabledImage"};auto& button=precise_[name];unsigned i{};
                        for(auto key:keys){const auto& image=properties.at(key);const auto split=image.find(" image:");if(!image.starts_with("set:")||split==image.npos)throw std::runtime_error("invalid precise source image");button.images[i++]=portable::ResolveTutorialImage(assets_,image.substr(4,split-4),image.substr(split+7));}
                    }
                }
                if(type&&name&&std::string_view(type).ends_with("FormatEditbox"))
                    panels_[name]=portable::PrepareTextPanelPresentation(assets_,"layouts/"+std::string(profile_.layout)+".xml",name);
                read_panels(e->FirstChildElement("Window"));
            }
        };
        read_panels(xml.RootElement()->FirstChildElement("Window"));
        if(std::string_view(profile_.page)=="equipment") {
            level_=portable::ReadBitmapFont(assets_,"fonts/level_font.font");
            equipped_=portable::ResolveTutorialImage(assets_,"gy0","equiped");
            auto& level=controls_["StaticLevel"];level.font="Level_font";level.horizontal=level.vertical=2;
        }
    }
    Rml::Element& E(std::string_view name){return session_.Element(profile_.page,name);}
    void Apply(const std::string& name,const portable::InventoryControl& c) {
        if(c.variant)session_.SetVariant(profile_.page,name,*c.variant);
        if(c.font&&*c.font!="Level_font"){
            const auto font=*c.font=="systemBold"?"systembold":"system";
            E(name).SetAttribute("data-font",font);E(name).SetProperty("font-family",std::string("pal4-")+font);
        }
        if(c.visible)session_.SetVisible(profile_.page,name,*c.visible);
        if(c.enabled)session_.SetEnabled(profile_.page,name,*c.enabled);
        if(c.selected){if(std::string_view(profile_.page)=="equipment")E(name).SetClass("chosen",*c.selected);else E(name).SetPseudoClass("focus",*c.selected);}
        if(c.highlighted)E(name).SetPseudoClass("focus",*c.highlighted);
        if(c.image&&!detail::LayoutOwns(E(name),"image")){if(c.image->empty()){if(auto* image=E(name).QuerySelector(".normal"))image->SetProperty("display","none");}
            else{session_.SetImage(profile_.page,name,*c.image);E(name).QuerySelector(".normal")->SetProperty("display","block");}}
        if(c.colour){const auto& v=*c.colour;const auto colour="rgba("+std::to_string(int(std::lround(v[0]*255)))+","+std::to_string(int(std::lround(v[1]*255)))+","+std::to_string(int(std::lround(v[2]*255)))+","+std::to_string(int(std::lround(v[3]*255)))+")";
            Rml::ElementList images;E(name).QuerySelectorAll(images,"img");
            for(auto* image:images)image->SetProperty("image-color",colour);}

    }
    bool TextInput(const std::string& name){return IsEnabled(name)&&IsVisible(name,true);}
    void Text(const std::string& name) {
        const auto it=controls_.find(name);
        if(it==controls_.end()||!it->second.text)return;
        const auto rich=text_.find(name);
        if(rich!=text_.end()){rich->second->Prepare(panels_.at(name),*it->second.text);return;}
        const auto& value=it->second;
        if(std::string_view(profile_.page)=="equipment" && name.starts_with("StaticAttr")) {
            // EquipmentItemDetails::FormatStat uses blue gains and red losses.
            // Keep ordinary text escaped, including a negative base value.
            auto* content=E(name).QuerySelector(".content");
            if(!content)throw std::runtime_error("equipment attribute presentation missing");
            const std::string_view text=*value.text;
            const auto split=text.find_first_of("+-",1);
            auto markup=EscapeText(text.substr(0,split));
            if(split!=text.npos){
                const auto colour=text[split]=='+'?"#1454d0":"#cc3000";
                markup+="<span style=\"color:"+std::string(colour)+";\">"+EscapeText(text.substr(split))+"</span>";
            }
            content->SetProperty("white-space","pre");
            content->SetInnerRML(markup);
        }else if(value.font&&*value.font=="Level_font") {
            if(!level_)level_=portable::ReadBitmapFont(assets_,"fonts/level_font.font");
            auto& e=E(name);auto* content=e.QuerySelector(".content");
            if(!content)throw std::runtime_error("inventory bitmap content missing");
            content->SetProperty("display","block");content->SetProperty("overflow","hidden");
            content->SetInnerRML(BitmapTextMarkup(*level_,portable::DecodeDialogUtf8(*value.text),Pixels(e,"width"),Pixels(e,"height"),value.horizontal,value.vertical));
        }else {
            session_.SetText(profile_.page,name,*value.text);
            if(std::string_view(profile_.page)=="equipment" &&
               name.size()==15 && name.starts_with("ImageRoleEquip") && name.back()>='1' && name.back()<='6') {
                // Original OLButton::drawNormal (OIRAMLOOK 1001736F) uses
                // Font::drawText(Centred), with the inherited TextXOffset=0.
                // The generic converted content starts at the left edge,
                // which otherwise draws the item name over the slot icon.
                auto* content=E(name).QuerySelector(".content");
                if(!content)throw std::runtime_error("equipment slot text presentation missing");
                content->SetProperty("text-align","center");
                content->SetProperty("white-space","pre");
            }
        }
    }
    void Open() {
        if(state_.document_open)return;
        const auto size=context_.GetDimensions();session_.Resize(size.x,size.y);
        session_.Open(profile_.page,root_+"/layouts/"+profile_.layout+".rml");session_.Document(profile_.page).SetProperty("pointer-events","none");
        state_.document_open=true;session_.SetPageVisible(profile_.page,false);
        Rml::Element& list=E(profile_.list);list.SetClass("list",false);list.SetProperty("overflow","visible");list.SetProperty("pointer-events","auto");
        width_=Pixels(list,"width");height_=Pixels(list,"height");
        // Actual OIRAMLOOK DLL Property/Equipment oracles: unlike Save
        // list, its area starts at 28 and extends two pixels below the control.
        state_.area={28,height_+2,2,width_-32};state_.page_size=state_.area[1]-state_.area[0];
        state_.columns={std::floor(width_*profile_.columns[0]+.5f),std::floor(width_*profile_.columns[1]+.5f)};
        const auto font=list.GetAttribute<Rml::String>("data-font","system");
        const auto font_bytes=OriginalFontSource(assets_,font);
        const auto metrics=FontMetrics("pal4-"+font,int(std::lround(panels_.at(profile_.description).font_size)),*font_bytes);
        baseline_=OriginalFontBaseline(*font_bytes,int(std::lround(panels_.at(profile_.description).font_size)));
        line_spacing_=metrics.line_spacing;
        // Original default item: rounded font height + 4 padding + XML extent.
        state_.row_height=std::ceil(line_spacing_)+4+extent_;
        state_.maximum=std::max(0.f,float(state_.rows.size())*state_.row_height-state_.page_size);
        state_.scroll=std::clamp(state_.scroll,0.f,state_.maximum);
        for(const auto& [name,p]:panels_){auto& text=text_[name];text=std::make_unique<RichTextViewport>(session_,assets_,profile_.page,name);text->Prepare(p,"");}
        for(const auto& [name,c]:controls_)Apply(name,c);
        for(const auto& [name,c]:controls_)Text(name);
        dirty_=true;
    }
    std::string Img(const portable::UiImage& image,float x,float y,float w,float h) {
        return "<img src=\""+OriginalImageUri(image)+"\" style=\""+Box(x,y,w,h)+"pointer-events:none;\"/>";
    }
    const portable::UiImage& Skin(const std::string& key)const{return skin_.at(key);}
    struct Bar {float up,down,track,thumb,top;};
    Bar Geometry()const {
        const auto up=Skin("olxVertScrollbarxUpButtonNormalImage").logical_height;
        const auto down=Skin("olxVertScrollbarxDownButtonNormalImage").logical_height;
        const auto& thumb=Skin("olxVertScrollbarxThumbNormalImage");
        const float track=height_-2-up-down,length=detail::ScrollThumbLength(track,32*thumb.logical_height/thumb.logical_width);
        return {up,down,track,length,up+(state_.maximum>0?(track-length)*state_.scroll/state_.maximum:0)};
    }
    void Build() {
        if(!state_.document_open||!dirty_)return;
        const auto& a=state_.area;const float w=a[3]-a[2];
        std::string header,body;
        auto& list=E(profile_.list);
        Rml::ElementList labels;list.QuerySelectorAll(labels,".inventory-column-label");
        auto* dynamic=list.QuerySelector(".inventory-list-content");
        if(labels.size()!=2||!dynamic)throw std::runtime_error("inventory requires authored header and dynamic content layers");
        float left=0;
        for(unsigned column=0;column<2;++column) {
            const auto cw=state_.columns[column];
            header+=Img(Skin("olxListHeaderxSegmentBackdropNormalImage"),left,0,cw,22);
            const auto& split=Skin("olxListHeaderxSegmentSplitterNormalImage");
            header+=Img(split,left+cw-split.logical_width,0,split.logical_width,22);
            labels[column]->SetProperty("left",std::to_string(2+left)+"dp");
            labels[column]->SetProperty("width",std::to_string(cw)+"dp");
            left+=cw;
        }
        const auto& rowline=Skin("olRowSegImage");const auto& separator=Skin("olColumnSegImage");
        float cx=0;
        for(unsigned c=0;c<2;++c){cx+=state_.columns[c];body+=Img(separator,cx-separator.logical_width*.5f-1,0,separator.logical_width,state_.page_size-4);}
        for(unsigned row=0;row<state_.rows.size();++row) {
            const float top=row*state_.row_height-state_.scroll;
            if(top+state_.row_height<0||top>state_.page_size)continue;
            // The property and equipment browsers move a single focus frame.
            // MultiListSelectionBrush is a white mask, not a second highlight.
            const auto focus=state_.hover>=0?state_.hover:state_.selected;
            if(int(row)==focus)body+=Img(Skin("olHoverRowImage"),0,top+2,w,state_.row_height);
            float x=0;
            for(unsigned c=0;c<2;++c) {
                const auto cw=state_.columns[c];std::string cell;


                cell+="<span style=\""+Box(7,2+extent_-(line_spacing_-baseline_)*.5f,std::max(0.f,cw-14),line_spacing_)+"display:block;white-space:pre;color:"+(state_.rows[row].disabled?std::string("#808080"):std::string("#000000"))+";font-size:13dp;font-kerning:none;line-height:"+std::to_string(line_spacing_)+"dp;pointer-events:none;\">"+EscapeText(c?state_.rows[row].right_text:state_.rows[row].name)+"</span>";
                if(c==0&&state_.rows[row].equipped&&equipped_) {
                    const float top_offset=state_.row_height>equipped_->logical_height?(state_.row_height-equipped_->logical_height)*.5f-2:0;
                    cell+=Img(*equipped_,104,top_offset,equipped_->logical_width,equipped_->logical_height);
                }
                body+="<div style=\""+Box(x,top,cw,state_.row_height+1)+"overflow:hidden;clip:always;pointer-events:none;\">"+cell+"</div>";x+=cw;
            }
        }
        for(unsigned row=0;row<=state_.rows.size();++row){const float y=row*state_.row_height-state_.scroll-rowline.logical_height;if(y>=0&&y<=state_.page_size)body+=Img(rowline,0,y,w,rowline.logical_height);}
        if(state_.scroll>0)body+=Img(rowline,0,0,w,rowline.logical_height);
        std::string markup="<div style=\""+Box(2,2,width_-36,22)+"overflow:hidden;clip:always;pointer-events:none;\">"+header+"</div>";
        markup+="<div style=\""+Box(a[2],a[0],w,state_.page_size-4)+"overflow:hidden;clip:always;pointer-events:auto;\">"+body+"</div>";
        const auto bar=Geometry();const auto bx=width_-32;
        markup+=Img(Skin("olxVertScrollbarBodyImage"),bx,std::floor(bar.up*.5f+.5f),32,height_-2);
        auto button=[&](const char* stem,int part){return Skin(std::string("olxVertScrollbarx")+stem+(bar_down_&&pressed_bar_==part?"PushedImage":hot_bar_==part?"HighlightImage":"NormalImage"));};
        markup+=Img(button("UpButton",1),bx,0,32,bar.up);
        markup+=Img(button("DownButton",2),bx,height_-2-bar.down,32,bar.down);
        const std::string prefix=std::string("olxVertScrollbarxThumb")+(hot_bar_==3||pressed_bar_==3?"Highlight":"Normal");
        const auto& top=Skin(prefix+"TopImage");const auto& bottom=Skin(prefix+"BottomImage");
        const float cap=std::min({top.logical_height,bottom.logical_height,bar.thumb*.5f});
        markup+=Img(top,bx,bar.top,32,cap);markup+=Img(Skin(prefix+"MiddleImage"),bx,bar.top+cap,32,bar.thumb-2*cap);markup+=Img(bottom,bx,bar.top+bar.thumb-cap,32,cap);
        dynamic->SetInnerRML(markup);dirty_=false;
    }
    void PrepareHit(){
        for(auto& [name,button]:precise_){
            auto& e=E(name);const bool enabled=!e.IsPseudoClassSet("disabled"),hover=name==precise_hover_||controls_[name].highlighted.value_or(false),pushed=name==precise_down_;
            const unsigned state=!enabled?3:hover?(pushed?2:1):0;
            auto& mask=button.masks[state];if(!mask)mask=ReadOriginalImage(reader_,OriginalImageUri(button.images[state]));
            const OriginalImagePixels* pixels=&*mask;
            if(state==1)if(const auto frame=session_.HoverSequenceFrame(profile_.page,name)){
                const auto key="set:"+frame->imageset+" image:"+frame->image;
                auto found=sequence_masks_.find(key);
                if(found==sequence_masks_.end())found=sequence_masks_.emplace(key,ReadOriginalImage(reader_,OriginalImageUri(portable::ResolveTutorialImage(assets_,frame->imageset,frame->image)))).first;
                pixels=&found->second;
            }
            const auto r=Rectangle(name);const float x=(x_-r[0])/r[2],y=(y_-r[1])/r[3];
            const bool hit=OriginalImageAlphaHit(*pixels,x,y);
            e.SetProperty("pointer-events",hit?"auto":"none");
        }
    }
    void PreciseVisuals(){for(const auto& [name,button]:precise_){E(name).SetPseudoClass("hover",name==precise_hover_);E(name).SetPseudoClass("active",name==precise_hover_&&name==precise_down_);}}
    std::string Hit() {
        if(!precise_.empty())PrepareHit();
        context_.Update();const auto size=context_.GetDimensions();const auto pixel=UiViewport(size.x,size.y).ToPixels(x_,y_);
        auto* e=context_.GetElementAtPoint({pixel[0],pixel[1]});
        for(;e;e=e->GetParentNode()) {
            if(e->GetOwnerDocument()!=&session_.Document(profile_.page))return {};
            if(e->IsPseudoClassSet("disabled"))return {};auto name=e->template GetAttribute<Rml::String>("data-name","");if(!name.empty())return name;
        }return {};
    }
    int Category(const std::string& name)const {for(unsigned i=0;i<6;++i)if(name==profile_.categories[i])return int(i);return -1;}
    int RowAt(float x,float y)const {
        const auto& a=state_.area;
        if(x<a[2]||x>=a[3]||y<a[0]||y>=a[1]||state_.row_height<=0)return -1;
        const int row=int((y-a[0]+state_.scroll)/state_.row_height);return row<int(state_.rows.size())?row:-1;
    }
public:
    InventoryPage(const PageProfile& profile,Rml::Context& c,std::string root,portable::UiReader reader,std::function<void()> activated,std::function<void(SoundEvent)> feedback)
        :profile_(profile),context_(c),root_(std::move(root)),session_(c,root_),reader_(reader),assets_(std::move(reader)),activated_(std::move(activated)),feedback_(std::move(feedback)){ReadSkin();}
    ~InventoryPage()override {try{input_={};SetPresented(false);}catch(...) {}}
    void BindInput(std::function<void(const portable::InventoryPointerEvent&)> f)override{PointerCancel();++release_revision_;input_=std::move(f);}
    void BindPointerRelease(std::function<void(const portable::InventoryPointerEvent&)> f)override{PointerCancel();++release_revision_;release_input_=std::move(f);}
    void SetPresented(bool value)override {
        const auto keep=this->weak_from_this().lock();
        PointerCancel();if(value){if(activated_)activated_();Open();state_.presented=true;session_.SetPageVisible(profile_.page,true);session_.Document(profile_.page).PullToFront();Build();}
        else {state_.presented=false;text_.clear();for(auto& [name,button]:precise_)for(auto& mask:button.masks)mask.reset();if(state_.document_open){session_.Close(profile_.page);context_.Update();state_.document_open=false;}}
    }
    bool Presented()const noexcept override{return state_.presented;}
    void SetRows(std::span<const portable::InventoryRow> rows)override {
        PointerCancel();++revision_;state_.rows.assign(rows.begin(),rows.end());state_.hover=state_.selected=-1;state_.scroll=0;
        state_.maximum=std::max(0.f,float(rows.size())*state_.row_height-state_.page_size);dirty_=true;
    }
    void SetHover(int row,bool ensure)override {
        if(row<-1||row>=int(state_.rows.size()))throw std::out_of_range("Inventory hover row");
        const bool changed=row!=state_.hover;state_.hover=row;
        if(ensure&&row>=0){const float top=row*state_.row_height;if(top<state_.scroll)state_.scroll=top;else if(top+state_.row_height>state_.scroll+state_.page_size)state_.scroll=top+state_.row_height-state_.page_size;}
        state_.scroll=std::clamp(state_.scroll,0.f,state_.maximum);dirty_=true;
        if(changed)Emit(portable::InventoryPointerEvent::Kind::hover,row);
    }
    void SetScroll(float scroll)override{if(!std::isfinite(scroll))throw std::invalid_argument("Inventory scroll");state_.scroll=std::clamp(scroll,0.f,state_.maximum);dirty_=true;}
    std::optional<std::uint32_t> HoveredSequence()const override{if(state_.hover<0||state_.hover>=int(state_.rows.size()))return {};return state_.rows[state_.hover].sequence;}
    void SetText(std::string_view name,std::string_view value)override {
        if(name==profile_.description)state_.description=value;
        if(name==profile_.effect)state_.effect=value;
        controls_[std::string(name)].text=value;if(state_.document_open)Text(std::string(name));
    }
    void SetVariant(std::string_view name,unsigned value)override{if(state_.document_open)session_.SetVariant(profile_.page,name,value);controls_[std::string(name)].variant=value;}
    void SetImage(std::string_view name,std::optional<portable::UiImage> image)override{auto& c=controls_[std::string(name)];c.image=image?OriginalImageUri(*image):"";if(state_.document_open)Apply(std::string(name),c);}
    void SetVisible(std::string_view name,bool value)override{auto& c=controls_[std::string(name)];c.visible=value;if(state_.document_open)Apply(std::string(name),c);}
    bool IsVisible(std::string_view name,bool recursive)override{if(!state_.document_open)return false;auto* e=&E(name);do{if(!e->IsVisible())return false;e=e->GetParentNode();}while(recursive&&e);return true;}
    void SetEnabled(std::string_view name,bool value)override{auto& c=controls_[std::string(name)];c.enabled=value;if(state_.document_open)Apply(std::string(name),c);}
    bool IsEnabled(std::string_view name)override{if(!state_.document_open)return false;return !E(name).IsPseudoClassSet("disabled");}
    void SetFont(std::string_view name,std::string_view font)override{
        if(font!="Level_font"&&font!="system"&&font!="systemBold")throw std::invalid_argument("inventory font");
        if(panels_.contains(std::string(name))&&font=="Level_font")throw std::invalid_argument("bitmap font on rich inventory panel");
        auto& c=controls_[std::string(name)];c.font=font;if(state_.document_open){Apply(std::string(name),c);Text(std::string(name));}
    }
    void SetFormatting(std::string_view name,unsigned h,unsigned v)override{
        if(h>2||v>2)throw std::invalid_argument("inventory formatting");
        auto& c=controls_[std::string(name)];c.horizontal=h;c.vertical=v;if(state_.document_open)Text(std::string(name));
    }
    void SetImageColour(std::string_view name,std::array<float,4> value)override{
        for(auto channel:value)if(!std::isfinite(channel)||channel<0||channel>1)throw std::invalid_argument("inventory image colour");
        auto& c=controls_[std::string(name)];c.colour=value;if(state_.document_open)Apply(std::string(name),c);
    }
    std::string HitControl(float x,float y)override{if(!Presented())return {};const auto px=x_,py=y_;x_=x;y_=y;auto hit=Hit();x_=px;y_=py;return hit;}
    void SetHighlighted(std::string_view name,bool value)override{auto& c=controls_[std::string(name)];c.highlighted=value;if(state_.document_open)Apply(std::string(name),c);}
    void SetSelected(std::string_view name,bool value)override{auto& c=controls_[std::string(name)];c.selected=value;if(state_.document_open)Apply(std::string(name),c);}
    std::array<float,4> Rectangle(std::string_view name)override {Open();context_.Update();const auto p=E(name).GetAbsoluteOffset(Rml::BoxArea::Border),d=E(name).GetBox().GetSize(Rml::BoxArea::Border);const auto size=context_.GetDimensions();return UiViewport(size.x,size.y).ToSourceRectangle(p.x,p.y,d.x,d.y);}
    portable::InventoryPageSnapshot Snapshot()const override{auto result=state_;result.controls=controls_;return result;}
    void Update(float elapsed)override{if(!std::isfinite(elapsed)||elapsed<0)throw std::invalid_argument("Inventory elapsed time");if(!Presented())return;const auto size=context_.GetDimensions();session_.Resize(size.x,size.y);Build();session_.AdvanceTime(elapsed);context_.Update();}
    void Draw(float elapsed)override{if(!Presented())return;Update(elapsed);context_.Render();}
    void PointerMove(float x,float y)override {
        const auto keep=this->weak_from_this().lock();
        if(!std::isfinite(x)||!std::isfinite(y))throw std::invalid_argument("Inventory pointer");if(!Presented())return;
        x_=x;y_=y;Build();const auto size=context_.GetDimensions();session_.Resize(size.x,size.y);context_.Update();const auto pixel=UiViewport(size.x,size.y).ToPixels(x,y);
        if(!precise_.empty())PrepareHit();
        context_.ProcessMouseMove(int(pixel[0]),int(pixel[1]),0);session_.DrainEvents();
        const auto r=Rectangle(profile_.list);const float px=x-r[0],py=y-r[1];
        if(drag_){const auto g=Geometry();if(g.track>g.thumb)SetScroll((py-g.up-drag_offset_)/(g.track-g.thumb)*state_.maximum);}
        int bar{};if(px>=width_-32&&px<width_&&py>=0&&py<height_-2){const auto g=Geometry();bar=py<g.up?1:py>=height_-2-g.down?2:detail::ScrollThumbHit(py,g.top,g.thumb)?3:4;}
        if(MobileUiEnabled() && bar_down_)return;
        if(bar!=hot_bar_){hot_bar_=bar;dirty_=true;}
        const auto hit=Hit();precise_hover_=precise_.contains(hit)?hit:std::string{};PreciseVisuals();const auto category=Category(hit);
        if(category>=0)Emit(portable::InventoryPointerEvent::Kind::category_hover,category);
        else if(!hit.empty()&&hit!=profile_.list)Emit(portable::InventoryPointerEvent::Kind::control_move,-1,hit);
        if(hit==profile_.list&&!drag_){const auto row=RowAt(px,py);if(row>=0)SetHover(row,false);}
        for(auto& [name,text]:text_)if(TextInput(name))text->PointerMove(x,y);
    }
    void PointerDown()override {
        const auto keep=this->weak_from_this().lock();
        if(!Presented()||down_)return;pending_release_revision_=release_revision_;down_=true;pressed_revision_=revision_;const auto hit=Hit();pressed_category_=Category(hit);pressed_control_=hit;
        const auto r=Rectangle(profile_.list);const float px=x_-r[0],py=y_-r[1];pressed_row_=hit==profile_.list?RowAt(px,py):-1;
        if(hit==profile_.list&&!hot_bar_)state_.selected=pressed_row_;
        if(hit==profile_.list&&hot_bar_){bar_down_=true;pressed_bar_=hot_bar_;dirty_=true;const auto g=Geometry();
            if(hot_bar_==1)SetScroll(state_.scroll-std::max(1.f,state_.page_size/10));else if(hot_bar_==2)SetScroll(state_.scroll+std::max(1.f,state_.page_size/10));
            else if(hot_bar_==3){drag_=true;drag_offset_=py-g.top;}else SetScroll(state_.scroll+(py<g.top?-state_.page_size:state_.page_size));return;}
        for(auto& [name,text]:text_)if(TextInput(name))text->PointerDown();context_.ProcessMouseButtonDown(0,0);session_.DrainEvents();precise_down_=precise_.contains(hit)?hit:std::string{};precise_hover_=precise_down_;PreciseVisuals();
    }
    void PointerUp()override {
        const auto keep=this->weak_from_this().lock();
        if(MobileUiEnabled() && bar_down_){PointerCancel();return;}
        if(Presented()&&state_.document_open){if(!precise_.empty())PrepareHit();if(detail::DisabledFeedbackButton(context_,session_,profile_.page,x_,y_))Feedback(SoundEvent::ClickDenied);}
        const auto pending=std::exchange(pending_release_revision_,{});const auto epoch=release_revision_;
        const auto release=down_?pressed_control_:(Presented()?Hit():std::string{});std::exception_ptr error;bool list_release_sent{};
        const auto activate=[&]{
        if(!down_)return;down_=false;drag_=false;if(bar_down_){bar_down_=false;pressed_bar_=0;dirty_=true;return;}
        const auto category=std::exchange(pressed_category_,-1),row=std::exchange(pressed_row_,-1);const auto pressed=std::exchange(pressed_control_,{});const auto hit=Hit();
        for(auto& [name,text]:text_)text->PointerUp();context_.ProcessMouseButtonUp(0,0);session_.DrainEvents();precise_down_.clear();PreciseVisuals();
        // System::injectMouseButtonUp dispatches Window::onMouseButtonUp
        // before MultiColumnList::onMouseClicked. OLButton instead performs
        // Clicked/sound inside its MouseButtonUp before the base release event.
        if(release==profile_.list&&(!pending||*pending==epoch)&&epoch==release_revision_){list_release_sent=true;Release(release);}
        if(!Presented()||!state_.document_open||pressed_revision_!=revision_)return;
        if(category>=0&&Category(hit)==category)Emit(portable::InventoryPointerEvent::Kind::category,category);
        else if(row>=0&&hit==profile_.list){const auto r=Rectangle(profile_.list);if(row==RowAt(x_-r[0],y_-r[1])){state_.selected=row;SetHover(row,false);Emit(portable::InventoryPointerEvent::Kind::activate,row);}}
        else if(!pressed.empty()&&pressed==hit&&hit!=profile_.list)Emit(portable::InventoryPointerEvent::Kind::control_activate,-1,hit);
        };
        try{activate();}catch(...){error=std::current_exception();}
        if(!list_release_sent&&(!pending||*pending==epoch)&&epoch==release_revision_)try{Release(release);}catch(...){if(!error)error=std::current_exception();}
        if(error)std::rethrow_exception(error);
    }
    void PointerCancel(bool allow_raw_release=false)override {
        const auto keep=this->weak_from_this().lock();if(!allow_raw_release&&pending_release_revision_)++release_revision_;
        precise_hover_.clear();precise_down_.clear();if(state_.document_open)PreciseVisuals();
        pressed_control_.clear();pressed_category_=pressed_row_=-1;hot_bar_=pressed_bar_=0;drag_=false;dirty_=true;
        for(auto& [name,text]:text_)text->PointerCancel();if(!down_)return;down_=false;if(bar_down_){bar_down_=false;return;}
        if(state_.document_open)session_.SetPageVisible(profile_.page,false);context_.ProcessMouseButtonUp(0,0);session_.DrainEvents();if(state_.document_open)session_.SetPageVisible(profile_.page,state_.presented);
    }
    void Scroll(float pixels)override {
        if(!Presented())return;const auto hit=Hit();if(const auto text=text_.find(hit);text!=text_.end()){if(TextInput(hit))text->second->Scroll(pixels);}else if(hit==profile_.list)SetScroll(state_.scroll+pixels);
    }
};
}
std::shared_ptr<portable::PropertyView> CreatePropertyView(Rml::Context& c,std::string root,portable::UiReader reader,std::function<void()> activated,std::function<void(SoundEvent)> feedback){return std::make_shared<InventoryPage<portable::PropertyView>>(PropertyProfile,c,std::move(root),std::move(reader),std::move(activated),std::move(feedback));}
std::shared_ptr<portable::PropertyView> CreatePropertyView(Rml::Context& c,std::string root,portable::UiReader reader,std::function<void()> activated){return CreatePropertyView(c,std::move(root),std::move(reader),std::move(activated),{});}
std::shared_ptr<portable::InventoryPageView> CreateEquipmentView(Rml::Context& c,std::string root,portable::UiReader reader,std::function<void()> activated,std::function<void(SoundEvent)> feedback){return std::make_shared<InventoryPage<portable::InventoryPageView>>(EquipmentProfile,c,std::move(root),std::move(reader),std::move(activated),std::move(feedback));}
std::shared_ptr<portable::InventoryPageView> CreateEquipmentView(Rml::Context& c,std::string root,portable::UiReader reader,std::function<void()> activated){return CreateEquipmentView(c,std::move(root),std::move(reader),std::move(activated),{});}
}
