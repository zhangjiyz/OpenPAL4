#include "core/scripting/tutorial.h"
#include "rmlui_system.h"

#include "rmlui_player_views.h"
#include "ui/game/save_warning.h"
#include "rmlui_equipment_page.h"
#include "rmlui_forge.h"
#include "rmlui_magic_page.h"
#include "rmlui_property_browser.h"
#include "rmlui_property_targets.h"
#include "rmlui_save_point.h"
#include "rmlui_scene_help.h"
#include "../../app/sdl/role_ui.h"
#include "core/session/game_session.h"
#include "core/session/save.h"
#include "core/resources/gameplay_database.h"
#include "media/audio/sound.h"
#include "ui/game/ui_sound_event.h"
#include "ui/game/mission_catalog.h"
#include "ui/game/mission_page.h"
#include "ui/game/slot_list_view.h"
#include "core/effects/dialog_manager_lifecycle.h"
#include "core/base/time_formatter.h"
#include "core/saves/native_dialog_settings_snapshot.h"
#include "core/effects/dialog_manager_settings.h"
#include "core/effects/atomic_distance.h"
#include "ui/rmlui/views/control_page_view.h"
#include "ui/rmlui/views/inventory_view.h"
#include "ui/rmlui/views/popup_menu_view.h"
#include "ui/rmlui/views/prompt_view.h"
#include "ui/rmlui/views/property_view.h"
#include "ui/rmlui/views/role_selector_view.h"
#include "ui/rmlui/views/system_menu_view.h"
#include <algorithm>
#include <array>
#include <bit>
#include <stdexcept>
#include <utility>

namespace pal4::sdl_game {
namespace {
using namespace portable;
enum class PointerTarget { none, toolbar, frame, info, help, role, mission, property, equipment, magic, magic_popup, magic_target, forge, settings, warning, tutorial, item_save };

struct Tab { const char* control; unsigned permission; };
constexpr std::array<Tab,7> tabs{{
    {"Role",8}, {"Property",9}, {"Equipment",10}, {"Magic",11},
    {"Forging",0}, {"Task",13}, {"System",14}
}};
constexpr unsigned role_selector=1,property_selector=2,equipment_selector=3,magic_selector=4,forge_selector=5,mission_selector=6,settings_selector=7;

class Presentation final : public RmlChapterSystemPresentation {
public:
    Presentation(ChapterHost& host,Rml::Context& context,const std::string& root,UiReader reader,
                 RmlPlayerViews& dialogue,DrawSystemBackdrop drawBackdrop,SceneRecoveryActions recovery)
        :host_(host),context_(context),root_(root),reader_(std::move(reader)),
         dialogue_(dialogue),drawBackdrop_(std::move(drawBackdrop)),recovery_(std::move(recovery)) {
        if(!drawBackdrop_)throw std::invalid_argument("Rml System requires the captured scene backdrop renderer");
    }

    bool CanOpenPage(std::uint32_t selector) const override {
        return selector==role_selector || selector==property_selector || selector==equipment_selector ||
            selector==magic_selector || selector==forge_selector || selector==mission_selector ||
            (selector==settings_selector && storage_load_available_);
    }
    bool ToolbarButtonEnabled(unsigned selector) const override {
        return toolbar_ && selector>=1u && selector<=tabs.size() && Enabled(selector) &&
            toolbar_->IsVisible(tabs[selector-1u].control,true) && toolbar_->IsEnabled(tabs[selector-1u].control);
    }
    std::array<float,2> ToolbarButtonCenter(unsigned selector) override {
        if(!ToolbarButtonEnabled(selector))throw std::logic_error("System toolbar button is unavailable");
        const auto rect=toolbar_->Rectangle(tabs[selector-1u].control);return {rect[0]+rect[2]*.5f,rect[1]+rect[3]*.5f};
    }
    void SetWorldBackground(std::function<void(float)> draw) override {worldBackground_=std::move(draw);}
    RmlEquipmentPreviewState EquipmentPreview() const override {
        if(selected_==property_selector && property_)return {true,property_->Preview()};
        if(selected_!=equipment_selector || !equipment_)return {};
        return {true,equipment_preview_item_};
    }
    void EnableStorageLoad() override {
        storage_load_available_=true;
        if(toolbar_)toolbar_->SetEnabled("System",Enabled(settings_selector));
    }
    std::optional<std::int32_t> TakeLoadRequest() override {return std::exchange(load_request_,{});}
    void ShowLoadFailure() override {
        ShowWarning(portable::kSaveInvalidData);
    }
    void ShowSaveWarning(std::string_view text) override {
        if(ItemSaveActive())item_save_->ShowSaveWarning(text);
        else ShowWarning(text);
    }
    void EnableStorageSave() override {storage_save_available_=true;if(settings_)settings_->SetEnabled(0,true);}
    std::optional<std::int32_t> TakeSaveRequest() override {return std::exchange(save_request_,{});}
    bool ItemSaveActive() const override {return item_save_ && item_save_->Presented();}
    bool TakeQuitToTitleRequest() override {return std::exchange(quit_request_,false);}
    void SetOptionsAudio(std::function<void(float,float)> callback) override {options_audio_=std::move(callback);}
    std::array<float,2> SettingsButtonCenter(unsigned button) override {
        if(!settings_ || !settings_->Presented())throw std::logic_error("System settings page is closed");
        const auto rect=settings_->ButtonRectangle(button);
        return {rect[0]+rect[2]*.5f,rect[1]+rect[3]*.5f};
    }
    void RefreshStorage() override {
        if(ItemSaveActive()){item_save_->Refresh(item_save_slot_);return;}
        if(!settings_rows_ || !settings_slots_)throw std::logic_error("System storage list is not open");
        const auto state=settings_slots_->Snapshot();settings_rows_->SetPage(state.page,state.hover);
    }
    RmlSystemObservation Observe() override {
        RmlSystemObservation result;
        result.selected=selected_;
        if(equipment_ && selected_==equipment_selector)result.equipment=equipment_->ObserveInput();
        if(role_ && selected_==role_selector) {
            const auto role=role_->Snapshot();
            const auto view=role_view_->Snapshot();
            result.visibleRoleCards=static_cast<unsigned>(std::count_if(role.cards.begin(),role.cards.end(),
                [](const auto& card){return card.visible;}));
            for(unsigned i=0;i<role.cards.size();++i) {
                const auto& card=role.cards[i];
                if(!card.visible)continue;
                const auto suffix=std::to_string(i+1);
                result.roleCards[i]={
                    card.player,true,view.controls.at("RoleName"+suffix).text.value(),
                    card.hp,card.mp,card.rage,card.experience,view.controls.at("RoleLevel"+suffix).role_level,
                    view.controls.at("RolePanel"+suffix).variant
                };
            }
        }
        if(mission_ && selected_==mission_selector) {
            const auto mission=mission_->Snapshot();
            result.missionVisible=mission.visible;
            result.missionMode=mission.mission_mode;
            result.missionRows=mission.list.rows.size();
            result.storyRows=mission.story.rows.size();
        }
        if(property_ && selected_==property_selector) {
            const auto property=property_view_->Snapshot();
            result.propertyVisible=property.presented;
            result.propertyRows=property.rows.size();
            result.propertyDescription=property.description;
        }
        if(magic_ && selected_==magic_selector) {
            const auto magic=magic_->Observe();
            result.magicVisible=magic.visible;
            result.magicWaterSelected=magic.waterSelected;
            result.magicFirstRowVisible=magic.firstRowVisible;
            result.magicFirstRowId=magic.firstRowId;
            result.magicRoleName=magic.roleName;
        }
        if(settings_ && selected_==settings_selector) {
            const auto menu=settings_->Snapshot();
            result.settingsStorage=menu.storage;
            result.settingsOptionsVisible=menu.options;
            result.settingsQuitConfirmVisible=menu.selected[3] && warning_ && warning_->Presented();
            if(result.settingsStorage && settings_slots_) {
                const auto slots=settings_slots_->Snapshot();
                result.settingsRows=slots.rows;
                result.settingsPage=slots.page;
                result.settingsHover=slots.hover;
            }
            result.loadConfirmVisible=load_slot_.has_value() && warning_is_load_ && warning_ && warning_->Presented();
            result.loadRequest=load_request_;
        }
        return result;
    }

