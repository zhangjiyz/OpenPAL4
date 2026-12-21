#include "original_font_source.h"
#include "ui/rmlui/views/control_list_viewport.h"
#include "ui/rmlui/views/session.h"
#include "ui/rmlui/views/font_metrics.h"
#include "ui/rmlui/views/original_image.h"
#include "ui/game/tutorial_assets.h"
#include "ui/game/rich_text_layout.h"
#include "mobile_scroll_controls.h"
#include "ui/game/rich_text_list_item.h"
#include <RmlUi/Core.h>
#include <tinyxml.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>
namespace pal4::rmlui {
namespace {
std::string Box(float x,float y,float w,float h){return "position:absolute;left:"+std::to_string(x)+"dp;top:"+std::to_string(y)+"dp;width:"+std::to_string(w)+"dp;height:"+std::to_string(h)+"dp;";}
std::string Colour(unsigned c){char value[10]{};std::snprintf(value,sizeof(value),"#%08x",(c<<8)|(c>>24));return value;}
float Pixel(Rml::Element& e,const char* key){const auto* p=e.GetLocalProperty(key);if(!p||p->unit!=Rml::Unit::DP)throw std::runtime_error("source list design pixels required");return p->Get<float>();}
}
class ControlListViewport::Impl final {
public:
    Session& session;portable::DialogAssets& assets;std::string name;
    portable::ControlListSnapshot& state;std::function<void(portable::ControlPointerEvent::Kind,int)> input;
    std::function<void(const portable::ControlQuantityEvent&)> quantity_input;
    struct QuantityTarget {unsigned row{},column{};SpinnerDirection direction{};bool operator==(const QuantityTarget&)const=default;};
    std::optional<QuantityTarget> quantity_hot,quantity_pressed;std::uint32_t pressed_cell_key{};
    bool quantity_repeat{},quantity_repeated{};float quantity_repeat_time{};
    std::array<std::array<portable::UiImage,4>,2> arrows;bool quantity_skin{};
    void QuantitySkin(){if(quantity_skin)return;constexpr const char* names[]{"sanjiaozuo","sanjiaoyou"};constexpr const char* states[]{"3","1","2","2"};for(unsigned i=0;i<2;++i)for(unsigned j=0;j<4;++j)arrows[i][j]=portable::ResolveTutorialImage(assets,"gy0",std::string(names[i])+states[j]);quantity_skin=true;}
    void QuantityEvent(portable::ControlQuantityEvent::Phase phase,QuantityTarget target){if(quantity_input){const auto callback=quantity_input;callback({phase,name,target.row,target.column,target.direction});}}
    const portable::QuantitySpinnerState& Quantity(QuantityTarget target){return *state.rows.at(target.row).cells.at(target.column).quantity;}
    bool QuantityEnabled(QuantityTarget target){const auto& q=Quantity(target);return target.direction==SpinnerDirection::increase?q.increase_enabled:q.decrease_enabled;}
    std::optional<QuantityTarget> HitQuantity(float px,float py,bool enabled_only=true){
        if(!eligible)return {};
        const auto row=HitRow(px,py);
        if(row<0)return {};
        const bool mobile=MobileUiEnabled();
        std::optional<QuantityTarget> nearest;
        float distance=13.f;
        for(const auto& g:state.quantities)if(g.row==unsigned(row)){
            for(unsigned i=0;i<2;++i){
                const auto& r=i?g.increase:g.decrease;
                const QuantityTarget t{g.row,g.column,i?SpinnerDirection::increase:SpinnerDirection::decrease};
                const float top=r[1]-state.scroll;
                if(px>=r[0] && px<r[0]+r[2] && py>=top && py<top+r[3]){
                    if(!enabled_only || QuantityEnabled(t))return t;
                    return {};
                }
                if(!mobile || r[2]<=0 || r[3]<=0)continue;
                // HitRow already excluded the scrollbar and neighbouring rows.
                // Leave a neutral gap between the +/- controls around the count.
                const float dx=std::max({0.f,r[0]-px,px-r[0]-r[2]});
                const float dy=std::max({0.f,top-py,py-top-r[3]});
                const bool inner=i?px<r[0]:px>=r[0]+r[2];
                if(dx>(inner?5.f:10.f) || dy>8.f)continue;
                const float d=std::hypot(dx,dy);
                if(d<distance){nearest=t;distance=d;}
                else if(d==distance)nearest.reset();
            }
        }
        if(nearest && enabled_only && !QuantityEnabled(*nearest))return {};
        return nearest;
    }
    std::string QuantityMarker(unsigned row,unsigned col){return "<!--quantity-"+std::to_string(row)+"-"+std::to_string(col)+"-->";}
    std::string QuantityMarkup(unsigned row,unsigned col){const auto& q=*state.rows.at(row).cells.at(col).quantity;std::string markup;const float lw=arrows[0][1].logical_width,rw=arrows[1][1].logical_width,h=arrows[1][1].logical_height;
        for(unsigned i=0;i<2;++i){QuantityTarget t{row,col,i?SpinnerDirection::increase:SpinnerDirection::decrease};const unsigned image=!QuantityEnabled(t)?2:down&&quantity_pressed==t&&quantity_hot==t?3:quantity_hot==t?1:0;const auto& arrow=arrows[i][image];markup+=Image(arrow,i?lw+15:0,2,i?rw:lw,arrows[i][1].logical_height);}
        markup+="<span style=\""+Box(lw,2+(h-normal.line_spacing)*.5f-1,15,normal.line_spacing)+"display:block;white-space:pre;text-align:center;font-kerning:none;line-height:"+std::to_string(normal.line_spacing)+"dp;color:#000000;pointer-events:none;\">"+EscapeText(q.text)+"</span>";return markup;}

