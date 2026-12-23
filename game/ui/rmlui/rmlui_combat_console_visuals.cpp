#include "rmlui_combat_console_visuals.h"

#include "combat_host_services.h"
#include "../../app/combat/live_battle.h"
#include "../../app/combat/platform.h"
#include "../../app/combat/combat_ending_window_port.h"
#include "rmlui_combat_actor_overlay.h"
#include "../../app/combat/ending_tasks.h"
#include "ui/game/combat_result_icon_creator.h"
#include "core/combat/system_owner.h"
#include "core/objects/object_memory.h"
#include "media/audio/sound.h"
#include "ui/game/ui_text_image_animation.h"
#include "ui/game/ui_text_image_overlay.h"
#include <bit>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

namespace pal4::sdl_game {
struct RmlCombatConsoleVisuals::Impl {
    portable::ChapterCombatSystemOwner& system;
    portable::SoundServices& sounds;
    portable::ObjectMemory& memory;
    std::unique_ptr<ICombatActorOverlay> overlay;
    ChapterCombatPlatform* platform{};
    ChapterCombatLiveBattle* battle{};
    std::set<std::uint32_t> owned;
    std::uint32_t pending{};
    bool constructed{};

    Impl(portable::ChapterCombatSystemOwner& combat,portable::SoundServices& sound,
        std::shared_ptr<portable::DrawOverlayView> view)
         :system(combat),sounds(sound),memory(system.Memory()),overlay(CreateRmlCombatActorOverlay(memory,std::move(view),
#if defined(__ANDROID__) || defined(PAL4_IOS)
            true
#else
            false
#endif
        )){}
    ChapterCombatConsoleQueue& Queue(){
        if(!platform || platform->LiveBattle()!=battle)
            throw std::logic_error("Combat ending visual requires its live console queue");
        return platform->ConsoleAnimations();
    }
    void RequirePending(std::uint32_t address) const {
        if(!pending || address!=pending)throw std::logic_error("foreign Combat ending visual candidate");
    }
    void RequireQueued(std::uint32_t address) const {
        if(address==pending || !owned.contains(address))throw std::logic_error("foreign Combat ending visual activity");
    }
    std::uint32_t Allocate(std::uint32_t size){
        (void)Queue();
        if(pending || (size!=68u && size!=72u))throw std::logic_error("Combat ending visual allocation");
        const auto address=memory.Allocate(size);
        try{owned.insert(address);}catch(...){(void)memory.Free(address);throw;}
        pending=address;
        return address;
    }
    std::uint32_t Construct(std::uint32_t address,bool delayed){
        RequirePending(address);
        const auto result=delayed?UiTextImageAnimation::ConstructDelayed(address,0u,overlay->Overlay()):
            UiTextImageAnimation::Construct(address,0u,overlay->Overlay());
        constructed=true;
        return result;
    }
    void Discard(){
        if(!pending)return;
        if(constructed)(void)UiTextImageOverlay::Destroy(pending,overlay->Overlay());
        (void)memory.Free(pending);
        owned.erase(pending);
        pending=0;
        constructed=false;
    }
    void Add(std::uint32_t address){
        RequirePending(address);
        if(!constructed)throw std::logic_error("Combat ending visual is unconstructed");
        Queue().Add(address,true,false);
        pending=0;
        constructed=false;
    }
    void Position(std::uint32_t address,float x,float y){
        RequirePending(address);
        (void)UiTextImageOverlay::SetPosition(address,std::bit_cast<std::uint32_t>(x),
            std::bit_cast<std::uint32_t>(y),overlay->Overlay());
    }
    void Image(std::uint32_t address,std::string_view set,std::string_view name,float scale){
        RequirePending(address);
        UiTextImageOverlay::SetImage(address,set,name,std::bit_cast<std::uint32_t>(scale),overlay->Overlay());
    }
    void Timing(std::uint32_t address,float start,float end){
        RequirePending(address);
        (void)UiTextImageAnimation::SetTiming(address,std::bit_cast<std::uint32_t>(start),
            std::bit_cast<std::uint32_t>(end),overlay->Overlay());
    }
    struct ResultRuntime final : ICombatResultIconRuntime {
        Impl& owner;
        ::ChapterCombatEndingTasks* tasks;
        ::ICombatEndingWindowPort* window;
        std::uint32_t child;
        ResultRuntime(Impl& value,::ChapterCombatEndingTasks* ending_tasks=nullptr,
            ::ICombatEndingWindowPort* ending_window=nullptr,std::uint32_t element=0)
            :owner(value),tasks(ending_tasks),window(ending_window),child(element){}
        std::uint32_t Allocate(std::uint32_t bytes) override {return owner.Allocate(bytes);}
        std::uint32_t ConstructFontElement(std::uint32_t address) override {return owner.Construct(address,false);}
        void SetDimensions(std::uint32_t address,float x,float y) override {owner.Position(address,x,y);}
        void SetImageset(std::uint32_t address,std::string_view set,std::string_view name,float scale) override {
            owner.Image(address,set,name,scale);
        }
        void SetFont(std::uint32_t address,std::string_view text,std::string_view font,float scale) override {
            owner.RequirePending(address);
            (void)UiTextImageOverlay::SetTextAndFont(address,text,font,std::bit_cast<std::uint32_t>(scale),
                owner.overlay->Overlay());
        }
        void SetFontProperties(std::uint32_t address,float first,float second) override {owner.Timing(address,first,second);}
        std::uint32_t ElementList() override {return owner.Queue().Console();}
        void AddElement(std::uint32_t list,bool owned,std::uint32_t address) override {
            if(!owned || list!=ElementList())throw std::logic_error("Combat ending visual queue identity");
            owner.Add(address);
        }
        std::uint32_t ReadWord(std::uint32_t address) override {
            if(tasks && window && address==child+60u)return tasks->Word(child,60u);
            if(window && address==window->Address()+428u)return window->PresentationWord(428u);
            throw std::out_of_range("Combat rank result word");
        }
        void WriteWord(std::uint32_t address,std::uint32_t value) override {
            if(!owner.pending || (address!=owner.pending && address!=owner.pending+68u))
                throw std::out_of_range("Combat rank animation word");
            owner.memory.WriteDword(address,value);
        }
        void PlaySound(std::string_view name,std::uint32_t mode) override {
            if(!window || mode!=1u || !name.ends_with(".wav"))throw std::logic_error("Combat rank sound");
            if(!owner.system.ReadByte(owner.system.Token()+516u))
                (void)owner.sounds.PlayEffectSample("gamedata\\PALSound\\"+std::string(name),true);
        }
    };
};

RmlCombatConsoleVisuals::RmlCombatConsoleVisuals(portable::ChapterCombatSystemOwner& system,
    portable::SoundServices& sound,std::shared_ptr<portable::DrawOverlayView> view)
    :impl_(std::make_unique<Impl>(system,sound,std::move(view))){}
RmlCombatConsoleVisuals::~RmlCombatConsoleVisuals(){try{Retire();}catch(...){std::terminate();}}
void RmlCombatConsoleVisuals::Bind(ChapterCombatPlatform& platform,ChapterCombatLiveBattle& battle){
    auto& p=*impl_;
    if(p.platform==&platform && p.battle==&battle)return;
    if(p.platform || platform.LiveBattle()!=&battle)
        throw std::logic_error("Combat ending visual binding requires the current live battle");
    battle.ReleaseConsoleActivity();
    platform.BindConsoleActivity(*this);
    p.platform=&platform;
    p.battle=&battle;
}
bool RmlCombatConsoleVisuals::Bound() const noexcept{return impl_->platform!=nullptr;}
void RmlCombatConsoleVisuals::ShowVictory(){
    auto& p=*impl_;
    Impl::ResultRuntime runtime(p);
    try{(void)CombatConsoleUiInitializer::Initialize(runtime);}
    catch(...){p.Discard();throw;}
}
void RmlCombatConsoleVisuals::ShowRank(std::uint32_t child,::ChapterCombatEndingTasks& tasks,::ICombatEndingWindowPort& window){
    auto& p=*impl_;
    (void)p.Queue();
    if(!tasks.UsesWindow(window) || tasks.Word(child,60u)!=window.Address())
        throw std::invalid_argument("Combat rank child belongs to another window");
    Impl::ResultRuntime runtime(p,&tasks,&window,child);
    try{(void)CombatResultIconCreator::Create(child,runtime);}
    catch(...){p.Discard();throw;}
}
void RmlCombatConsoleVisuals::ShowDefeat(std::string_view set,std::string_view name,float scale,float x,float y){
    auto& p=*impl_;
    try{
        const auto address=p.Allocate(72u);
        (void)p.Construct(address,true);
        p.memory.WriteDword(address+68u,std::bit_cast<std::uint32_t>(2.f));
        p.Timing(address,1.f,2.f);
        p.Position(address,x,y);
        p.Image(address,set,name,scale);
        p.Add(address);
    }catch(...){p.Discard();throw;}
}
void RmlCombatConsoleVisuals::Render(){
    auto& p=*impl_;
    if(!p.platform)return;
    p.overlay->Render([&]{(void)p.Queue().Dispatch(0);});
}
void RmlCombatConsoleVisuals::Reset(){
    auto& p=*impl_;
    if(p.platform)p.Queue().Reset();
    p.Discard();
    if(!p.owned.empty())throw std::logic_error("Combat ending visual queue retained activity");
}
void RmlCombatConsoleVisuals::Retire(){
    auto& p=*impl_;
    Reset();
    if(!p.platform)return;
    p.platform->UnbindConsoleActivity(*this);
    p.platform=nullptr;
    p.battle=nullptr;
}
void RmlCombatConsoleVisuals::DeleteAnimation(std::uint32_t address){
    auto& p=*impl_;p.RequireQueued(address);
    p.overlay->Activities().DeleteAnimation(address);
    p.owned.erase(address);
}
void RmlCombatConsoleVisuals::AdvanceAnimation(std::uint32_t address,float elapsed){
    auto& p=*impl_;p.RequireQueued(address);
    p.overlay->Activities().AdvanceAnimation(address,elapsed);
}
void RmlCombatConsoleVisuals::CallAnimationEvent(std::uint32_t address,std::uint32_t event){
    auto& p=*impl_;p.RequireQueued(address);
    p.overlay->Activities().CallAnimationEvent(address,event);
}
std::uint32_t RmlCombatConsoleVisuals::AnimationFinished(std::uint32_t address){
    auto& p=*impl_;p.RequireQueued(address);
    return p.overlay->Activities().AnimationFinished(address);
}
}