    void EnsureChrome() {
        // Retain the chrome documents and their decoded PNG imagesets across
        // System close/reopen; rebuilding them on every portrait tap costs
        // ~200 ms on HarmonyOS due to lodepng decode and RML layout.
        if(toolbar_)return;
        toolbar_=NewPage("sysToolBar");
        frame_=NewPage("frameToolbar");
        info_=NewPage("gameInfo");
        info_->BindInput([this](const ControlPointerEvent& event) {
            if(event.kind!=ControlPointerEvent::Kind::activate || event.control!="btnHelp")return;
            if(!help_)help_=std::make_unique<RmlSceneHelp>(host_,context_,root_,reader_,
                [this](std::uint32_t seed){host_.game_random.Seed(seed);});
            help_->Show(host_.scene_ui.help_topic);
        });
        toolbar_->BindInput([this](const ControlPointerEvent& event) {
            if(event.kind!=ControlPointerEvent::Kind::activate)return;
            for(unsigned i=0;i<tabs.size();++i)
                if(event.control==tabs[i].control && Enabled(i+1))pending_selection_=i+1;
        });
        frame_->BindInput([this](const ControlPointerEvent& event) {
            if(event.kind==ControlPointerEvent::Kind::activate && event.control=="btnClose")close_requested_=true;
        });
    }

    void WarmupStep() override {
        if(warmup_step_>=4)return;
        EnsureChrome();
        const auto loadHidden=[](const std::shared_ptr<ControlPageView>& page){
            page->SetHidden(false);
            page->SetHidden(true);
        };
        // Stop warming if the player opened System before warmup finished.
        switch(warmup_step_++){
            case 0: loadHidden(toolbar_);break;
            case 1: loadHidden(frame_);break;
            case 2: loadHidden(info_);break;
            case 3:
                if(!role_view_)role_view_=NewPage("RoleStateWindow");
                loadHidden(role_view_);
                break;
            default: break;
        }
    }

    void Open(std::span<const std::uint8_t> sceneRgba) override {
        backdrop_.assign(sceneRgba.begin(),sceneRgba.end());
        warmup_step_=4;
        EnsureChrome();
        toolbar_->SetHidden(false);
        frame_->SetHidden(false);
        info_->SetHidden(false);
        UpdateInfo();
        for(unsigned i=0;i<tabs.size();++i)toolbar_->SetEnabled(tabs[i].control,Enabled(i+1));
        host_.scene_ui.help_topic=5;
    }

    void SelectPage(std::uint32_t selector) override {
        if(!toolbar_ || !CanOpenPage(selector))throw std::logic_error("System subpage has no Rml service");
        if(!Enabled(selector))return;
        // Load the new page before closing the current one. A missing database
        // must not escape to ChapterStateRegistry::Update and fault the scene.
        if(selector==magic_selector && !magic_) {
            try {
                auto page=NewPage("magicWindow");
                auto targets=std::make_unique<RmlPropertyTargets>(host_,
                    rmlui::CreateRoleSelectorView(context_,root_,reader_,[]{}));
                auto popup=rmlui::CreatePopupMenuView(context_,root_,reader_,[]{});
                magic_=std::make_unique<RmlMagicPage>(host_,page,reader_,recovery_,*targets,*popup,
                    [this](std::string_view text){ShowWarning(text);});
                magic_popup_=std::move(popup);
                magic_view_=std::move(page);
                magic_targets_=std::move(targets);
            } catch(const DatabaseRecordError& error) {
                DatabaseWarning(error);
                return;
            }
        }
        PointerCancel();
        if(role_ && selected_==role_selector)role_->Close();
        if(mission_ && selected_==mission_selector)mission_->SetVisible(false);
        if(property_ && selected_==property_selector)property_->Close();
        if(equipment_ && selected_==equipment_selector)equipment_->Close();
        if(magic_ && selected_==magic_selector)magic_->Close();
        if(forge_ && selected_==forge_selector)forge_->Close();
        if(settings_ && selected_==settings_selector)settings_->SetPresented(false);
        if(selector==role_selector) {
            if(!role_) {
                role_view_=NewPage("RoleStateWindow");
                role_=std::make_unique<ChapterRoleUi>(host_,role_view_,
                    ChapterRoleServices{[this](std::string_view text){ShowWarning(text);}});
            }
            role_->Open();
            frame_->SetPresented(true);
            host_.scene_ui.help_topic=5;
            ShowTutorial(1);
        } else if(selector==mission_selector) {
            if(!mission_)CreateMission();
            mission_->SetVisible(true);
            if(!dialogue_.TutorialVisible())frame_->SetPresented(true);
        } else if(selector==property_selector) {
            if(!property_) {
                property_view_=rmlui::CreatePropertyView(context_,root_,reader_);
                property_=std::make_unique<RmlPropertyBrowser>(host_,property_view_,
                    rmlui::CreatePopupMenuView(context_,root_,reader_,[]{}),
                    rmlui::CreateRoleSelectorView(context_,root_,reader_,[]{}),recovery_,
                    [this](std::string_view text,std::function<void(bool)> reply){ConfirmDiscard(text,std::move(reply));});
            }
            property_->Open();
            frame_->SetPresented(true);
        } else if(selector==equipment_selector) {
            if(!equipment_) {
                equipment_=std::make_unique<RmlEquipmentPage>(host_,
                    rmlui::CreateEquipmentView(context_,root_,reader_,[]{},[this](SoundEvent event){
                        if(host_.sound_services)try{(void)host_.sound_services->PlayNamedSound(DefaultUiSoundFile(event),1);}catch(const OriginalSoundNotFound&){}
                    }),
                    rmlui::CreatePopupMenuView(context_,root_,reader_,[]{},[this](SoundEvent event){
                        if(host_.sound_services)try{(void)host_.sound_services->PlayNamedSound(DefaultUiSoundFile(event),1);}catch(const OriginalSoundNotFound&){}
                    }),
                    [this](std::string_view text){ShowWarning(text);},
                    [this](std::string_view text,std::function<void(bool)> reply){ConfirmDiscard(text,std::move(reply));});
                equipment_->BindPreview([this](std::optional<EquipmentPreviewSelection> item){
                    equipment_preview_item_=std::move(item);
                });
            }
            equipment_->Open();
            frame_->SetPresented(true);
            host_.scene_ui.help_topic=7;
            ShowTutorial(3);
        } else if(selector==magic_selector) {
            magic_->Open();
            frame_->SetPresented(true);
            host_.scene_ui.help_topic=8;
            ShowTutorial(4);
        } else if(selector==forge_selector) {
            if(!forge_)forge_=CreateRmlChapterForgePresentation(host_,context_,root_,reader_,
                [this](ForgeOrigin){return_to_toolbar_=true;});
            forge_->Open(ForgeOrigin::system);
            frame_->SetPresented(true);
        } else {
            OpenSettings();
            frame_->SetPresented(true);
        }
        SetSelected(selector);
    }

