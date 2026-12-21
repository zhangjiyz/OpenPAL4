#include "original_font_source.h"
#ifdef __ANDROID__
#include "ports/android/app/src/main/cpp/secondary_combat.h"
#include "ports/android/app/src/main/cpp/secondary_screen.h"
#endif
#include "ui/rmlui/mobile_ui.h"
#include "ui/rmlui/views/viewport.h"
#include "ui/rmlui/views/control_page_view.h"
#include "source_root_size.h"
#include "frame_window_input.h"
#include "layout_ownership.h"
#include "role_level.h"
#include "role_portrait_variant.h"
#include "ui/rmlui/views/session.h"
#include "ui/rmlui/views/rich_text_viewport.h"
#include "ui/rmlui/views/original_image.h"
#include "ui/rmlui/views/font_metrics.h"
#include "ui/rmlui/views/bitmap_text.h"
#include "ui/rmlui/views/control_list_viewport.h"
#include "ui/game/source_font_metrics.h"
#include <lodepng.h>
#include "ui/game/tutorial_assets.h"
#include <RmlUi/Core.h>
#include <RmlUi/Core/StyleSheetContainer.h>
#include <RmlUi/Core/Elements/ElementFormControlSelect.h>
#include <tinyxml.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <stdexcept>
#include <utility>
namespace pal4::rmlui {
namespace {
void UpgradeViewport(Rml::ElementDocument& document,bool smith){
    const char* marker=smith?"smith-viewport":"trade-viewport";
    auto* canvas=document.GetElementById("canvas");
    if(!canvas || canvas->IsClassSet(marker))return;
    const char* rules=smith?
#include "smith_viewport.inc"
    :
#include "trade_viewport.inc"
    ;
    const auto sheet=Rml::Factory::InstanceStyleSheetString(rules);
    const auto* original=document.GetStyleSheetContainer();
    if(!sheet || !original)throw std::runtime_error("cannot load control viewport rules");
    document.SetStyleSheetContainer(original->CombineStyleSheetContainer(*sheet));
    canvas->SetClass(marker,true);
}
std::string Colour(std::uint32_t c){char value[10]{};std::snprintf(value,sizeof(value),"#%08x",(c<<8)|(c>>24));return value;}
class ControlPage final:public portable::ControlPageView,public std::enable_shared_from_this<ControlPage> {
    Rml::Context& context_;std::string root_,layout_;
#ifdef __ANDROID__
    // Keep original pages alive for gamepad navigation, callbacks and timers.
    // The main document also owns the timed joint attack prompt on the top display.
    bool lowerScreen_{};
    void RouteBattlePage(){
        if(!layout_.starts_with("Combat") || context_.GetName()==sdl_game::kCommandContext)return;
        // The first HUD snapshot is published after Present. Route the
        // original controls as soon as the secondary display is attached.
        const bool lower=sdl_game::SecondaryActive();
        if(lower==lowerScreen_)return;
        lowerScreen_=lower;
        auto route=[lower](Rml::Element& e){
            if(lower)e.SetProperty("opacity","0");
            else e.RemoveProperty("opacity");
        };
        if(layout_=="CombatMainWindow"){
            for(auto name:{"StaticActionSequence","guai","guaishuliang","X","PanelMonsterInfo",
                           "StaticRole1","StaticRole2","StaticRole3","StaticMonster1","StaticMonster2",
                           "StaticMonster3","StaticMonster4","StaticMonster5","StaticMonster6"})
                route(E(name));
        }else if(layout_=="CombatRoleState" || layout_=="CombatActionConsoleWindow" ||
                 layout_=="CombatMagicSelectWindow" || layout_=="CombatStuntSelectWindow" ||
                 layout_=="CombatPropertySelectWindow"){
            route(session_.Document("controls"));
        }else lowerScreen_=false;
    }
#endif
    // RmlUi geometry getters update renderer layout caches, even for snapshots.
    mutable Session session_;portable::UiReader reader_;portable::DialogAssets assets_;
    std::function<void(const portable::ControlQuantityEvent&)> quantity_input_;
    bool quantity_repeat_{};
    std::function<void(std::string_view,unsigned)> choice_input_;
    std::uint64_t choice_revision_{};
    void ChoiceEvents(){
        const auto keep=weak_from_this().lock();
        const auto revision=choice_revision_;
        for(const auto& event:session_.DrainEvents()){
            if(revision!=choice_revision_)break;
            if(event.type!="change"||!state_.document_open)continue;
            auto found=state_.controls.find(event.control);
            if(found==state_.controls.end()||!found->second.choices)continue;
            unsigned index{};try{std::size_t end{};index=std::stoul(event.value,&end);if(end!=event.value.size())continue;}catch(const std::exception&){continue;}
            if(index>=found->second.choices->size()||!IsVisible(event.control,true)||!IsEnabled(event.control))continue;
            if(found->second.choice==int(index))continue;
            found->second.choice=int(index);
            const auto callback=choice_input_;if(callback)callback(event.control,index);
        }
    }
    std::function<void(std::uint32_t)> key_input_;
    std::function<void(const portable::ControlPointerEvent&)> press_input_,release_input_;
    std::function<void()> order_changed_;
    std::string source_root_;
    std::function<void(const portable::ControlGestureEvent&)> gesture_input_;
    std::string gesture_control_;
    std::uint64_t gesture_binding_revision_{};
    portable::ControlPageSnapshot state_;std::function<void()> activated_;std::function<void(const portable::ControlPointerEvent&)> input_;
    std::map<std::string,portable::TutorialPresentation> panels_;std::map<std::string,std::unique_ptr<RichTextViewport>> rich_;
    std::set<std::string> plain_text_;
    std::map<std::string,detail::SourceFrameWindow> frame_windows_;detail::FrameWindowInput frame_input_;
    struct SourceArea {std::string name,parent;std::array<float,8> rect;};std::vector<SourceArea> source_areas_;
    std::set<std::string> source_buttons_;
    std::map<std::string,ControlFeedbackPolicy> feedback_policy_;
    std::function<void(SoundEvent)> feedback_;
    void Feedback(const std::string& name,SoundEvent event){
        const auto it=feedback_policy_.find(name);
        const auto policy=it==feedback_policy_.end()?ControlFeedbackPolicy::normal:it->second;
        if(policy==ControlFeedbackPolicy::silent)return;
        if(policy==ControlFeedbackPolicy::denied_as_click){
            if(event!=SoundEvent::ClickDenied)return;
            event=SoundEvent::Clicked;
        }
        const auto callback=feedback_;if(callback)callback(event);
    }
    std::map<std::string,portable::ControlListSnapshot> list_state_;
    std::map<std::string,std::shared_ptr<ControlListViewport>> lists_;
    struct Precise {std::array<portable::UiImage,4> images;std::array<std::optional<OriginalImagePixels>,4> masks;};
    std::map<std::string,Precise> precise_;std::map<std::string,std::array<std::uint32_t,4>> source_colours_;
    std::map<std::pair<std::string,int>,float> line_spacing_;
    std::map<std::string,portable::BitmapFont> bitmap_fonts_;
    struct ImageFormat{unsigned horizontal{3},vertical{3};std::array<float,2> natural{};};
    std::map<std::string,ImageFormat> image_formats_;
    std::string hover_,pressed_;float x_{},y_{};bool down_{};
    RootSizing root_sizing_;std::string limited_root_;std::optional<std::array<float,4>> root_maximum_;
    struct Copy {std::string source,name,parent;};std::vector<Copy> copies_;
    std::map<std::string,std::string> parents_;
    Rml::Element& E(std::string_view name){return session_.Element("controls",name);}
    Rml::Element& E(std::string_view name)const{return session_.Element("controls",name);}
    std::array<float,4> DesignRectangle(Rml::Element& e){const auto p=e.GetAbsoluteOffset(Rml::BoxArea::Border),s=e.GetBox().GetSize(Rml::BoxArea::Border);const auto v=context_.GetDimensions();return UiViewport(v.x,v.y).ToSourceRectangle(p.x,p.y,s.x,s.y);}
    std::array<float,4> MeasuredRectangle(std::string_view name,bool physical){
        Open();const auto size=context_.GetDimensions();session_.Resize(size.x,size.y);
        auto& e=E(name);std::vector<Rml::Element*> hidden;
        // Source controls can be hidden when a scene or display reset prepares
        // geometry. Temporarily lay out locally hidden ancestors, then restore
        // their exact explicit display state before any render or input.
        for(auto* node=&e;node;node=node->GetParentNode()){
            const auto* display=node->GetLocalProperty("display");
            if(display && display->ToString()=="none"){hidden.push_back(node);node->SetProperty("display","block");}
        }
        context_.Update();const auto p=e.GetAbsoluteOffset(Rml::BoxArea::Border),s=e.GetBox().GetSize(Rml::BoxArea::Border);
        const std::array<float,4> result=physical?std::array<float,4>{p.x,p.y,s.x,s.y}:UiViewport(size.x,size.y).ToSourceRectangle(p.x,p.y,s.x,s.y);
        for(auto* node:hidden)node->SetProperty("display","none");
        if(!hidden.empty())context_.Update();
        return result;
    }
    static Rml::String FontFamily(Rml::Element& e){
        if(const auto* family=e.GetLocalProperty("font-family"))return family->Get<Rml::String>();
        // Copied controls keep the source font attribute, but their new
        // data-name no longer matches the template's local style rule.
        return "pal4-"+e.GetAttribute<Rml::String>("data-font","system");
    }
    float Pixels(Rml::Element& e,const char* key) const {
        const auto* p=e.GetLocalProperty(key);
        if(p&&p->unit==Rml::Unit::DP)return p->Get<float>();
        // Authored responsive styles may use percentages or opposite-edge
        // anchors. Query their real layout instead of assuming literal dp.
        context_.Update();const auto viewport=context_.GetDimensions();
        const float scale=UiViewport(viewport.x,viewport.y).Scale();
        const std::string_view name(key);
        if(name=="font-size"){
            // Copied source controls receive a new data-name, so selectors
            // authored for the template no longer match the clone. Keep its
            // source font size rather than silently inheriting a different one.
            const auto control=e.GetAttribute<Rml::String>("data-name","");
            for(const auto& copy:copies_)if(copy.name==control)return Pixels(E(copy.source),key);
            const float size=e.GetComputedValues().font_size()/scale;
            if(std::isfinite(size)&&size>0)return size;
            throw std::runtime_error("control page requires a positive computed font size");
        }
        if(name=="width"||name=="height"){
            const auto size=e.GetBox().GetSize(Rml::BoxArea::Border);
            return (name=="width"?size.x:size.y)/scale;
        }
        if(name=="left"||name=="top"){
            const auto position=e.GetRelativeOffset(Rml::BoxArea::Border);
            return (name=="left"?position.x:position.y)/scale;
        }
        throw std::runtime_error("control page requires source design pixels");
    }
    portable::UiImage SourceImage(const std::string& ref){const auto split=ref.find(" image:");if(!ref.starts_with("set:")||split==ref.npos)throw std::runtime_error("invalid source control image");return portable::ResolveTutorialImage(assets_,ref.substr(4,split-4),ref.substr(split+7));}
    void ReadSource(){const auto bytes=assets_.Read("layouts/"+layout_+".xml");TiXmlDocument xml;xml.Parse(std::string(bytes.begin(),bytes.end()).c_str());if(xml.Error()||!xml.RootElement())throw std::runtime_error("control page source XML");
        std::function<void(const TiXmlElement*)> visit=[&](const TiXmlElement* node){for(;node;node=node->NextSiblingElement("Window")){
            const auto* name=node->Attribute("Name");const auto* type=node->Attribute("Type");
            if(name&&type){std::map<std::string,std::string> properties;for(const auto* p=node->FirstChildElement("Property");p;p=p->NextSiblingElement("Property"))if(p->Attribute("Name")&&p->Attribute("Value"))properties[p->Attribute("Name")]=p->Attribute("Value");
                if(node->Parent()==xml.RootElement())source_root_=name;
                if(std::string_view(type)=="OiramLook/Button")source_buttons_.insert(name);
                if(std::string_view(type).ends_with("MultiColumnList"))list_state_[name]={};
                if(root_sizing_==RootSizing::source_maximum&&node->Parent()==xml.RootElement())if(const auto it=properties.find("UnifiedMaxSize");it!=properties.end()){
                    limited_root_=name;root_maximum_=detail::ParseSourceRootMaximum(it->second);
                }
                if(std::string_view(type).ends_with("FormatEditbox"))panels_[name]=portable::PrepareTextPanelPresentation(assets_,"layouts/"+layout_+".xml",name);
                if(std::string_view(type).ends_with("MultiLineEditbox"))plain_text_.insert(name);
                if(const auto area=properties.find("UnifiedAreaRect");area!=properties.end()&&node->Parent()!=xml.RootElement()){
                    SourceArea source{name,node->Parent()->ToElement()->Attribute("Name"),{}};
                    auto& r=source.rect;
                    if(std::sscanf(area->second.c_str(),"{{%f,%f},{%f,%f},{%f,%f},{%f,%f}}",&r[0],&r[1],&r[2],&r[3],&r[4],&r[5],&r[6],&r[7])!=8)throw std::runtime_error("source control area syntax");
                    for(const auto v:r)if(!std::isfinite(v))throw std::runtime_error("source control area value");source_areas_.push_back(std::move(source));
                }
                if(std::string_view(type).ends_with("FrameWindow")){
                    auto& frame=frame_windows_[name];frame.title=properties["TitlebarEnabled"]!="False";frame.moving=properties["DragMovingEnabled"]!="False";frame.sizing=properties["SizingEnabled"]!="False";
                    const auto title=properties.find("olxTitleBarLeftEndSectionImage");
                    if(title!=properties.end())frame.title_height=SourceImage(title->second).logical_height;
                    if(const auto border=properties.find("SizingBorderThickness");border!=properties.end())frame.border=std::stof(border->second);
                    if(!std::isfinite(frame.border)||frame.border<0)throw std::runtime_error("source frame sizing border");
                    if(const auto minimum=properties.find("UnifiedMinSize");minimum!=properties.end())frame.minimum=detail::ParseSourceRootMaximum(minimum->second);
                    if(const auto maximum=properties.find("UnifiedMaxSize");maximum!=properties.end())frame.maximum=detail::ParseSourceRootMaximum(maximum->second);
                }
                if(std::string_view(type).ends_with("StaticImage")){
                    const auto format=[](const std::string& value){if(value=="LeftAligned"||value=="TopAligned")return 0u;if(value=="RightAligned"||value=="BottomAligned")return 1u;if(value=="HorzCentred"||value=="VertCentred")return 2u;return 3u;};
                    ImageFormat f;f.horizontal=format(properties["HorzFormatting"]);f.vertical=format(properties["VertFormatting"]);
                    if(f.horizontal!=3||f.vertical!=3){const auto ref=properties.contains("olNormalImage")?properties["olNormalImage"]:properties["Image"];if(ref.starts_with("set:")){const auto image=SourceImage(ref);f.natural={image.logical_width,image.logical_height};}image_formats_[name]=f;state_.controls.try_emplace(name);}
                }
                const char* colours[]{"NormalTextColour","HoverTextColour","DisabledTextColour","PushedTextColour"};std::array<std::uint32_t,4> values{};
                values.fill(0xff000000u);
                // Static text uses a ColourRect; state colours are primarily
                // button properties. Preserve the converter's source fallback
                // instead of replacing explicit TextColours with black.
                const auto text_colours=properties.find("TextColours");
                if(text_colours!=properties.end()){const auto& text=text_colours->second;const auto at=text.rfind(':');const auto colour=at==text.npos?text:text.substr(at+1);if(colour.size()!=8)throw std::runtime_error("source TextColours value");values.fill(std::stoul(colour,nullptr,16));}
                for(unsigned i=0;i<4;++i)if(auto it=properties.find(colours[i]);it!=properties.end())values[i]=std::stoul(it->second,nullptr,16);else if(i)values[i]=values[0];source_colours_[name]=values;
                if(text_colours!=properties.end())state_.controls[name].text_colours=values;
                if(properties["PreciseHitTest"]=="True"){const char* keys[]{"olNormalImage","olHighlightImage","olDisabledImage","olPushedImage"};auto& p=precise_[name];for(unsigned i=0;i<4;++i)p.images[i]=SourceImage(properties.at(keys[i]));}
            }visit(node->FirstChildElement("Window"));
        }};visit(xml.RootElement()->FirstChildElement("Window"));
    }
    void Image(const std::string& name,const char* state,const std::string& uri){auto& e=E(name);auto* image=e.QuerySelector(std::string(".")+state);
        if(detail::LayoutOwns(e,"image"))return;
        if(!image){auto created=session_.Document("controls").CreateElement("img");created->SetClassNames(std::string("sprite ")+state);image=e.InsertBefore(std::move(created),std::string_view(state)=="background"?e.GetFirstChild():e.QuerySelector(".content"));}
        if(uri.empty())image->SetProperty("display","none");else{image->SetAttribute("src",uri);image->RemoveProperty("display");}
    }
    void PrepareRich(const std::string& name,const portable::PageControl& c){
        auto p=panels_.at(name);if(c.size){auto& element=E(name);p.text_rect[2]=p.text_rect[0]+(detail::LayoutOwns(element,"width")?Pixels(element,"width"):(*c.size)[0]);p.text_rect[3]=p.text_rect[1]+(detail::LayoutOwns(element,"height")?Pixels(element,"height"):(*c.size)[1]);}
        rich_.at(name)->Prepare(p,c.text.value_or(""),c.text_wrapping.value_or(true));
    }
    void RelayoutFrameChildren(const std::string& frame){
        std::set<std::string> changed{frame};
        for(const auto& area:source_areas_)if(changed.contains(area.parent)){
            auto& parent=E(area.parent);auto& child=E(area.name);const float w=Pixels(parent,"width"),h=Pixels(parent,"height");const auto& r=area.rect;
            const auto control=state_.controls.find(area.name);
            if(control==state_.controls.end()||!control->second.position){detail::SetGeometryProperty(child,"left",r[0]*w+r[1]);detail::SetGeometryProperty(child,"top",r[2]*h+r[3]);}
            if(control==state_.controls.end()||!control->second.size){detail::SetGeometryProperty(child,"width",std::max(0.f,(r[4]-r[0])*w+r[5]-r[1]));detail::SetGeometryProperty(child,"height",std::max(0.f,(r[6]-r[2])*h+r[7]-r[3]));}
            changed.insert(area.name);
        }
    }
    void PlainText(const std::string& name,std::string_view source){
        auto* content=E(name).QuerySelector(".content");if(!content)throw std::runtime_error("multiline content missing");
        // RmlUi omits empty text line boxes. Explicit breaks preserve the
        // original multiline control's blank lines without parsing game tags.
        const auto escaped=EscapeText(source);std::string markup;markup.reserve(escaped.size());
        for(const char c:escaped){if(c=='\n')markup+="<br/>";else markup+=c;}
        content->SetInnerRML(markup);
    }
    void FormatImage(const std::string& name,const portable::PageControl& c){
        if(detail::LayoutOwns(E(name),"image"))return;
        const auto found=image_formats_.find(name);if(found==image_formats_.end()&&!c.image_format)return;
        auto& e=E(name);auto* image=e.QuerySelector(".normal");if(!image)return;
        const auto f=found==image_formats_.end()?ImageFormat{}:found->second;const auto natural=c.image_size.value_or(f.natural);
        const auto formatting=c.image_format.value_or(std::array{f.horizontal,f.vertical});
        const auto axis=[&](unsigned format,float natural,float extent,const char* position,const char* size){
            if(format==3){image->SetProperty(position,"0dp");image->SetProperty(size,"100%");return;}
            image->SetProperty(size,std::to_string(natural)+"dp");const auto offset=format==1?extent-natural:format==2?(extent-natural)*.5f:0;
            image->SetProperty(position,std::to_string(offset)+"dp");
        };
        axis(formatting[0],natural[0],Pixels(e,"width"),"left","width");axis(formatting[1],natural[1],Pixels(e,"height"),"top","height");
    }
    void ApplyVariant(std::string_view name,unsigned value) {
        // The original role presenter has already supplied the source image.
        // Only authored RolePanel layouts additionally own a sprite variant.
        if((layout_=="RoleStateWindow" || layout_=="roleStateWindow") &&
            detail::UsesSourceRolePortrait(E(name),name,value))return;
        session_.SetVariant("controls",name,value);
    }
    void Apply(const std::string& name,const portable::PageControl& c,bool text_changed=false){auto& e=E(name);
        if(c.variant)ApplyVariant(name,*c.variant);
        if(c.choices){
            std::vector<ListRow> rows;for(unsigned i=0;i<c.choices->size();++i)rows.push_back({std::to_string(i),{c.choices->at(i)}});session_.SetOptions("controls",name,rows);session_.SetValue("controls",name,std::to_string(c.choice));session_.DrainEvents();
            const auto family=FontFamily(e);const auto size=int(Pixels(e,"font-size"));
            const auto source=session_.SourceMetrics(family.starts_with("pal4-")?family.substr(5):family,size);
            const auto line=source?source->line_spacing:FontMetrics(family,size).line_spacing;
            auto* entry=e.QuerySelector(".entry");entry->SetProperty("height",std::to_string(line*1.5f)+"dp");entry->SetProperty("line-height",std::to_string(line)+"dp");
            auto* select=dynamic_cast<Rml::ElementFormControlSelect*>(entry);
            if(select&&select->GetNumOptions())select->GetOption(0)->GetParentNode()->SetProperty("max-height",std::to_string(std::max(0.f,Pixels(e,"height")-line*1.5f))+"dp");
        }
        if(c.position){detail::SetGeometryProperty(e,"left",(*c.position)[0]);detail::SetGeometryProperty(e,"top",(*c.position)[1]);}
        if(c.size){detail::SetGeometryProperty(e,"width",(*c.size)[0]);detail::SetGeometryProperty(e,"height",(*c.size)[1]);}
        if(c.blocks_pointer)e.SetProperty("pointer-events",*c.blocks_pointer?"auto":"none");
        if(c.clipped){e.SetProperty("overflow",*c.clipped?"hidden":"visible");e.SetProperty("clip",*c.clipped?"always":"auto");}
        if(c.topmost){e.SetProperty("z-index",*c.topmost?"5":"0");if(name==source_root_)session_.Document("controls").SetProperty("z-index",*c.topmost?"100":"0");}
        if(c.visible)session_.SetVisible("controls",name,*c.visible);if(c.enabled)session_.SetEnabled("controls",name,*c.enabled);
        if(c.selected)e.SetClass("chosen",*c.selected);if(c.highlighted)e.SetPseudoClass("focus",*c.highlighted);
        if(c.image)Image(name,"normal",*c.image);
        if(c.background_image)Image(name,"background",*c.background_image);
        FormatImage(name,c);
        if(c.sequence)e.SetAttribute("data-sequence",*c.sequence);
        if(c.button_images){const char* names[]{"normal","hover","disabled","pressed"};for(unsigned i=0;i<4;++i)Image(name,names[i],(*c.button_images)[i]);e.SetClass("has-hover",true);e.SetClass("has-disabled",true);e.SetClass("has-pressed",true);}
        {const char* names[]{"normal","hover","disabled","pressed"};const char* classes[]{"","has-hover","has-disabled","has-pressed"};for(unsigned i=0;i<4;++i)if(c.button_image_overrides[i]){Image(name,names[i],*c.button_image_overrides[i]);if(i)e.SetClass(classes[i],true);}}
        if(c.image_colour){const auto& v=*c.image_colour;const auto colour="rgba("+std::to_string(int(std::lround(v[0]*255)))+","+std::to_string(int(std::lround(v[1]*255)))+","+std::to_string(int(std::lround(v[2]*255)))+","+std::to_string(int(std::lround(v[3]*255)))+")";
            Rml::ElementList images;e.QuerySelectorAll(images,"img");for(auto* image:images){bool own=true;for(auto* parent=image->GetParentNode();parent&&parent!=&e;parent=parent->GetParentNode())if(!parent->GetAttribute<Rml::String>("data-name","").empty()){own=false;break;}if(own)image->SetProperty("image-color",colour);}}
        if(c.role_level){
            detail::ApplyRoleLevel(e,*c.role_level);
        }else if(c.bitmap_font){
            const auto& key=*c.bitmap_font;if(!bitmap_fonts_.contains(key))bitmap_fonts_.emplace(key,portable::ReadBitmapFont(assets_,key));
            auto* content=e.QuerySelector(".content");if(!content)throw std::runtime_error("bitmap text content missing");
            content->SetInnerRML(BitmapTextMarkup(bitmap_fonts_.at(key),portable::DecodeDialogUtf8(c.text.value_or("")),Pixels(e,"width"),Pixels(e,"height"),c.bitmap_format[0],c.bitmap_format[1]));
        }else if(rich_.contains(name)&&(text_changed||c.size||c.text_wrapping))PrepareRich(name,c);else if(text_changed&&c.text){if(plain_text_.contains(name))PlainText(name,*c.text);else session_.SetText("controls",name,*c.text);}
        if(c.text_format){
            auto* content=e.QuerySelector(".content");if(!content)throw std::runtime_error("source formatted text content missing");
            const auto family=FontFamily(e);const int size=int(Pixels(e,"font-size"));
            const auto source=session_.SourceMetrics(family.starts_with("pal4-")?family.substr(5):family,size);
            const auto line=source?source->line_spacing:FontMetrics(family,size).line_spacing;
            const auto lines=c.text?1+std::count(c.text->begin(),c.text->end(),'\n'):1;const auto height=line*lines;
            const auto vertical=(*c.text_format)[1];const auto y=vertical==1?Pixels(e,"height")-height:vertical==2?(Pixels(e,"height")-height)*.5f:0.f;
            const char* align[]{"left","right","center"};content->SetProperty("text-align",align[(*c.text_format)[0]]);content->SetProperty("top",std::to_string(y)+"dp");content->SetProperty("line-height",std::to_string(line)+"dp");
        }
        Colours(name,c);
    }
    void Colours(const std::string& name,const portable::PageControl& c){auto& e=E(name);
        if(detail::LayoutOwns(e,"text-style"))return;
        if(auto* content=detail::OwnedContent(e)){content->SetProperty("z-index","1");const auto& colours=c.text_colours?*c.text_colours:source_colours_.at(name);const unsigned index=e.IsPseudoClassSet("disabled")?2:(down_&&name==pressed_&&name==hover_)?3:(name==hover_||c.highlighted.value_or(false))?1:0;content->SetProperty("color",Colour(colours[index]));}
    }
    void RefreshColours(){for(const auto& [name,colours]:source_colours_){const auto it=state_.controls.find(name);Colours(name,it==state_.controls.end()?portable::PageControl{}:it->second);
        auto& e=E(name);if(!e.IsClassSet("button")||detail::LayoutOwns(e,"image"))continue;
        const bool selected=it!=state_.controls.end()&&it->second.selected.value_or(false)&&e.QuerySelector(".selected");
        const bool highlighted=it!=state_.controls.end()&&it->second.highlighted.value_or(false);
        const char* image=selected?"selected":e.IsPseudoClassSet("disabled")?"disabled":down_&&name==pressed_&&name==hover_?"pressed":name==hover_||highlighted?"hover":"normal";
        if(!e.QuerySelector(std::string(".")+image))image="normal";
        for(const char* state:{"normal","hover","disabled","pressed","selected"})if(auto* sprite=e.QuerySelector(std::string(".")+state))sprite->SetProperty("display",std::string_view(state)==image?"block":"none");
    }}
    void ButtonText(){for(const auto& [name,colours]:source_colours_){auto& e=E(name);if(!e.IsClassSet("button")||detail::LayoutOwns(e,"text-style"))continue;auto* content=e.QuerySelector(".content");if(!content)continue;
        const auto font=e.GetAttribute<Rml::String>("data-font","system");const int size=int(std::lround(Pixels(e,"font-size")));const auto key=std::pair{font,size};
        if(!line_spacing_.contains(key))line_spacing_[key]=FontMetrics("pal4-"+font,size,*OriginalFontSource(assets_,font)).line_spacing;
        const auto spacing=line_spacing_.at(key);content->SetProperty("text-align","center");content->SetProperty("white-space","pre");content->SetProperty("font-kerning","none");content->SetProperty("top",std::to_string((Pixels(e,"height")-spacing)*.5f-1)+"dp");content->SetProperty("height",std::to_string(spacing)+"dp");content->SetProperty("line-height",std::to_string(spacing)+"dp");
    }}

