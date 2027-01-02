#include "rmlui_store_presentation.h"
#include "equipment_display_text.h"
#include "recipe_product_cells.h"
#include "ui/rmlui/views/control_page_view.h"
#include "ui/rmlui/views/prompt_view.h"
#include "ui/game/tutorial_assets.h"
#include "ui/game/ui_icon_catalog.h"
#include "core/session/game_session.h"
#include "core/inventory/trade_window_page_presentation.h"
#include "core/inventory/trade_slot_difference.h"
#include "core/scripting/quest_dialog.h"
#include <stdexcept>
#include <utility>

namespace pal4::sdl_game {
namespace {
constexpr std::array<const char*,8> buttons{"BtnBuyEquip","BtnSellEquip","BtnBuyProp","BtnSellProp",
    "BtnBuyDescription","BtnExit","BtnTask","BtnSmith"};

// Resolve the same portrait family as TradeWindowPlayerSlot, not the four
// placeholder portraits baked into the layout (which are not in party order).
struct ShopPortraits final : IUiIconImagesRuntime {
    portable::DialogAssets assets;
    std::string set;
    std::optional<portable::UiImage> image;
    explicit ShopPortraits(portable::UiReader reader):assets(std::move(reader)){}
    std::uint32_t GetImageset(std::string_view name) override {set=name;return 1;}
    std::uint32_t GetImage(std::uint32_t,std::string_view name) override {
        image=portable::ResolveTutorialImage(assets,set,name);
        return 1;
    }
    void Bind(portable::ControlPageView& view,const StoreSelection& item){
        view.SetVisible("WindowRoleState",item.count!=0);
        if(!item.count)return;
        constexpr std::array names{"StaticRoleWu","StaticRoleFang","StaticRoleSu","StaticRoleYun","StaticRoleLing"};
        for(unsigned slot=0;slot<item.party.size();++slot){
            const auto suffix=std::to_string(slot+1),portrait="ImageRole"+suffix;
            view.SetVisible(portrait,slot<item.count);
            view.SetVisible("Icon"+suffix,slot<item.count);
            if(slot>=item.count)continue;
            const auto& role=item.party[slot];
            if(UiIconCatalog::GetIconImageForPlayerState(role.role,2,item.alternate_portraits,*this))
                view.SetImage(portrait,image);
            view.SetImageColour(portrait,role.eligible?std::array{1.f,1.f,1.f,1.f}:std::array{.576f,.725f,.87f,1.f});
            view.SetTextColour("StaticLevel"+suffix,0xfffbffd8u);
            view.SetText("StaticLevel"+suffix,std::to_string(role.level));
            for(unsigned i=0;i<names.size();++i){
                const auto value=role.difference[i];
                const auto label=names[i]+suffix;
                view.SetText(label,TradeSlotDifferenceText(value));
            }
        }
    }
};
}
StorePresentationCallbacks MakeStorePresentationCallbacks(portable::ChapterHost& host,
    std::function<void()> requestFoundry){
    auto revision=std::make_shared<std::uint64_t>(0);
    StorePresentationCallbacks out;
    out.details=[&host](int row){return DescribeStoreSelection(host,host.trade.View(),row);};
    const bool hasFoundryOwner=bool(requestFoundry);
    out.observe=[&host,revision,hasFoundryOwner](StorePage page,std::optional<std::uint64_t> seen){
        const auto& source=host.trade.View(); StorePresentationFrame frame;
        frame.revision=*revision;
        frame.page=(!source.visible || host.trade.FoundryActive())?StorePage::closed:
            source.list_visible?StorePage::trade:StorePage::selector;
        if(frame.page==StorePage::closed || (frame.page==page && seen==frame.revision))return frame;
        const bool canForge=hasFoundryOwner && source.foundry_available && host.game_entries.Get(15u).value_or(0)!=0;
        frame.selector_enabled={source.categories[0],source.categories[0],source.categories[1],source.categories[1],source.categories[2],true,source.quest_visible,canForge};
        constexpr std::array<unsigned,8> label_ids{147,148,145,146,149,30,189,258};
        for(unsigned i=0;i<label_ids.size();++i)frame.selector_labels[i]=host.interaction_text.at(label_ids[i]);
        frame.money=std::to_string(source.money);
        frame.caption=TradePageCaptionKey(static_cast<TradePageFamily>(source.category),source.page);
        frame.buying=source.buying;
        frame.multiple_pages=source.multiple_pages;
        frame.column_layout=source.category==2u?static_cast<unsigned>(TradeColumnLayout::RecipeItem)+source.page:
            static_cast<unsigned>(source.category==1u?TradeColumnLayout::Property:TradeColumnLayout::Equipment);
        const bool foundry=source.category==2u && source.page==0u;
        if(source.category==1u)frame.columns={{"名称",.38f,{}},{"数量",.20f,{}},{"存量",.15f,{}},{"价格",.17f,{}}};
        else if(foundry)frame.columns={{"",.45f,{}},{"",.15f,{}},{"",.15f,{}},{"",.15f,{}}};
        else if(source.category==2u)frame.columns={{"",.40f,{}},{"",.30f,{}},{"",.20f,{}}};
        else frame.columns={{"",.45f,{}},{"",.25f,{}},{"",.20f,{}}};
        for(const auto& item:source.rows){portable::ControlListRow row;row.key=item.sequence?item.sequence:item.id;
            row.cells.push_back({item.id,source.category==0u && !source.buying?
                rmlui::EquipmentDisplayText(host.equipment_catalog,item.id,"EA_NAME",item.name):item.name});
            if(foundry)rmlui::AppendRecipeProductCells(row,host.equipment_catalog,item.product_id);
            else if(source.category==2u)row.cells.push_back({item.id,std::to_string(item.requirement)});
            else if(source.category==0u){
                const auto& definitions=host.equipment_catalog.definitions;
                const auto entry=definitions.find(item.id);
                row.cells.push_back({item.id,entry==definitions.end()?"":rmlui::EquipmentLevel(entry->second)});
            }
            portable::ControlListCell quantity;quantity.key=item.id;
            if(source.category==1u){portable::QuantitySpinnerState spinner;
                spinner.value=static_cast<std::int32_t>(item.quantity);spinner.minimum=0;
                spinner.maximum=static_cast<std::int32_t>(item.max_quantity);
                spinner.decrease_enabled=item.quantity>0;spinner.increase_enabled=item.quantity<item.max_quantity;
                spinner.text=std::to_string(item.quantity);quantity.quantity=spinner;}
            if(source.category==1u){row.cells.push_back(std::move(quantity));
                const auto owned=source.buying ? (item.max_quantity<=99u?99u-item.max_quantity:0u) : item.max_quantity;
                row.cells.push_back({item.id,std::to_string(owned)});}
            row.cells.push_back({item.id,std::to_string(item.price)});frame.rows.push_back(std::move(row));}
        frame.total=std::to_string(source.total_price);
        if(source.selected && *source.selected<source.rows.size()){
            frame.selected=static_cast<int>(*source.selected);
        }
        if(source.prompt){frame.confirmation=host.interaction_text.at(*source.prompt);frame.result_prompt=*source.prompt!=0x2cu;}
        return frame;
    };
    out.pointer=[&host,revision,requestFoundry=std::move(requestFoundry)](StorePage page,const portable::ControlPointerEvent& event){
        if(event.kind!=portable::ControlPointerEvent::Kind::activate)return;
        if(page==StorePage::selector){
            if(event.control=="BtnBuyEquip")host.trade.SelectCategory(0,true);
            else if(event.control=="BtnSellEquip")host.trade.SelectCategory(0,false);
            else if(event.control=="BtnBuyProp")host.trade.SelectCategory(1,true);
            else if(event.control=="BtnSellProp")host.trade.SelectCategory(1,false);
            else if(event.control=="BtnBuyDescription")host.trade.SelectCategory(2,true);
            else if(event.control=="BtnTask")host.trade.RequestQuest();
            else if(event.control=="BtnSmith" && requestFoundry)requestFoundry();
            else if(event.control=="BtnExit")host.trade.Cancel();
        }else if(page==StorePage::trade){
            if(event.control=="List" && event.row>=0)host.trade.SelectRow(static_cast<std::size_t>(event.row));
            else if(event.control=="BtnLeftArrow" || event.control=="BtnRightArrow")host.trade.ChangePage(event.control=="BtnRightArrow");
            else if(event.control=="BtnOk")host.trade.RequestConfirm();
            else if(event.control=="BtnCancel" || event.control=="BtnClose")host.trade.Cancel();
        }
        ++*revision;
    };
    out.quantity=[&host,revision](const portable::ControlQuantityEvent& event){
        if(event.phase!=portable::ControlQuantityEvent::Phase::activate)return;
        const auto& view=host.trade.View();if(event.row>=view.rows.size())return;
        const auto& row=view.rows[event.row];auto quantity=row.quantity;
        if(event.direction==SpinnerDirection::increase){if(quantity<row.max_quantity)++quantity;}
        else if(quantity>0)--quantity;
        host.trade.SelectRow(event.row);
        host.trade.SetQuantity(event.row,quantity);++*revision;
    };
    out.key=[&host,revision](std::uint32_t key){
        if(key==1u)host.trade.Cancel();
        else if(key==28u && host.trade.View().list_visible){
            if(!host.trade.View().selected)host.trade.SelectRow(0);
            host.trade.RequestConfirm();
        }
        else if((key==200u || key==208u) && host.trade.View().list_visible){
            const auto& v=host.trade.View();if(!v.rows.empty()){
                auto index=v.selected.value_or(0);if(key==200u && index>0)--index;else if(key==208u && index+1<v.rows.size())++index;
                host.trade.SelectRow(index);
            }
        }else if((key==203u || key==205u) && host.trade.View().list_visible){
            const auto& v=host.trade.View();if(v.category==1u && !v.selected)host.trade.SelectRow(0);
            if(v.category==1u && v.selected && *v.selected<v.rows.size()){
                const auto index=*v.selected;const auto& row=v.rows[index];auto quantity=row.quantity;
                if(key==203u && quantity>0)--quantity;else if(key==205u && quantity<row.max_quantity)++quantity;
                host.trade.SetQuantity(index,quantity);
            }
        }else if((key==201u || key==209u) && host.trade.View().list_visible){
            host.trade.ChangePage(key==209u);
        }else return false;
        ++*revision;return true;
    };
    out.confirm=[&host,revision](bool yes){const auto& v=host.trade.View();if(v.prompt && *v.prompt==0x2cu)host.trade.Confirm(yes);else host.trade.DismissResult();++*revision;};
    return out;
}
struct RmlStorePresentation::Impl {
    StorePresentationCallbacks callbacks;
    ShopPortraits portraits;
    std::optional<StorePreview> preview;
    int hover{-1},detail_row{-1};
    std::shared_ptr<portable::ControlPageView> selector,trade;
    std::shared_ptr<portable::PromptView> prompt, result;
    std::uint64_t order{};
    StorePage page{StorePage::closed};
    bool dispatching{};
    bool gamepad_hints{};
    unsigned selector_focus{};
    std::optional<std::uint32_t> trade_layout;
    bool buying{};
    std::optional<std::uint32_t> trade_caption;
    std::optional<std::uint64_t> revision;
    std::optional<std::array<std::array<float,2>,8>> selector_positions;
    Impl(Rml::Context& context,std::string root,portable::UiReader reader,StorePresentationCallbacks input)
        :callbacks(std::move(input)),portraits(reader),
         selector(rmlui::CreateControlPageView(context,root,reader,"TradeSelectWindow")),
         trade(rmlui::CreateControlPageView(context,root,reader,"TradeWindow")),
         prompt(rmlui::CreatePromptView(context,root,reader,portable::PromptKind::common,[this]{return ++order;})),
         result(rmlui::CreatePromptView(context,std::move(root),std::move(reader),portable::PromptKind::common,[this]{return ++order;})) {
        if(!callbacks.observe || !callbacks.details || !callbacks.pointer || !callbacks.quantity || !callbacks.key || !callbacks.confirm)
            throw std::invalid_argument("Store presentation requires live typed owner callbacks");
        // Original TradeWindow uses CommonDialog flags 3 for confirmation and 4 for results.
        prompt->SetVisible(portable::PromptControl::ok,false);
        result->SetVisible(portable::PromptControl::yes,false);
        result->SetVisible(portable::PromptControl::no,false);
        result->SetVisible(portable::PromptControl::ok,true);
        for(auto pair:{std::pair{StorePage::selector,selector},std::pair{StorePage::trade,trade}}) {
            pair.second->BindInput([this,owner=pair.first](const portable::ControlPointerEvent& event){
                if(page!=owner)throw std::logic_error("inactive Store page delivered input");
                if(owner==StorePage::trade && event.control=="List" && event.kind==portable::ControlPointerEvent::Kind::move){
                    hover=event.row;
                    return;
                }
                struct Guard {bool& flag; explicit Guard(bool& f):flag(f){if(flag)throw std::logic_error("Store input reentered");flag=true;} ~Guard(){flag=false;}} guard(dispatching);
                callbacks.pointer(owner,event);
            });
        }
        prompt->BindInput([this](bool key,std::uint32_t value){
            const bool yes=key?value==28u:value==std::uint32_t(portable::PromptControl::yes);
            const bool no=key?value==1u:value==std::uint32_t(portable::PromptControl::no);
            if(yes || no)callbacks.confirm(yes);
        });
        result->BindInput([this](bool key,std::uint32_t value){
            if((key && (value==28u || value==1u)) || (!key && value==std::uint32_t(portable::PromptControl::ok))) callbacks.confirm(true);
        });
        trade->SetQuantityRepeat(true);
        trade->BindQuantityInput([this](const portable::ControlQuantityEvent& event){
            if(page!=StorePage::trade || dispatching)throw std::logic_error("invalid Store quantity dispatch");
            dispatching=true;try{callbacks.quantity(event);dispatching=false;}catch(...){dispatching=false;throw;}
        });
    }
    void ShowItem(int row){
        auto item=callbacks.details(row);
        trade->SetText("EditDescription",item.description);
        trade->SetText("EditProp",item.properties);
        portraits.Bind(*trade,item);
        if(item.preview.model.empty())preview.reset();
        else preview=std::move(item.preview);
        detail_row=row;
    }
    portable::ControlPageView* Current() const noexcept {
        return page==StorePage::selector?selector.get():page==StorePage::trade?trade.get():nullptr;
    }
    portable::PromptView* Modal() const noexcept {return result->Presented()?result.get():prompt->Presented()?prompt.get():nullptr;}
};
RmlStorePresentation::RmlStorePresentation(Rml::Context& context,std::string root,portable::UiReader reader,StorePresentationCallbacks callbacks)
    :impl_(std::make_unique<Impl>(context,std::move(root),std::move(reader),std::move(callbacks))){}
RmlStorePresentation::~RmlStorePresentation()=default;
void RmlStorePresentation::SetGamepadHints(bool enabled){
    auto& p=*impl_;
    if(p.gamepad_hints==enabled)return;
    p.gamepad_hints=enabled;
    if(p.Modal())p.revision.reset();
}
void RmlStorePresentation::Sync(){
    auto& p=*impl_;if(p.dispatching)throw std::logic_error("Store presentation sync during input");
    const auto frame=p.callbacks.observe(p.page,p.revision);
    if(frame.page!=p.page){if(auto* previous=p.Current()){previous->PointerCancel();previous->SetPresented(false);}p.page=frame.page;p.selector_focus=0;p.revision.reset();p.trade_caption.reset();if(auto* next=p.Current())next->SetPresented(true);}
    if(p.revision && *p.revision==frame.revision){
        if(frame.page==StorePage::trade && p.hover!=p.detail_row)p.ShowItem(p.hover);
        return;
    }
    if(frame.page!=StorePage::trade){p.preview.reset();p.hover=p.detail_row=-1;p.trade_layout.reset();}
    for(auto modal:{p.prompt,p.result}){const bool show=frame.confirmation && frame.page!=StorePage::closed && (modal==p.result)==frame.result_prompt;
        if(show){
            auto message=*frame.confirmation;
            if(p.gamepad_hints && !frame.result_prompt)message+="\nA 确定    B 取消";
            modal->SetText(message);
            portable::LayoutGamePrompt(*modal);
            if(!modal->Presented())modal->SetPresented(true);
        }
        else if(modal->Presented()){modal->PointerCancel();modal->SetPresented(false);}}
    p.revision=frame.revision;
    if(frame.page==StorePage::selector){
        if(!p.selector_positions){std::array<std::array<float,2>,8> positions{};
            constexpr std::array<unsigned,8> original_order{0,1,2,3,4,7,6,5};
            for(unsigned slot=0;slot<original_order.size();++slot){const auto i=original_order[slot];
                const auto pos=p.selector->RelativePosition(buttons[i]),size=p.selector->ParentSize(buttons[i]);
                positions[slot]={pos[0]*size[0],pos[1]*size[1]};}p.selector_positions=positions;}
        constexpr std::array<unsigned,8> display_order{0,1,2,3,4,6,7,5};unsigned slot=0;
        for(const auto i:display_order){p.selector->SetVisible(buttons[i],frame.selector_enabled[i]);p.selector->SetEnabled(buttons[i],frame.selector_enabled[i]);p.selector->SetText(buttons[i],frame.selector_labels[i]);
            if(frame.selector_enabled[i])p.selector->SetPosition(buttons[i],(*p.selector_positions)[slot++]);}}
    else if(frame.page==StorePage::trade){
        p.trade->SetVariant("StaticGoodsType",frame.caption);
        p.trade->SetVisible("StaticBuy",frame.buying);
        p.trade->SetVisible("StaticSell",!frame.buying);
        p.trade->SetVisible("BtnLeftArrow",frame.multiple_pages);
        p.trade->SetVisible("BtnRightArrow",frame.multiple_pages);
        p.trade->SetVariant("List",frame.column_layout);
        p.trade->SetText("StaticMoney",frame.money);p.trade->SetText("StaticNeedMoney",frame.total);
        const bool same_layout=p.trade_layout==frame.column_layout;
        bool preserve=same_layout && p.trade_caption==frame.caption && p.buying==frame.buying;
        if(preserve){
            const auto previous=p.trade->ListSnapshot("List");
            preserve=std::equal(frame.rows.begin(),frame.rows.end(),previous.rows.begin(),previous.rows.end(),
                [](const auto& a,const auto& b){return a.key==b.key;});
        }
        if(!same_layout){
            p.trade->SetListRows("List",{});
            p.trade->SetListColumns("List",frame.columns,true);
            p.trade_layout=frame.column_layout;
        }
        p.trade->SetListRows("List",frame.rows,preserve);
        p.trade_caption=frame.caption;
        p.buying=frame.buying;
        // Original TradeWindow browses with the hover frame. The generic
        // selection brush is an opaque white mask, not the shop highlight.
        p.trade->SetListSelected("List",-1);
        p.hover=frame.selected>=0?frame.selected:(frame.rows.empty()?-1:0);
        p.trade->SetListHover("List",p.hover,true);
        p.ShowItem(p.hover);
    }
}
bool RmlStorePresentation::Active()const noexcept{return impl_->page!=StorePage::closed;}
StorePage RmlStorePresentation::Page()const noexcept{return impl_->page;}
const std::optional<StorePreview>& RmlStorePresentation::PreviewState()const noexcept{return impl_->preview;}
std::optional<std::array<float,2>> RmlStorePresentation::ControlCenter(std::string_view name)const{
    auto* view=impl_->Current();
    if(!view || impl_->Modal() || !view->IsVisible(name,true))return std::nullopt;
    const auto r=view->PhysicalRectangle(name);
    return std::array<float,2>{r[0]+r[2]*.5f,r[1]+r[3]*.5f};
}
std::optional<std::array<float,2>> RmlStorePresentation::ListRowCenter(unsigned row,bool increase)const{
    if(impl_->page!=StorePage::trade || impl_->Modal())return std::nullopt;
    auto& view=*impl_->trade; const auto list=view.ListSnapshot("List");
    if(row>=list.tops.size() || row>=list.heights.size())return std::nullopt;
    float x=list.area[2]+4,y=list.area[0]+list.tops[row]-list.scroll+list.heights[row]*.5f;
    if(increase){
        const auto it=std::find_if(list.quantities.begin(),list.quantities.end(),[row](const auto& cell){return cell.row==row;});
        if(it==list.quantities.end())return std::nullopt;
        const auto& r=it->increase;
        x=r[0]+r[2]*.5f;
        y=r[1]+r[3]*.5f-list.scroll;
    }
    if(y<list.area[0] || y>=list.area[1])return std::nullopt;
    const auto logical=view.Rectangle("List"),physical=view.PhysicalRectangle("List");
    if(logical[2]<=0 || logical[3]<=0)return std::nullopt;
    return std::array<float,2>{physical[0]+x*physical[2]/logical[2],
        physical[1]+y*physical[3]/logical[3]};
}
std::optional<std::array<float,2>> RmlStorePresentation::ListScrollRange()const{
    if(impl_->page!=StorePage::trade || impl_->Modal())return std::nullopt;
    const auto list=impl_->trade->ListSnapshot("List");
    return std::array<float,2>{list.scroll,list.maximum};
}
void RmlStorePresentation::Draw(float elapsed){if(auto* modal=impl_->Modal())modal->Draw(elapsed);else if(auto* view=impl_->Current())view->Draw(elapsed);}
bool RmlStorePresentation::Key(std::uint32_t code){
    auto& p=*impl_;if(auto* modal=p.Modal()){modal->Key(code);return true;}
    if(p.page==StorePage::selector && (code==200u || code==208u || code==28u)){
        constexpr std::array<unsigned,8> order{0,1,2,3,4,6,7,5};
        auto available=[&](unsigned slot){return p.selector->IsVisible(buttons[order[slot]],true) && p.selector->IsEnabled(buttons[order[slot]]);};
        if(!available(p.selector_focus)){for(unsigned i=0;i<order.size();++i)if(available(i)){p.selector_focus=i;break;}}
        if(code!=28u){p.selector->SetHighlighted(buttons[order[p.selector_focus]],false);
            for(unsigned i=0;i<order.size();++i){p.selector_focus=(p.selector_focus+(code==208u?1u:7u))%8u;if(available(p.selector_focus))break;}
            p.selector->SetHighlighted(buttons[order[p.selector_focus]],true);
        }else if(available(p.selector_focus)){
            p.callbacks.pointer(StorePage::selector,{portable::ControlPointerEvent::Kind::activate,buttons[order[p.selector_focus]]});
        }
        return true;
    }
    return Active() && p.callbacks.key(code);
}
void RmlStorePresentation::PointerMove(float x,float y){if(auto* modal=impl_->Modal())modal->PointerMove(x,y);else if(auto* view=impl_->Current())view->PointerMove(x,y);}
void RmlStorePresentation::PointerDown(){if(auto* modal=impl_->Modal())modal->PointerDown();else if(auto* view=impl_->Current())view->PointerDown();}
void RmlStorePresentation::PointerUp(){if(auto* modal=impl_->Modal())modal->PointerUp();else if(auto* view=impl_->Current())view->PointerUp();}
void RmlStorePresentation::PointerCancel(){if(auto* modal=impl_->Modal())modal->PointerCancel();else if(auto* view=impl_->Current())view->PointerCancel();}
void RmlStorePresentation::Scroll(float steps){
    if(!impl_->Modal())if(auto* view=impl_->Current())view->Scroll(-steps*30.f);
}

struct RmlQuestDialog::Impl {
    portable::QuestDialog& owner;
    std::shared_ptr<portable::PromptView> prompt;
    bool selected_yes{true};
    Impl(Rml::Context& context,std::string root,portable::UiReader reader,portable::QuestDialog& value)
        :owner(value),prompt(rmlui::CreatePromptView(context,std::move(root),std::move(reader),portable::PromptKind::yes_no,[]{return 1u;})) {
        prompt->BindInput([this](bool key,std::uint32_t value){if(key)return;
            if(value==std::uint32_t(portable::PromptControl::yes))owner.Choose(true);
            else if(value==std::uint32_t(portable::PromptControl::no))owner.Choose(false);});
    }
    void Select(bool yes){selected_yes=yes;prompt->SetSelected(portable::PromptControl::yes,yes);prompt->SetSelected(portable::PromptControl::no,!yes);}
};
RmlQuestDialog::RmlQuestDialog(Rml::Context& context,std::string root,portable::UiReader reader,portable::QuestDialog& owner)
    :impl_(std::make_unique<Impl>(context,std::move(root),std::move(reader),owner)){}
RmlQuestDialog::~RmlQuestDialog()=default;
void RmlQuestDialog::Sync(){auto& p=*impl_;if(p.owner.Visible()){
    if(!p.prompt->Presented()){p.prompt->SetText(p.owner.Text());const auto extent=p.prompt->ParentExtent(portable::PromptControl::root);
        auto box=p.prompt->Geometry(portable::PromptControl::root);box[0]=extent[0]*.2875f;box[1]=extent[1]*.32f;
        p.prompt->SetGeometry(portable::PromptControl::root,box);p.prompt->SetPresented(true);p.Select(true);}
    }else if(p.prompt->Presented()){p.prompt->PointerCancel();p.prompt->SetPresented(false);}}
bool RmlQuestDialog::Active()const noexcept{return impl_->prompt->Presented();}
bool RmlQuestDialog::Key(std::uint32_t key){auto& p=*impl_;if(!Active())return false;
    if(key==1u)p.owner.Choose(false);else if(key==28u)p.owner.Choose(p.selected_yes);
    else if(key==200u || key==203u)p.Select(true);else if(key==208u || key==205u)p.Select(false);else return false;return true;}
void RmlQuestDialog::Draw(float elapsed){if(Active())impl_->prompt->Draw(elapsed);}
void RmlQuestDialog::PointerMove(float x,float y){if(Active())impl_->prompt->PointerMove(x,y);}
void RmlQuestDialog::PointerDown(){if(Active())impl_->prompt->PointerDown();}
void RmlQuestDialog::PointerUp(){if(Active())impl_->prompt->PointerUp();}
void RmlQuestDialog::PointerCancel(){impl_->prompt->PointerCancel();}
}