    bool Update(float elapsed) override {
        if(!toolbar_)throw std::logic_error("Rml System update before open");
        if(std::exchange(item_save_close_,false)){item_save_->Close();property_->Refresh();}
        if(std::exchange(return_to_toolbar_,false))ReturnToToolbar();
        if(const auto selector=std::exchange(pending_selection_,0u)){
            const bool gamepad=std::exchange(pending_gamepad_,false);
            if(Enabled(selector)){
                gamepad_dispatch_=gamepad;
                try{SelectPage(selector);}catch(...){gamepad_dispatch_=false;throw;}
                gamepad_dispatch_=false;
                // sysToolBar uses PushButton::SoundClicked (0x4C3340), not list
                // selection feedback. Only user activations pass through here;
                // opening the initial page via SelectPage must stay silent.
                if(host_.sound_services){
                    try{(void)host_.sound_services->PlayNamedSound(DefaultUiSoundFile(SoundEvent::Clicked),1);}
                    catch(const OriginalSoundNotFound&){} // Missing feedback must not interrupt navigation.
                }
            }
        }
        if(role_ && role_->TakeToolbarRequested())ReturnToToolbar();
        toolbar_->Update(elapsed);
        frame_->Update(elapsed);
        UpdateInfo();
        info_->Update(elapsed);
        if(selected_==role_selector)role_->Update(elapsed);
        if(selected_==mission_selector)mission_view_->Update(elapsed);
        if(selected_==property_selector){
            if(const auto sequence=property_->TakeSaveItemRequested()){
                const auto item=host_.inventory->FindSequence(*sequence);
                if(item && item->id==3182 && item->count && CanSaveChapterWithItem(host_)){
                    if(!item_save_) {
                        try {
                            item_save_=std::make_unique<RmlSavePoint>(host_,context_,root_,reader_,dialogue_.SaveRoot(),
                                [this](std::int32_t slot){item_save_slot_=slot;save_request_=slot;},
                                [this]{item_save_close_=true;});
                        } catch(const DatabaseRecordError& error) {
                            DatabaseWarning(error);
                            return false;
                        }
                    }
                    const auto slot=host_.global_settings?std::min(host_.global_settings->Word(44),99u):0u;
                    item_save_->Open(static_cast<std::int32_t>(slot));
                    try{host_.inventory->Remove(3182,1);}catch(...){item_save_->Close();throw;}
                    host_.trace<<"Property item save opened item=3182 consumed=1"<<std::endl;
                }
            }
            if(property_->TakeEarthBallRequested() && QueueChapterEarthBall(host_)){
                close_requested_=true;
                return true;
            }
            property_->Update(elapsed);
        }
        if(selected_==magic_selector){magic_view_->Update(elapsed);magic_targets_->Update(elapsed);}
        if(selected_==equipment_selector)equipment_->Update(elapsed);
        if(selected_==forge_selector)forge_->Update(elapsed);
        dialogue_.PrepareDialogue();
        return close_requested_;
    }

    void Render(float elapsed) override {
        if(worldBackground_)worldBackground_(elapsed);else drawBackdrop_(backdrop_);
        if(ItemSaveActive()){item_save_->Draw(elapsed);return;}
        if(dialogue_.DrawDialogue(elapsed))return;
        if(warning_ && warning_->Presented())warning_->Draw(elapsed);
        else if(selected_==settings_selector)settings_->Draw(elapsed);
        else if(selected_==forge_selector)forge_->Draw(elapsed);
        else toolbar_->Draw(0.f); // Draw submits the shared context, including the current subpage.
    }