    std::map<std::string,portable::UiImage> skin;portable::UiImage chapter_line,equipped;
    portable::DialogFontMetrics normal,bold;float baseline{},width{},height{},extent{},x{},y{},drag_offset{};
    bool use_focus_strip{};
    bool source_header{true},down{},drag{},eligible{},dirty{true};int hot{},pressed{},pressed_row{-1};
    std::vector<std::string> rows;
    Rml::Element& E(){return session.Element("controls",name);}
    Impl(Session& s,portable::DialogAssets& a,std::string layout,std::string n,portable::ControlListSnapshot& v,std::function<void(portable::ControlPointerEvent::Kind,int)> f,std::function<void(const portable::ControlQuantityEvent&)> q)
        :session(s),assets(a),name(std::move(n)),state(v),input(std::move(f)),quantity_input(std::move(q)){
        const auto bytes=assets.Read("layouts/"+layout+".xml");TiXmlDocument xml;xml.Parse(std::string(bytes.begin(),bytes.end()).c_str());if(xml.Error()||!xml.RootElement())throw std::runtime_error("source control list XML");
        const TiXmlElement* node{};std::function<void(const TiXmlElement*)> visit=[&](const TiXmlElement* p){for(;p;p=p->NextSiblingElement("Window")){if(p->Attribute("Name")&&name==p->Attribute("Name"))node=p;visit(p->FirstChildElement("Window"));}};visit(xml.RootElement()->FirstChildElement("Window"));if(!node)throw std::runtime_error("source list missing");
        for(const auto* p=node->FirstChildElement("Property");p;p=p->NextSiblingElement("Property")){
            const std::string key=p->Attribute("Name"),value=p->Attribute("Value");
            if(key=="ItemHeightExtent")extent=std::stof(value);
            if(key=="ShowHeader")source_header=value!="False";
            // This is an opaque white tint mask, not standalone row art. Smith,
            // combat stunts and items all pair it with a native focus strip.
            if(key=="olSelectionBrushImage"&&value=="set:OiramLook image:MultiListSelectionBrush"){
                use_focus_strip=true;
                continue;
            }
            const auto split=value.find(" image:");
            if(value.starts_with("set:")&&split!=value.npos)skin[key]=portable::ResolveTutorialImage(assets,value.substr(4,split-4),value.substr(split+7));
        }
        auto& e=E();width=Pixel(e,"width");height=Pixel(e,"height");e.SetClass("list",false);e.SetProperty("overflow","visible");e.SetProperty("pointer-events","auto");
        const auto font=e.GetAttribute<Rml::String>("data-font","system");const int size=int(std::lround(Pixel(e,"font-size")));const auto bytes_font=OriginalFontSource(assets,font);normal=FontMetrics("pal4-"+font,size,*bytes_font);bold=FontMetrics("pal4-systembold",size,*OriginalFontSource(assets,"systemBold"));baseline=OriginalFontBaseline(*bytes_font,size);
        equipped=portable::ResolveTutorialImage(assets,"gy0","equiped");chapter_line=portable::ResolveTutorialImage(assets,"gy0","fenglanxian");Rebuild();
    }
    const portable::UiImage& Skin(const std::string& key)const{return skin.at(key);}
    std::string Image(const portable::UiImage& image,float x,float y,float w,float h){return "<img src=\""+OriginalImageUri(image)+"\" style=\""+Box(x,y,w,h)+"pointer-events:none;\"/>";}
    struct Bar{float up,down,track,thumb,top;};
    Bar Geometry()const{const float up=Skin("olxVertScrollbarxUpButtonNormalImage").logical_height,down=Skin("olxVertScrollbarxDownButtonNormalImage").logical_height,track=height-2-up-down;const auto& image=Skin("olxVertScrollbarxThumbNormalImage");const float thumb=detail::ScrollThumbLength(track,32*image.logical_height/image.logical_width);return {up,down,track,thumb,up+(state.maximum>0?(track-thumb)*state.scroll/state.maximum:0)};}
    void Rebuild(bool preserve=false){
        if(preserve&&quantity_pressed){const auto& t=*quantity_pressed;const auto& cell=state.rows.at(t.row).cells.at(t.column);if(!cell.quantity||cell.key!=pressed_cell_key)PointerCancel();}
        if(!preserve)PointerCancel();rows.clear();state.quantities.clear();state.tops.clear();state.heights.clear();state.column_width=std::floor(width*state.column_fraction+.5f);
        state.column_widths.clear();for(const auto& c:state.columns)state.column_widths.push_back(std::floor(width*c.fraction+.5f));
        // Verified OIRAMLOOK source policies: XML ShowHeader=False uses the
        // compact list inset. Paged rich rows retain the border-only viewport.
        state.area={state.header?28.f:source_header?2.f:6.f,state.header?height+2:source_header?height-2:height+2,2,width-32};
        if(source_header&&!state.header&&state.rows.empty())state.area[1]-=22;
        state.page_size=state.area[1]-state.area[0];float top{};
        for(unsigned ri=0;ri<state.rows.size();++ri){const auto& row=state.rows[ri];state.tops.push_back(top);float h=std::ceil(normal.line_spacing)+4+extent;std::string markup;
            if(std::any_of(row.cells.begin(),row.cells.end(),[](const auto& c){return c.quantity.has_value();})){QuantitySkin();h=std::max(h,arrows[1][1].logical_height+2);}

            if(!state.columns.empty()){
                if(row.rich||row.cells.size()!=state.columns.size())throw std::invalid_argument("source list cell count");
                float x{};for(unsigned i=0;i<row.cells.size();++i){const auto& cell=row.cells[i];const float cw=state.column_widths[i];
                    std::string content="<span style=\""+Box(7,2+extent-(normal.line_spacing-baseline)*.5f,std::max(0.f,cw-14),normal.line_spacing)+"display:block;white-space:pre;font-kerning:none;line-height:"+std::to_string(normal.line_spacing)+"dp;color:"+(cell.dimmed?"#808080":"#000000")+";pointer-events:none;\">"+EscapeText(cell.text)+"</span>";
                    if(cell.quantity){const float lw=arrows[0][1].logical_width,rw=arrows[1][1].logical_width,rh=arrows[1][1].logical_height;
                        state.quantities.push_back({ri,i,{state.area[2]+x,state.area[0]+top+2,lw,arrows[0][1].logical_height},{state.area[2]+x+lw,state.area[0]+top+2,15,rh},{state.area[2]+x+lw+15,state.area[0]+top+2,rw,rh}});
                        content=QuantityMarker(ri,i);
                    }
                    if(cell.equipped)content+=Image(equipped,104,h>equipped.logical_height?(h-equipped.logical_height)*.5f-2:0,equipped.logical_width,equipped.logical_height);
                    if(cell.image){const auto& image=*cell.image;content+=Image(image,104,h>image.logical_height?(h-image.logical_height)*.5f-2:0,image.logical_width,image.logical_height);}
                    markup+="<div style=\""+Box(x,0,cw,h+1)+"overflow:hidden;clip:always;pointer-events:none;\">"+content+"</div>";x+=cw;
                }
            }else if(row.rich){const auto resolve=[&](const std::string& set,const std::string& name){const auto image=portable::ResolveTutorialImage(assets,set,name);return portable::RichTextImage{set,name,image.logical_width,image.logical_height};};const auto lines=portable::LayoutRichText(portable::DecodeDialogUtf8(row.text),normal,bold,std::max(1.f,state.column_width-20),true,resolve,0xff000000u);float y=10;
                for(const auto& line:lines){float x=10;for(const auto& run:line.runs){if(run.image){const auto image=portable::ResolveTutorialImage(assets,run.image->set,run.image->name);const float w=run.width*line.height/run.height;markup+=Image(image,x,y,w,line.height);x+=w;}else{const auto& metrics=run.bold?bold:normal;markup+="<span style=\""+Box(x,y+line.height-metrics.line_spacing-1,run.width+2,metrics.line_spacing)+"display:block;white-space:pre;font-kerning:none;line-height:"+std::to_string(metrics.line_spacing)+"dp;color:"+Colour(run.color.value_or(0xff000000u))+";font-family:"+(run.bold?std::string("pal4-systembold"):std::string("pal4-system"))+";pointer-events:none;\">"+EscapeText(portable::EncodeDialogUtf8(run.text))+"</span>";x+=run.width;}}y+=line.height+10;}
                h=RichTextListItem::PageHeight(static_cast<std::int32_t>((y+chapter_line.logical_height)/state.page_size),state.page_size);markup+=Image(chapter_line,0,h-chapter_line.logical_height,state.column_width,chapter_line.logical_height);
            }else{const auto offset=row.text_offset.value_or(std::array<float,2>{7,2+extent});markup="<span style=\""+Box(offset[0],offset[1]-(normal.line_spacing-baseline)*.5f,std::max(0.f,state.column_width-14),normal.line_spacing)+"display:block;white-space:pre;font-kerning:none;line-height:"+std::to_string(normal.line_spacing)+"dp;color:"+(row.dimmed?"#808080":"#000000")+";pointer-events:none;\">"+EscapeText(row.text)+"</span>";}
            if(row.marker){const auto& m=*row.marker;const auto& image=m.image;const float available=h-m.top_inset-image.logical_height;const float y=m.center_vertically?m.top_inset+(available>0?available*.5f+m.top:0.f):m.top;markup+=Image(image,m.left,y,image.logical_width,image.logical_height);}
            rows.push_back(std::move(markup));state.heights.push_back(h);top+=h;
        }state.maximum=std::max(0.f,top-state.page_size);state.scroll=std::clamp(state.scroll,0.f,state.maximum);dirty=true;
    }
    void Build(){if(!dirty)return;std::string body;const float w=state.area[3]-state.area[2];
        const int focus=use_focus_strip && state.hover<0?state.selected:state.hover;
        for(unsigned i=0;i<rows.size();++i){
            const float top=state.tops[i]-state.scroll,h=state.heights[i];
            if(top+h<0||top>state.page_size)continue;
            if(int(i)==focus&&skin.contains("olHoverRowImage"))body+=Image(Skin("olHoverRowImage"),0,top+2,w,h);
            if(int(i)==state.selected&&skin.contains("olSelectionBrushImage"))body+=Image(Skin("olSelectionBrushImage"),0,top+2,w,h);
            auto row_markup=rows[i];for(const auto& g:state.quantities)if(g.row==i){const auto marker=QuantityMarker(g.row,g.column);const auto at=row_markup.find(marker);if(at==row_markup.npos)throw std::logic_error("quantity markup missing");row_markup.replace(at,marker.size(),QuantityMarkup(g.row,g.column));}body+="<div style=\""+Box(0,top,state.column_width,h+1)+"overflow:hidden;clip:always;pointer-events:none;\">"+row_markup+"</div>";}
        if(skin.contains("olRowSegImage")){const auto& line=Skin("olRowSegImage");for(float top:state.tops){const float y=top-state.scroll-line.logical_height;if(y>=0&&y<state.page_size)body+=Image(line,0,y,w,line.logical_height);}}
        const bool authored_header=E().QuerySelector(".control-list-header")!=nullptr;
        std::string header;
        if(state.header&&!state.columns.empty()){
            float left{};for(unsigned i=0;i<state.columns.size();++i){const auto& column=state.columns[i];const auto cw=state.column_widths[i];
                header+=Image(Skin("olxListHeaderxSegmentBackdropNormalImage"),left,0,cw,22);
                const auto& split=Skin("olxListHeaderxSegmentSplitterNormalImage");header+=Image(split,left+cw-split.logical_width,0,split.logical_width,22);
                if(!authored_header){
                    if(column.image){const auto& label=*column.image;header+=Image(label,left+std::floor((cw-label.logical_width)/2),std::floor((22-label.logical_height)/2),label.logical_width,label.logical_height);}
                    else header+="<span style=\""+Box(left,0,cw,22)+"text-align:center;pointer-events:none;\">"+EscapeText(column.title)+"</span>";
                }
                left+=cw;
            }
            if(skin.contains("olColumnSegImage")){const auto& line=Skin("olColumnSegImage");float x{};for(float cw:state.column_widths){x+=cw;body+=Image(line,x-line.logical_width*.5f-1,0,line.logical_width,state.page_size-4);}}
        }
        std::string markup="<div style=\""+Box(state.area[2],2,state.area[3]-state.area[2]-2,22)+"overflow:hidden;clip:always;pointer-events:none;\">"+header+"</div><div style=\""+Box(state.area[2],state.area[0],w,state.page_size)+"overflow:hidden;clip:always;pointer-events:none;\">"+body+"</div>";
        const auto bar=Geometry();const float bx=width-32;markup+=Image(Skin("olxVertScrollbarBodyImage"),bx,std::floor(bar.up*.5f+.5f),32,height-2);
        const auto button=[&](const char* stem,int part){return Skin(std::string("olxVertScrollbarx")+stem+(down&&pressed==part?"PushedImage":hot==part?"HighlightImage":"NormalImage"));};markup+=Image(button("UpButton",1),bx,0,32,bar.up);markup+=Image(button("DownButton",2),bx,height-2-bar.down,32,bar.down);
        const auto prefix=std::string("olxVertScrollbarxThumb")+(hot==3||pressed==3?"Highlight":"Normal");const auto& t=Skin(prefix+"TopImage");const auto& b=Skin(prefix+"BottomImage");const float cap=std::min({t.logical_height,b.logical_height,bar.thumb*.5f});markup+=Image(t,bx,bar.top,32,cap);markup+=Image(Skin(prefix+"MiddleImage"),bx,bar.top+cap,32,bar.thumb-2*cap);markup+=Image(b,bx,bar.top+bar.thumb-cap,32,cap);
        auto* content=E().QuerySelector(".control-list-content");
        (content?*content:E()).SetInnerRML(markup);dirty=false;
    }
    int HitRow(float px,float py){if(px<state.area[2]||px>=state.area[3]||py<state.area[0]||py>=state.area[1])return -1;const float point=py-state.area[0]+state.scroll;for(unsigned i=0;i<state.tops.size();++i)if(point>=state.tops[i]&&point<state.tops[i]+state.heights[i])return int(i);return -1;}
    void SetHover(int row,bool ensure){if(row<-1||row>=int(state.rows.size()))throw std::out_of_range("source list hover");const bool changed=row!=state.hover;state.hover=row;if(ensure&&row>=0)ScrollRow(unsigned(row),false);dirty=true;if(changed&&input)input(portable::ControlPointerEvent::Kind::move,row);}
    void SetScroll(float v){if(!std::isfinite(v))throw std::invalid_argument("source list scroll");state.scroll=std::clamp(v,0.f,state.maximum);dirty=true;}
    void ScrollRow(unsigned row,bool top){if(row>=state.rows.size())throw std::out_of_range("source list row");const auto y=state.tops[row];if(top||y<state.scroll)SetScroll(y);else if(y+state.heights[row]>state.scroll+state.page_size)SetScroll(y+state.heights[row]-state.page_size);}
    void PointerMove(float px,float py,bool can){x=px;y=py;eligible=can;quantity_hot=HitQuantity(x,y);hot=0;const auto bar=Geometry();if(drag&&down){const float track=bar.track-bar.thumb;SetScroll(track>0?(y-drag_offset-bar.up)/track*state.maximum:0);
            if(MobileUiEnabled()){hot=3;quantity_hot.reset();return;}
        }
        if(can&&x>=width-32&&x<width&&y>=0&&y<height){if(y<bar.up)hot=1;else if(y>=height-2-bar.down)hot=2;else if(detail::ScrollThumbHit(y,bar.top,bar.thumb))hot=3;else hot=4;}else if(can){const auto row=HitRow(x,y);if(row>=0)SetHover(row,false);}dirty=true;
    }
    void PointerDown(){if(!eligible)return;if(const auto target=HitQuantity(x,y,false);target&&!QuantityEnabled(*target)){down=false;pressed_row=-1;return;}down=true;quantity_pressed=quantity_hot;quantity_repeated=false;quantity_repeat_time=0;if(quantity_pressed){pressed_cell_key=state.rows.at(quantity_pressed->row).cells.at(quantity_pressed->column).key;dirty=true;QuantityEvent(portable::ControlQuantityEvent::Phase::press,*quantity_pressed);return;}pressed=hot;pressed_row=hot?-1:HitRow(x,y);const auto bar=Geometry();if(hot==1)SetScroll(state.scroll-std::max(1.f,state.page_size/10));else if(hot==2)SetScroll(state.scroll+std::max(1.f,state.page_size/10));else if(hot==3){drag=true;drag_offset=y-bar.top;}else if(hot==4)SetScroll(state.scroll+(y<bar.top?-state.page_size:state.page_size));dirty=true;}
    void PointerUp(){if(quantity_pressed){const auto target=*quantity_pressed;const bool activate=down&&eligible&&!quantity_repeated&&HitQuantity(x,y)==target;down=drag=false;pressed=0;pressed_row=-1;quantity_pressed.reset();dirty=true;
        std::exception_ptr error;try{if(activate)QuantityEvent(portable::ControlQuantityEvent::Phase::activate,target);}catch(...){error=std::current_exception();}
        try{QuantityEvent(portable::ControlQuantityEvent::Phase::release,target);}catch(...){if(!error)throw;}
        if(error)std::rethrow_exception(error);return;}const bool activate=down&&!pressed&&pressed_row>=0&&pressed_row==HitRow(x,y)&&eligible;const int row=pressed_row;PointerCancel();if(activate){state.selected=row;dirty=true;if(input)input(portable::ControlPointerEvent::Kind::activate,row);}}
    void PointerCancel(){const auto target=std::exchange(quantity_pressed,{});down=drag=false;pressed=0;pressed_row=-1;quantity_hot.reset();dirty=true;if(target)QuantityEvent(portable::ControlQuantityEvent::Phase::cancel,*target);}
    void Update(float elapsed){
        if(!quantity_repeat||!down||!quantity_pressed)return;
        const auto target=*quantity_pressed;
        if(!eligible||HitQuantity(x,y)!=target){quantity_repeat_time=0;return;}
        quantity_repeat_time+=elapsed;
        if(quantity_repeat_time<(quantity_repeated?.1f:.4f))return;
        quantity_repeat_time=0;quantity_repeated=true;
        QuantityEvent(portable::ControlQuantityEvent::Phase::activate,target);
    }
};
ControlListViewport::ControlListViewport(Session& s,portable::DialogAssets& a,std::string l,std::string n,portable::ControlListSnapshot& v,std::function<void(portable::ControlPointerEvent::Kind,int)> f,std::function<void(const portable::ControlQuantityEvent&)> q):impl_(std::make_unique<Impl>(s,a,std::move(l),std::move(n),v,std::move(f),std::move(q))){}
ControlListViewport::~ControlListViewport()=default;
void ControlListViewport::RebuildRows(bool preserve){impl_->Rebuild(preserve);}
void ControlListViewport::Build(){impl_->Build();}
void ControlListViewport::SetHover(int r,bool e){impl_->SetHover(r,e);}
void ControlListViewport::SetSelected(int row){if(row<-1||row>=int(impl_->state.rows.size()))throw std::out_of_range("source list selected row");impl_->state.selected=row;impl_->dirty=true;}
void ControlListViewport::SetScroll(float v){impl_->SetScroll(v);}
void ControlListViewport::ScrollRow(unsigned r,bool t){impl_->ScrollRow(r,t);}
void ControlListViewport::PointerMove(float x,float y,bool e){impl_->PointerMove(x,y,e);}
void ControlListViewport::PointerDown(){impl_->PointerDown();}
void ControlListViewport::PointerUp(){impl_->PointerUp();}
void ControlListViewport::PointerCancel(){impl_->PointerCancel();}
void ControlListViewport::SetQuantityRepeat(bool enabled){impl_->quantity_repeat=enabled;}
void ControlListViewport::Update(float elapsed){impl_->Update(elapsed);}
void ControlListViewport::Scroll(float v){impl_->SetScroll(impl_->state.scroll+v);}
int ControlListViewport::HitRow(float x,float y){return impl_->HitRow(x,y);}
}
