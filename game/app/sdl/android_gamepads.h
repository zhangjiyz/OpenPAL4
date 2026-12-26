#pragma once

#include "sdl_gamepad.h"
#include <map>

namespace pal4::sdl_game {

// SDL Android drops axis events from unopened devices and translates their
// buttons to keyboard input. Keep eligible devices open, but consume one at
// a time: a passive built-in node must not hide a newly connected pad.
class AndroidGamepads {
    struct Entry {
        Controller pad;
        bool tilted{};
    };
    std::map<SDL_JoystickID,Entry> devices_;
    SDL_JoystickID selected_{-1};
    const Controller* Selected() const {
        const auto it=devices_.find(selected_);
        return it==devices_.end()?nullptr:&it->second.pad;
    }
public:
    void Open(){
        std::erase_if(devices_,[](const auto& pair){return !pair.second.pad.Attached();});
        for(int i=0;i<SDL_NumJoysticks();++i){
            const auto id=SDL_JoystickGetDeviceInstanceID(i);
            if(id<0)continue;
            auto [it,added]=devices_.try_emplace(id);
            if(!added)continue;
            it->second.pad.Open(id);
            if(!it->second.pad.Attached())devices_.erase(it);
        }
        if(!Selected())selected_=devices_.empty()?-1:devices_.begin()->first;
    }
    bool Attached() const {const auto* p=Selected();return p && p->Attached();}
    bool Active() const {const auto* p=Selected();return p && p->Active();}
    bool Mapped() const {const auto* p=Selected();return p && p->Mapped();}
    bool Button(SDL_GameControllerButton button,int fallback) const {
        const auto* p=Selected();return p && p->Button(button,fallback);
    }
    float Axis(SDL_GameControllerAxis axis,int fallback) const {
        const auto* p=Selected();return p?p->Axis(axis,fallback):0.f;
    }
    void ObserveButton(const SDL_Event& event){
        if(event.type==SDL_JOYHATMOTION && event.jhat.value==SDL_HAT_CENTERED)return;
        const auto id=event.type==SDL_CONTROLLERBUTTONDOWN?event.cbutton.which:
            event.type==SDL_JOYBUTTONDOWN?event.jbutton.which:event.jhat.which;
        const auto it=devices_.find(id);
        if(it==devices_.end())return;
        it->second.pad.ObserveButton(event);
        selected_=id;
    }
    SemanticGamepadFrame Sample(){
        SemanticGamepadFrame current;
        for(auto& [id,entry]:devices_){
            const auto frame=entry.pad.Sample();
            const auto magnitude=frame.x*frame.x+frame.y*frame.y;
            if(magnitude<.04f)entry.tilted=false;
            if(!entry.tilted && magnitude>.25f){
                selected_=id;
                entry.tilted=true;
            }
            if(id==selected_)current=frame;
        }
        return current;
    }
};
}
