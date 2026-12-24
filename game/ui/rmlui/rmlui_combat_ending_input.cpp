#include "rmlui_combat_ending_input.h"
#include "../../app/combat/ending_request.h"

#include "core/combat/combat_ending_window_input.h"
#include "core/combat/system_owner.h"
#include "ui/game/control_page_view.h"
#include <stdexcept>
#include <utility>

namespace pal4::sdl_game {
struct RmlCombatEndingInput::Impl final : ICombatEndingWindowInputRuntime {
    static constexpr std::uint32_t window=0x1000u,event=0x2000u;
    portable::ControlPageView& view;
    portable::ChapterCombatSystemOwner& system;
    RmlCombatEndingInputServices services;
    CombatEndingRequest end;
    std::uint32_t result{3u},input{};
    bool busy{},closed{};

    Impl(portable::ControlPageView& page,portable::ChapterCombatSystemOwner& combat,RmlCombatEndingInputServices callbacks)
        :view(page),system(combat),services(std::move(callbacks)){
        if(!services.resultStep || !services.showResult || !services.hideResult || !services.writeResult)
            throw std::invalid_argument("Combat Ending input requires its live presentation and sequence");
        view.SetInputBlocker("Root",true);
        view.BindPointerPress([this](const portable::ControlPointerEvent& action){
            if(action.kind==portable::ControlPointerEvent::Kind::press)(void)Dispatch(0u,true);
        });
    }
    std::uint32_t ReadWord(std::uint32_t address) override {
        if(address==window+436u)return result;
        if(address==window+716u)return services.resultStep();
        if(address==event+16u || address==event+28u)return input;
        throw std::out_of_range("Combat Ending input word");
    }
    void WriteWord(std::uint32_t address,std::uint32_t value) override {
        if(address!=window+436u || value!=3u)throw std::invalid_argument("Combat Ending result write");
        services.writeResult(value);
        result=value;
    }
    std::uint32_t CombatSystem() override {return system.Token();}
    std::uint32_t EndCombatSequence(std::uint32_t owner,std::uint32_t value) override {
        if(owner!=system.Token())throw std::invalid_argument("Combat Ending foreign system");
        RequestEnd(value);
        return 0;
    }
    void ShowResult(std::uint32_t owner) override {
        if(owner!=window)throw std::invalid_argument("Combat Ending window");
        services.showResult();
    }
    void HideResult(std::uint32_t owner) override {
        if(owner!=window)throw std::invalid_argument("Combat Ending window");
        services.hideResult();
    }
    bool Dispatch(std::uint32_t key,bool mouse) {
        if(closed || !view.Presented() || end.Pending() || result==3u)return false;
        if(busy)throw std::logic_error("Combat Ending input reentered");
        busy=true;input=key;
        struct Reset{bool& busy;~Reset(){busy=false;}} reset{busy};
        return mouse?CombatEndingWindowInput::HandleMouseDown(window,event,*this)!=0:
            CombatEndingWindowInput::HandleInput(window+40u,event,*this)!=0;
    }
    void RequestEnd(std::uint32_t value) {
        if(closed)throw std::logic_error("Combat Ending input is closed");
        end.Request(value);
    }
};

RmlCombatEndingInput::RmlCombatEndingInput(portable::ControlPageView& view,portable::ChapterCombatSystemOwner& system,
    RmlCombatEndingInputServices services):impl_(std::make_unique<Impl>(view,system,std::move(services))){}
RmlCombatEndingInput::~RmlCombatEndingInput(){try{Close();}catch(...){std::terminate();}}
void RmlCombatEndingInput::SetResult(std::uint32_t value){
    if(impl_->closed || (value!=3u && (impl_->busy || impl_->end.Pending())))
        throw std::logic_error("Combat Ending result unavailable");
    impl_->result=value;
}
bool RmlCombatEndingInput::Key(std::uint32_t key){return impl_->Dispatch(key,false);}
bool RmlCombatEndingInput::Pointer(const portable::ControlPointerEvent& action){
    return action.kind==portable::ControlPointerEvent::Kind::press && impl_->Dispatch(0u,true);
}
void RmlCombatEndingInput::RequestEnd(std::uint32_t value){impl_->RequestEnd(value);}
std::optional<std::uint32_t> RmlCombatEndingInput::TakeEndRequest(){
    if(impl_->busy)throw std::logic_error("cannot retire Combat Ending during input");
    if(impl_->end.Pending())impl_->result=3u;
    return impl_->end.Take();
}
void RmlCombatEndingInput::Close(){
    auto& p=*impl_;
    if(p.closed)return;
    if(p.busy)throw std::logic_error("cannot close Combat Ending during input");
    p.view.BindPointerPress({});
    p.view.SetInputBlocker("Root",false);
    p.end={};
    p.closed=true;
}
}
