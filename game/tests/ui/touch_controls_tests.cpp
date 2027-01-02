#include "../../app/sdl/touch_controls.h"
#include "../../app/sdl/mobile_virtual_pad.h"
#include "../../app/sdl/sdl_gamepad.h"
#include "../../app/sdl/status_input.h"

#include <cmath>
#include <stdexcept>

namespace {
using namespace pal4::sdl_game;

void Check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void Finger(TouchControls& controls, Uint32 type, SDL_FingerID finger, float x, float y) {
    const auto& layout = controls.Layout();
    SDL_Event event{};
    event.type = type;
    event.tfinger.touchId = 1;
    event.tfinger.fingerId = finger;
    event.tfinger.x = x / layout.width;
    event.tfinger.y = y / layout.height;
    Check(controls.Handle(event), "finger event was not routed");
}

void CheckPointer(TouchControls& controls, Uint32 type) {
    SDL_Event event{};
    Check(controls.PopPointer(event) && event.type == type, "unexpected UI pointer sequence");
}
}

static void CheckMobilePad() {
    using Page=MobileVirtualPad::Page;
    for(auto page:{Page::menu,Page::shop,Page::trade,Page::forge})
        Check(MobileVirtualPad::LayoutFor(page)==Page::menu,"shop must reuse menu buttons");
    for(auto page:{Page::hidden,Page::field,Page::combat,Page::selector,Page::combo})
        Check(MobileVirtualPad::LayoutFor(page)==page,"shop layout leaked into another context");
    Check(GamepadPolicy::ShowVirtualPad(true,false,false) &&
          !GamepadPolicy::ShowVirtualPad(true,true,false) &&
          GamepadPolicy::ShowVirtualPad(true,true,true) &&
          !GamepadPolicy::ShowVirtualPad(false,true,true),"virtual pad precedence");
    MobilePadActivation pad;
    pad.Sample(0,-1,0,1);
    pad.Sample(0,-1,0,1);
    Check(!pad.Active(),"non-neutral startup axes took over touch");
    SDL_Event press{};
    press.type=SDL_CONTROLLERBUTTONDOWN;press.cbutton.which=2;
    pad.ObserveButton(press,3);
    Check(!pad.Active(),"unrelated device took over touch");
    pad.ObserveButton(press,2);
    Check(pad.Active() && !pad.AcceptAxis(SDL_CONTROLLER_AXIS_RIGHTY),"stuck right stick moved camera");
    pad.Sample(0,0,0,0);
    Check(pad.AcceptAxis(SDL_CONTROLLER_AXIS_RIGHTY),"centered stick still ignored");
    pad={};
    pad.Sample(0,0,0,0);
    pad.Sample(.04f,.06f,-1,0);
    Check(!pad.Active(),"right stick alone or drift took over touch");
    pad.Sample(-.7f,0,0,0);
    Check(pad.Active() && pad.AcceptAxis(SDL_CONTROLLER_AXIS_LEFTX),"intentional left stick ignored");
}