    // Transparent document bodies must not occlude sibling HUD documents.
    // Source controls and explicit blockers opt into pointer input.
    void Open(){if(state_.document_open)return;
#ifdef __ANDROID__
        lowerScreen_=false;
#endif
        const auto size=context_.GetDimensions();session_.Resize(size.x,size.y);session_.Open("controls",root_+"/layouts/"+layout_+".rml");session_.Document("controls").SetProperty("pointer-events","none");state_.document_open=true;session_.SetPageVisible("controls",false);
        if(layout_=="TradeWindow" || layout_=="SmithWindow")
            UpgradeViewport(session_.Document("controls"),layout_=="SmithWindow");
        if(root_maximum_&&!state_.controls[limited_root_].size && !(detail::LayoutOwns(E(limited_root_),"width")&&detail::LayoutOwns(E(limited_root_),"height"))){auto& element=E(limited_root_);auto* parent=element.GetParentNode();if(!parent)throw std::runtime_error("source root parent missing");
            const auto& maximum=*root_maximum_;const std::array<float,2> limit{maximum[0]*Pixels(*parent,"width")+maximum[1],maximum[2]*Pixels(*parent,"height")+maximum[3]};
            if(limit[0]<=0||limit[1]<=0)throw std::runtime_error("source root maximum must be positive");const std::array<float,2> extent{std::min(Pixels(element,"width"),limit[0]),std::min(Pixels(element,"height"),limit[1])};
            state_.controls[limited_root_].size=extent;detail::SetGeometryProperty(element,"width",extent[0]);detail::SetGeometryProperty(element,"height",extent[1]);}
        for(const auto& name:plain_text_){auto& e=E(name);e.SetProperty("overflow-y","auto");e.SetProperty("overflow-x","hidden");e.SetProperty("pointer-events","auto");if(auto* content=e.QuerySelector(".content")){
            // The generic sprite label is absolutely positioned. Multiline
            // text needs a normal-flow block so its lines define scroll height.
            content->SetProperty("position","relative");content->SetProperty("display","block");content->SetProperty("height","auto");
        }}
        for(const auto& [name,p]:panels_){rich_[name]=std::make_unique<RichTextViewport>(session_,assets_,"controls",name);rich_[name]->Prepare(p,"");}
        for(auto& [name,state]:list_state_)lists_[name]=std::make_shared<ControlListViewport>(session_,assets_,layout_,name,state,[this,name](auto kind,int row){if(input_){const auto callback=input_;callback({kind,name,x_,y_,row});}if(kind==portable::ControlPointerEvent::Kind::activate&&list_state_.at(name).selected>=0)Feedback(name,SoundEvent::SelectionChanged);},[this](const auto& event){if(quantity_input_){const auto callback=quantity_input_;callback(event);}});
        for(auto& [name,list]:lists_)list->SetQuantityRepeat(quantity_repeat_);
        for(const auto& copy:copies_)session_.CopyControl("controls",copy.source,copy.name,copy.parent);
        for(const auto& [name,parent]:parents_)session_.ReparentControl("controls",name,parent);
        for(const auto& [name,c]:state_.controls)Apply(name,c,true);for(const auto& [name,source]:frame_windows_)RelayoutFrameChildren(name);ButtonText();RefreshColours();
    }
    void Filter(){for(auto& [name,p]:precise_){auto& e=E(name);const unsigned index=e.IsPseudoClassSet("disabled")?2:name==hover_?(down_&&name==pressed_?3:1):0;auto& mask=p.masks[index];if(!mask)mask=ReadOriginalImage(reader_,OriginalImageUri(p.images[index]));const auto r=Rectangle(name);e.SetProperty("pointer-events",OriginalImageAlphaHit(*mask,(x_-r[0])/r[2],(y_-r[1])/r[3])?"auto":"none");}}
    std::string HitIncludingDisabled(){return Hit(false);}
    std::string Hit(bool enabled_only=true){Filter();context_.Update();const auto size=context_.GetDimensions();const auto pixel=UiViewport(size.x,size.y).ToPixels(x_,y_);auto* e=context_.GetElementAtPoint({pixel[0],pixel[1]});for(;e;e=e->GetParentNode()){if(e->GetOwnerDocument()!=&session_.Document("controls"))return {};if(enabled_only&&e->IsPseudoClassSet("disabled"))return {};const auto name=e->GetAttribute<Rml::String>("data-name","");if(!name.empty())return name;}return {};}
    void CancelUnavailableLists(){if(!state_.document_open)return;const auto lists=lists_;for(const auto& [name,list]:lists){if(!state_.document_open)return;bool unavailable=false;for(auto* e=&E(name);e;e=e->GetParentNode()){
            const auto source=e->GetAttribute<Rml::String>("data-name","");const auto c=state_.controls.find(source);
            // Display style may not have been recomputed yet. The operation's
            // published state must cancel the gesture before another timer tick.
            if((c!=state_.controls.end()&&(!c->second.visible.value_or(true)||!c->second.enabled.value_or(true)))||e->IsPseudoClassSet("disabled")||!e->IsVisible()){unavailable=true;break;}}
            if(unavailable)list->PointerCancel();}}
    void Emit(portable::ControlPointerEvent::Kind kind,const std::string& name){
        if(input_&&!name.empty()){const auto callback=input_;callback({kind,name,x_,y_});}
        // OLButton calls its base Clicked subscribers before consulting its
        // sound sink. The callback may close the document; keep source identity.
        if(kind==portable::ControlPointerEvent::Kind::activate&&source_buttons_.contains(name))Feedback(name,SoundEvent::Clicked);
    }
    void Gesture(portable::ControlGestureEvent::Phase phase,const std::string& name){if(gesture_input_&&!name.empty()){const auto callback=gesture_input_;callback({phase,name});}}
    bool GestureAvailable(const std::string& control){
        if(control.empty()||!state_.document_open)return false;
        for(auto* e=&E(control);e;e=e->GetParentNode()){
            const auto name=e->GetAttribute<Rml::String>("data-name","");const auto c=state_.controls.find(name);
            if((c!=state_.controls.end()&&(!c->second.visible.value_or(true)||!c->second.enabled.value_or(true)))||e->IsPseudoClassSet("disabled")||!e->IsVisible())return false;
        }
        return true;
    }
    void CancelUnavailableGesture(){if((!gesture_control_.empty()&&!GestureAvailable(gesture_control_))||(frame_input_.Active()&&!GestureAvailable(frame_input_.Name())))PointerCancel();}
public:
#ifdef __ANDROID__
    // Only the secondary pass may expose this modal in the shared Rml context.
    void DrawSecondary(){
        auto& doc=session_.Document("controls");
        doc.RemoveProperty("opacity");
        try {
            context_.Update();
            context_.Render();
        } catch(...) {
            doc.SetProperty("opacity","0");
            throw;
        }
        doc.SetProperty("opacity","0");
        context_.Update();
    }
#endif
    void BindControlFeedback(std::function<void(SoundEvent)> callback)override{feedback_=std::move(callback);}
    void SetControlFeedbackPolicy(std::string_view name,ControlFeedbackPolicy policy)override{feedback_policy_[std::string(name)]=policy;}
    ControlPage(Rml::Context& c,std::string root,portable::UiReader reader,std::string layout,std::function<void()> activated,RootSizing sizing):context_(c),root_(std::move(root)),layout_(std::move(layout)),session_(c,root_),reader_(reader),assets_(std::move(reader)),activated_(std::move(activated)),root_sizing_(sizing){
        ReadSource();
        if(layout_=="CombatMainWindow")SetBitmapFont("guaishuliang","fonts/RoleHpDec.font",0u,2u);
        if(layout_=="portrait")SetBitmapFont("StaticTimer","fonts/RoleHpDec.font",0u,0u);
    }
    ~ControlPage()override{try{input_={};quantity_input_={};key_input_={};gesture_input_={};SetPresented(false);}catch(...) {}}
    void BindGestureInput(std::function<void(const portable::ControlGestureEvent&)> f)override{const auto keep=weak_from_this().lock();PointerCancel();++gesture_binding_revision_;gesture_input_=std::move(f);}
    void BindQuantityInput(std::function<void(const portable::ControlQuantityEvent&)> f)override{PointerCancel();quantity_input_=std::move(f);}
    void SetQuantityRepeat(bool enabled)override{quantity_repeat_=enabled;for(auto& [name,list]:lists_)list->SetQuantityRepeat(enabled);}
    void BindKeyInput(std::function<void(std::uint32_t)> f)override{key_input_=std::move(f);}
    void BindChoiceInput(std::function<void(std::string_view,unsigned)> f)override{PointerCancel();++choice_revision_;choice_input_=std::move(f);}
    void SetChoices(std::string_view name,std::span<const std::string> labels,unsigned selected)override{
        if(selected>=labels.size())throw std::out_of_range("choice selected index");
        PointerCancel();++choice_revision_;auto& c=state_.controls[std::string(name)];c.choices=std::vector<std::string>(labels.begin(),labels.end());c.choice=int(selected);
        if(state_.document_open)Apply(std::string(name),c);
    }
    std::vector<std::array<float,4>> ChoiceRectangles(std::string_view name)override{
        Open();context_.Update();auto* entry=E(name).QuerySelector(".entry");if(!entry)throw std::invalid_argument("choice entry missing");
        auto* select=dynamic_cast<Rml::ElementFormControlSelect*>(entry);if(!select)throw std::invalid_argument("not a choice control");
        std::vector<std::array<float,4>> result{DesignRectangle(*entry)};for(int i=0;i<select->GetNumOptions();++i)result.push_back(DesignRectangle(*select->GetOption(i)));return result;
    }
    void Key(std::uint32_t scan)override{if(Presented()&&key_input_){const auto callback=key_input_;callback(scan);}}
    void CopyControl(std::string_view source,std::string_view name,std::string_view parent)override{
        const auto keep=weak_from_this().lock();
        Open();if(panels_.contains(std::string(source))||list_state_.contains(std::string(source)))throw std::invalid_argument("dynamic copy requires a scalar source widget");
        PointerCancel();session_.CopyControl("controls",source,name,parent);
        source_colours_.emplace(std::string(name),source_colours_.at(std::string(source)));
        if(const auto it=precise_.find(std::string(source));it!=precise_.end())precise_.emplace(std::string(name),Precise{it->second.images,{}});
        copies_.push_back({std::string(source),std::string(name),std::string(parent)});ButtonText();RefreshColours();
    }
    void ReparentControl(std::string_view name,std::string_view parent)override{
        const auto keep=weak_from_this().lock();
        Open();PointerCancel();session_.ReparentControl("controls",name,parent);parents_[std::string(name)]=parent;
    }
    void BindInput(std::function<void(const portable::ControlPointerEvent&)> f)override{input_=std::move(f);}
    void BindPointerRelease(std::function<void(const portable::ControlPointerEvent&)> f)override{release_input_=std::move(f);}
    void BindPointerPress(std::function<void(const portable::ControlPointerEvent&)> f)override{press_input_=std::move(f);}
    void BindOrderChanged(std::function<void()> f)override{order_changed_=std::move(f);}
    void OrderChanged()override{const auto keep=weak_from_this().lock();if(Presented()&&order_changed_){const auto callback=order_changed_;callback();}}
    void SetTextFormatting(std::string_view n,unsigned h,unsigned v)override{if(h>2||v>2)throw std::invalid_argument("source text formatting");auto& c=state_.controls[std::string(n)];c.text_format=std::array{h,v};if(state_.document_open)Apply(std::string(n),c);}
    void SetClipped(std::string_view n,bool v)override{auto& c=state_.controls[std::string(n)];c.clipped=v;if(state_.document_open)Apply(std::string(n),c);}
    void SetTextWrapping(std::string_view n,bool v)override{auto& c=state_.controls[std::string(n)];c.text_wrapping=v;if(state_.document_open&&rich_.contains(std::string(n)))PrepareRich(std::string(n),c);}
    std::array<float,2> TextExtent(std::string_view n)override{Open();const auto name=std::string(n);if(!rich_.contains(name))throw std::invalid_argument("text extent requires source rich text control");PrepareRich(name,state_.controls[name]);return rich_.at(name)->TextExtent();}
    void SetPresented(bool v)override{
        const auto keep=weak_from_this().lock();
        PointerCancel();
        ++choice_revision_;
        if(v){
            if(activated_)activated_();
            Open();
#ifdef __ANDROID__
            // A sibling page can render the shared context before our first Update.
            RouteBattlePage();
#endif
            state_.presented=true;
            session_.SetPageVisible("controls",true);
            session_.Document("controls").PullToFront();
        }else{
            state_.presented=false;
            rich_.clear();
            lists_.clear();
            for(auto& [name,p]:precise_)for(auto& mask:p.masks)mask.reset();
            if(state_.document_open){
                session_.Close("controls");
                context_.Update();
                state_.document_open=false;
            }
        }
    }
    bool Presented()const noexcept override{return state_.presented;}
    void SetRootTopDocked(bool top){
        auto& root=E("Root");
        if(top){
            root.SetProperty("top","0dp");
            root.SetProperty("bottom","auto");
        }else{
            root.RemoveProperty("top");
            root.RemoveProperty("bottom");
        }
    }
    void SetPosition(std::string_view n,std::array<float,2> position)override{if(!std::isfinite(position[0])||!std::isfinite(position[1]))throw std::invalid_argument("source control position");auto& c=state_.controls[std::string(n)];c.position=position;if(state_.document_open)Apply(std::string(n),c);}
    void SetSize(std::string_view n,std::array<float,2> size)override{if(!std::isfinite(size[0])||!std::isfinite(size[1])||size[0]<0||size[1]<0)throw std::invalid_argument("source control size");if(root_maximum_&&n==limited_root_){const auto parent=ParentSize(n);const auto& limit=*root_maximum_;size[0]=std::min(size[0],limit[0]*parent[0]+limit[1]);size[1]=std::min(size[1],limit[2]*parent[1]+limit[3]);}const std::string name(n);auto& c=state_.controls[name];c.size=size;if(state_.document_open){Apply(name,c);if(frame_windows_.contains(name))RelayoutFrameChildren(name);}}
    portable::TextWindowSnapshot FormattedTextSnapshot(std::string_view name)const override{
        if(!state_.document_open)return {};
        const auto found=rich_.find(std::string(name));
        if(found!=rich_.end())return found->second->Snapshot();
        if(!plain_text_.contains(std::string(name)))throw std::invalid_argument("snapshot requires text control");
        context_.Update();auto& element=E(name);
        portable::TextWindowSnapshot result;result.visible=state_.presented&&element.IsVisible();result.layout=layout_;
        result.viewport_width=element.GetClientWidth();result.viewport_height=element.GetClientHeight();
        result.content_height=element.GetScrollHeight();result.scroll=element.GetScrollTop();
        result.maximum=std::max(0.f,result.content_height-result.viewport_height);
        return result;
    }
    void SetTextScroll(std::string_view name,float position)override{
        if(!std::isfinite(position))throw std::invalid_argument("invalid formatted text scroll");
        if(!state_.document_open)return;
        if(const auto text=rich_.find(std::string(name));text!=rich_.end()){text->second->Scroll(position-text->second->Snapshot().scroll);return;}
        if(!plain_text_.contains(std::string(name)))throw std::invalid_argument("scroll requires text control");
        context_.Update();auto& element=E(name);element.SetScrollTop(std::clamp(position,0.f,std::max(0.f,element.GetScrollHeight()-element.GetClientHeight())));
    }
    void SetText(std::string_view n,std::string_view t)override{auto& c=state_.controls[std::string(n)];if(c.text&&*c.text==t)return;c.text=t;if(state_.document_open)Apply(std::string(n),c,true);}
    void SetVariant(std::string_view name,unsigned value)override{if(state_.document_open)ApplyVariant(name,value);state_.controls[std::string(name)].variant=value;}
    void SetBitmapFont(std::string_view n,std::string_view font,unsigned horizontal,unsigned vertical)override{if(horizontal>2||vertical>2)throw std::invalid_argument("bitmap text format");auto& c=state_.controls[std::string(n)];c.bitmap_font=font;c.bitmap_format={horizontal,vertical};if(state_.document_open)Apply(std::string(n),c,true);}
    void SetRoleLevel(std::string_view n,int level)override{auto& c=state_.controls[std::string(n)];c.role_level=level;if(state_.document_open)Apply(std::string(n),c,true);}
    void SetBackgroundImage(std::string_view n,std::optional<portable::UiImage> image)override{auto& c=state_.controls[std::string(n)];c.background_image=image?OriginalImageUri(*image):"";if(state_.document_open)Apply(std::string(n),c);}
    void SetImage(std::string_view n,std::optional<portable::UiImage> image)override{auto& c=state_.controls[std::string(n)];c.image=image?OriginalImageUri(*image):"";c.image_size=image?std::optional{std::array{image->logical_width,image->logical_height}}:std::nullopt;if(state_.document_open)Apply(std::string(n),c);}
    void SetImageFormatting(std::string_view n,unsigned horizontal,unsigned vertical)override{if(horizontal>3||vertical>3)throw std::invalid_argument("source image formatting");auto& c=state_.controls[std::string(n)];c.image_format=std::array{horizontal,vertical};if(state_.document_open)FormatImage(std::string(n),c);}
    void SetSequence(std::string_view n,std::string_view sequence)override{auto& c=state_.controls[std::string(n)];c.sequence=sequence;if(state_.document_open)E(n).SetAttribute("data-sequence",std::string(sequence));}
    void SetImageColour(std::string_view n,std::array<float,4> value)override{for(const auto channel:value)if(!std::isfinite(channel)||channel<0||channel>1)throw std::invalid_argument("control image colour");auto& c=state_.controls[std::string(n)];c.image_colour=value;if(state_.document_open)Apply(std::string(n),c);}
    void SetButtonImages(std::string_view n,const std::array<portable::UiImage,4>& images)override{auto& c=state_.controls[std::string(n)];std::array<std::string,4> uris;for(unsigned i=0;i<4;++i)uris[i]=OriginalImageUri(images[i]);c.button_images=std::move(uris);c.button_image_overrides={};if(state_.document_open){Apply(std::string(n),c);RefreshColours();}}
    void SetButtonImage(std::string_view n,unsigned state,const portable::UiImage& image)override{if(state>=4)throw std::out_of_range("source button image state");auto& c=state_.controls[std::string(n)];c.button_image_overrides[state]=OriginalImageUri(image);if(state_.document_open){Apply(std::string(n),c);RefreshColours();}}
    void SetTextColour(std::string_view n,std::uint32_t colour)override{auto& c=state_.controls[std::string(n)];std::array<std::uint32_t,4> values;values.fill(colour);c.text_colours=values;if(state_.document_open)Apply(std::string(n),c);}
    void CopyNormalToHoverTextColour(std::string_view n)override{auto& c=state_.controls[std::string(n)];auto colours=c.text_colours.value_or(source_colours_.at(std::string(n)));colours[1]=colours[0];c.text_colours=colours;if(state_.document_open)Apply(std::string(n),c);}
    void SetInputBlocker(std::string_view n,bool v)override{auto& c=state_.controls[std::string(n)];c.blocks_pointer=v;if(state_.document_open)E(n).SetProperty("pointer-events",v?"auto":"none");}
    void SetAlwaysOnTop(std::string_view n,bool v)override{auto& c=state_.controls[std::string(n)];c.topmost=v;if(state_.document_open){E(n).SetProperty("z-index",v?"5":"0");if(n==source_root_)session_.Document("controls").SetProperty("z-index",v?"100":"0");}}
    void SetVisible(std::string_view n,bool v)override{const auto keep=weak_from_this().lock();auto& c=state_.controls[std::string(n)];c.visible=v;if(state_.document_open){session_.SetVisible("controls",n,v);CancelUnavailableLists();CancelUnavailableGesture();}}
    bool IsVisible(std::string_view n,bool recursive)override{if(!state_.document_open)return false;auto* e=&E(n);do{if(!e->IsVisible())return false;e=e->GetParentNode();}while(recursive&&e);return true;}
    void SetEnabled(std::string_view n,bool v)override{const auto keep=weak_from_this().lock();auto& c=state_.controls[std::string(n)];c.enabled=v;if(state_.document_open){session_.SetEnabled("controls",n,v);Apply(std::string(n),c);RefreshColours();CancelUnavailableLists();CancelUnavailableGesture();}}
    bool IsEnabled(std::string_view n)override{return state_.document_open&&!E(n).IsPseudoClassSet("disabled");}
    void SetSelected(std::string_view n,bool v)override{auto& c=state_.controls[std::string(n)];c.selected=v;if(state_.document_open){E(n).SetClass("chosen",v);RefreshColours();}}
    void SetHighlighted(std::string_view n,bool v)override{auto& c=state_.controls[std::string(n)];c.highlighted=v;if(state_.document_open){E(n).SetPseudoClass("focus",v);RefreshColours();}}
    bool IsSelected(std::string_view n)const override{const auto i=state_.controls.find(std::string(n));return i!=state_.controls.end()&&i->second.selected.value_or(false);}
    std::array<float,4> Rectangle(std::string_view n)override{return MeasuredRectangle(n,false);}
    std::array<float,4> PhysicalRectangle(std::string_view n)override{return MeasuredRectangle(n,true);}
    std::array<float,2> RelativeSize(std::string_view n)override{Open();auto& e=E(n);auto* parent=e.GetParentNode();return {Pixels(e,"width")/Pixels(*parent,"width"),Pixels(e,"height")/Pixels(*parent,"height")};}
    std::array<float,2> RelativePosition(std::string_view n)override{Open();auto& e=E(n);auto* parent=e.GetParentNode();return {Pixels(e,"left")/Pixels(*parent,"width"),Pixels(e,"top")/Pixels(*parent,"height")};}
    std::array<float,2> ParentSize(std::string_view n)override{Open();auto* parent=E(n).GetParentNode();return {Pixels(*parent,"width"),Pixels(*parent,"height")};}
    std::string HitControl(float x,float y)override{if(!Presented())return {};
#ifdef __ANDROID__
        if(lowerScreen_ && layout_!="CombatMainWindow")return {};
#endif
        const auto px=x_,py=y_;x_=x;y_=y;auto hit=Hit();x_=px;y_=py;return hit;}
    portable::ControlPageSnapshot Snapshot()const override{return state_;}
    void SetListColumn(std::string_view n,std::string_view title,float width,bool header)override{if(!std::isfinite(width)||width<=0||width>1)throw std::invalid_argument("source list column fraction");auto& s=list_state_.at(std::string(n));if(s.columns.empty()&&s.title==title&&s.column_fraction==width&&s.header==header)return;s.title=title;s.column_fraction=width;s.header=header;s.columns.clear();if(state_.document_open){const auto list=lists_.at(std::string(n));list->RebuildRows();}}
    void SetListColumns(std::string_view n,std::span<const portable::ControlListColumn> columns,bool header)override{
        if(columns.empty())throw std::invalid_argument("source list requires columns");
        float total{};for(const auto& c:columns){if(!std::isfinite(c.fraction)||c.fraction<=0||c.fraction>1)throw std::invalid_argument("source list column fraction");total+=c.fraction;}if(total>1.001f)throw std::invalid_argument("source list column extent");
        if(state_.document_open){const auto list=lists_.at(std::string(n));list->PointerCancel();}auto& s=list_state_.at(std::string(n));s.columns.assign(columns.begin(),columns.end());s.header=header;
        if(state_.document_open){const auto list=lists_.at(std::string(n));list->RebuildRows();}
    }
    void SetListRows(std::string_view n,std::span<const portable::ControlListRow> rows,bool preserve)override{auto& s=list_state_.at(std::string(n));
        if(!preserve&&state_.document_open){const auto list=lists_.at(std::string(n));list->PointerCancel();}
        if(preserve){if(rows.size()!=s.rows.size())throw std::invalid_argument("preserve source list row identities");for(unsigned i=0;i<rows.size();++i)if(rows[i].key!=s.rows[i].key)throw std::invalid_argument("preserve source list row identities");}
        s.rows.assign(rows.begin(),rows.end());if(!preserve){s.hover=s.selected=-1;s.scroll=0;}if(state_.document_open){const auto list=lists_.at(std::string(n));list->RebuildRows(preserve);}}
    portable::ControlListSnapshot ListSnapshot(std::string_view n)override{return list_state_.at(std::string(n));}
    void SetListHover(std::string_view n,int row,bool ensure)override{Open();const auto list=lists_.at(std::string(n));list->SetHover(row,ensure);}
    void SetListSelected(std::string_view n,int row)override{auto& state=list_state_.at(std::string(n));if(row<-1||row>=int(state.rows.size()))throw std::out_of_range("source list selected row");state.selected=row;if(state_.document_open)lists_.at(std::string(n))->SetSelected(row);}
    void SetListScroll(std::string_view n,float v)override{Open();lists_.at(std::string(n))->SetScroll(v);}
    void ScrollListRow(std::string_view n,unsigned row,bool top)override{Open();lists_.at(std::string(n))->ScrollRow(row,top);}
    void SetFileImage(std::string_view n,std::optional<std::string> path)override{if(!path){SetImage(n,{});return;}auto bytes=assets_.Read(*path);lodepng::State png;unsigned w{},h{};if(lodepng_inspect(&w,&h,&png,bytes.data(),bytes.size())||!w||!h||w>4096||h>4096)throw std::runtime_error("source control PNG dimensions");SetImage(n,portable::UiImage{*path,0,0,int(w),int(h),float(w),float(h)});}
    void Update(float elapsed)override{if(!std::isfinite(elapsed)||elapsed<0)throw std::invalid_argument("control page time");if(!Presented())return;
#ifdef __ANDROID__
        RouteBattlePage();
#endif
        const auto s=context_.GetDimensions();session_.Resize(s.x,s.y);session_.AdvanceTime(elapsed);const auto lists=lists_;for(const auto& [name,list]:lists){if(!Presented())return;list->Update(elapsed);if(!Presented())return;list->Build();}context_.Update();}
    void Draw(float elapsed)override{if(Presented()){Update(elapsed);context_.Render();}}
    void PointerMove(float x,float y)override{if(!Presented())return;if(!std::isfinite(x)||!std::isfinite(y))throw std::invalid_argument("control page pointer");x_=x;y_=y;
        if(frame_input_.Active()){
            const auto name=frame_input_.Name();if(!GestureAvailable(name)){PointerCancel();return;}
            const auto rect=frame_input_.Move(x,y);SetPosition(name,{rect[0],rect[1]});if(frame_input_.Resizing())SetSize(name,{rect[2],rect[3]});
        }
        Filter();const auto size=context_.GetDimensions();const auto pixel=UiViewport(size.x,size.y).ToPixels(x,y);context_.ProcessMouseMove(int(pixel[0]),int(pixel[1]),0);ChoiceEvents();hover_=Hit();RefreshColours();const auto lists=lists_;for(const auto& [name,list]:lists)if(Presented()&&IsVisible(name,true)&&IsEnabled(name)){const auto r=Rectangle(name);list->PointerMove(x-r[0],y-r[1],hover_==name);}
        if(!Presented())return;for(auto& [name,text]:rich_)if(IsEnabled(name)&&IsVisible(name,true))text->PointerMove(x,y);if(!lists_.contains(hover_))Emit(portable::ControlPointerEvent::Kind::move,hover_);}
    void PointerDown()override{
        const auto keep=weak_from_this().lock();if(!Presented()||down_)return;pressed_=Hit();down_=true;
        try{
            if(press_input_&&!pressed_.empty()&&IsEnabled(pressed_)&&IsVisible(pressed_,true)){
                const auto callback=press_input_;callback({portable::ControlPointerEvent::Kind::press,pressed_,x_,y_});
            }
            if(!Presented()||!down_)return;
            if(const auto frame=frame_windows_.find(pressed_);frame!=frame_windows_.end()){
                const auto rectangle=Rectangle(pressed_);
                const std::array<float,4> local{Pixels(E(pressed_),"left"),Pixels(E(pressed_),"top"),Pixels(E(pressed_),"width"),Pixels(E(pressed_),"height")};
                if(frame_input_.Begin(pressed_,frame->second,rectangle,local,{x_,y_},ParentSize(pressed_)))return;
            }
            if(gesture_input_&&!pressed_.empty()&&E(pressed_).IsClassSet("button")){
                if(!GestureAvailable(pressed_)){pressed_.clear();down_=false;return;}
                gesture_control_=pressed_;Gesture(portable::ControlGestureEvent::Phase::press,gesture_control_);
            }
            if(!Presented()||!down_)return;
            const auto lists=lists_;for(const auto& [name,list]:lists)if(Presented()&&name==pressed_&&IsEnabled(name)&&IsVisible(name,true))list->PointerDown();
            if(!Presented()||!down_)return;
            for(auto& [name,text]:rich_)if(IsEnabled(name)&&IsVisible(name,true))text->PointerDown();
            context_.ProcessMouseButtonDown(0,0);ChoiceEvents();if(state_.document_open)RefreshColours();
        }catch(...){const auto error=std::current_exception();try{PointerCancel();}catch(...){}std::rethrow_exception(error);}
    }
    void PointerUp()override{
        const auto keep=weak_from_this().lock();
        if(frame_input_.Active()){frame_input_.Cancel();pressed_.clear();down_=false;return;}
        if(Presented()){
            const auto hit=HitIncludingDisabled();
            if(source_buttons_.contains(hit)&&!GestureAvailable(hit))Feedback(hit,SoundEvent::ClickDenied);
        }
        // Dragging the scroll thumb across a button is not a press on it.
        if(Presented()&&release_input_){
            const auto hit=Hit();
            const bool fromScroll=MobileUiEnabled() && hit!=pressed_ &&
                (lists_.contains(pressed_) || rich_.contains(pressed_));
            if(!fromScroll && !hit.empty() && IsEnabled(hit) && IsVisible(hit,true)){
                const auto callback=release_input_;
                callback({portable::ControlPointerEvent::Kind::activate,hit,x_,y_});
            }
        }
        if(!down_)return;
        const auto hit=Hit(),pressed=std::exchange(pressed_,{}),gesture=std::exchange(gesture_control_,{});down_=false;
        const auto revision=gesture_binding_revision_;
        std::exception_ptr error;const auto lists=lists_;for(const auto& [name,list]:lists)try{list->PointerUp();}catch(...){if(!error)error=std::current_exception();}
        try{
            if(Presented())for(auto& [name,text]:rich_)text->PointerUp();
            context_.ProcessMouseButtonUp(0,0);ChoiceEvents();if(state_.document_open)RefreshColours();
            if(!error&&Presented()&&!pressed.empty()&&pressed==hit&&!lists_.contains(hit))Emit(portable::ControlPointerEvent::Kind::activate,hit);
        }catch(...){if(!error)error=std::current_exception();}
        // Original PushButton invokes Clicked before MouseButtonUp. Activation
        // may close the document; still finish this capture, never next frame.
        try{if(revision==gesture_binding_revision_)Gesture(portable::ControlGestureEvent::Phase::release,gesture);}catch(...){if(!error)error=std::current_exception();}
        if(error)std::rethrow_exception(error);
    }
    void PointerContext()override{const auto keep=weak_from_this().lock();if(!Presented())return;const auto hit=Hit();if(!hit.empty())Emit(portable::ControlPointerEvent::Kind::context,hit);}
    void PointerCancel()override{
        frame_input_.Cancel();
        const auto keep=weak_from_this().lock();hover_.clear();pressed_.clear();const auto gesture=std::exchange(gesture_control_,{});const auto down=std::exchange(down_,false);
        std::exception_ptr error;const auto lists=lists_;for(const auto& [name,list]:lists)try{list->PointerCancel();}catch(...){if(!error)error=std::current_exception();}
        for(auto& [name,text]:rich_)text->PointerCancel();if(state_.document_open)RefreshColours();
        if(down){if(state_.document_open)session_.SetPageVisible("controls",false);context_.ProcessMouseButtonUp(0,0);session_.DrainEvents();if(state_.document_open)session_.SetPageVisible("controls",state_.presented);}
        try{Gesture(portable::ControlGestureEvent::Phase::cancel,gesture);}catch(...){if(!error)error=std::current_exception();}
        if(error)std::rethrow_exception(error);
    }
    void Scroll(float v)override{if(!Presented())return;const auto hit=Hit();if(auto i=lists_.find(hit);i!=lists_.end()&&IsEnabled(hit)&&IsVisible(hit,true)){i->second->Scroll(v);return;}if(auto i=rich_.find(hit);i!=rich_.end()&&IsEnabled(hit)&&IsVisible(hit,true)){i->second->Scroll(v);return;}if(plain_text_.contains(hit)){auto& e=E(hit);e.SetScrollTop(std::max(0.f,e.GetScrollTop()-v*60.f));}}
};
}
#ifdef __ANDROID__
void DrawSecondarySelector(portable::ControlPageView& view){
    dynamic_cast<ControlPage&>(view).DrawSecondary();
}
#endif
std::shared_ptr<portable::ControlPageView> CreateControlPageView(Rml::Context& c,std::string root,portable::UiReader reader,std::string layout,std::function<void()> activated,RootSizing sizing){return std::make_shared<ControlPage>(c,std::move(root),std::move(reader),std::move(layout),std::move(activated),sizing);}
void SetControlPageRootTopDocked(portable::ControlPageView& view,bool top){
    dynamic_cast<ControlPage&>(view).SetRootTopDocked(top);
}
}