    void Close() noexcept override {
        try {PointerCancel();} catch (...) {}
        try {if(item_save_)item_save_->Close();item_save_close_=false;} catch (...) {}
        try {dialogue_.CloseDialogue();} catch (...) {}
        try {if(mission_)mission_->SetVisible(false);} catch (...) {}
        try {if(property_)property_->Close();} catch (...) {}
        try {if(equipment_)equipment_->Close();} catch (...) {}
        try {if(magic_)magic_->Close();} catch (...) {}
        try {if(forge_)forge_->Close();} catch (...) {}
        try {if(settings_)settings_->SetPresented(false);} catch (...) {}
        try {if(role_)role_->Close();} catch (...) {}
        try {if(warning_)warning_->SetPresented(false);} catch (...) {}
        try {if(frame_)frame_->SetPresented(false);} catch (...) {}
        try {if(help_)help_->Hide();} catch (...) {}
        try {if(info_)info_->SetPresented(false);} catch (...) {}
        try {if(toolbar_)toolbar_->SetPresented(false);} catch (...) {}
        warning_.reset();
        settings_rows_.reset();
        settings_slots_.reset();
        settings_.reset();
        load_slot_.reset();
        load_request_.reset();
        save_request_.reset();
        property_.reset();
        property_view_.reset();
        equipment_.reset();
        magic_.reset();
        magic_popup_.reset();
        magic_targets_.reset();
        forge_.reset();
        magic_view_.reset();
        mission_.reset();
        mission_view_.reset();
        if(role_ && selected_==role_selector){try{role_->Close();}catch(...){}}
        // Keep the chrome/role documents hidden but loaded for the next open.
        if(role_view_)role_view_->SetHidden(true);
        if(frame_)frame_->SetHidden(true);
        help_.reset();
        if(info_)info_->SetHidden(true);
        if(toolbar_)toolbar_->SetHidden(true);
        backdrop_.clear();
        close_requested_=return_to_toolbar_=false;
        quit_request_=false;
        selected_=pending_selection_=0;
    }

    bool Key(unsigned key) override {
        if(!toolbar_)return false;
        if(ItemSaveActive()){item_save_->Key(key);return true;}
        if(selected_==property_selector && property_->ModalActive())return property_->Key(key);
        if(help_ && help_->Visible()){help_->Key(key);return true;}
        if(dialogue_.TutorialVisible()) {
            if(key==1 || key==28)dialogue_.ConfirmDialogue();
            return true;
        }
        if(warning_ && warning_->Presented()){warning_->Key(key);return true;}
        if(magic_targets_ && magic_targets_->Presented()){magic_targets_->Key(key);return true;}
        if(magic_popup_ && magic_popup_->Presented()){magic_popup_->Key(key);return true;}
        if(gamepad_dispatch_ && selected_==0 && (key==203 || key==205 || key==28)) {
            if(key==28) {if(ToolbarButtonEnabled(pad_tab_)){pending_selection_=pad_tab_;pending_gamepad_=true;}}
            else {
                const int direction=key==203?-1:1;
                for(unsigned n=0;n<tabs.size();++n){
                    pad_tab_=unsigned((int(pad_tab_)-1+direction+int(tabs.size()))%int(tabs.size()))+1;
                    if(ToolbarButtonEnabled(pad_tab_))break;
                }
                for(unsigned i=0;i<tabs.size();++i)toolbar_->SetHighlighted(tabs[i].control,i+1==pad_tab_);
            }
            return true;
        }
        if(selected_==settings_selector && SettingsKey(key))return true;
        if(selected_==forge_selector && forge_->Key(key))return true;
        if(key>=59 && key<=65) {
            // Original F1–F7 order is Role, Property, Equipment, Magic, Forging, Task, System.
            const unsigned selector=key-58;
            if(Enabled(selector))pending_selection_=selector;
            return true;
        }
        if(selected_==role_selector && role_->Key(key))return true;
        if(selected_==mission_selector && mission_->Key(key))return true;
        if(selected_==property_selector && property_->Key(key))return true;
        if(selected_==equipment_selector && equipment_->Key(key))return true;
        if(selected_==magic_selector) {
            if(magic_->Key(key))return true;
        }
        if(key==1){
            if(selected_!=0)ReturnToToolbar();
            else close_requested_=true;
            return true;
        }
        return false;
    }

    bool Gamepad(SystemGamepadAction action,unsigned code) override {
        if(!toolbar_)return false;
        struct Scope {bool& active; explicit Scope(bool& v):active(v){active=true;} ~Scope(){active=false;}} scope(gamepad_dispatch_);
        if(ItemSaveActive() || (selected_==property_selector && property_->ModalActive()))
            return action==SystemGamepadAction::key ? Key(code) : true;
        if((help_ && help_->Visible()) || dialogue_.TutorialVisible() || (warning_ && warning_->Presented()))
            return action==SystemGamepadAction::key ? Key(code) : true;
        if((magic_targets_ && magic_targets_->Presented()) || (magic_popup_ && magic_popup_->Presented()))
            return action==SystemGamepadAction::key ? Key(code) : true;
        if(selected_==forge_selector && forge_->ModalActive())
            return action==SystemGamepadAction::key ? Key(code) : true;
        if(selected_==equipment_selector && equipment_->PopupVisible())
            return action==SystemGamepadAction::key ? Key(code) : true;
        // Inject did not assign the equipment Tab action to a controller key.
        // VK exposes it through the otherwise unused secondary action here.
        if(action==SystemGamepadAction::secondary)
            return selected_==equipment_selector && equipment_->Key(15u);
        if(action==SystemGamepadAction::key && selected_==equipment_selector && (code==203u || code==205u))
            return equipment_->GamepadKey(code);
        if(action==SystemGamepadAction::key)return Key(code);
        if(action==SystemGamepadAction::previous_main || action==SystemGamepadAction::next_main){
            unsigned tab=selected_?selected_:pad_tab_;
            const int direction=action==SystemGamepadAction::previous_main?-1:1;
            for(unsigned i=0;i<tabs.size();++i){
                tab=unsigned((int(tab)-1+direction+int(tabs.size()))%int(tabs.size()))+1;
                if(ToolbarButtonEnabled(tab)){pad_tab_=tab;pending_selection_=tab;pending_gamepad_=true;break;}
            }
            return true;
        }
        const int direction=action==SystemGamepadAction::previous_child?-1:1;
        if(selected_==magic_selector)return magic_->CycleCategory(direction);
        if(selected_==property_selector)return property_->Key(direction<0?203u:205u);
        if(selected_==equipment_selector)return equipment_->CycleCategory(direction);
        if(selected_==mission_selector){const auto state=mission_->Snapshot();return mission_->Key(state.mission_mode?3u:2u);}
        return false;
    }

