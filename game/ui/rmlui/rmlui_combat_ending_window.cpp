#include "rmlui_combat_ending_window.h"
#include "rmlui_combat_ending_layout.h"
#include "rmlui_combat_activities.h"
#include "rmlui_combat_pages.h"
#include "ui_frame_manager.h"
#include "core/combat/combat_ending_window_visibility.h"
#include "core/combat/combat_ending_window_elements.h"
#include "core/combat/combat_ending_window_constructor.h"
#include "core/combat/combat_ending_window_prize_events.h"
#include "ui/game/native_control_page_binding.h"
#include "core/scripting/native_script_event_router.h"
#include "core/combat/combat_task_queue.h"
#include "core/combat/report.h"
#include "core/characters/player.h"
#include "media/audio/sound.h"
#include "ui/game/ui_icon_catalog.h"
#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>

namespace pal4::sdl_game {
struct RmlCombatEndingWindow::Impl final:pal4::ICombatEndingWindowVisibilityRuntime,
    pal4::ICombatEndingWindowActivityRuntime,pal4::ICombatEndingWindowElementsRuntime,
    pal4::ICombatEndingWindowConstructorRuntime,pal4::IUiIconImagesRuntime {
    static constexpr std::uint32_t owner=0x7a000000u,control_base=0x7b000000u,callback=0x7c000000u,
        hint_memory=0x7e000000u,list_node=0x7f000000u;
    RmlCombatPages& pages;
    ICombatSystemUiRuntime& ui;
    RmlCombatActivities& activities;
    portable::CombatTaskQueue& queue;
    portable::SoundServices& sounds;
    NativeScriptEventRouter& router;
    RmlCombatEndingWindowServices services;
    portable::PlayerRoster& party;
    NativeControlPageBinding view;
    std::vector<portable::UiControlDefinition> definitions;
    std::array<std::uint32_t,180> image{};
    std::map<std::string,std::uint32_t,std::less<>> controls;
    RmlCombatEndingLayout layout{view};
    portable::ChapterCombatReport report;
    std::array<std::uint32_t,6> callback_words{};
    std::uint32_t next_control{},next_hint{},prize{};
    bool visible{},closed{};

    Impl(RmlCombatPages& p,std::shared_ptr<portable::ControlPageView> page,portable::UiReader reader,
        portable::PlayerRoster& players,ICombatSystemUiRuntime& u,RmlCombatActivities& frames,
        portable::CombatTaskQueue& q,portable::SoundServices& sound,NativeScriptEventRouter& r,
        RmlCombatEndingWindowServices callbacks)
        :pages(p),ui(u),activities(frames),queue(q),sounds(sound),router(r),services(std::move(callbacks)),
         party(players),view("CombatEndingWindow/",std::move(page),reader),
         definitions(portable::DialogAssets(std::move(reader)).ControlTree("CombatEndingWindow")) {
        if(!party.Prepared() || &pages.View(RmlCombatPages::Page::ending)!=view.view.get() ||
           !services.setResult || !services.processPrize || !services.acquireHint || !services.cleanupHint || !services.releaseHint)
            throw std::invalid_argument("Ending requires live party, event, hint and page owners");
        try{(void)CombatEndingWindowConstructor::Construct(owner,"CombatEndingWindow",*this);}
        catch(...){Retire();throw;}
    }
    ~Impl(){try{Close();}catch(...){std::terminate();}}
    std::uint32_t Token(std::string_view name){
        if(const auto it=controls.find(name);it!=controls.end())return it->second;
        const auto id=control_base+(++next_control)*0x1000u;
        view.RegisterWindow(id,name);
        controls.emplace(name,id);
        return id;
    }
    std::uint32_t Parent(std::uint32_t id){
        const auto& name=view.Name(id);
        const auto control=std::find_if(definitions.begin(),definitions.end(),[&](const auto& item){return item.name==name;});
        if(control==definitions.end())throw std::out_of_range("Ending source parent");
        return control->parent.empty()?0:Token(control->parent);
    }
    std::uint32_t ReadWord(std::uint32_t a)override{
        if(a>=callback && a<callback+24u && !(a%4u))return callback_words[(a-callback)/4u];
        if(a>=68u && view.Owns(a-68u))return Parent(a-68u);
        if(a<owner || a>=owner+720u || a%4u)throw std::out_of_range("Ending word");
        return image[(a-owner)/4u];
    }
    void WriteWord(std::uint32_t a,std::uint32_t value)override{
        if(a>=callback && a<callback+24u && !(a%4u)){callback_words[(a-callback)/4u]=value;return;}
        if(a<owner || a>=owner+720u || a%4u)throw std::out_of_range("Ending word write");
        if(a==owner+436u)services.setResult(value);
        image[(a-owner)/4u]=value;
    }
    void WriteByte(std::uint32_t a,std::uint8_t value)override{
        if(a<owner || a>=owner+720u)throw std::out_of_range("Ending byte write");
        auto& word=image[(a-owner)/4u];const auto shift=((a-owner)%4u)*8u;word=(word&~(0xffu<<shift))|(static_cast<std::uint32_t>(value)<<shift);
    }
    void LoadLayout(std::uint32_t a,std::string_view name)override{if(a!=owner || name!="CombatEndingWindow")throw std::invalid_argument("Ending layout");image[9]=Token(definitions.at(0).name);}
    std::uint32_t CreateListNode()override{return list_node;}
    void ConstructStream(std::uint32_t a)override{if(a!=owner+420u)throw std::invalid_argument("Ending report stream");report={};}
    std::uint32_t GetImageset(std::string_view name)override{return view.SourceImageset(name);}
    std::uint32_t GetImage(std::uint32_t set,std::string_view name)override{return view.SourceImage(set,name);}
    std::uint32_t FindImage(std::string_view set,std::string_view name)override{return GetImage(GetImageset(set),name);}
    std::uint32_t FindIcon(std::uint32_t slot,std::uint32_t variant,std::uint32_t flags)override{
        if(slot>=4u || variant || flags)throw std::invalid_argument("Ending icon arguments");
        return UiIconCatalog::GetIconImageForPlayerState(static_cast<std::int32_t>(slot),0,party.Slots()[0].name=="102",*this);
    }
    std::uint32_t AllocateHint(std::uint32_t bytes)override{if(bytes!=pal4::CombatEndingWindowConstructor::kHintSize || next_hint>=4u)throw std::invalid_argument("Ending hint allocation");return hint_memory+(++next_hint)*0x100u;}
    std::uint32_t ConstructHint(std::uint32_t memory,std::string_view name)override{if(memory<=hint_memory || (memory-hint_memory)%0x100u || memory>hint_memory+0x400u)throw std::invalid_argument("Ending hint memory");return services.acquireHint((memory-hint_memory)/0x100u-1u,name);}
    void FreeHint(std::uint32_t memory)override{if(memory<=hint_memory || memory>hint_memory+0x400u)throw std::invalid_argument("Ending hint release");}
    void SetupElements(std::uint32_t a)override{if(a!=owner)throw std::invalid_argument("Ending elements owner");pal4::CombatEndingWindowElements::Setup(owner,*this);}
    std::uint32_t EventKey(std::string_view name)override{return router.Key(name);}
    std::uint32_t EventRouter()override{return 1u;}
    std::uint32_t Register(std::uint32_t r,std::uint32_t mode,std::uint32_t key,std::uint32_t a,std::uint32_t method)override{
        if(r!=1u || mode!=2u || a!=owner || method!=pal4::CombatEndingWindowPrizeEvents::kUpdateCallback || prize)throw std::invalid_argument("Ending prize subscription");
        prize=router.Subscribe(key,mode,[this](std::uint32_t payload){services.processPrize(payload);});return prize;
    }
    bool TryClearOwnedSlots(std::uint32_t a,std::uint32_t offset,std::uint32_t count)override{
        if(a!=owner || offset!=pal4::CombatEndingWindowPrizeEvents::kHandleOffset || count!=1u)throw std::invalid_argument("Ending subscription cleanup");
        if(prize){(void)router.Unsubscribe(prize);prize=0u;}image[offset/4u]=0u;return true;
    }
    std::uint32_t FindEventGroup(std::uint32_t,std::uint32_t)override{throw std::logic_error("Ending legacy event group unavailable");}
    void ReleaseOwnedSlot(std::uint32_t)override{throw std::logic_error("Ending legacy subscription unavailable");}
    void FreeNode(std::uint32_t)override{throw std::logic_error("Ending legacy subscription node unavailable");}
    void SetParent(std::uint32_t a,std::uint8_t value,std::uint32_t parent)override{
        if(a!=owner || value>1u || parent)throw std::invalid_argument("Ending parent");
        pages.SetVisible(RmlCombatPages::Page::ending,value!=0u);visible=value!=0u;
    }
    void SetVisible(std::uint32_t id,bool value)override{
        view.Visible(id,value);
    }
    std::string LayoutPrefix(std::uint32_t a)override{if(a!=owner+20u)throw std::invalid_argument("Ending prefix");return {};}
    std::uint32_t FindWindow(std::uint32_t a,std::string_view name)override{if(a!=owner)throw std::invalid_argument("Ending layout owner");return Token(name);}
    void SetAlwaysOnTop(std::uint32_t id,bool value)override{view.view->SetAlwaysOnTop(view.Name(id),value);}
    void SetFormatting(std::uint32_t id,std::uint32_t h,std::uint32_t v)override{view.view->SetTextFormatting(view.Name(id),h,v);}
    void SetHorizontalFormatting(std::uint32_t id,std::uint32_t h)override{
        const auto state=view.view->Snapshot();const auto it=state.controls.find(view.Name(id));
        const auto v=it!=state.controls.end() && it->second.text_format?(*it->second.text_format)[1]:2u;
        SetFormatting(id,h,v);
    }
    void SetClippedByParent(std::uint32_t id,bool value)override{view.view->SetClipped(view.Name(id),value);}
    float GetYPosition(std::uint32_t id)override{return layout.PanelY(id);}
    float GetWidth(std::uint32_t id)override{return layout.BarWidth(id);}
    CombatUiPosition GetPosition(std::uint32_t id,std::uint32_t mode)override{
        if(mode>1u)throw std::invalid_argument("Ending position mode");
        const auto pos=mode?view.Position(id):view.view->RelativePosition(view.Name(id));
        return {pos[0],pos[1]};
    }
    CombatUiPosition WindowToScreen(std::uint32_t id,CombatUiPosition pos)override{
        const auto xy=view.Position(id),size=view.Size(id);
        return {xy[0]+pos.x*size[0],xy[1]+pos.y*size[1]};
    }
    std::uint32_t GuiRootWindow()override{return image[9];}
    CombatUiPosition AbsoluteToRelative(std::uint32_t id,CombatUiPosition pos)override{
        if(id!=image[9])throw std::invalid_argument("Ending position root");
        return {pos.x/800.f,pos.y/600.f};
    }
    std::uint32_t AllocateCallback(std::uint32_t bytes)override{if(bytes!=24u)throw std::invalid_argument("Ending callback size");return callback;}
    std::uint32_t SubscribeMouseDown(std::uint32_t root,std::uint32_t token)override{
        if(root!=image[9] || token!=callback || callback_words[2]!=pal4::CombatEndingWindowElements::kMouseDownCallback || callback_words[4]!=owner)throw std::invalid_argument("Ending mouse callback");
        // RmlCombatEndingInput owns the corresponding synchronous press subscription.
        return callback;
    }
    void ReleaseCallback(std::uint32_t token)override{if(token!=callback)throw std::invalid_argument("Ending callback release");callback_words={};}
    void CleanupHint(std::uint32_t hint)override{services.cleanupHint(hint);}
    void PlayStoredSound(std::uint32_t a)override{
        if(a<owner+700u || a>owner+712u || a%4u)throw std::invalid_argument("Ending sound field");
        const auto handle=ReadWord(a);if(handle)sounds.StopSample(handle);
    }
    std::uint32_t FrameManager()override{return activities.Manager().Address();}
    std::uint32_t ResetListFlags(std::uint32_t list)override{if(list!=owner+44u)throw std::invalid_argument("Ending task queue");queue.ResetFlags();return 0u;}
    void SyncActivity(std::uint32_t handler) {
        if(handler!=owner+40u)throw std::invalid_argument("Ending activity");
        std::array<bool,4> presented{};
        for(unsigned i=0;i<presented.size();++i)presented[i]=pages.View(static_cast<RmlCombatPages::Page>(i)).Presented();
        activities.Sync(presented);
    }
    std::uint32_t InsertEndingHandler(std::uint32_t handler)override{SyncActivity(handler);return activities.Manager().Active();}
    void RemoveEndingHandler(std::uint32_t handler)override{SyncActivity(handler);}
    void Retire(){
        if(prize){(void)router.Unsubscribe(prize);prize=0u;}
        for(unsigned i=0;i<4u;++i){auto& hint=image[(684u+4u*i)/4u];if(hint){services.releaseHint(hint);hint=0u;}}
        // Escape can retire the sequence between two MoveDownWindow ticks.
        layout.Restore();
    }
    void Close(){if(closed)return;if(visible)(void)pal4::CombatEndingWindowVisibility::Update(owner,0u,0u,*this,*this);queue.Clear();Retire();closed=true;}
};

RmlCombatEndingWindow::RmlCombatEndingWindow(RmlCombatPages& pages,std::shared_ptr<portable::ControlPageView> page,
    portable::UiReader reader,portable::PlayerRoster& party,ICombatSystemUiRuntime& ui,RmlCombatActivities& activities,
    portable::CombatTaskQueue& queue,portable::SoundServices& sound,NativeScriptEventRouter& router,
    RmlCombatEndingWindowServices services)
    :impl_(std::make_unique<Impl>(pages,std::move(page),std::move(reader),party,ui,activities,queue,sound,router,std::move(services))){}
RmlCombatEndingWindow::~RmlCombatEndingWindow()=default;
void RmlCombatEndingWindow::SetVisible(bool value){
    if(impl_->closed)throw std::logic_error("Ending is closed");
    (void)CombatEndingWindowVisibility::Update(Impl::owner,value?1u:0u,0,*impl_,*impl_);
}
bool RmlCombatEndingWindow::Visible() const noexcept{return impl_->visible;}
std::uint32_t RmlCombatEndingWindow::Address()const noexcept{return Impl::owner;}
std::uint32_t RmlCombatEndingWindow::PresentationWord(std::uint32_t offset)const{
    if(impl_->closed || offset>=720u || offset%4u)throw std::out_of_range("Ending presentation word");
    return impl_->image[offset/4u];
}
void RmlCombatEndingWindow::WritePresentationWord(std::uint32_t offset,std::uint32_t value){
    if(impl_->closed || offset>=720u || offset%4u)throw std::out_of_range("Ending presentation word");
    impl_->WriteWord(Impl::owner+offset,value);
}
std::uint32_t RmlCombatEndingWindow::ResolveIcon(std::uint32_t slot){return impl_->FindIcon(slot,0,0);}
portable::ChapterCombatReport& RmlCombatEndingWindow::PresentationReport(){return impl_->report;}
void RmlCombatEndingWindow::Close(){impl_->Close();}
bool RmlCombatEndingWindow::UsesUi(const ICombatSystemUiRuntime& ui)const noexcept{return &impl_->ui==&ui;}
bool RmlCombatEndingWindow::UsesQueue(const portable::CombatTaskQueue& queue)const noexcept{return &impl_->queue==&queue;}
void RmlCombatEndingWindow::ValidateControl(std::uint32_t id){(void)impl_->view.Name(id);}
void RmlCombatEndingWindow::SetControlImage(std::uint32_t id,std::uint32_t value){impl_->view.ImageHandle(id,value);}
bool RmlCombatEndingWindow::SetActorCaption(std::uint32_t id,std::string_view name){
    // ImgName owns the name; the adjacent StaticName is the numeric level.
    SetControlText(id,name);
    return true;
}
bool RmlCombatEndingWindow::SetScoreRank(std::uint32_t id,std::uint32_t rank){
    if(id!=PresentationWord(64u) || rank>4u)throw std::invalid_argument("Ending score rank control/value");
    impl_->view.Variant(id,rank);return true;
}
void RmlCombatEndingWindow::SetControlText(std::uint32_t id,std::string_view value){impl_->view.Text(id,value);}
void RmlCombatEndingWindow::SetControlVisible(std::uint32_t id,bool value){impl_->view.Visible(id,value);}
float RmlCombatEndingWindow::ControlY(std::uint32_t id){return impl_->view.RelativeY(id);}
void RmlCombatEndingWindow::SetControlY(std::uint32_t id,float value){impl_->view.RelativeY(id,value);}
float RmlCombatEndingWindow::ControlHeight(std::uint32_t id){return impl_->view.Height(id);}
float RmlCombatEndingWindow::ControlHeight(std::uint32_t id,std::uint32_t metric){return impl_->view.Height(id,metric);}
void RmlCombatEndingWindow::SetControlWidth(std::uint32_t id,float value){impl_->view.RelativeWidth(id,value);}
void RmlCombatEndingWindow::SetControlHeight(std::uint32_t id,std::uint32_t metric,float value){impl_->view.Height(id,metric,value);}
void RmlCombatEndingWindow::SetControlFormatting(std::uint32_t id,std::uint32_t h,std::uint32_t v){impl_->SetFormatting(id,h,v);}
float RmlCombatEndingWindow::ControlTextHeight(std::uint32_t id){return impl_->view.view->TextExtent(impl_->view.Name(id))[1];}
}
