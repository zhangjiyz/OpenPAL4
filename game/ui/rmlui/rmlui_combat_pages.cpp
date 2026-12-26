#include "rmlui_combat_pages.h"
#ifdef PAL4_ANDROID_DUAL_SCREEN
#include "ports/android-ds/cpp/secondary_combat.h"
#endif
#include "ui/rmlui/views/control_page_view.h"
#include "core/combat/combat_command_selection.h"
#include "core/combat/combat_actor_registry.h"
#include "core/combat/combat_monster_model.h"
#include <stdexcept>
#include <utility>

namespace pal4::sdl_game {
std::size_t RmlCombatPages::Index(Page page) {
    const auto index=static_cast<std::size_t>(page);
    if(index>=4)throw std::out_of_range("unknown Combat page");
    return index;
}
RmlCombatPages::RmlCombatPages(Rml::Context& context,const std::string& assets,portable::UiReader reader) {
    constexpr const char* layouts[]{"CombatMainWindow","CombatActionConsoleWindow","CombatRoleState","CombatEndingWindow"};
    for(std::size_t i=0;i<pages_.size();++i){
        pages_[i]=rmlui::CreateControlPageView(context,assets,reader,layouts[i]);
        pages_[i]->BindInput([this,i](const portable::ControlPointerEvent& event){
            if(!inputs_[i])throw std::logic_error("Combat page input owner is not bound");
            inputs_[i](event);
        });
    }
    // The original Main staging hides the monster hover panel before it is
    // exposed; a real hover owner may show it later with populated text.
    pages_[Index(Page::main)]->SetVisible("PanelMonsterInfo",false);
}
RmlCombatPages::~RmlCombatPages(){try{PointerCancel();for(auto& page:pages_)page->SetPresented(false);}catch(...) {}}
void RmlCombatPages::BindFeedback(std::function<void(SoundEvent)> feedback){
    feedback_=std::move(feedback);
    for(auto& page:pages_)page->BindControlFeedback(feedback_);
    if(modal_)modal_->BindControlFeedback(feedback_);
}
void RmlCombatPages::Bind(Page page,Input input){
    const auto i=Index(page);if(pages_[i]->Presented())throw std::logic_error("Combat page binding must change while hidden");
    inputs_[i]=std::move(input);
}
void RmlCombatPages::BindAction(portable::CombatCommandSelection& commands,
    portable::CombatActorRegistry& actors,std::function<std::optional<std::uint32_t>()> actor,Input other){
    if(!actor || !other)throw std::invalid_argument("Combat Action requires live actor and other command owners");
    Bind(Page::action,[&commands,&actors,actor=std::move(actor),other=std::move(other)](const portable::ControlPointerEvent& event){
        if(event.kind!=portable::ControlPointerEvent::Kind::activate || event.control!="BtnAttack"){other(event);return;}
        const auto current=actor();
        if(!current || !actors.Contains(*current) || actors.Kind(*current)!=portable::CombatActorKind::player)
            throw std::logic_error("Combat Attack requires the live Action Player");
        commands.DispatchAttack(*current);
    });
}
portable::ControlPageView& RmlCombatPages::View(Page page){return *pages_[Index(page)];}
std::shared_ptr<portable::ControlPageView> RmlCombatPages::RetainView(Page page){return pages_[Index(page)];}
#ifdef PAL4_ANDROID_DUAL_SCREEN
void RmlCombatPages::SecondaryAction(const portable::ControlPointerEvent& event){
    const auto index=Index(Page::action);
    if(!modal_ && pages_[index]->Presented() && inputs_[index])inputs_[index](event);
}
#endif
void RmlCombatPages::SetVisible(Page page,bool visible){
    const auto i=Index(page);if(visible && !inputs_[i])throw std::logic_error("Combat page requires a real input owner");
    if(page==Page::main && !visible && monsterInfoRecord_){
        pages_[i]->SetVisible("PanelMonsterInfo",false);
        monsterInfoRecord_.reset();
    }
    if(!visible && captured_==i)PointerCancel();pages_[i]->SetPresented(visible);
}
void RmlCombatPages::ShowMonsterInfo(const portable::CombatActorRegistry& actors,std::uint32_t target){
    auto& view=View(Page::main);
    constexpr auto panel="PanelMonsterInfo",edit="EditMonsterInfo";
    const auto* monster=view.Presented() && !modal_ && target && actors.Contains(target) &&
        actors.Kind(target)==portable::CombatActorKind::monster ? &actors.Monster(target) : nullptr;
    if(monster && monsterInfoRecord_==monster->Id())return;
    // MA_DESC is the original record +1032, already decoded by the database reader.
    const auto* field=monster?monster->BaseProperties().Find("MA_DESC"):nullptr;
    const auto* text=field?std::get_if<std::string>(field):nullptr;
    if(!text || text->empty()){
        if(monsterInfoRecord_)view.SetVisible(panel,false);
        monsterInfoRecord_.reset();
        return;
    }
    view.SetTextWrapping(edit,false);
    view.SetText(edit,*text);
    // Same 5dp text allowance and original frame insets as UpdateDialogLayout.
    const auto extent=view.TextExtent(edit);
    const auto inner=view.Rectangle(edit),outer=view.Rectangle(panel);
    const std::array size{extent[0]+5.f,extent[1]+5.f};
    view.SetSize(edit,size);
    view.SetSize(panel,{size[0]+outer[2]-inner[2],size[1]+outer[3]-inner[3]});
    // The rich text view enables mouse input when rebuilt; override it last.
    view.SetInputBlocker(edit,false);
    view.SetInputBlocker(panel,false);
    view.SetVisible(panel,true);
    monsterInfoRecord_=monster->Id();
}
void RmlCombatPages::SetModal(std::shared_ptr<portable::ControlPageView> modal){
    if(modal_==modal)return;
    PointerCancel();
    if(modal_)modal_->SetPresented(false);
    modal_=std::move(modal);
    if(modal_)modal_->BindControlFeedback(feedback_);
}
void RmlCombatPages::Draw(float elapsed){
    // All pages share one Rml context; one Draw submits the entire context.
    for(auto& page:pages_)if(page->Presented())page->Update(elapsed);
    if(modal_ && modal_->Presented()){modal_->Update(elapsed);modal_->Draw(0);return;}
    for(auto& page:pages_)if(page->Presented()){page->Draw(0);return;}
}
void RmlCombatPages::PointerMove(float x,float y){
#ifdef PAL4_ANDROID_DUAL_SCREEN
    if(modal_ && SecondaryCombatVisible()){PointerCancel();return;}
#endif
    if(modal_){modal_->PointerMove(x,y);return;}
    if(captured_){pages_[*captured_]->PointerMove(x,y);return;}
    hovered_.reset();
    for(std::size_t i=pages_.size();i-->0;)if(pages_[i]->Presented() && !pages_[i]->HitControl(x,y).empty()){hovered_=i;break;}
    if(hovered_)pages_[*hovered_]->PointerMove(x,y);
}
bool RmlCombatPages::PointerDown(){
#ifdef PAL4_ANDROID_DUAL_SCREEN
    if(modal_ && SecondaryCombatVisible())return true;
#endif
    if(modal_){modalCaptured_=true;modal_->PointerDown();return true;}
    if(!hovered_)return false;captured_=hovered_;pages_[*captured_]->PointerDown();return true;
}
bool RmlCombatPages::PointerUp(){
    if(modal_){
        auto modal=modal_;
        if(std::exchange(modalCaptured_,false))modal->PointerUp();
        return true;
    }
    if(!captured_)return false;const auto i=*std::exchange(captured_,{});auto page=pages_[i];page->PointerUp();return true;
}
void RmlCombatPages::PointerCancel(){
    if(modal_)modal_->PointerCancel();
    modalCaptured_=false;
    if(captured_){const auto i=*std::exchange(captured_,{});pages_[i]->PointerCancel();}
    hovered_.reset();
}
bool RmlCombatPages::ScrollModal(float steps){
    if(!modal_ || !modal_->Presented())return false;
    modal_->Scroll(steps);
    return true;
}
}