    void PointerMove(float x,float y) override {
        if(!toolbar_)return;
        // [PAL4_OHOS] SystemMenu is only hit-tested while its own page is selected,
        // but its hover refresh on presentation must use the live pointer rather
        // than a stale coordinate from the last time the system page was open.
        if(settings_)settings_->SetPointer(x,y);
        const auto next=Hit(x,y);
        if(capture_==PointerTarget::none && hovered_==PointerTarget::role && next!=hovered_)
            role_->PointerCancel();
        hovered_=next;
        const auto target=capture_==PointerTarget::none?hovered_:capture_;
        if(target==PointerTarget::item_save)item_save_->PointerMove(x,y);
        else if(target==PointerTarget::help)help_->PointerMove(x,y);
        else if(target==PointerTarget::tutorial)dialogue_.DialoguePointerMove(x,y);
        else if(target==PointerTarget::warning)warning_->PointerMove(x,y);
        else if(target==PointerTarget::property)property_->PointerMove(x,y);
        else if(target==PointerTarget::magic_target)magic_targets_->PointerMove(x,y);
        else if(target==PointerTarget::magic_popup)magic_popup_->PointerMove(x,y);
        else if(target==PointerTarget::equipment)equipment_->PointerMove(x,y);
        else if(target==PointerTarget::forge)forge_->PointerMove(x,y);
        else if(target==PointerTarget::settings)settings_->PointerMove(x,y);
        else if(auto* page=Page(target))page->PointerMove(x,y);
    }
    void PointerDown() override {
        if(capture_!=PointerTarget::none)return;
        capture_=hovered_;
        if(capture_==PointerTarget::item_save)item_save_->PointerDown();
        else if(capture_==PointerTarget::help)help_->PointerDown();
        else if(capture_==PointerTarget::tutorial)dialogue_.DialoguePointerDown();
        else if(capture_==PointerTarget::warning)warning_->PointerDown();
        else if(capture_==PointerTarget::property)property_->PointerDown();
        else if(capture_==PointerTarget::magic_target)magic_targets_->PointerDown();
        else if(capture_==PointerTarget::magic_popup)magic_popup_->PointerDown();
        else if(capture_==PointerTarget::equipment)equipment_->PointerDown();
        else if(capture_==PointerTarget::forge)forge_->PointerDown();
        else if(capture_==PointerTarget::settings)settings_->PointerDown();
        else if(auto* page=Page(capture_))page->PointerDown();
    }
    void PointerUp() override {
        const auto target=std::exchange(capture_,PointerTarget::none);
        if(target==PointerTarget::item_save)item_save_->PointerUp();
        else if(target==PointerTarget::help)help_->PointerUp();
        else if(target==PointerTarget::tutorial)dialogue_.DialoguePointerUp();
        else if(target==PointerTarget::warning)warning_->PointerUp();
        else if(target==PointerTarget::property)property_->PointerUp();
        else if(target==PointerTarget::magic_target)magic_targets_->PointerUp();
        else if(target==PointerTarget::magic_popup)magic_popup_->PointerUp();
        else if(target==PointerTarget::equipment)equipment_->PointerUp();
        else if(target==PointerTarget::forge)forge_->PointerUp();
        else if(target==PointerTarget::settings)settings_->PointerUp();
        else if(auto* page=Page(target))page->PointerUp();
    }
    void PointerCancel() override {
        const auto target=std::exchange(capture_,PointerTarget::none);
        hovered_=PointerTarget::none;
        if(target==PointerTarget::item_save && item_save_)item_save_->PointerCancel();
        else if(target==PointerTarget::help && help_)help_->PointerCancel();
        else if(target==PointerTarget::tutorial)dialogue_.CancelDialoguePointer();
        else if(target==PointerTarget::warning)warning_->PointerCancel();
        else if(target==PointerTarget::role && role_)role_->PointerCancel();
        else if(target==PointerTarget::property && property_)property_->PointerCancel();
        else if(target==PointerTarget::magic_target && magic_targets_)magic_targets_->PointerCancel();
        else if(target==PointerTarget::magic_popup && magic_popup_)magic_popup_->PointerCancel();
        else if(target==PointerTarget::equipment && equipment_)equipment_->PointerCancel();
        else if(target==PointerTarget::forge && forge_)forge_->PointerCancel();
        else if(target==PointerTarget::settings && settings_)settings_->PointerCancel();
        else if(auto* page=Page(target))page->PointerCancel();
        SetChromeHitFront(PointerTarget::none);
    }
    void Scroll(float steps) override {
        if(ItemSaveActive()){item_save_->Scroll(steps);return;}
        if(selected_==property_selector && property_->ModalActive())return;
        if(help_ && help_->Visible())help_->Scroll(steps);
        else if(dialogue_.TutorialVisible())dialogue_.ScrollDialogue(-steps*60.f);
        else if(hovered_==PointerTarget::mission)mission_view_->Scroll(steps);
        else if(hovered_==PointerTarget::property)property_view_->Scroll(steps);
        else if(hovered_==PointerTarget::equipment)equipment_->Scroll(steps);
        else if(hovered_==PointerTarget::forge)forge_->Scroll(steps);
        else if(hovered_==PointerTarget::settings && settings_slots_ && settings_slots_->Presented())settings_slots_->Scroll(steps);
    }

private:
    void UpdateInfo() {
        if(!host_.inventory)throw std::logic_error("System info requires initialized inventory");
        const auto elapsed=host_.game_clock.Elapsed();
        info_->SetText("staticMoney",std::to_string(host_.inventory->Money()));
        info_->SetText("staticTimeInfo",pal4::TimeFormatter::FormatSeconds(std::bit_cast<int>(elapsed+host_.game_clock.Offset())));
        info_->SetText("staticGameTimeInfo",pal4::TimeFormatter::FormatSeconds(std::bit_cast<int>(elapsed)));
    }
    std::shared_ptr<ControlPageView> NewPage(std::string layout) {
        return rmlui::CreateControlPageView(context_,root_,reader_,std::move(layout));
    }
    bool Enabled(unsigned selector) const {
        if(selector==forge_selector)
            return host_.players.Prepared() && host_.players.Slots()[3].inventory_enabled;
        return CanOpenPage(selector) && host_.game_entries.Get(tabs.at(selector-1).permission).value_or(0)!=0;
    }
    void SetSelected(unsigned selected) {
        selected_=selected;
        if(selected!=role_selector)SetChromeHitFront(PointerTarget::none);
        for(unsigned i=0;i<tabs.size();++i)toolbar_->SetSelected(tabs[i].control,i+1==selected);
    }
    void ReturnToToolbar() {
        PointerCancel();
        if(selected_==role_selector)role_->Close();
        if(selected_==mission_selector)mission_->SetVisible(false);
        if(selected_==property_selector)property_->Close();
        if(selected_==equipment_selector)equipment_->Close();
        if(selected_==magic_selector)magic_->Close();
        if(selected_==forge_selector)forge_->Close();
        if(selected_==settings_selector)settings_->SetPresented(false);
        frame_->SetPresented(true);
        if(gamepad_dispatch_ && selected_>=1 && selected_<=tabs.size())pad_tab_=selected_;
        SetSelected(0);
        if(gamepad_dispatch_)for(unsigned i=0;i<tabs.size();++i)toolbar_->SetHighlighted(tabs[i].control,i+1==pad_tab_);
        host_.scene_ui.help_topic=5;
    }
    void ShowTutorial(unsigned id) {
        if(!host_.tutorial)throw std::logic_error("System page requires live tutorial records");
        (void)host_.tutorial->ShowFromUi(id);
        dialogue_.PrepareDialogue();
    }
    void DatabaseWarning(const DatabaseRecordError& error) {
        host_.trace<<"System database error: "<<error.what()<<std::endl;
        ShowWarning(kDatabaseUnavailable);
    }
    void ShowWarning(std::string_view text) {
        PointerCancel();
        if(!warning_ || warning_is_load_) {
            warning_=rmlui::CreatePromptView(context_,root_,reader_,PromptKind::common,[this]{return ++order_;});
            warning_->BindInput([this](bool key,std::uint32_t value){
                if((key && (value==1 || value==28)) || (!key && value==std::uint32_t(PromptControl::ok)))
                    warning_->SetPresented(false);
            });
        }
        warning_is_load_=false;
        warning_->SetVisible(PromptControl::ok,true);
        warning_->SetVisible(PromptControl::yes,false);
        warning_->SetVisible(PromptControl::no,false);
        warning_->SetText(text);
        LayoutGamePrompt(*warning_);
        warning_->SetPresented(true);
    }
    void OpenSettings() {
        const bool can_save=storage_save_available_ && CanSaveChapter(host_);
        if(!settings_) {
            settings_=rmlui::CreateSystemMenuView(context_,root_,reader_);
            settings_->SetEnabled(0,can_save);
            settings_->BindInput([this](unsigned button){if(button==1)OpenStorage(true);else if(button==0 && storage_save_available_ && CanSaveChapter(host_))OpenStorage(false);else if(button==2)OpenOriginalOptions();else if(button==3)ConfirmQuit();});
            settings_->BindOptions([this](unsigned index){ChangeOriginalOption(index);},[this](unsigned index,float value,bool preview){ChangeOriginalAudio(index,value,preview);});
        }
        settings_->SetEnabled(0,can_save);
        settings_->SetOptions(false);
        settings_->SetPresented(true);
        if(gamepad_dispatch_){pad_settings_=settings_->Snapshot().enabled[0]?0u:1u;
            for(unsigned i=0;i<4;++i)settings_->SetHighlighted(i,i==pad_settings_);}
        host_.scene_ui.help_topic=13;
        // [PAL4_OHOS] 从底部柜子图标进入系统页时直接展示存档栏目：可存档场景打开
        // 「储存游戏」，只读场景（含原版 type==2 迷宫/战斗）打开「读取游戏」。
        if(can_save)OpenStorage(false);
        else if(storage_load_available_)OpenStorage(true);
    }
    void RefreshOriginalOptions() {
        if(!host_.global_settings || !host_.global_snapshot)throw std::logic_error("System options require global settings");
        const auto seq=host_.global_settings->Word(4),clip=host_.global_settings->Word(12),autosave=host_.global_settings->Word(0),intro=host_.global_settings->Word(8);
        const unsigned selected[]{std::min(seq,2u),3u+std::min(clip,1u),5u+(autosave==2u?2u:autosave==1u?0u:1u),8u+(intro?0u:1u)};
        for(unsigned i=0;i<10;++i)settings_->SetOptionSelected(i,std::find(std::begin(selected),std::end(selected),i)!=std::end(selected));
        for(unsigned i=0;i<2;++i)settings_->SetSliderValue(i,1.f-host_.global_snapshot->AudioLevel(i));
    }
    void OpenOriginalOptions(){settings_->SetOptions(true);RefreshOriginalOptions();
        if(gamepad_dispatch_){pad_option_=0;settings_->SetOptionHighlighted(0,true);}
    }
    void ChangeOriginalOption(unsigned index){
        if(!host_.global_settings || !host_.save_global_settings || index>=10)throw std::logic_error("System option service unavailable");
        if(index<3)host_.global_settings->SetWord(4,index);
        else if(index<5){host_.global_settings->SetWord(12,index-3);if(host_.distance)host_.distance->SetScaleOption(index-3);}
        else if(index<8)host_.global_settings->SetWord(0,index==5?1u:index==6?0u:2u);
        else host_.global_settings->SetWord(8,index==8?1u:0u);
        host_.save_global_settings();RefreshOriginalOptions();
    }
    void ChangeOriginalAudio(unsigned index,float value,bool preview){
        if(index>=2 || !host_.global_snapshot || !host_.save_global_settings || !options_audio_)throw std::logic_error("System audio options require live audio service");
        const float level=1.f-std::clamp(value,0.f,1.f);
        settings_->SetSliderValue(index,value);
        host_.global_snapshot->SetAudioLevel(index,level);
        if(index==1)host_.global_snapshot->SetAudioLevel(2,level);
        options_audio_(host_.global_snapshot->AudioLevel(0),host_.global_snapshot->AudioLevel(1));
        if(!preview)host_.save_global_settings();
    }
    void ConfirmDiscard(std::string_view text,std::function<void(bool)> reply){
        PointerCancel();
        warning_=rmlui::CreatePromptView(context_,root_,reader_,PromptKind::common,[this]{return ++order_;});
        warning_->SetVisible(PromptControl::ok,false);
        warning_is_load_=true;
        warning_->BindInput([this,reply=std::move(reply)](bool key,std::uint32_t value){
            const bool yes=key?value==28u:value==std::uint32_t(PromptControl::yes);
            const bool no=key?value==1u:value==std::uint32_t(PromptControl::no);
            if(!yes && !no)return;
            warning_->SetPresented(false);
            reply(yes);
        });
        warning_->SetText(text);
        portable::LayoutGamePrompt(*warning_);
        warning_->SetPresented(true);
    }
    void ConfirmQuit(){
        PointerCancel();
        warning_=rmlui::CreatePromptView(context_,root_,reader_,PromptKind::common,[this]{return ++order_;});
        warning_->SetVisible(PromptControl::ok,false);
        warning_is_load_=true;
        settings_->SetSelected(3,true);
        warning_->BindInput([this](bool key,std::uint32_t value){
            const bool yes=key?value==28:value==std::uint32_t(PromptControl::yes);
            const bool no=key?value==1:value==std::uint32_t(PromptControl::no);
            if(!yes && !no)return;
            warning_->SetPresented(false);settings_->SetSelected(3,false);
            if(yes)quit_request_=true;
        });
        warning_->SetText(host_.interaction_text.at(217));
        LayoutGamePrompt(*warning_);
        warning_->SetPresented(true);
    }
    void OpenStorage(bool load) {
        settings_->SetStorage(load);
        if(!settings_rows_) {
            settings_slots_=settings_->StorageList();
            try {
                settings_rows_=std::make_unique<RmlSaveRows>(host_,dialogue_.SaveRoot(),settings_slots_);
            } catch(const DatabaseRecordError& error) {
                settings_->SetOptions(false);
                DatabaseWarning(error);
                return;
            }
            settings_slots_->BindInput([this](SlotListEvent event){
                if(load_slot_ || load_request_ || save_request_)return;
                switch(event.kind) {
                case SlotListEvent::Kind::close:settings_->SetOptions(false);break;
                case SlotListEvent::Kind::page:settings_rows_->SetPage(event.index);break;
                case SlotListEvent::Kind::row:ConfirmStorage(event.index);break;
                }
            });
        }
        const unsigned slot=host_.global_settings?std::min(host_.global_settings->Word(44),99u):0u;
        settings_rows_->SetPage(static_cast<int>(slot/10),static_cast<int>(slot%10));
    }
    void ConfirmStorage(int row) {
        const bool load=settings_->Snapshot().storage==2;
        const auto problem=settings_rows_->Problem(row);
        if(load && problem==portable::SaveSlotProblem::unreadable){
            ShowWarning(portable::kSaveUnreadable);
            return;
        }
        const bool populated=bool(settings_rows_->Selected(row));
        if(load)load_slot_=settings_rows_->Selected(row);
        else if(row>=0 && row<10)load_slot_=settings_slots_->Snapshot().page*10+row;
        if(!load_slot_)return;
        PointerCancel();
        warning_=rmlui::CreatePromptView(context_,root_,reader_,PromptKind::common,[this]{return ++order_;});
        warning_->SetVisible(PromptControl::ok,false);
        warning_is_load_=true;
        warning_->BindInput([this,load](bool key,std::uint32_t value){
            const bool yes=key?value==28:value==std::uint32_t(PromptControl::yes);
            const bool no=key?value==1:value==std::uint32_t(PromptControl::no);
            if(!yes && !no)return;
            if(yes){if(load)load_request_=load_slot_;else save_request_=load_slot_;}
            load_slot_.reset();
            warning_->SetPresented(false);
        });
        if(problem!=portable::SaveSlotProblem::none)
            warning_->SetText(load?portable::kSaveInvalidTitle:portable::kSaveOverwriteWarning);
        else warning_->SetText(host_.interaction_text.at(load?229:(populated?109:231)));
        LayoutGamePrompt(*warning_);
        warning_->SetPresented(true);
    }
    bool SettingsKey(unsigned key) {
        const auto menu=settings_->Snapshot();
        if(gamepad_dispatch_ && menu.options) {
            if(key==1){settings_->SetOptions(false);return true;}
            if(key==200 || key==208){
                pad_option_=unsigned((int(pad_option_)+(key==200?-1:1)+12)%12);
                for(unsigned i=0;i<10;++i)settings_->SetOptionHighlighted(i,i==pad_option_);
                for(unsigned i=0;i<2;++i)settings_->SetSliderHighlighted(i,i+10==pad_option_);
                return true;
            }
            if(key==28 && pad_option_<10){ChangeOriginalOption(pad_option_);return true;}
            if((key==203 || key==205) && pad_option_>=10){
                const auto index=pad_option_-10;
                ChangeOriginalAudio(index,menu.slider_values[index]+(key==203?-.05f:.05f),false);
                return true;
            }
            return true;
        }
        if(gamepad_dispatch_ && menu.storage==0 && (key==200 || key==208 || key==28)) {
            if(key==28){
                if(menu.enabled[pad_settings_])switch(pad_settings_){
                case 0:if(CanSaveChapter(host_))OpenStorage(false);break;
                case 1:OpenStorage(true);break;
                case 2:OpenOriginalOptions();break;
                case 3:ConfirmQuit();break;
                }
            }else {
                const int direction=key==200?-1:1;
                for(unsigned n=0;n<4;++n){pad_settings_=unsigned((int(pad_settings_)+direction+4)%4);if(menu.enabled[pad_settings_])break;}
                for(unsigned i=0;i<4;++i)settings_->SetHighlighted(i,i==pad_settings_);
            }
            return true;
        }
        if(menu.options && key==1){settings_->SetOptions(false);return true;}
        if(menu.storage==1 || menu.storage==2) {
            switch(key) {
            case 1:settings_->SetOptions(false);return true;
            case 28:ConfirmStorage(settings_slots_->Snapshot().hover);return true;
            case 200:settings_rows_->MoveRow(-1);return true;
            case 208:settings_rows_->MoveRow(1);return true;
            case 203:settings_rows_->MovePage(-1);return true;
            case 205:settings_rows_->MovePage(1);return true;
            default:break;
            }
        } else if(key==3) {OpenStorage(true);return true;}
        else if(key==2 && storage_save_available_ && CanSaveChapter(host_)) {OpenStorage(false);return true;}
        else if(key==4) {OpenOriginalOptions();return true;}
        else if(key==5) {ConfirmQuit();return true;}
        else if(key==1) {ReturnToToolbar();return true;}
        return false;
    }
    void CreateMission() {
        mission_view_=NewPage("MissionWindow");
        MissionPageServices services;
        services.assigned=[this]{return AssignedMissions(host_.missions,host_.game_globals);};
        services.missions=[this]{return std::span<const OriginalMission>(host_.missions);};
        services.chapters=[this]{return std::span<const OriginalStoryDescription>(host_.story_descriptions);};
        services.story=[this]{return host_.game_globals[0];};
        services.trigger=[this](unsigned id){return host_.interaction_text.at(id);};
        services.event=[this](unsigned key,unsigned first,unsigned second){
            if(second)throw std::logic_error("unexpected System mission event payload");
            switch(key){
            case 0x8b1394: case 0x8b13a0:
                if(first>1)throw std::logic_error("invalid Mission visibility event");
                if(frame_->Presented()!=(first!=0))frame_->SetPresented(first!=0);
                break;
            case 0x8b13a4: host_.scene_ui.help_topic=first;break;
            case 0x8a80ac: return_to_toolbar_=true;break;
            default:throw std::logic_error("unbound System mission event");
            }
        };
        services.tutorial=[this](unsigned id){ShowTutorial(id);};
        mission_=std::make_unique<MissionPage>(mission_view_,reader_,std::move(services));
    }
    void SetChromeHitFront(PointerTarget target) {
        if(chrome_hit_front_==target)return;
        if(auto* page=Page(chrome_hit_front_))page->SetAlwaysOnTop("Root",false);
        chrome_hit_front_=target;
        if(auto* page=Page(chrome_hit_front_))page->SetAlwaysOnTop("Root",true);
    }

