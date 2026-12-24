#include "apple_player.h"
#include "story_speed_hint.h"
#include "core/session/party_debug_actions.h"
#include <cstdio>
namespace pal4::vulkan { std::uint32_t AndroidPresentedFrameCount() noexcept; }
#include <RmlUi/Core.h>
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace pal4::sdl_game {
namespace {
// SDL events, simulation and overlay draws all run on the game thread.
enum Action { None, Tab, Feedback, Title, Advance, AutoSpeed, HP, Rage, MP, Lock, Money, Chase, Lethal, Fps, Graph,
              Confirm, Cancel, Hold, Block, Collapse };
struct Control {
    Action action;
    float x,y,w,h;
    bool Contains(float px,float py) const {
        return px>=x && px<x+w && py>=y && py<y+h;
    }
};
struct {
    bool feedback{}, title{}, lock{}, chase{}, lethal{}, story{};
    std::uint64_t movie{}, heldMovie{}, since{};
    Action pressed{};
    void ResetHold() { since=0; heldMovie=0; }
    bool Held() const { return since && SDL_GetTicks64()-since>=800; }
} panel;
portable::PartyDebugQueue debugQueue;
}
bool TakeAppleFeedbackRequest() { return std::exchange(panel.feedback,false); }
bool StoryAutoAdvanceEnabled() noexcept { return appleSettings.advance; }
bool StoryAutoSpeedEnabled() noexcept { return appleSettings.speed; }
bool TakeReturnToTitleRequest() noexcept { return std::exchange(panel.title,false); }
portable::PartyDebugActions TakePartyDebugActions() noexcept {
    return debugQueue.Take();
}
void ApplePlayerHost::PresentMovieSkip(std::uint64_t id) {
    if(panel.movie!=id)panel.ResetHold();
    panel.movie=id;
}
bool ApplePlayerHost::ConsumeMovieSkip(std::uint64_t id) {
    if(!id || panel.heldMovie!=id || !panel.Held())return false;
    panel.ResetHold();
    return true;
}
void ApplePlayerHost::PresentStorySpeed(bool available) {
    if(!available && !panel.movie)panel.ResetHold();
    panel.story=available;
}
bool ApplePlayerHost::StorySpeedHeld() const {
    return panel.story && !panel.movie && panel.Held();
}

struct ApplePanel::Impl {
    Rml::Context* context{};
    Rml::ElementDocument* document{};
    std::vector<Control> controls;
    int width{},height{};
    float startX{}, startY{},unit{};
    bool open{},confirm{},drag{},finger{},playing{};
    SDL_FingerID owner{};
    std::string previous;
    std::vector<float> history;
    std::uint32_t frames{};
    std::uint64_t sampleTime{};
    StorySpeedHint storyHint;
    bool paused{};
    void Sample() {
        if(paused || (!appleSettings.fps && !appleSettings.graph)){
            history.clear();sampleTime=0;return;
        }
        auto now=SDL_GetTicks64();
        if(sampleTime && now-sampleTime<500)return;
        auto count=vulkan::AndroidPresentedFrameCount();
        if(sampleTime){
            if(history.size()==60)history.erase(history.begin());
            history.push_back(float(count-frames)*1000.f/float(now-sampleTime));
        }
        sampleTime=now;frames=count;
    }
    Impl() {
        panel={};debugQueue.Reset();
        context=Rml::CreateContext("pal4-apple-panel",{800,600});
        if(!context)throw std::runtime_error("无法创建悬浮菜单");
        document=context->LoadDocumentFromMemory(R"(<rml><head><style>
          body { font-family:pal4-system; color:#f8f6e8; }
          div { position:absolute; box-sizing:border-box; text-align:center;
                border-radius:7px; background-color:#173738ed; border:1px #85ac9d; }
          .active { background-color:#326b5f; border-color:#e4c990; color:#ffe3a2; }
          .notice { background-color:#172c33fa; color:#f4d395; }
        </style></head><body></body></rml>)");
        if(!document){
            Rml::RemoveContext("pal4-apple-panel");
            throw std::runtime_error("无法加载悬浮菜单");
        }
        document->Show();
    }
    ~Impl() { Rml::RemoveContext("pal4-apple-panel"); panel={}; }
    void Release() {
        if(panel.pressed==Hold && !panel.movie)storyHint.Reveal(SDL_GetTicks64()/1000.);
        panel.pressed=None;
        panel.ResetHold();
        drag=false;
    }
    void Activate(Action action) {
        switch(action){
        case Tab: open=!open;confirm=false;break;
        case Collapse: open=false;break;
        case Feedback: panel.feedback=true;open=false;break;
        case Title: if(playing)confirm=true;break;
        case Cancel: confirm=false;break;
        case Confirm: panel.title=true;open=confirm=false;break;
        case Advance: appleSettings.advance=!appleSettings.advance;SavePanelSettings();break;
        case AutoSpeed: appleSettings.speed=!appleSettings.speed;SavePanelSettings();break;
        case HP: debugQueue.Submit(1);break;
        case Rage: debugQueue.Submit(2);break;
        case MP: debugQueue.Submit(3);break;
        case Lock: panel.lock=!panel.lock;debugQueue.Submit(panel.lock?4:5);break;
        case Money: debugQueue.Submit(7);break;
        case Chase: panel.chase=!panel.chase;debugQueue.Submit(panel.chase?8:9);break;
        case Lethal: panel.lethal=!panel.lethal;debugQueue.Submit(panel.lethal?10:11);break;
        case Fps: appleSettings.fps=!appleSettings.fps;SavePanelSettings();break;
        case Graph: appleSettings.graph=!appleSettings.graph;SavePanelSettings();break;
        default: break;
        }
    }
    Action Hit(float x,float y) const {
        for(auto& c:controls)if(c.Contains(x,y))return c.action;
        return confirm?Block:None;
    }
    bool Event(const SDL_Event& e, SDL_Window* window) {
        if(e.type==SDL_APP_WILLENTERBACKGROUND ||
           (e.type==SDL_WINDOWEVENT && e.window.event==SDL_WINDOWEVENT_FOCUS_LOST)){
            Release();paused=true;sampleTime=0;history.clear();return false;
        }
        if(e.type==SDL_APP_DIDENTERFOREGROUND ||
           (e.type==SDL_WINDOWEVENT && e.window.event==SDL_WINDOWEVENT_FOCUS_GAINED))paused=false;
        bool touch=e.type==SDL_FINGERDOWN || e.type==SDL_FINGERUP || e.type==SDL_FINGERMOTION;
        bool motion=e.type==SDL_MOUSEMOTION;
        if(!touch && !motion && e.type!=SDL_MOUSEBUTTONDOWN && e.type!=SDL_MOUSEBUTTONUP){
            if(e.type==SDL_KEYDOWN && !e.key.repeat && (e.key.keysym.sym==SDLK_F10 ||
               (open && e.key.keysym.sym==SDLK_ESCAPE))){
                Activate(confirm?Cancel:Tab);return true;
            }
            return false;
        }
        if(!touch && (motion ? e.motion.which==SDL_TOUCH_MOUSEID :
            e.button.which==SDL_TOUCH_MOUSEID || e.button.button!=SDL_BUTTON_LEFT))return false;
        int w,h;SDL_GetWindowSize(window,&w,&h);
        if(!width || !height || w<=0 || h<=0)return false;
        float x=touch?e.tfinger.x*width:float(motion?e.motion.x:e.button.x)*width/w;
        float y=touch?e.tfinger.y*height:float(motion?e.motion.y:e.button.y)*height/h;
        auto hit=Hit(x,y);
        if(panel.pressed!=None){
            if(touch!=finger || (touch && e.tfinger.fingerId!=owner))return false;
            if(panel.pressed==Tab && (drag || std::hypot(x-startX,y-startY)>6*unit)){
                drag=true;
                appleSettings.position=std::clamp(x/width,0.f,1.f);
                appleSettings.height=std::clamp(y/height,.05f,.95f);
            }
            if(panel.pressed==Hold && hit!=Hold)panel.ResetHold();
            if(e.type==SDL_FINGERUP || e.type==SDL_MOUSEBUTTONUP){
                if(drag)SavePanelSettings();
                else if(panel.pressed==hit)Activate(hit);
                Release();
            }
            return true;
        }
        if((e.type==SDL_FINGERDOWN || e.type==SDL_MOUSEBUTTONDOWN) && hit!=None){
            panel.pressed=hit;
            finger=touch;
            if(touch)owner=e.tfinger.fingerId;
            startX=x;startY=y;
            if(hit==Hold){panel.since=SDL_GetTicks64();panel.heldMovie=panel.movie;}
            return true;
        }
        return false;
    }
    void Draw(int w,int h,SDL_Window* window,bool feedback,bool active) {
        controls.clear();
        if(feedback || w<=0 || h<=0){Release();open=confirm=false;return;}
        if(!active)confirm=false;
        playing=active;
        if(width!=w || height!=h){
            context->SetDimensions({w,h});width=w;height=h;
        }
        float left=0,right=w,bottom=h;
        (void)window;
        unit=std::min({(right-left)/540.f,bottom/365.f,1.15f});
        if(unit<=0)return;
        float s=unit,row=39*s,tab=32*s,col=138*s;
        float mid=std::clamp(appleSettings.height*h,row*.6f,bottom-row*.6f);
        float anchor=std::clamp(appleSettings.position*w-tab*.5f,left+3*s,right-tab-3*s);
        bool rtl=anchor+tab+2*col+3*s>right;
        std::string html;
        auto add=[&](Action action,float x,float y,float a,float b,std::string label,bool on=false){
            if(action!=None)controls.push_back({action,x,y,a,b});
            // Register the full hit target even after the smaller icon fades.
            std::string hintStyle;
            if(action==Hold && !panel.movie){
                const auto opacity=panel.since?1.f:storyHint.Opacity(SDL_GetTicks64()/1000.);
                if(opacity<=0)return;
                x+=a*.25f;y+=b*.25f;a*=.5f;b*=.5f;
                hintStyle="opacity:"+std::to_string(opacity)+";";
            }
            auto px=[](float v){return std::to_string(int(std::round(v)))+"px;";};
            std::string style=action==Block?"notice":on || (action!=None && panel.pressed==action)?"active":"";
            html+="<div class='"+style+"' style='"+hintStyle+"left:"+px(x)+"top:"+px(y)+"width:"+px(a)+
                "height:"+px(b)+"line-height:"+px(b-2)+"font-size:"+px((hintStyle.empty()?16:12)*s)+"'>"+label+"</div>";
        };
        if(!panel.movie)add(Tab,anchor,mid-tab*.5f,tab,tab,rtl==open?"&gt;":"&lt;",
            panel.lock || panel.chase || panel.lethal);
        if(open && !panel.movie){
            const bool debug=appleSettings.debug && active;
            float x=std::max(left,rtl?anchor-2*col-3*s:anchor+tab+3*s);
            float y=std::clamp(mid-row,4*s,bottom-(confirm?2:debug?7:4)*row-4*s);
            auto button=[&](Action action,int i,std::string title,bool on=false){
                add(action,x+(i%2)*col,y+(i/2)*row,col-2*s,row-2*s,title,on);
            };
            if(confirm){
                add(Block,x,y,2*col-2*s,row-2*s,"返回主界面？未存档进度会丢失");
                button(Cancel,2,"取消");button(Confirm,3,"确认返回");
            }else{
                const float shortcut=col-24*s;
                add(Feedback,x,y,shortcut-2*s,row-2*s,"问题反馈");
                add(Title,x+shortcut,y,shortcut-2*s,row-2*s,"返回主界面");
                add(Collapse,x+2*shortcut,y,46*s,row-2*s,"收起");
                auto check=[](bool on,std::string label){return (on?"[x] ":"[ ] ")+label;};
                add(Advance,x,y+row,2*col-2*s,row-2*s,check(appleSettings.advance,"自动剧情推进"),appleSettings.advance);
                add(AutoSpeed,x,y+2*row,2*col-2*s,row-2*s,check(appleSettings.speed,"自动10倍速"),appleSettings.speed);
                button(Fps,6,check(appleSettings.fps,"显示帧率"),appleSettings.fps);
                button(Graph,7,check(appleSettings.graph,"帧率曲线"),appleSettings.graph);
                if(debug){
                    const float third=2*col/3;
                    add(HP,x,y+4*row,third-2*s,row-2*s,"精 +100");
                    add(Rage,x+third,y+4*row,third-2*s,row-2*s,"气 +100");
                    add(MP,x+2*third,y+4*row,third-2*s,row-2*s,"神 +100");
                    button(Money,10,"加钱 +1000");button(Lock,11,panel.lock?"取消锁血":"锁血 100",panel.lock);
                    button(Chase,12,check(panel.chase,"怪物不再追击"),panel.chase);
                    button(Lethal,13,check(panel.lethal,"1击毙命"),panel.lethal);
                }
            }
            controls.push_back({Block,x,y,2*col,(confirm?2:debug?7:4)*row});
        }else if(panel.movie || panel.story){
            float x=right-86*s;
            if(rtl && mid<83*s)x-=tab;
            add(Hold,x,10*s,80*s,48*s,panel.since?
                std::to_string(std::min<Uint64>(100,(SDL_GetTicks64()-panel.since)/8))+"%":
                panel.movie?"长按跳过":"10×",panel.Held());
        }
        Sample();
        if(appleSettings.fps || appleSettings.graph){
            float x=left+12*s,y=12*s;
            if(appleSettings.fps){
                char text[48]="— FPS";
                if(!history.empty())std::snprintf(text,sizeof(text),"%.1f FPS",history.back());
                add(None,x,y,90*s,24*s,text);
                y+=24*s;
            }
            if(appleSettings.graph){
                int ceiling=60;
                for(float value:history)ceiling=std::max(ceiling,int(std::ceil(value/30.f))*30);
                add(None,x,y,153*s,52*s,"");
                auto px=[](float v){return std::to_string(v)+"px;";};
                for(int tick=0;tick<3;++tick){
                    const float top=y+(7+19*tick)*s;
                    html+="<div style='border-width:0px;left:"+px(x+2*s)+"top:"+px(top-6*s)+
                        "width:"+px(23*s)+"height:"+px(12*s)+"font-size:"+px(10*s)+"'>"+
                        std::to_string(ceiling*(2-tick)/2)+"</div>";
                    html+="<div style='left:"+px(x+26*s)+"top:"+px(top)+"width:"+px(122*s)+"height:1px; border-width:0px;background-color:#69857e;'></div>";
                }
                for(size_t i=1;i<history.size();++i){
                    float dx=122*s/59,dy=(history[i-1]-history[i])*38*s/ceiling;
                    float ax=x+26*s+dx*(59-history.size()+i);
                    float ay=y+(45-history[i-1]*38/ceiling)*s;
                    html+="<div style='border-width:0px;background-color:#8ce6cc;left:"+px(ax)+
                        "top:"+px(ay)+"width:"+px(std::hypot(dx,dy)+1)+"height:"+px(1.7f*s)+
                        "transform-origin:0% 50%;transform:rotate("+std::to_string(std::atan2(dy,dx))+"rad);'></div>";
                }
            }
        }
        if(previous!=html){
            document->SetInnerRML(html);previous=std::move(html);context->Update();
        }
        context->Render();
    }
};
ApplePanel::ApplePanel():impl(std::make_unique<Impl>()){}
ApplePanel::~ApplePanel()=default;
bool ApplePanel::HandleEvent(const SDL_Event& e,SDL_Window* window){return impl->Event(e,window);}
void ApplePanel::Draw(int w,int h,SDL_Window* window,bool feedback,bool active){
    impl->Draw(w,h,window,feedback,active);
}
}
