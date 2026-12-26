#pragma once

#include <SDL.h>
#include <algorithm>

namespace pal4::sdl_game {

// Platform bindings live at the SDL boundary. Upper game logic consumes these
// capabilities and semantic button states without checking a platform macro.
struct GamepadPolicy {
    static bool ShowVirtualPad(bool available,bool active,bool force) {
        return available && (force || !active);
    }
#if defined(__SWITCH__) || defined(__ANDROID__) || defined(PAL4_IOS)
    static constexpr bool field_shortcuts=true;
    static constexpr bool hold_confirm_to_jump=true;
#else
    static constexpr bool field_shortcuts=false;
    static constexpr bool hold_confirm_to_jump=false;
#endif
#ifdef __SWITCH__
    static constexpr bool return_to_dev_launcher=true;
#else
    static constexpr bool return_to_dev_launcher=false;
#endif
    static bool JumpHeld(bool confirm, bool scene_ready, bool previous_confirm, bool already_held) {
        return hold_confirm_to_jump && confirm && scene_ready && (already_held || !previous_confirm);
    }
};

// Android can expose keyboards, remappers and vendor input nodes as gamepads.
// Enumeration and a nonzero axis at rest are not evidence of player intent.
class MobilePadActivation {
    bool active_{}, leftCentered_{}, rightCentered_{};
public:
    void ObserveButton(const SDL_Event& event, SDL_JoystickID id) {
        if(id<0)return;
        if((event.type==SDL_CONTROLLERBUTTONDOWN && event.cbutton.which==id) ||
           (event.type==SDL_JOYBUTTONDOWN && event.jbutton.which==id) ||
           (event.type==SDL_JOYHATMOTION && event.jhat.which==id && event.jhat.value!=SDL_HAT_CENTERED))
            active_=true;
    }
    void Sample(float x,float y,float rx,float ry) {
        leftCentered_|=x*x+y*y<.04f;
        rightCentered_|=rx*rx+ry*ry<.04f;
        if(leftCentered_ && x*x+y*y>.25f)active_=true;
    }
    bool Active() const {return active_;}
    bool AcceptAxis(SDL_GameControllerAxis axis) const {
        if(!active_)return false;
        if(axis==SDL_CONTROLLER_AXIS_LEFTX || axis==SDL_CONTROLLER_AXIS_LEFTY)return leftCentered_;
        if(axis==SDL_CONTROLLER_AXIS_RIGHTX || axis==SDL_CONTROLLER_AXIS_RIGHTY)return rightCentered_;
        return true;
    }
};

struct GamepadButton {
    bool held{}, pressed{}, released{};
};

struct SemanticGamepadFrame {
    GamepadButton confirm, cancel, secondary;
    GamepadButton switch_leader;
    GamepadButton previous_page, next_page, previous_category, next_category;
    bool up{}, down{}, left{}, right{};
    float x{}, y{}; // Original chapter convention: positive Y is forward/up.
    int MenuVertical(float adjusted_y) const { return up || adjusted_y > .5f ? -1 : down || adjusted_y < -.5f ? 1 : 0; }
    int MenuHorizontal(float adjusted_x) const { return left || adjusted_x < -.5f ? -1 : right || adjusted_x > .5f ? 1 : 0; }
};

// The platform mapping and transitions are captured once per application
// frame. Consumers must not infer an edge again after a modal closes.
class Controller {
#ifdef __ANDROID__
    MobilePadActivation activation_;
    bool rawCamera_{};
#endif
    SDL_GameController* game_{};
    SDL_Joystick* raw_{};
    int rawSecondaryButton_{2};
    bool confirm_{},cancel_{},secondary_{},switch_leader_{};
    bool previous_page_{},next_page_{},previous_category_{},next_category_{};
    static GamepadButton Edge(bool now,bool& previous) {
        const GamepadButton result{now,now&&!previous,!now&&previous};previous=now;return result;
    }
public:
    ~Controller(){Close();}
    Controller()=default;
    Controller(const Controller&)=delete;
    Controller& operator=(const Controller&)=delete;
    bool Mapped() const noexcept{return game_!=nullptr;}
    bool Attached() const noexcept{return raw_ && SDL_JoystickGetAttached(raw_)==SDL_TRUE;}
    SDL_JoystickID Instance() const noexcept{return raw_?SDL_JoystickInstanceID(raw_):-1;}
    bool Active() const noexcept {
#ifdef __ANDROID__
        return activation_.Active() && Attached();
#else
        return Attached();
#endif
    }
#ifdef __ANDROID__
    void ObserveButton(const SDL_Event& event){
        activation_.ObserveButton(event,Instance());
    }
#endif
    void Close(){
#ifdef __ANDROID__
        activation_={};
        rawCamera_=false;
        confirm_=cancel_=secondary_=switch_leader_=false;
        previous_page_=next_page_=previous_category_=next_category_=false;
#endif
        if(game_)SDL_GameControllerClose(game_);else if(raw_)SDL_JoystickClose(raw_);game_=nullptr;raw_=nullptr;
    }
    // Explicit device selection for the private in-process virtual-pad test.
    // Normal gameplay continues to use Open() and its existing policy.
    bool OpenTestInstance(SDL_JoystickID instance){
        Close();
        for(int i=0;i<SDL_NumJoysticks();++i){
            if(SDL_JoystickGetDeviceInstanceID(i)!=instance)continue;
            if(!SDL_IsGameController(i))return false;
            game_=SDL_GameControllerOpen(i);
            if(!game_)return false;
            raw_=SDL_GameControllerGetJoystick(game_);
            return raw_ && SDL_JoystickInstanceID(raw_)==instance;
        }
        return false;
    }
    void Open(SDL_JoystickID preferred=-1){
        Close();
        rawSecondaryButton_=2;
        const int count=SDL_NumJoysticks();
        for(int i=0;i<count;++i){
            if(preferred>=0 && SDL_JoystickGetDeviceInstanceID(i)!=preferred)continue;
            if(!SDL_IsGameController(i))continue;
            game_=SDL_GameControllerOpen(i);
            if(!game_)continue;
            raw_=SDL_GameControllerGetJoystick(game_);
#if defined(__ANDROID__) || defined(PAL4_IOS)
            // SDL also maps Android D-pad keyboards as controllers, including
            // the emulator keyboard with Enter mapped to A. They must not take
            // over from touchscreen controls or claim the active controller.
            const bool hasStick=SDL_JoystickNumAxes(raw_)>=2;
            const bool hasFaceButtons=SDL_GameControllerHasButton(game_,SDL_CONTROLLER_BUTTON_X) ||
                SDL_GameControllerHasButton(game_,SDL_CONTROLLER_BUTTON_Y);
            if(!hasStick && !hasFaceButtons){
                Close();
                continue;
            }
#endif
            return;
        }
        for(int i=0;i<count && !raw_;++i){
            if(preferred>=0 && SDL_JoystickGetDeviceInstanceID(i)!=preferred)continue;
#if defined(__ANDROID__) || defined(PAL4_IOS)
            // Raw mapping requires a known game controller with stick axes.
            if(SDL_JoystickGetDeviceType(i)!=SDL_JOYSTICK_TYPE_GAMECONTROLLER)continue;
#endif
            raw_=SDL_JoystickOpen(i);
#if defined(__ANDROID__) || defined(PAL4_IOS)
            if(raw_ && SDL_JoystickNumAxes(raw_)<2)Close();
#ifdef __ANDROID__
            // Android SDL stores the Java axis capability mask in GUID bytes
            // 14-15. Do not undo the trigger filter on the unmapped path.
            if(raw_)rawCamera_=(SDL_JoystickGetGUID(raw_).data[14]&0x0c)==0x0c;
#endif
#endif
        }
#if defined(_WIN32)
        // Beitong Asura 3 Switch-mode USB receiver is exposed as raw HID.
        // Its physical X is button 3, not the generic raw X at button 2.
        if(raw_ && SDL_JoystickGetVendor(raw_)==0x20bc && SDL_JoystickGetProduct(raw_)==0x506d)
            rawSecondaryButton_=3;
#endif
    }
    bool Button(SDL_GameControllerButton button,int fallback)const{
#ifdef __ANDROID__
        if(!activation_.Active())return false;
#endif
        if(game_)return SDL_GameControllerGetButton(game_,button)!=0;
        if(!raw_)return false;
        if(SDL_JoystickNumHats(raw_)>0){const auto hat=SDL_JoystickGetHat(raw_,0);
            if(button==SDL_CONTROLLER_BUTTON_DPAD_UP)return hat&SDL_HAT_UP;
            if(button==SDL_CONTROLLER_BUTTON_DPAD_DOWN)return hat&SDL_HAT_DOWN;
            if(button==SDL_CONTROLLER_BUTTON_DPAD_LEFT)return hat&SDL_HAT_LEFT;
            if(button==SDL_CONTROLLER_BUTTON_DPAD_RIGHT)return hat&SDL_HAT_RIGHT;}
        return fallback<SDL_JoystickNumButtons(raw_) && SDL_JoystickGetButton(raw_,fallback)!=0;
    }
private:
    float ReadAxis(SDL_GameControllerAxis axis,int fallback)const{
#ifdef __ANDROID__
        if(!game_ && !rawCamera_ && (axis==SDL_CONTROLLER_AXIS_RIGHTX || axis==SDL_CONTROLLER_AXIS_RIGHTY))return 0.f;
#endif
        const auto value=game_?SDL_GameControllerGetAxis(game_,axis):raw_ && fallback<SDL_JoystickNumAxes(raw_)?SDL_JoystickGetAxis(raw_,fallback):0;
        return std::clamp(value/32767.f,-1.f,1.f);
    }
public:
    float Axis(SDL_GameControllerAxis axis,int fallback)const{
#ifdef __ANDROID__
        if(!activation_.AcceptAxis(axis))return 0.f;
#endif
        return ReadAxis(axis,fallback);
    }
    SemanticGamepadFrame Sample(){
#ifdef __ANDROID__
        if(!Attached())return {};
        activation_.Sample(ReadAxis(SDL_CONTROLLER_AXIS_LEFTX,0),ReadAxis(SDL_CONTROLLER_AXIS_LEFTY,1),
                           ReadAxis(SDL_CONTROLLER_AXIS_RIGHTX,2),ReadAxis(SDL_CONTROLLER_AXIS_RIGHTY,3));
        if(!activation_.Active())return {};
#endif
#ifdef __SWITCH__
        const bool confirm=Button(SDL_CONTROLLER_BUTTON_B,1),cancel=Button(SDL_CONTROLLER_BUTTON_A,0),secondary=Button(SDL_CONTROLLER_BUTTON_Y,3);
#else
        const bool confirm=Button(SDL_CONTROLLER_BUTTON_A,0),cancel=Button(SDL_CONTROLLER_BUTTON_B,1),secondary=Button(SDL_CONTROLLER_BUTTON_X,rawSecondaryButton_);
#endif
        SemanticGamepadFrame result;
        result.confirm=Edge(confirm,confirm_);result.cancel=Edge(cancel,cancel_);result.secondary=Edge(secondary,secondary_);
        result.switch_leader=Edge(Mapped() && Button(SDL_CONTROLLER_BUTTON_LEFTSTICK,0),switch_leader_);
        result.previous_page=Edge(Button(SDL_CONTROLLER_BUTTON_LEFTSHOULDER,4),previous_page_);
        result.next_page=Edge(Button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,5),next_page_);
        result.previous_category=Edge(Axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT,4)>.5f,previous_category_);
        result.next_category=Edge(Axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT,5)>.5f,next_category_);
        result.up=Button(SDL_CONTROLLER_BUTTON_DPAD_UP,11);result.down=Button(SDL_CONTROLLER_BUTTON_DPAD_DOWN,12);
        result.left=Button(SDL_CONTROLLER_BUTTON_DPAD_LEFT,13);result.right=Button(SDL_CONTROLLER_BUTTON_DPAD_RIGHT,14);
        result.x=Axis(SDL_CONTROLLER_AXIS_LEFTX,0);result.y=-Axis(SDL_CONTROLLER_AXIS_LEFTY,1);
        return result;
    }
};
}