    PointerTarget Hit(float x,float y) {
        if(ItemSaveActive())return PointerTarget::item_save;
        if(selected_==property_selector && property_->ModalActive())return PointerTarget::property;
        if(help_ && help_->Visible())return PointerTarget::help;
        // Each source page is a separate document in one Rml context. The
        // The Role document can cover the shared controls in Rml's hit test
        // even where their buttons are visible. Lift only the control's
        // document at its own rectangle, not the whole page for every click.
        const auto over_control=[&](ControlPageView& page,std::string_view name) {
            if(!page.Presented() || !page.IsVisible(name,true) || !page.IsEnabled(name))return false;
            const auto rect=page.Rectangle(name);
            return x>=rect[0] && x<rect[0]+rect[2] && y>=rect[1] && y<rect[1]+rect[3];
        };
        auto chrome_front=PointerTarget::none;
        if(selected_==role_selector && !dialogue_.TutorialVisible() &&
           !(warning_ && warning_->Presented())){
            if((capture_==PointerTarget::none || capture_==PointerTarget::frame) &&
               over_control(*frame_,"btnClose")){
                chrome_front=PointerTarget::frame;
            }else if(capture_==PointerTarget::none || capture_==PointerTarget::toolbar){
                for(unsigned i=0;i<tabs.size();++i){
                    if(Enabled(i+1) && over_control(*toolbar_,tabs[i].control)){
                        chrome_front=PointerTarget::toolbar;
                        break;
                    }
                }
            }
        }
        SetChromeHitFront(chrome_front);
        if(dialogue_.TutorialVisible())return PointerTarget::tutorial;
        if(warning_ && warning_->Presented())return PointerTarget::warning;
        if(magic_targets_ && magic_targets_->Presented())return PointerTarget::magic_target;
        if(magic_popup_ && magic_popup_->Presented())return PointerTarget::magic_popup;
        if(selected_==forge_selector && forge_->ModalActive())return PointerTarget::forge;
        if(selected_==equipment_selector && equipment_->PopupVisible())return PointerTarget::equipment;
        if(frame_->Presented() && frame_->HitControl(x,y)=="btnClose")return PointerTarget::frame;
        if(info_->Presented() && info_->HitControl(x,y)=="btnHelp")return PointerTarget::info;
        if(selected_==role_selector && !role_view_->HitControl(x,y).empty())return PointerTarget::role;
        if(selected_==mission_selector && !mission_view_->HitControl(x,y).empty())return PointerTarget::mission;
        if(selected_==property_selector && !property_view_->HitControl(x,y).empty())return PointerTarget::property;
        if(selected_==equipment_selector && equipment_->Hit(x,y))return PointerTarget::equipment;
        if(selected_==magic_selector && !magic_view_->HitControl(x,y).empty())return PointerTarget::magic;
        if(!toolbar_->HitControl(x,y).empty())return PointerTarget::toolbar;
        if(selected_==forge_selector && forge_->Hit(x,y))return PointerTarget::forge;
        return selected_==settings_selector?PointerTarget::settings:PointerTarget::none;
    }
    ControlPageView* Page(PointerTarget target) {
        switch(target) {
        case PointerTarget::toolbar:return toolbar_.get();
        case PointerTarget::frame:return frame_.get();
        case PointerTarget::info:return info_.get();
        case PointerTarget::role:return role_view_.get();
        case PointerTarget::mission:return mission_view_.get();
        case PointerTarget::magic:return magic_view_.get();
        default:return nullptr;
        }
    }

