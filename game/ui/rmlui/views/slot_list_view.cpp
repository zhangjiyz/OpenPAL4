#include "ui/rmlui/views/viewport.h"
#include "ui/rmlui/views/slot_list_view.h"
#include "ui/rmlui/views/session.h"
#include "button_feedback.h"
#include "ui/rmlui/views/numbered_row.h"
#include "ui/rmlui/views/original_image.h"
#include "ui/game/tutorial_assets.h"
#include "mobile_scroll_controls.h"
#include <RmlUi/Core.h>
#include <tinyxml.h>
#include <lodepng.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>

namespace pal4::rmlui {
namespace {
std::string Box(float x,float y,float w,float h){return "position:absolute;left:"+std::to_string(x)+"dp;top:"+std::to_string(y)+"dp;width:"+std::to_string(w)+"dp;height:"+std::to_string(h)+"dp;";}
class SlotList final:public portable::SlotListView,public std::enable_shared_from_this<SlotList> {
    Rml::Context& context_;std::string root_;portable::SlotListKind kind_;Session owned_session_;Session& session_;bool embedded_{};std::function<void(unsigned)> command_;std::string page_,page_button_,mask_,mask_label_;portable::DialogAssets assets_;portable::UiReader reader_;
    INumberedListRenderDataRuntime* data_{};RowTextCodec codec_;
    std::function<void(portable::SlotListEvent)> input_;
    std::function<void()> activated_;
    std::function<void(SoundEvent)> feedback_;
    std::uint64_t input_revision_{};
    int selected_row_{-1};
    void Feedback(SoundEvent event){const auto callback=feedback_;if(callback)callback(event);}
    std::vector<portable::UiImage> images_{portable::UiImage{}};
    std::map<std::string,unsigned> keys_;std::map<std::string,portable::UiImage> skin_;
    std::vector<NumberedRowData> rows_;std::array<std::string,10> labels_{};
    portable::SlotListSnapshot state_;bool opened_{},presented_{},down_{},bar_down_{},drag_{};
    int hot_{},pressed_{};
    float pointer_x_{},pointer_y_{},drag_offset_{},list_width_{},list_height_{};bool dirty_=true;
    void Open(){if(opened_)return;const auto size=context_.GetDimensions();session_.Resize(size.x,size.y);
        selected_row_=-1;
        if(!embedded_)session_.Open(page_,root_+(kind_==portable::SlotListKind::load?"/layouts/LoadWindow.rml":"/layouts/SaveWindow.rml"));opened_=true;if(!embedded_)session_.SetPageVisible(page_,false);
        auto& list=session_.Element(page_,"List");list.SetClass("list",false);list.SetProperty("overflow","hidden");list.SetProperty("pointer-events","auto");
        list_width_=P(list,"width");list_height_=P(list,"height");state_.area={24,list_height_-2,2,list_width_-32};state_.page_size=state_.area[1]-state_.area[0];dirty_=true;
        for(unsigned i=0;i<labels_.size();++i)if(!labels_[i].empty())SetPageLabel(int(i),labels_[i]);
        SetPage(state_.page); // A new parent document starts with the source mask parent; replay the chosen page.
    }
    Rml::Element& E(std::string_view name){Open();return session_.Element(page_,name);}
    std::string Uri(unsigned key){return OriginalImageUri(images_.at(key));}
    void DropThumbnails(){for(const auto& [name,key]:keys_)if(name.starts_with("save/"))(void)Rml::ReleaseTexture(Uri(key));}
    float P(Rml::Element& e,const char* name){const auto* p=e.GetLocalProperty(name);if(!p||p->unit!=Rml::Unit::DP)throw std::runtime_error("slot list requires source design pixels");return p->Get<float>();}
    float Maximum() const{return std::max(0.f,float(rows_.size())*state_.row_height-state_.page_size);}
    std::array<float,2> Origin(){context_.Update();const auto p=E("List").GetAbsoluteOffset(Rml::BoxArea::Border);const auto size=context_.GetDimensions();return UiViewport(size.x,size.y).ToSource(p.x,p.y);}
    struct Bar{float up,down,track,thumb,top;};
    Bar Geometry(){const float up=skin_.at("UpButtonNormalImage").logical_height,down=skin_.at("DownButtonNormalImage").logical_height;
        const float track=list_height_-2-up-down;const auto& image=skin_.at("ThumbNormalImage");
        const float thumb=detail::ScrollThumbLength(track,32*image.logical_height/image.logical_width);
        return {up,down,track,thumb,up+(Maximum()>0?(track-thumb)*state_.scroll/Maximum():0)};}
    std::string Img(const portable::UiImage& image,float x,float y,float w,float h){return "<img src=\""+OriginalImageUri(image)+"\" style=\""+Box(x,y,w,h)+"pointer-events:none;\"/>";}
    const portable::UiImage& ButtonImage(const char* name,int part){return skin_.at(std::string(name)+(bar_down_&&pressed_==part?"PushedImage":hot_==part?"HighlightImage":"NormalImage"));}
    void Build(){
        if(!opened_||!dirty_||!data_||!codec_)return;
        std::string body;const auto& a=state_.area;
        for(unsigned i=0;i<rows_.size();++i){auto row=rows_[i];row.hovered=int(i)==state_.hover;
            body+="<div data-row=\""+std::to_string(i)+"\" style=\""+Box(0,float(i)*state_.row_height-state_.scroll+1,a[3]-a[2],state_.row_height)+"pointer-events:auto;\">"+
                NumberedRowMarkup(row,a[3]-a[2],state_.row_height,*data_,[&](unsigned key){return Uri(key);},codec_)+"</div>";
        }
        std::string markup="<div style=\""+Box(a[2],a[0],a[3]-a[2],state_.page_size)+"overflow:hidden;clip:always;pointer-events:auto;\">"+body+"</div>";
        const auto bar=Geometry();const float x=list_width_-32;
        markup+=Img(skin_.at("BodyImage"),x,std::floor(bar.up*.5f+.5f),32,list_height_-2);
        markup+=Img(ButtonImage("UpButton",1),x,0,32,bar.up);
        markup+=Img(ButtonImage("DownButton",2),x,list_height_-2-bar.down,32,bar.down);
        const std::string prefix=hot_==3||pressed_==3?"ThumbHighlight":"ThumbNormal";
        const auto& top=skin_.at(prefix+"TopImage");const auto& bottom=skin_.at(prefix+"BottomImage");
        const float cap=std::min({top.logical_height,bottom.logical_height,bar.thumb*.5f});
        markup+=Img(top,x,bar.top,32,cap);markup+=Img(skin_.at(prefix+"MiddleImage"),x,bar.top+cap,32,std::max(0.f,bar.thumb-2*cap));
        markup+=Img(bottom,x,bar.top+bar.thumb-cap,32,cap);
        E("List").SetInnerRML(markup);
        dirty_=false;
    }
    void Events(){
        const auto keep=weak_from_this().lock();const auto revision=input_revision_;
        for(const auto& e:session_.DrainEvents()){
            if(revision!=input_revision_)break;
            if(e.type!="click"||!opened_)continue;
            const bool button=detail::SourceFeedbackButton(session_,page_,e.control);
            const bool row=e.control=="List"&&e.row>=0&&e.row<int(rows_.size());
            if(embedded_&&command_){constexpr const char* names[]{"BtnSaveData","BtnLoadData","BtnSystemSetting","BtnExit"};for(unsigned i=0;i<4;++i)if(e.control==names[i]){const auto callback=command_;callback(i);break;}}
            if(input_){const auto callback=input_;
                if(e.control=="BtnClose")callback({portable::SlotListEvent::Kind::close,0});
                else if(e.control.starts_with(page_button_))callback({portable::SlotListEvent::Kind::page,std::stoi(e.control.substr(page_button_.size()))});
                else if(row)callback({portable::SlotListEvent::Kind::row,e.row});
            }
            if(button)Feedback(SoundEvent::Clicked);
            else if(row&&selected_row_>=0)Feedback(SoundEvent::SelectionChanged);
        }
    }
public:
    SlotList(Rml::Context& context,std::string root,portable::UiReader reader,std::function<void()> activated,portable::SlotListKind kind,Session* borrowed=nullptr,std::function<void(unsigned)> command={},std::function<void(SoundEvent)> feedback={}):context_(context),root_(std::move(root)),kind_(kind),owned_session_(context,root_),session_(borrowed?*borrowed:owned_session_),embedded_(borrowed!=nullptr),command_(std::move(command)),page_(embedded_?"system":"load"),page_button_(embedded_?"BtnData":"BtnLoad"),mask_(embedded_?"ImgDataMask":"ImgSelectMask"),mask_label_(embedded_?"StaticDataMask":"StaticMask"),assets_(reader),reader_(std::move(reader)),activated_(std::move(activated)),feedback_(std::move(feedback)){
        Open();
        // OLMultiColumnList absolute Rect: top,bottom,left,right. The source
        // list size and native DLL oracle determine the original content area.
        auto bytes=assets_.Read(embedded_?"layouts/SystemSetting.xml":kind_==portable::SlotListKind::load?"layouts/LoadWindow.xml":"layouts/SaveWindow.xml");TiXmlDocument xml;xml.Parse(std::string(bytes.begin(),bytes.end()).c_str());
        if(xml.Error())throw std::runtime_error("invalid original LoadWindow XML");
        std::function<void(const TiXmlElement&)> visit=[&](const TiXmlElement& node){
            if(std::string_view(node.Attribute("Name"))=="List")for(const auto* p=node.FirstChildElement("Property");p;p=p->NextSiblingElement("Property")){
                const std::string_view name=p->Attribute("Name");if(!name.starts_with("olxVertScrollbar"))continue;
                std::string value=p->Attribute("Value");const auto split=value.find(" image:");
                if(!value.starts_with("set:")||split==value.npos)throw std::runtime_error("invalid original list scrollbar image");
                auto key=std::string(name.substr(16));if(key.starts_with('x'))key.erase(0,1);
                skin_[key]=portable::ResolveTutorialImage(assets_,value.substr(4,split-4),value.substr(split+7));
            }
            for(const auto* child=node.FirstChildElement("Window");child;child=child->NextSiblingElement("Window"))visit(*child);
        };visit(*xml.RootElement()->FirstChildElement("Window"));
    }
    ~SlotList() override{try{PointerCancel();if(!embedded_)session_.CloseAll();}catch(...) {}}
    void BindData(INumberedListRenderDataRuntime* data,RowTextCodec codec) override{data_=data;codec_=std::move(codec);dirty_=true;}
    void BindInput(std::function<void(portable::SlotListEvent)> input) override{PointerCancel();++input_revision_;input_=std::move(input);}
    void SetPresented(bool value) override{
        const auto keep=weak_from_this().lock();++input_revision_;
        if(!value){PointerCancel();presented_=false;if(opened_){if(!embedded_)session_.Close(page_);opened_=false;context_.Update();DropThumbnails();}return;}
        Open();if(activated_)activated_();presented_=true;if(!embedded_){session_.SetPageVisible(page_,true);session_.Document(page_).PullToFront();}
    }
    bool Presented() const noexcept override{return presented_;}
    std::uint32_t ImageKey(std::string_view set,std::string_view name) override{
        const auto key=std::string(set)+":"+std::string(name);if(auto it=keys_.find(key);it!=keys_.end())return it->second;
        const auto file=set=="gy0"?"gy_0":set=="kuang0"?"kuang_0":set=="kuang20"?"kuang2_0":"";
        if(!*file)throw std::runtime_error("unbound save-card imageset");
        images_.push_back(assets_.Image(std::string("imagesets/")+file+".imageset",std::string(name)));
        return keys_[key]=static_cast<unsigned>(images_.size()-1);
    }
    std::uint32_t Thumbnail(int slot) override{
        if(slot<0||slot>=100)throw std::invalid_argument("thumbnail slot");const auto name="save/"+std::to_string(slot)+".png";
        auto bytes=reader_(name);if(!bytes)return 0;lodepng::State png;unsigned w{},h{};
        if(lodepng_inspect(&w,&h,&png,bytes->data(),bytes->size())||!w||!h||w>4096||h>4096)throw std::runtime_error("invalid original save thumbnail");
        unsigned key{};
        if(auto it=keys_.find(name);it!=keys_.end()){key=it->second;(void)Rml::ReleaseTexture(Uri(key));images_[key]={name,0,0,int(w),int(h),float(w),float(h)};}
        else {images_.push_back({name,0,0,int(w),int(h),float(w),float(h)});key=keys_[name]=static_cast<unsigned>(images_.size()-1);}
        return key;
    }
    bool InvalidateThumbnail(int slot) override{
        if(slot<0||slot>=100)throw std::invalid_argument("thumbnail slot");
        const auto it=keys_.find("save/"+std::to_string(slot)+".png");
        if(it==keys_.end())return false;
        dirty_=true;return Rml::ReleaseTexture(Uri(it->second));
    }
    std::array<float,2> ImageExtent(unsigned key) override{const auto& image=images_.at(key);return {image.logical_width,image.logical_height};}
    void SetPageLabel(int page,std::string_view text) override{Open();labels_.at(page)=text;const auto name=page_button_+std::to_string(page);session_.SetText(page_,name,text);
        auto& button=E(name);if(auto* content=button.QuerySelector(".content")){content->SetProperty("text-align","center");content->SetProperty("line-height",std::to_string(P(button,"height"))+"dp");}}
    void SetPage(int page) override{
        if(page<0||page>=10)throw std::invalid_argument("load page");if(state_.page!=page)selected_row_=-1;state_.page=page;auto& mask=E(mask_);
        auto owned=mask.GetParentNode()->RemoveChild(&mask);E(page_button_+std::to_string(page)).AppendChild(std::move(owned));
        const float w=P(mask,"width"),h=P(mask,"height");session_.SetRectangle(page_,mask_,{-30,-25,w,h});session_.SetText(page_,mask_label_,labels_[page]);E(mask_label_).SetProperty("text-align","center");
    }
    void SetRows(std::span<const NumberedRowData> rows,float height) override{if(selected_row_>=0&&(selected_row_>=int(rows.size())||selected_row_>=int(rows_.size())||rows[selected_row_].number!=rows_[selected_row_].number))selected_row_=-1;rows_.assign(rows.begin(),rows.end());state_.rows=unsigned(rows_.size());state_.row_height=height;state_.scroll=std::clamp(state_.scroll,0.f,Maximum());dirty_=true;if(rows.empty()&&opened_){E("List").SetInnerRML("");context_.Update();DropThumbnails();}}
    void SetHover(int row,bool ensure) override{if(row<-1||row>=int(rows_.size()))throw std::out_of_range("load hovered row");state_.hover=row;
        if(ensure&&row>=0){const float top=row*state_.row_height,bottom=top+state_.row_height;if(top<state_.scroll)state_.scroll=top;else if(bottom>state_.scroll+state_.page_size)state_.scroll=bottom-state_.page_size;}
        state_.scroll=std::clamp(state_.scroll,0.f,Maximum());dirty_=true;
        // The system menu shares its document with other views. A prompt or
        // dialogue can submit that context without going through Draw().
        // Page binding and keyboard navigation finish with ensure=true;
        // pointer motion already builds after updating the scrollbar.
        if(embedded_ && presented_ && ensure)Build();
    }
    void SetScroll(float scroll) override{if(!std::isfinite(scroll))throw std::invalid_argument("load scroll");state_.scroll=std::clamp(scroll,0.f,Maximum());dirty_=true;}
    portable::SlotListSnapshot Snapshot() const override{auto result=state_;result.document_open=opened_;return result;}
    void Draw(float elapsed) override{const auto size=context_.GetDimensions();session_.Resize(size.x,size.y);Build();session_.AdvanceTime(elapsed);context_.Update();context_.Render();}
    void PointerMove(float x,float y) override{
        const auto keep=weak_from_this().lock();
        if(!presented_)return;if(!std::isfinite(x)||!std::isfinite(y))throw std::invalid_argument("invalid load pointer");
        pointer_x_=x;pointer_y_=y;Build();const auto origin=Origin();const float px=x-origin[0],py=y-origin[1];
        if(drag_){const auto g=Geometry();if(g.track>g.thumb)SetScroll((py-g.up-drag_offset_)/(g.track-g.thumb)*Maximum());}
        if(MobileUiEnabled() && bar_down_){Build();return;}
        if(!drag_&&px>=state_.area[2]&&px<state_.area[3]&&py>=state_.area[0]&&py<state_.area[1]&&!rows_.empty()){
            const int row=int((py-state_.area[0]+state_.scroll)/state_.row_height);if(row>=0&&row<int(rows_.size())&&row!=state_.hover)SetHover(row,false);
        }
        int hot{};if(px>=list_width_-32&&px<list_width_&&py>=0&&py<list_height_-2){const auto g=Geometry();hot=py<g.up?1:py>=list_height_-2-g.down?2:detail::ScrollThumbHit(py,g.top,g.thumb)?3:4;}
        if(hot!=hot_){hot_=hot;dirty_=true;}
        Build();const auto size=context_.GetDimensions();const auto pixel=UiViewport(size.x,size.y).ToPixels(x,y);
        context_.Update();context_.ProcessMouseMove(int(pixel[0]),int(pixel[1]),0);Events();
    }
    void PointerDown() override{const auto keep=weak_from_this().lock();if(!presented_||down_)return;down_=true;const auto origin=Origin();const float x=pointer_x_-origin[0],y=pointer_y_-origin[1];
        if(x>=list_width_-32&&x<list_width_&&y>=0&&y<list_height_-2){bar_down_=true;pressed_=hot_;dirty_=true;const auto g=Geometry();
            if(y<g.up)Scroll(-std::max(1.f,state_.page_size/10));else if(y>=list_height_-2-g.down)Scroll(std::max(1.f,state_.page_size/10));
            else if(detail::ScrollThumbHit(y,g.top,g.thumb)){drag_=true;drag_offset_=y-g.top;}else Scroll(y<g.top?-state_.page_size:state_.page_size);return;}
        if(x>=state_.area[2]&&x<state_.area[3]&&y>=state_.area[0]&&y<state_.area[1]){
            const auto row=state_.row_height>0?int((y-state_.area[0]+state_.scroll)/state_.row_height):-1;
            selected_row_=row>=0&&row<int(rows_.size())?row:-1;
        }
        context_.ProcessMouseButtonDown(0,0);Events();}
    void PointerUp() override{const auto keep=weak_from_this().lock();if(MobileUiEnabled() && bar_down_){PointerCancel();return;}if(presented_&&opened_&&detail::DisabledFeedbackButton(context_,session_,page_,pointer_x_,pointer_y_))Feedback(SoundEvent::ClickDenied);if(!down_)return;down_=false;drag_=false;if(bar_down_){bar_down_=false;pressed_=0;dirty_=true;return;}context_.ProcessMouseButtonUp(0,0);Events();}
    void PointerCancel() override{if(hot_||pressed_){hot_=pressed_=0;dirty_=true;}if(!down_)return;down_=false;drag_=false;if(bar_down_){bar_down_=false;return;}session_.SetPageVisible(page_,false);context_.ProcessMouseButtonUp(0,0);session_.DrainEvents();session_.SetPageVisible(page_,embedded_||presented_);}
    void Scroll(float delta) override{
        SetScroll(state_.scroll+delta);
        if(embedded_ && presented_)Build();
    }
};
}
std::shared_ptr<portable::SlotListView> CreateSystemSlotListPanel(Rml::Context& context,Session& session,std::string root,portable::UiReader reader,std::function<void(unsigned)> command,std::function<void(SoundEvent)> feedback){return std::make_shared<SlotList>(context,std::move(root),std::move(reader),std::function<void()>{},portable::SlotListKind::load,&session,std::move(command),std::move(feedback));}
std::shared_ptr<portable::SlotListView> CreateSystemSlotListPanel(Rml::Context& context,Session& session,std::string root,portable::UiReader reader,std::function<void(unsigned)> command){return CreateSystemSlotListPanel(context,session,std::move(root),std::move(reader),std::move(command),{});}
std::shared_ptr<portable::SlotListView> CreateSlotListView(Rml::Context& context,std::string root,portable::UiReader reader,std::function<void()> activated,portable::SlotListKind kind,std::function<void(SoundEvent)> feedback){return std::make_shared<SlotList>(context,std::move(root),std::move(reader),std::move(activated),kind,nullptr,std::function<void(unsigned)>{},std::move(feedback));}
std::shared_ptr<portable::SlotListView> CreateSlotListView(Rml::Context& context,std::string root,portable::UiReader reader,std::function<void()> activated,portable::SlotListKind kind){return CreateSlotListView(context,std::move(root),std::move(reader),std::move(activated),kind,{});}
}