static void CheckCustomPad() {
    using Page=MobileVirtualPad::Page;
    struct Probe final : MobileVirtualPad::Overlay {
        Page page{};
        Uint32 generation{};
        bool available=true;
        bool Present(Page layout,Uint32 token,bool,pal4::portable::InteractionHint) override {
            page=layout;
            generation=token;
            return available;
        }
        void ShowSpeed(int) override {}
    };
    TouchControls controls;
    controls.Configure(1600,720,TouchControlMode::field,true);
    MobileVirtualPad disabled(nullptr);
    disabled.Sync(controls,Page::field);
    Check(!controls.Layout().externalButtons,"missing custom layout suppressed native buttons");
    auto overlay=std::make_unique<Probe>();
    auto* view=overlay.get();
    MobileVirtualPad pad(std::move(overlay));
    pad.Sync(controls,Page::field);
    Check(controls.Layout().externalButtons && view->page==Page::field,"field layout not presented");
    auto action=[&](const char* name,bool down=true){
        MobileVirtualPad::Post(view->generation,name,down);
        SDL_Event event{};
        Check(SDL_PeepEvents(&event,1,SDL_GETEVENT,SDL_USEREVENT,SDL_LASTEVENT)==1,"missing pad event");
        return event;
    };
    auto jump=action("jump");
    Check(pad.Consume(jump,controls) && controls.Held(TouchButton::y),"held jump lost");
    jump=action("jump",false);
    Check(pad.Consume(jump,controls) && !controls.Held(TouchButton::y),"jump release lost");
    controls.Configure(1600,720,TouchControlMode::combat);
    pad.Sync(controls,Page::combat);
    auto attack=action("x");
    Check(pad.Consume(attack,controls) && controls.TakePress(TouchButton::x),"combat attack lost");
    pad.Sync(controls,Page::combo);
    Check(!controls.Held(TouchButton::x),"combat button stayed held on combo page");
    controls.Configure(1600,720,TouchControlMode::pointer);
    pad.Sync(controls,Page::shop);
    auto stale=action("enter");
    Check(view->page==Page::menu && pad.IsMenuInput(stale),"shop missing menu input");
    pad.Sync(controls,Page::trade);
    Check(!pad.IsMenuInput(stale) && pad.Consume(stale,controls),"late shop tap confirmed a trade");
    auto enter=action("enter");
    Check(!pad.Consume(enter,controls) && enter.type==SDL_KEYDOWN && enter.key.keysym.sym==SDLK_RETURN,
          "menu enter not forwarded");
    pad.Sync(controls,Page::selector);
    auto back=action("b");
    Check(!pad.Consume(back,controls) && back.key.keysym.sym==SDLK_ESCAPE,"selector B did not cancel");
    view->available=false;
    pad.Sync(controls,Page::field);
    Check(!pad.Enabled() && !controls.Layout().externalButtons,"overlay failure suppressed native buttons");
}

static void CheckStatusInput() {
    struct Status final:pal4::portable::IChapterStatusWindows {
        unsigned mode{},presses{},releases{};
        void Open(std::uint32_t n)override{mode=n;}
        bool Visible(std::uint32_t n)const override{return mode==n;}
        bool RepeatPositionInRange()override{return false;}
        void Advance(float)override{}
        void KeyDown(std::uint32_t key)override{Check(key==28,"wrong status key");++presses;}
        void KeyUp(std::uint32_t key)override{Check(key==28,"wrong status key up");++releases;}
        void MouseClick(std::uint32_t)override{}
    } status;
    SDL_Event input{};
    for(unsigned mode:{2u,3u}){
        status.Open(mode);
        input.type=SDL_FINGERDOWN;
        Check(HandleStatusConfirm(status,input),"timing touch waited for release");
        input.type=SDL_FINGERUP;
        Check(!HandleStatusConfirm(status,input),"timing touch fired twice");
    }
    status.Open(1);
    input.type=SDL_FINGERDOWN;
    Check(!HandleStatusConfirm(status,input),"ice taps must use the original click path");
    for(auto key:{SDL_SCANCODE_SPACE,SDL_SCANCODE_RETURN,SDL_SCANCODE_KP_ENTER}){
        input={};input.type=SDL_KEYDOWN;input.key.keysym.scancode=key;
        Check(HandleStatusConfirm(status,input),"missing status confirm");
        input.key.repeat=1;
        Check(!HandleStatusConfirm(status,input),"status auto repeat");
        input.key.repeat=0;input.type=SDL_KEYUP;
        Check(HandleStatusConfirm(status,input),"missing status release");
    }
    Check(status.presses==5 && status.releases==3,"status trigger count");
}