    ChapterHost& host_;
    Rml::Context& context_;
    std::string root_;
    UiReader reader_;
    RmlPlayerViews& dialogue_;
    DrawSystemBackdrop drawBackdrop_;
    std::vector<std::uint8_t> backdrop_;
    std::function<void(float)> worldBackground_;
    std::shared_ptr<ControlPageView> toolbar_,frame_,info_,role_view_,mission_view_;
    unsigned warmup_step_{};
    std::unique_ptr<RmlSceneHelp> help_;
    PointerTarget chrome_hit_front_{PointerTarget::none};
    std::shared_ptr<PromptView> warning_;
    std::unique_ptr<ChapterRoleUi> role_;
    std::unique_ptr<MissionPage> mission_;
    SceneRecoveryActions recovery_;
    std::shared_ptr<PropertyView> property_view_;
    std::unique_ptr<RmlPropertyBrowser> property_;
    std::unique_ptr<RmlSavePoint> item_save_;
    std::int32_t item_save_slot_{};
    bool item_save_close_{};
    std::optional<EquipmentPreviewSelection> equipment_preview_item_;
    std::unique_ptr<RmlEquipmentPage> equipment_;
    std::shared_ptr<ControlPageView> magic_view_;
    std::unique_ptr<RmlPropertyTargets> magic_targets_;
    std::shared_ptr<PopupMenuView> magic_popup_;
    std::unique_ptr<RmlMagicPage> magic_;
    std::unique_ptr<RmlForgePresentation> forge_;
    std::shared_ptr<SystemMenuView> settings_;
    std::shared_ptr<SlotListView> settings_slots_;
    std::unique_ptr<RmlSaveRows> settings_rows_;
    std::optional<std::int32_t> load_slot_,load_request_,save_request_;
    bool storage_save_available_{};
    bool storage_load_available_{};
    bool warning_is_load_{};
    bool quit_request_{};
    std::function<void(float,float)> options_audio_;
    std::uint64_t order_{};
    unsigned selected_{},pending_selection_{};
    unsigned pad_tab_{1},pad_settings_{},pad_option_{};
    bool gamepad_dispatch_{},pending_gamepad_{};
    bool close_requested_{},return_to_toolbar_{};
    PointerTarget hovered_{PointerTarget::none},capture_{PointerTarget::none};
};
}

std::unique_ptr<RmlChapterSystemPresentation> CreateRmlChapterSystemPresentation(
    portable::ChapterHost& host,Rml::Context& context,const std::string& root,portable::UiReader reader,
    RmlPlayerViews& dialogue,DrawSystemBackdrop drawBackdrop,SceneRecoveryActions recovery) {
    return std::make_unique<Presentation>(host,context,root,std::move(reader),dialogue,std::move(drawBackdrop),std::move(recovery));
}
}
