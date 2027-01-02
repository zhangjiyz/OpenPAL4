#include "rmlui_equipment_page.h"
#include "item_details.h"
#include "equipment_level.h"
#include "equipment_display_text.h"
#include "core/session/game_session.h"
#include "core/base/game_text_format.h"
#include "media/audio/sound.h"
#include "core/characters/player_equipment.h"
#include "core/inventory/equipment_inventory.h"
#include "ui/game/inventory_view.h"
#include "ui/game/popup_menu_view.h"
#include <algorithm>
#include <array>
#include <bit>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace pal4::sdl_game {
namespace {
using namespace portable;
constexpr std::array<unsigned,6> slot_order{0,2,3,1,4,5};
// Original navigation walks each column top to bottom, then the right column.
constexpr std::array<unsigned,6> slot_navigation{0,1,4,3,2,5};
}
struct RmlEquipmentPage::Impl {
    ChapterHost& host;std::shared_ptr<InventoryPageView> view;std::shared_ptr<PopupMenuView> popup;
    std::function<void(std::string_view)> warning;
    std::function<void(std::string_view,std::function<void(bool)>)> confirm;
    std::function<void(std::optional<EquipmentPreviewSelection>)> preview;
    unsigned role{},category{5},slot_focus{},popup_choice{};bool filling{},open{},slot_mode{};
    std::uint32_t pending{};std::uint64_t generation{};
    Impl(ChapterHost& h,std::shared_ptr<InventoryPageView> v,std::shared_ptr<PopupMenuView> p,std::function<void(std::string_view)> w,
         std::function<void(std::string_view,std::function<void(bool)>)> confirmation)
        :host(h),view(std::move(v)),popup(std::move(p)),warning(std::move(w)),confirm(std::move(confirmation)) {
        if(!view || !popup || !confirm || !host.player_equipment || !host.players.Prepared())throw std::invalid_argument("Equipment requires live inventory, roster and views");
        view->BindInput([this](const InventoryPointerEvent& e){
            if(filling || !open || popup->Presented())return;
            using K=InventoryPointerEvent::Kind;
            if(e.kind==K::category && e.index>=0)Populate(static_cast<unsigned>(e.index));
            else if(e.kind==K::hover)Details();
            else if(e.kind==K::activate)ShowActions(e.x,e.y);
            else if(e.kind==K::control_activate){
                if(e.control=="BtnLeftArrow")ChangeRole(-1);
                else if(e.control=="BtnRightArrow")ChangeRole(1);
                else if(e.control.starts_with("ImageRoleEquip") && e.control.size()==15 && e.control.back()>='1' && e.control.back()<='6')Unequip(unsigned(e.control.back()-'1'));
            }
        });
        popup->BindInput([this](std::optional<unsigned> index){
            if(!index){popup->SetPresented(false);pending=0;return;}
            const auto sequence=std::exchange(pending,0u);popup->SetPresented(false);
            if(!open || !sequence)return;
            if(*index==1u){
                const auto* item=Find(sequence);
                if(!item || host.player_equipment->IsEquipped(sequence))return;
                const auto text=pal4::FormatGameTextArgument(host.interaction_text.at(0x6au),rmlui::EquipmentDisplayText(host.equipment_catalog,item->snapshot,"EA_NAME"));
                const auto request_generation=generation;
                confirm(text,[this,sequence,request_generation](bool yes){
                    if(!yes || !open || generation!=request_generation)return;
                    if(host.player_equipment->RemoveUnequipped(sequence)){
                        if(host.sound_services)(void)host.sound_services->PlayUiSound("WA07",1u);
                        Populate(category);
                    }
                });
                return;
            }
            if(*index!=0u)return;
            const auto result=host.player_equipment->EquipExisting(role,sequence);
            if(result.status!=EquipmentSelectionStatus::allowed){Warn(result.status);return;}
            Populate(category);
        },[this](unsigned key){
            if(key==1u){pending=0;popup->SetPresented(false);}
            else if(key==200u || key==208u){
                const auto state=popup->Snapshot();const auto other=1u-popup_choice;
                if(other<state.entries.size() && state.entries[other].enabled){popup_choice=other;popup->SetHighlighted(0u,popup_choice==0u);popup->SetHighlighted(1u,popup_choice==1u);}
            }else if(key==28u)popup->Activate(popup_choice);
        });
    }
    ~Impl(){try{popup->BindInput({},{});popup->SetPresented(false);view->BindInput({});view->SetPresented(false);}catch(...) {}}
    const EquipmentInstance* Find(std::uint32_t id)const{
        const auto& all=host.player_equipment->Instances();const auto it=std::find_if(all.begin(),all.end(),[&](const auto& x){return x.sequence==id;});
        return it==all.end()?nullptr:&*it;
    }
    void Warn(EquipmentSelectionStatus status){
        if(!warning)return;
        switch(status){
        case EquipmentSelectionStatus::role_restricted:warning("该角色无法装备此物品。");break;
        case EquipmentSelectionStatus::level_too_low:warning("等级不足，无法装备。");break;
        case EquipmentSelectionStatus::already_equipped:warning("该装备已由队伍成员使用。");break;
        case EquipmentSelectionStatus::unsupported_skill:warning("该装备的附加技能暂不支持。");break;
        default:warning("无法装备此物品。");break;
        }
    }
    void Details(){
        const auto selected=view->HoveredSequence();const auto* item=selected?Find(*selected):nullptr;
        auto details=item?DescribeEquipment(host,item->snapshot):ItemDetails{};
        view->SetText("StaticDescription",details.description);
        view->SetText("StaticProperty",details.properties);
        const auto projected=item?host.player_equipment->PreviewStats(role,item->sequence):std::nullopt;
        const auto& current=host.players.Slots().at(role).combat_source.State().current;
        for(unsigned i=0;i<10;++i){
            const auto before=std::bit_cast<std::int32_t>(current[i<5?i+4:i+26]);
            const auto after=projected?std::bit_cast<std::int32_t>(
                i<5?projected->core[i+3]:projected->elements[i-5]):before;
            const auto delta=std::int64_t(after)-before;
            auto text=std::to_string(before);
            if(delta>0)text+="+";
            if(delta)text+=std::to_string(delta);
            view->SetText("StaticAttr"+std::to_string(i+1),text);
        }
        if(preview){
            if(item)preview(EquipmentPreviewSelection{item->sequence,item->snapshot.type,
                std::move(details.model),std::move(details.texture)});
            else preview(std::nullopt);
        }
    }
    void RefreshRole(){
        const auto& player=host.players.Slots().at(role);
        view->SetText("StaticRoleName",player.role.Text("RA_NAME"));
        view->SetText("StaticLevel",std::to_string(player.progress.level));
        for(unsigned i=0;i<4;++i)view->SetVisible("ImgRole"+std::to_string(i),i==role);
        unsigned count{};for(const auto& p:host.players.Slots())if(p.inventory_enabled)++count;
        view->SetVisible("BtnLeftArrow",count>1);view->SetVisible("BtnRightArrow",count>1);
        for(unsigned i=0;i<6;++i){const auto* item=Find(player.equipment[slot_order[i]]);const auto control="ImageRoleEquip"+std::to_string(i+1);
            view->SetText(control,item?rmlui::EquipmentDisplayText(host.equipment_catalog,item->snapshot,"EA_NAME"):"");view->SetEnabled(control,item && i!=0);}
    }
    void Populate(unsigned next){
        if(next>=6)throw std::out_of_range("Equipment category");category=next;
        const auto& stock=host.player_equipment->Stock();const auto& instances=stock.Instances();
        struct Row {InventoryRow value;unsigned group;std::int32_t required;};std::vector<Row> rows;
        auto add=[&](const EquipmentInstance& item){
            for(const auto& player:host.players.Slots())if(!player.inventory_enabled && std::find(player.equipment.begin(),player.equipment.end(),item.sequence)!=player.equipment.end())return;
            const auto required=rmlui::RequiredLevel(item.snapshot,role);const auto equipped=host.player_equipment->IsEquipped(item.sequence);
            const auto self=std::find(host.players.Slots()[role].equipment.begin(),host.players.Slots()[role].equipment.end(),item.sequence)!=host.players.Slots()[role].equipment.end();
            const auto selection=host.player_equipment->EvaluateEquip(role,item.sequence);
            const auto group=required<=0?3u:self?0u:required>host.players.Slots()[role].progress.level?2u:1u;
            rows.push_back({{item.sequence,rmlui::EquipmentDisplayText(host.equipment_catalog,item.snapshot,"EA_NAME"),required>0?std::to_string(required):"--",selection.status!=EquipmentSelectionStatus::allowed,equipped},group,required});
        };
        if(category==5){for(auto sequence:stock.Recent())if(const auto* item=Find(sequence))add(*item);}
        else for(const auto& item:instances){if(item.snapshot.type<stock.Catalog().classes.size() && stock.Catalog().classes[item.snapshot.type]==category)add(item);}
        std::stable_sort(rows.begin(),rows.end(),[](const Row& a,const Row& b){if(a.group!=b.group)return a.group<b.group;if(a.group==1 || a.group==2)return a.required<b.required;return false;});
        std::vector<InventoryRow> values;values.reserve(rows.size());for(auto& row:rows)values.push_back(std::move(row.value));
        filling=true;try{view->SetRows(values);view->SetHover(values.empty()?-1:0,true);view->SetScroll(0);for(unsigned i=0;i<6;++i)view->SetSelected("BtnEquipmentClass"+std::to_string(i),i==category);view->SetVariant("PropertyClassImage",category);RefreshRole();}catch(...){filling=false;throw;}
        filling=false;
        if(slot_mode)FocusFirstSlot();
        Details();
    }
    void ChangeRole(int direction){for(unsigned i=0;i<4;++i){role=unsigned((int(role)+direction+4)%4);if(host.players.Slots()[role].inventory_enabled){Populate(category);return;}}}
    void Unequip(unsigned visual){if(visual==0 || visual>=6)return;if(host.player_equipment->UnequipSlot(role,slot_order[visual]))Populate(category);}
    static std::string SlotControl(unsigned navigation_index){
        return "ImageRoleEquip"+std::to_string(slot_navigation.at(navigation_index)+1);
    }
    void ClearSlotFocus(){
        if(!slot_mode)return;
        view->SetHighlighted(SlotControl(slot_focus),false);
        slot_mode=false;
    }
    void FocusFirstSlot(){
        ClearSlotFocus();
        for(unsigned index=0;index<slot_navigation.size();++index){
            if(!view->IsEnabled(SlotControl(index)))continue;
            slot_focus=index;
            slot_mode=true;
            view->SetHighlighted(SlotControl(index),true);
            return;
        }
    }
    bool SlotKey(unsigned key){
        if(key==15u){
            if(slot_mode)ClearSlotFocus();else FocusFirstSlot();
            return true;
        }
        if(!slot_mode)return false;
        if(key==1u){ClearSlotFocus();return false;}
        if(key==28u){Unequip(slot_navigation[slot_focus]);return true;}
        auto target=slot_focus;
        if(key==203u || key==205u){
            if(key==203u && target>=3)target-=3;
            if(key==205u && target<3)target+=3;
        }else if(key==200u || key==208u){
            const auto column=target-target%3;
            const auto step=(key==200u?2u:1u);
            do{target=column+(target%3+step)%3;}
            while(target!=slot_focus && !view->IsEnabled(SlotControl(target)));
        }else return false;
        if(target!=slot_focus && view->IsEnabled(SlotControl(target))){
            view->SetHighlighted(SlotControl(slot_focus),false);
            slot_focus=target;
            view->SetHighlighted(SlotControl(target),true);
        }
        return true;
    }
    void ShowActions(float x,float y){
        const auto selected=view->HoveredSequence();if(!selected)return;const auto result=host.player_equipment->EvaluateEquip(role,*selected);
        const bool can_equip=result.status==EquipmentSelectionStatus::allowed;
        const bool can_discard=Find(*selected) && !host.player_equipment->IsEquipped(*selected);
        pending=*selected;popup_choice=can_equip?0u:1u;
        popup->SetEntries({{host.interaction_text.at(0x18u),can_equip,can_equip},
                           {host.interaction_text.at(0x17u),can_discard,!can_equip && can_discard}});
        const auto row=popup->SourceRectangle("BtnModel");popup->SetHeight(row[1]*2+row[3]*2);popup->SetPosition(x,y);popup->SetPresented(true);
    }
};
RmlEquipmentPage::RmlEquipmentPage(ChapterHost& h,std::shared_ptr<InventoryPageView> v,std::shared_ptr<PopupMenuView> p,std::function<void(std::string_view)> w,std::function<void(std::string_view,std::function<void(bool)>)> confirm):impl_(std::make_unique<Impl>(h,std::move(v),std::move(p),std::move(w),std::move(confirm))){}
RmlEquipmentPage::~RmlEquipmentPage()=default;
EquipmentInputObservation RmlEquipmentPage::ObserveInput()const {
    const auto& s=*impl_;const auto page=s.view->Snapshot();
    return {s.role,s.category,s.slot_focus,s.open,s.slot_mode,s.popup->Presented(),page.rows.size(),page.hover};
}
void RmlEquipmentPage::Open(){auto& s=*impl_;const auto& players=s.host.players.Slots();const auto it=std::find_if(players.begin(),players.end(),[](const auto& p){return p.inventory_enabled;});if(it==players.end())throw std::logic_error("Equipment requires an active party member");s.role=static_cast<unsigned>(it-players.begin());s.open=true;s.view->SetPresented(true);s.Populate(5);}
void RmlEquipmentPage::Close(){auto& s=*impl_;++s.generation;s.pending=0;s.ClearSlotFocus();s.popup->SetPresented(false);s.view->SetPresented(false);s.open=false;if(s.preview)s.preview(std::nullopt);}
void RmlEquipmentPage::BindPreview(std::function<void(std::optional<EquipmentPreviewSelection>)> callback){
    auto& s=*impl_;s.preview=std::move(callback);if(s.preview && s.open)s.Details();
}
bool RmlEquipmentPage::CycleCategory(int direction){
    if(!direction)return false;
    if(!impl_->popup->Presented())
        impl_->Populate(unsigned((int(impl_->category)+(direction<0?-1:1)+6)%6));
    return true;
}
bool RmlEquipmentPage::Key(unsigned key){auto& s=*impl_;if(!s.open)return false;if(s.popup->Presented()){s.popup->Key(key);return true;}
    if(s.SlotKey(key))return true;
    if(key>=2 && key<=7){s.Populate(key-2);return true;}if(key==203||key==205)return CycleCategory(key==203?-1:1);if(key==200||key==208){const auto list=s.view->Snapshot();if(!list.rows.empty())s.view->SetHover(std::clamp(list.hover+(key==200?-1:1),0,int(list.rows.size()-1)),true);return true;}if(key==28){const auto rect=s.view->Rectangle("List");s.ShowActions(rect[0]+rect[2]*.5f,rect[1]+rect[3]*.5f);return true;}return false;}