int main() {
    SDL_SetMainReady();
    Check(SDL_Init(SDL_INIT_EVENTS)==0,"SDL event queue unavailable");
    CheckCustomPad();
    CheckStatusInput();
    SDL_Quit();
    CheckMobilePad();
    TouchControls controls;
    SDL_Event event{};
    controls.Configure(1600, 720, TouchControlMode::pointer);
    Finger(controls, SDL_FINGERDOWN, 1, 940, 440);
    Finger(controls, SDL_FINGERMOTION, 1, 880, 440);
    Finger(controls, SDL_FINGERUP, 1, 880, 440);
    CheckPointer(controls, SDL_MOUSEBUTTONDOWN);
    CheckPointer(controls, SDL_MOUSEMOTION);
    CheckPointer(controls, SDL_MOUSEBUTTONUP);
    Check(!controls.PopPointer(event) && !controls.Visual().visible, "menu was treated as a field control");

    controls.Configure(1600, 720, TouchControlMode::field);
    for (auto origin : {TouchControlPoint{15, 610}, TouchControlPoint{520, 170}, TouchControlPoint{95, 350}}) {
        Finger(controls, SDL_FINGERDOWN, 1, origin.x, origin.y);
        const auto view = controls.Visual();
        Check(view.stickActive && std::abs(view.stickCenter.x-origin.x)<.01f &&
              std::abs(view.stickCenter.y-origin.y)<.01f && view.stickCenter==view.stickKnob &&
              controls.Movement()==TouchControlPoint{}, "floating stick snapped or drifted on press");
        Finger(controls, SDL_FINGERMOTION, 1, origin.x+90, origin.y);
        Check(controls.Visual().stickCenter==view.stickCenter && controls.Movement().x>.99f,
              "floating stick lost its origin");
        Finger(controls, SDL_FINGERUP, 1, origin.x+90, origin.y);
        Check(!controls.Visual().stickActive && !controls.PopPointer(event), "drag leaked into UI");
    }
    const TouchControlPoint stick{300,550};
    TouchControls large(true);
    large.Configure(1600,720,TouchControlMode::field,true);
    Check(large.Layout().buttonRadius>controls.Layout().buttonRadius,"mobile buttons did not grow");
    SDL_Event press{};press.type=SDL_FINGERDOWN;
    press.tfinger.x=large.Layout().buttonCenters[0].x/1600.f;
    press.tfinger.y=large.Layout().buttonCenters[0].y/720.f;
    large.Handle(press,false,TouchControlPoint{20,20});
    Check(large.TakePress(TouchButton::a) && !large.PopPointer(event),"assist stole overlaid interact button");
    large.Cancel();
    TouchControls custom(true);
    custom.Configure(1600,720,TouchControlMode::field,true);
    custom.UseExternalButtons(true);
    custom.Handle(press);
    Check(!custom.Held(TouchButton::a) && !custom.TakePress(TouchButton::a),"old button hit after custom layout");
    custom.Cancel();
    Finger(custom,SDL_FINGERDOWN,8,300,550);
    custom.ExternalButton(TouchButton::a,true);
    custom.ExternalButton(TouchButton::a,false);
    Check(custom.Visual().stickActive && !custom.Held(TouchButton::a) &&
          custom.TakePress(TouchButton::a) && !custom.TakePress(TouchButton::a),"lost short tap while moving");
    custom.ExternalButton(TouchButton::y,true);
    Check(custom.Held(TouchButton::y),"lost custom jump hold");
    custom.Configure(1600,720,TouchControlMode::pointer);
    Check(!custom.Held(TouchButton::y) && !custom.TakePress(TouchButton::y),"custom hold leaked into menu");
    press.tfinger.touchId=1;press.tfinger.x=.0625f;press.tfinger.y=.125f;
    large.Handle(press,true);
    Check(large.PopPointer(event) && event.type==SDL_MOUSEBUTTONDOWN && event.button.x==100,
          "HUD press was swallowed by stick");
    Finger(large,SDL_FINGERUP,0,98,90);
    Check(large.PopPointer(event) && event.type==SDL_MOUSEBUTTONUP && event.button.x==100,
          "edge jitter lost HUD release");
    large.Handle(press,true);
    CheckPointer(large,SDL_MOUSEBUTTONDOWN);
    Finger(large,SDL_FINGERMOTION,0,160,90);
    CheckPointer(large,SDL_MOUSEMOTION);
    Finger(large,SDL_FINGERUP,0,98,90);
    Check(large.PopPointer(event) && event.type==SDL_MOUSEBUTTONUP && event.button.x==98,
          "returning from a drag reattached the original HUD button");
    const auto a = controls.Layout().buttonCenters[0];
    Finger(controls, SDL_FINGERDOWN, 1, stick.x, stick.y);
    Finger(controls, SDL_FINGERDOWN, 2, 1120, 290);
    Finger(controls, SDL_FINGERDOWN, 3, a.x, a.y);
    Finger(controls, SDL_FINGERMOTION, 1, stick.x, stick.y - 90);
    Finger(controls, SDL_FINGERMOTION, 2, 1195, 310);
    Finger(controls, SDL_FINGERUP, 3, a.x, a.y);
    Check(controls.Visual().stickActive && controls.Movement().y > .99f, "multitouch interrupted the joystick");
    const auto camera = controls.TakeCamera();
    Check(std::abs(camera.x - 75.f) < .01f && std::abs(camera.y - 20.f) < .01f, "camera gesture was not relative");
    Check(!controls.Held(TouchButton::a) && controls.TakePress(TouchButton::a) && !controls.TakePress(TouchButton::a),
          "short button tap did not produce one edge");
    Finger(controls, SDL_FINGERUP, 2, 1195, 310);
    Check(!controls.PopPointer(event) && controls.Movement().y > .99f, "camera drag leaked into UI or movement");
    Finger(controls, SDL_FINGERUP, 1, stick.x, stick.y - 90);
    Check(!controls.Visual().stickActive && controls.Movement().y == 0.f, "releasing the joystick kept movement held");

    Finger(controls, SDL_FINGERDOWN, 10, 810, 300);
    Finger(controls, SDL_FINGERUP, 10, 812, 300);
    CheckPointer(controls, SDL_MOUSEBUTTONDOWN);
    CheckPointer(controls, SDL_MOUSEBUTTONUP);
    Finger(controls, SDL_FINGERDOWN, 10, 810, 300);
    Finger(controls, SDL_FINGERMOTION, 10, 1200, 300);
    Finger(controls, SDL_FINGERUP, 10, 810, 300);
    Check(!controls.PopPointer(event) && controls.TakeCamera()==TouchControlPoint{},
          "single center drag clicked or rotated the camera");

    Finger(controls, SDL_FINGERDOWN, 1, 200, 300);
    Finger(controls, SDL_FINGERMOTION, 1, 310, 300);
    Finger(controls, SDL_FINGERDOWN, 10, 600, 300);
    Finger(controls, SDL_FINGERDOWN, 11, 980, 300);
    Finger(controls, SDL_FINGERMOTION, 10, 580, 300);
    Check(controls.TakeDistanceSteps()==0, "pinch jitter moved the camera");
    Finger(controls, SDL_FINGERMOTION, 10, 520, 300);
    Check(controls.TakeDistanceSteps()==-1 && controls.TakeDistanceSteps()==0,
          "spread did not step closer exactly once");
    Finger(controls, SDL_FINGERMOTION, 10, 640, 300);
    Finger(controls, SDL_FINGERMOTION, 11, 1100, 300);
    Check(controls.TakeDistanceSteps()==0 && controls.Movement().x>.99f,
          "parallel pinch motion changed distance or interrupted movement");
    Finger(controls, SDL_FINGERUP, 10, 730, 300);
    Finger(controls, SDL_FINGERUP, 11, 1100, 300);
    Finger(controls, SDL_FINGERUP, 1, 310, 300);
    Check(controls.TakeDistanceSteps()==1 && !controls.PopPointer(event) &&
          controls.TakeCamera()==TouchControlPoint{}, "pinch release lost zoom or leaked input");

    press.tfinger.x=.5f;press.tfinger.y=.5f;
    controls.Handle(press,true);
    CheckPointer(controls,SDL_MOUSEBUTTONDOWN);
    Finger(controls,SDL_FINGERUP,0,800,360);
    CheckPointer(controls,SDL_MOUSEBUTTONUP);
    Finger(controls, SDL_FINGERDOWN, 10, 700, 300);
    Finger(controls, SDL_FINGERDOWN, 11, 920, 300);
    Finger(controls, SDL_FINGERUP, 11, 1180, 300);
    controls.Cancel();
    Finger(controls, SDL_FINGERUP, 10, 700, 300);
    Check(controls.TakeDistanceSteps()==0 && !controls.PopPointer(event),
          "canceled pinch leaked a step or tap");

    Finger(controls, SDL_FINGERDOWN, 4, 1300, 310);
    Finger(controls, SDL_FINGERUP, 4, 1300, 310);
    CheckPointer(controls, SDL_MOUSEBUTTONDOWN);
    CheckPointer(controls, SDL_MOUSEBUTTONUP);
    Finger(controls, SDL_FINGERDOWN, 5, 1530, 90);
    CheckPointer(controls, SDL_MOUSEBUTTONDOWN);
    controls.Cancel();
    CheckPointer(controls, SDL_MOUSEMOTION);
    CheckPointer(controls, SDL_MOUSEBUTTONUP);
    Finger(controls, SDL_FINGERUP, 5, 1530, 90);
    Check(!controls.PopPointer(event), "canceled finger triggered a click");

    Finger(controls, SDL_FINGERDOWN, 6, stick.x, stick.y);
    Finger(controls, SDL_FINGERMOTION, 6, stick.x, stick.y + 100);
    controls.Configure(1600, 720, TouchControlMode::pointer);
    Check(controls.Movement().y == 0.f && !controls.Visual().visible, "opening a modal did not release touch controls");

    controls.Configure(1600, 720, TouchControlMode::combat);
    const TouchControlPoint battleStick{620,190};
    Finger(controls, SDL_FINGERDOWN, 7, battleStick.x, battleStick.y);
    Finger(controls, SDL_FINGERUP, 7, battleStick.x, battleStick.y);
    CheckPointer(controls, SDL_MOUSEBUTTONDOWN);
    CheckPointer(controls, SDL_MOUSEBUTTONUP);
    const auto battleB = controls.Layout().buttonCenters[1];
    Finger(controls, SDL_FINGERDOWN, 7, battleStick.x, battleStick.y);
    Finger(controls, SDL_FINGERMOTION, 7, battleStick.x + 80, battleStick.y);
    Check(controls.Visual().combat && controls.Movement().x > .99f, "combat stick cannot select to the right");
    Finger(controls, SDL_FINGERMOTION, 7, battleStick.x - 80, battleStick.y);
    Check(controls.Movement().x < -.99f, "combat stick cannot select to the left");
    Finger(controls, SDL_FINGERUP, 7, battleStick.x, battleStick.y);
    Check(!controls.PopPointer(event), "combat drag confirmed an enemy");
    Finger(controls, SDL_FINGERDOWN, 8, battleB.x, battleB.y);
    Finger(controls, SDL_FINGERUP, 8, battleB.x, battleB.y);
    Check(controls.TakePress(TouchButton::b), "combat B tap was not delivered");
    Finger(controls, SDL_FINGERDOWN, 9, 1120, 235);
    Finger(controls, SDL_FINGERUP, 9, 1120, 235);
    CheckPointer(controls, SDL_MOUSEBUTTONDOWN);
    CheckPointer(controls, SDL_MOUSEBUTTONUP);
    Check(controls.TakeCamera().x == 0.f, "combat contact was routed to the field camera");
}
