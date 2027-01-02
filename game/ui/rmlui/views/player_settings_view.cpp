#include "ui/rmlui/views/player_settings_view.h"
#include "ui/rmlui/views/session.h"
#include "ui/rmlui/views/viewport.h"
#include <RmlUi/Core.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <utility>
namespace pal4::rmlui {
namespace {
using namespace portable;
class Settings final:public PlayerSettingsView {
    Rml::Context& context_;Session session_;std::string root_;
    DisplaySettingsOwnership display_owner_;
    std::function<void()> onClick_;
    void Click(){if(onClick_)onClick_();}
    PlayerDisplaySettings draft_;
    std::vector<PlayerDisplayMode> modes_;
    std::vector<PlayerMonitor> monitors_;
    std::vector<PlayerSettingOption> options_;
    std::optional<PlayerDisplaySettings> apply_;
    std::vector<std::string> rows_;
    unsigned tab_{},selected_{};
    bool open_{},down_{},close_{},awaiting_{};
    static constexpr std::array<const char*,4> tabs_{"Display","Audio","Game","Controller"};
    Rml::Element* Find(std::string_view name){return session_.Document("player-settings").QuerySelector("[data-name=\""+std::string(name)+"\"]");}
    void Text(std::string_view name,std::string_view text){if(auto* element=Find(name)){if(auto* content=element->QuerySelector(".content"))element=content;element->SetInnerRML(EscapeText(text));}}
    void Status(std::string_view text,std::optional<bool> result={}){
        if(auto* e=Find("SettingsStatus")){e->SetClass("success",result&&*result);e->SetClass("failed",result&&!*result);}
        const bool restart_hint=tab_==0 && std::any_of(options_.begin(),options_.end(),[](const auto& option){
            return option.id=="FrameRateLimit" || option.id=="Anisotropy";
        });
        Text("SettingsStatus",text.empty()&&restart_hint?"帧率上限与各向异性过滤需重启游戏生效":text);
    }
    std::string Value(std::string_view row){
        if(row=="Resolution")return std::to_string(draft_.width)+" × "+std::to_string(draft_.height);
        if(row=="WindowMode")return draft_.mode==PlayerWindowMode::windowed?"窗口":draft_.mode==PlayerWindowMode::fullscreen?"独占全屏":"无边框全屏";
        if(row=="VSync")return draft_.vsync?"开启":"关闭";
        if(row=="Monitor"){for(const auto& m:monitors_)if(m.id==draft_.monitor)return m.label;return "当前显示器";}
        for(const auto& o:options_)if(o.id==row&&o.value>=0&&std::size_t(o.value)<o.choices.size())return o.choices[o.value];return "不可用";
    }
    bool Enabled(std::string_view row)const{for(const auto& o:options_)if(o.id==row)return o.enabled;return true;}
    void Highlight(){
        if(!open_)return;Rml::ElementList buttons;session_.Document("player-settings").QuerySelectorAll(buttons,"button");for(auto* b:buttons)b->SetPseudoClass("focus",false);
        const std::string target=selected_==0?"Tab"+std::string(tabs_[tab_]):selected_<=rows_.size()?"Next"+rows_[selected_-1]:selected_==rows_.size()+1?"ApplySettings":"CloseSettings";
        if(auto* e=Find(target)){
            e->SetPseudoClass("focus",true);
            // Keep keyboard/controller selection reachable when a platform or
            // an older UI pack has more rows than fit in the viewport.
            if(selected_>0 && selected_<=rows_.size())if(auto* viewport=Find("SettingsRows")){
                const auto top=viewport->GetAbsoluteOffset(Rml::BoxArea::Content).y;
                const auto y=e->GetAbsoluteOffset(Rml::BoxArea::Border).y;
                const auto bottom=top+viewport->GetClientHeight();
                const auto end=y+e->GetBox().GetSize(Rml::BoxArea::Border).y;
                if(y<top)viewport->SetScrollTop(viewport->GetScrollTop()+y-top);
                else if(end>bottom)viewport->SetScrollTop(viewport->GetScrollTop()+end-bottom);
            }
        }
    }
    void Update(){
        for(const auto& row:rows_){Text(row+"Value",Value(row));for(const auto* prefix:{"Previous","Next"})if(auto* b=Find(std::string(prefix)+row))b->SetPseudoClass("disabled",awaiting_||!Enabled(row));}
        for(const auto* name:{"ApplySettings","CloseSettings"})if(auto* b=Find(name))b->SetPseudoClass("disabled",awaiting_);Highlight();
    }
    void RenderTab(){
        rows_.clear();std::string html;
        const auto row=[&](const std::string& id,const std::string& label){
            rows_.push_back(id);
            // Leave room for the full enhancement label even with older installed UI packs.
            const auto choiceStyle=id=="FieldBattleMusicResume"?" style='width:168dp'":"";
            html+="<div class='settings-field"+(id=="Monitor"?std::string(" settings-monitor-field"):std::string())+
                "'><div class='settings-label'>"+EscapeText(label)+"</div><div class='settings-choice'"+choiceStyle+
                "><button class='settings-arrow' data-name='Previous"+id+"'>&lt;</button><div class='settings-value"+
                (id=="Monitor"?" settings-monitor-value":"")+"' data-name='"+id+
                "Value'></div><button class='settings-arrow' data-name='Next"+id+"'>&gt;</button></div></div>";
        };
        if(tab_==0 && display_owner_==DisplaySettingsOwnership::system)
#if defined(PAL4_IOS)
            html="<div class='settings-empty'>屏幕输出由 iOS 系统管理</div>";
#elif defined(__ANDROID__)
            html="<div class='settings-empty'>屏幕输出由 Android 系统管理</div>";
#else
            html="<div class='settings-empty'>屏幕输出由 Nintendo Switch 系统管理</div>";
#endif
        else if(tab_==0){row("Monitor","显示器");row("Resolution","分辨率");row("WindowMode","显示模式");row("VSync","垂直同步");}
        // A system-owned display still has game-side rendering choices.
        for(const auto& o:options_)if(o.section==tabs_[tab_])row(o.id,o.label);
        if(html.empty())html="<div class='settings-empty'>当前平台未提供此类设置</div>";
        Find("SettingsRows")->SetInnerRML(html);
        for(unsigned i=0;i<tabs_.size();++i)if(auto* b=Find("Tab"+std::string(tabs_[i])))b->SetClass("selected",tab_==i);
        selected_=std::min(selected_,unsigned(rows_.size()+2));Update();context_.Update();
    }
    void SelectTab(unsigned tab){if(awaiting_)return;tab_=tab;selected_=0;RenderTab();Status("");Click();}
    void SwitchTab(int delta){SelectTab((int(tab_)+delta+4)%4);}
    void Change(const std::string& row,int delta){
        if(awaiting_||!Enabled(row))return;const auto cycle=[&](int i,int n){return (i+delta+n)%n;};
        if(row=="Resolution"){const auto f=std::find(modes_.begin(),modes_.end(),PlayerDisplayMode{draft_.width,draft_.height});const auto& m=modes_[cycle(f==modes_.end()?0:int(f-modes_.begin()),int(modes_.size()))];draft_.width=m.width;draft_.height=m.height;}
        else if(row=="WindowMode")draft_.mode=PlayerWindowMode(cycle(int(draft_.mode),3));
        else if(row=="VSync")draft_.vsync=!draft_.vsync;
        else if(row=="Monitor"&&!monitors_.empty()){const auto f=std::find_if(monitors_.begin(),monitors_.end(),[&](const auto& m){return m.id==draft_.monitor;});draft_.monitor=monitors_[cycle(f==monitors_.end()?0:int(f-monitors_.begin()),int(monitors_.size()))].id;}
        else for(auto& o:options_)if(o.id==row&&!o.choices.empty())o.value=o.wrap?cycle(o.value,int(o.choices.size())):std::clamp(o.value+delta,0,int(o.choices.size())-1);
        Status("");Update();Click();
    }
    void Apply(){if(!open_||awaiting_)return;apply_=draft_;awaiting_=true;selected_=unsigned(rows_.size()+1);Update();Status("正在应用设置……");}
    void Close(){if(!open_||awaiting_)return;close_=true;Hide();Click();}
    void Events(){for(const auto& e:session_.DrainEvents()){
        if(e.type!="click"||!open_||awaiting_)continue;
        if(e.control=="ApplySettings"){Apply();continue;}if(e.control=="CloseSettings"){Close();continue;}
        bool tab=false;for(unsigned i=0;i<tabs_.size();++i)if(e.control=="Tab"+std::string(tabs_[i])){SelectTab(i);tab=true;break;}if(tab)continue;
        for(unsigned i=0;i<rows_.size();++i)if(e.control=="Previous"+rows_[i]||e.control=="Next"+rows_[i]){selected_=i+1;Change(rows_[i],e.control.starts_with("Next")?1:-1);break;}
    }}
public:
    Settings(Rml::Context& c,std::string root,DisplaySettingsOwnership display_owner,std::function<void()> onClick)
        :context_(c),session_(c,root),root_(std::move(root)),display_owner_(display_owner),onClick_(std::move(onClick)){if(root_.empty())throw std::invalid_argument("settings asset root missing");if(root_.back()!='/')root_+='/';}
    ~Settings()override{try{Hide();}catch(...) {}}
    void Configure(std::vector<PlayerMonitor> monitors,std::vector<PlayerSettingOption> options)override{
        for(const auto& o:options)if(o.id.empty()||o.choices.empty()||o.value<0||std::size_t(o.value)>=o.choices.size())throw std::invalid_argument("invalid player setting option");monitors_=std::move(monitors);options_=std::move(options);
    }
    std::vector<PlayerSettingOption> Options()const override{return options_;}
    void Show(const PlayerDisplaySettings& current,const std::vector<PlayerDisplayMode>& modes)override{
        if(current.width<=0||current.height<=0||static_cast<unsigned>(current.mode)>2)throw std::invalid_argument("invalid display settings");
        modes_.clear();for(const auto& m:modes){if(m.width<=0||m.height<=0)throw std::invalid_argument("invalid display mode");if(std::find(modes_.begin(),modes_.end(),m)==modes_.end())modes_.push_back(m);}
        const PlayerDisplayMode active{current.width,current.height};if(std::find(modes_.begin(),modes_.end(),active)==modes_.end())modes_.insert(modes_.begin(),active);
        const bool reopening=open_;const auto old_tab=tab_;Hide();draft_=current;apply_.reset();close_=awaiting_=false;tab_=reopening?old_tab:0;selected_=0;
        const auto size=context_.GetDimensions();session_.Resize(size.x,size.y);session_.Open("player-settings",root_+"layouts/PlayerSettings.rml");open_=true;
        // Installed UI packs may predate the extra graphics controls.
        // Include the four native desktop controls or the system-managed notice.
        const auto display_rows=std::count_if(options_.begin(),options_.end(),[](const auto& o){return o.section=="Display";});
        const auto rows=display_rows+(display_owner_==DisplaySettingsOwnership::app?4:1);
        if(rows>5){
            if(auto* root=Find("SettingsRoot")){
                const int height=std::min(570,450+40*(int(rows)-6));
                root->SetProperty("top",std::to_string((600-height)/2)+"dp");
                root->SetProperty("height",std::to_string(height)+"dp");
            }
        }
        RenderTab();Status("");
    }
    void Hide()override{if(open_){PointerCancel();session_.Close("player-settings");open_=false;}}
    bool Visible()const noexcept override{return open_;}
    std::optional<PlayerDisplaySettings> TakeApplyRequest()override{return std::exchange(apply_,{});}
    bool TakeClose()override{return std::exchange(close_,false);}
    void SetApplyResult(bool ok,std::string_view text)override{
        awaiting_=false;
        if(open_){
            Update();Status(text.empty()?(ok?"设置已应用":"设置应用失败"):text,ok);
            if(ok)Click(); // Use the newly applied sound volume.
        }
    }
    void Draw(float dt)override{if(!open_)return;if(!std::isfinite(dt)||dt<0)throw std::invalid_argument("invalid settings time");const auto s=context_.GetDimensions();session_.Resize(s.x,s.y);session_.AdvanceTime(dt);context_.Update();context_.Render();}
    void PointerMove(float x,float y)override{if(!open_)return;if(!std::isfinite(x)||!std::isfinite(y))throw std::invalid_argument("invalid settings pointer");const auto s=context_.GetDimensions();session_.Resize(s.x,s.y);context_.Update();const auto p=UiViewport(s.x,s.y).ToPixels(x,y);context_.ProcessMouseMove(int(p[0]),int(p[1]),0);Events();}
    void PointerDown()override{if(open_&&!down_){down_=true;context_.ProcessMouseButtonDown(0,0);Events();}}
    void PointerUp()override{if(down_){down_=false;context_.ProcessMouseButtonUp(0,0);Events();}}
    void PointerCancel()override{if(!open_||!down_)return;session_.SetPageVisible("player-settings",false);context_.ProcessMouseButtonUp(0,0);down_=false;session_.SetPageVisible("player-settings",true);session_.DrainEvents();}
    void Key(PlayerSettingsKey k)override{
        if(!open_||awaiting_)return;const auto n=unsigned(rows_.size()+3);
        switch(k){
        case PlayerSettingsKey::tab_previous:SwitchTab(-1);break;
        case PlayerSettingsKey::tab_next:SwitchTab(1);break;
        case PlayerSettingsKey::previous:selected_=(selected_+n-1)%n;Highlight();break;
        case PlayerSettingsKey::next:selected_=(selected_+1)%n;Highlight();break;
        case PlayerSettingsKey::decrease:case PlayerSettingsKey::increase:if(selected_==0)SwitchTab(k==PlayerSettingsKey::increase?1:-1);else if(selected_<=rows_.size())Change(rows_[selected_-1],k==PlayerSettingsKey::increase?1:-1);break;
        case PlayerSettingsKey::activate:if(selected_==0)SwitchTab(1);else if(selected_<=rows_.size())Change(rows_[selected_-1],1);else if(selected_==rows_.size()+1)Apply();else Close();break;
        case PlayerSettingsKey::close:Close();break;}
    }
};
}
std::unique_ptr<portable::PlayerSettingsView> CreatePlayerSettingsView(
    Rml::Context& c,std::string root,DisplaySettingsOwnership display_owner,std::function<void()> onClick){
    return std::make_unique<Settings>(c,std::move(root),display_owner,std::move(onClick));
}
}