bool RmlEquipmentPage::GamepadKey(unsigned key){
    auto& s=*impl_;
    if(s.open && !s.slot_mode && !s.popup->Presented() && (key==203u || key==205u)){
        s.ChangeRole(key==203u?-1:1);
        return true;
    }
    return Key(key);
}
bool RmlEquipmentPage::PopupVisible()const noexcept{return impl_->popup->Presented();}
void RmlEquipmentPage::Update(float elapsed){impl_->view->Update(elapsed);}
bool RmlEquipmentPage::Hit(float x,float y){return impl_->popup->Presented() || !impl_->view->HitControl(x,y).empty();}
void RmlEquipmentPage::PointerMove(float x,float y){if(impl_->popup->Presented())impl_->popup->PointerMove(x,y);else impl_->view->PointerMove(x,y);}
void RmlEquipmentPage::PointerDown(){if(impl_->popup->Presented())impl_->popup->PointerDown();else impl_->view->PointerDown();}
void RmlEquipmentPage::PointerUp(){if(impl_->popup->Presented())impl_->popup->PointerUp();else impl_->view->PointerUp();}
void RmlEquipmentPage::PointerCancel(){impl_->view->PointerCancel();impl_->popup->PointerCancel();}
void RmlEquipmentPage::Scroll(float value){if(!impl_->popup->Presented())impl_->view->Scroll(value);}
}
