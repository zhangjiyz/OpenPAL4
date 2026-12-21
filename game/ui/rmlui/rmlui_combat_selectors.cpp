#include "rmlui_combat_selectors.h"
#ifdef __ANDROID__
#include "ports/android/combat_item_outside_touch.h"
#endif
#include "rmlui_combat_pages.h"
#include "core/combat/battle_session.h"
#include "core/combat/combat_actor_registry.h"
#include "core/combat/combat_command_selection.h"
#include "core/combat/combat_player_model.h"
#include "core/combat/combat_stunt_effect.h"
#include "core/combat/original_combat_data.h"
#include "ui/game/tutorial_assets.h"
#include "ui/rmlui/views/control_page_view.h"
#include <algorithm>
#include <array>
#include <bit>
#include <stdexcept>
#include <utility>

namespace pal4::vulkan {
namespace {
using namespace portable;
enum class Kind { magic, stunt, item };
constexpr std::array<CombatActionKind,3> commandKinds{
    CombatActionKind::Magic,CombatActionKind::Stunt,CombatActionKind::Property};
constexpr std::array<std::string_view,5> magicButtons{"BtnWater","BtnFire","BtnThunder","BtnAir","BtnEarth"};
constexpr std::array<std::string_view,3> itemButtons{"BtnCure","BtnAuxiliary","BtnAttackable"};
constexpr std::array<std::uint32_t,3> itemGroups{0,2,1};
constexpr std::array<const char*,3> layouts{"CombatMagicSelectWindow","CombatStuntSelectWindow","CombatPropertySelectWindow"};
std::optional<Kind> SelectorKind(std::string_view name) {
    if(name=="BtnMagic")return Kind::magic;
    if(name=="BtnStunt")return Kind::stunt;
    if(name=="BtnArticle")return Kind::item;
    return std::nullopt;
}
std::uint32_t Word(const OriginalCombatRecord& record,std::string_view field) {
    const auto* value=record.Find(field);
    if(!value)throw std::logic_error("Missing Combat selector field " + std::string(field));
    return std::get<std::uint32_t>(*value);
}
std::string Text(const OriginalCombatRecord& record,std::string_view field) {
    if(const auto* value=record.Find(field))return std::get<std::string>(*value);
    return {};
}
std::string_view Icon(std::uint32_t type) {
    if(type==0)return "skillattack";
    if(type==2)return "skillcure";
    return "skillbuff";
}

struct SelectionRow { ControlListRow display; std::string description; };
}

struct RmlCombatSelectors::Impl {
    Rml::Context& context;
    std::string assetsRoot;
    UiReader reader;
    DialogAssets assets;
    sdl_game::RmlCombatPages& pages;
    const OriginalDatabaseCatalogs& db;
    const OriginalCombatData& data;
    Inventory& inventory;
    std::map<std::uint32_t,std::uint32_t> itemTypes;
    bool itemTypesLoaded{};
#ifdef __ANDROID__
    pal4::android::CombatItemOutsideTouch outsideTouch;
    std::shared_ptr<const sdl_game::BattleHud::Window> window;
#endif
    std::array<std::uint32_t,3> preferredItem{};
    std::shared_ptr<ControlPageView> view;
    CombatActorRegistry::Lease actorLease;
    CombatPlayerModel* player{};
    CombatCommandSelection* commands{};
    std::vector<SelectionRow> rows;
    std::uint32_t actor{};
    unsigned category{};
    int hover{-1};
    Kind kind{};

    Impl(Rml::Context& c,const std::string& root,UiReader source,sdl_game::RmlCombatPages& parent,
         const OriginalDatabaseCatalogs& database,const OriginalCombatData& combat,Inventory& inv)
        :context(c),assetsRoot(root),reader(std::move(source)),assets(reader),pages(parent),db(database),data(combat),inventory(inv) {}

    void LoadItemTypes() {
        if(itemTypesLoaded)return;
        const auto& table=db.property_table;
        const auto index=[&](std::string_view name){
            const auto found=std::find_if(table.fields.begin(),table.fields.end(),[&](const auto& field){return field.name==name;});
            if(found==table.fields.end())throw std::logic_error("Missing Combat Property selector field " + std::string(name));
            return static_cast<std::size_t>(found-table.fields.begin());
        };
        const auto id=index("ID");
        const auto type=index("AI_CMD_TYPE");
        std::map<std::uint32_t,std::uint32_t> types;
        for(const auto& row:table.rows)types.emplace(std::get<std::uint32_t>(row.at(id)),std::get<std::uint32_t>(row.at(type)));
        itemTypes=std::move(types);
        itemTypesLoaded=true;
    }

    std::span<const std::string_view> Buttons() const {
        if(kind==Kind::magic)return magicButtons;
        if(kind==Kind::item)return itemButtons;
        return {};
    }

    bool ItemAllowed(std::uint32_t id) const {
        const auto type=itemTypes.find(id);
        return type!=itemTypes.end() && type->second<6;
    }

    bool CategoryEnabled(unsigned index) const {
        if(kind==Kind::magic)return !player->Collections().indexed.at(index).empty();
        const auto group=itemGroups.at(index);
        return std::any_of(inventory.Records().begin(),inventory.Records().end(),
            [&](const auto& item){return item.category==group && item.count && ItemAllowed(item.id);});
    }

    bool StuntUsable(const OriginalCombatRecord& record) const {
        const auto stunt=CombatStuntEffectRecord::FromOriginal(record);
        if(std::bit_cast<std::int32_t>(stunt.rage_cost)>player->CurrentStat(8) ||
           std::bit_cast<std::int32_t>(stunt.money_cost)>inventory.Money())return false;
        const auto depended=Word(record,"SKILL_DEPENDED");
        if(depended) {
            const auto active=[depended](const CombatOwnedSkill& skill) {
                return !skill.tombstone && std::bit_cast<std::uint32_t>(skill.id)==depended;
            };
            const auto& skills=player->Skills();
            if(std::none_of(skills.Timed().begin(),skills.Timed().end(),active) &&
               std::none_of(skills.Permanent().begin(),skills.Permanent().end(),active))return false;
        }
        const auto required=Word(record,"NEED_PROP_ID");
        if(required && inventory.HasDefinition(required) && !inventory.Count(required))return false;
        for(unsigned index=0;index<stunt.item_ids.size();++index)
            if(stunt.item_ids[index] && inventory.HasDefinition(stunt.item_ids[index]) &&
               std::bit_cast<std::int32_t>(inventory.Count(stunt.item_ids[index]))<
                   std::bit_cast<std::int32_t>(stunt.item_counts[index]))return false;
        return true;
    }

    void Add(std::uint32_t id,std::string name,std::string description,std::string value,
             bool disabled,std::optional<UiImage> icon={}) {
        ControlListRow row;
        row.key=id;
        row.dimmed=disabled;
        row.cells.push_back({id,std::move(name),disabled,false,{},std::move(icon)});
        row.cells.push_back({id,std::move(value),disabled});
        rows.push_back({std::move(row),std::move(description)});
    }

    void LoadSkills() {
        const bool magic=kind==Kind::magic;
        const auto& records=magic?data.magic:data.stunt;
        const auto& learned=magic?player->Collections().indexed.at(category):player->Collections().learned;
        for(const auto id:learned) {
            const auto it=records.find(std::bit_cast<std::int32_t>(id));
            if(it==records.end())continue;
            const auto& record=it->second;
            const auto type=Word(record,"AI_CMD_TYPE");
            if(type==3 || type==6)continue;
            const auto cost=std::bit_cast<std::int32_t>(Word(record,magic?"CONSUMED_MP":"CONSUMED_RAGE"));
            const auto& forbidden=player->Collections().forbidden;
            const bool disabled=std::find(forbidden.begin(),forbidden.end(),it->first)!=forbidden.end() ||
                (magic?cost>player->CurrentStat(9):!StuntUsable(record)) ||
                !commands->CanUseResource(commandKinds.at(static_cast<unsigned>(kind)),actor,id);
            // The combat selectors read the effect summary (Magic + 48, Stunt + 44).
            Add(id,Text(record,"NAME"),Text(record,"PROP"),std::to_string(cost),disabled,
                ResolveTutorialImage(assets,"gy0",Icon(type)));
        }
    }

    void LoadItems() {
        const auto group=itemGroups.at(category);
        const auto count=inventory.CategoryCount(group);
        for(std::size_t index=0;index<count;++index) {
            const auto item=inventory.AtReverse(group,index);
            if(!item || !item->count || !ItemAllowed(item->id))continue;
            const auto& definition=db.properties.at(item->id);
            // CombatPropertySelectWindow reads the PA_PROPERTY text at +52.
            Add(item->id,definition.name,definition.property,std::to_string(item->count),
                !commands->CanUseResource(CombatActionKind::Property,actor,item->id));
            if(item->id==preferredItem[group])std::rotate(rows.begin(),rows.end()-1,rows.end());
        }
    }

    void SetHover(int row,bool ensure=false) {
#ifdef __ANDROID__
        window.reset();
#endif
        hover=rows.empty()?-1:std::clamp(row,0,static_cast<int>(rows.size()-1));
        view->SetListHover("List",hover,ensure);
        view->SetText("EditDescription",hover<0?std::string_view{}:std::string_view(rows[hover].description));
    }

    void Refresh() {
        const auto buttons=Buttons();
        for(unsigned index=0;index<buttons.size();++index) {
            view->SetEnabled(buttons[index],CategoryEnabled(index));
            view->SetSelected(buttons[index],category==index);
        }
        rows.clear();
        if(kind==Kind::item)LoadItems();else LoadSkills();
        std::vector<ControlListRow> display;
        display.reserve(rows.size());
        for(const auto& row:rows)display.push_back(row.display);
        view->SetListRows("List",display);
        SetHover(0,true);
    }

    void Close() {
#ifdef __ANDROID__
        window.reset();
        outsideTouch.Invalidate();
#endif
        if(view) {
            pages.SetModal({});
            view->BindInput({});
            view.reset();
        }
        rows.clear();
        player=nullptr;
        commands=nullptr;
        actor=0;
        actorLease.Reset();
    }

    bool Open(Kind next,std::uint32_t source,CombatActorRegistry& registry,ChapterCombatBattleSession& battle) {
        Close();
        player=&registry.Player(source);
        actorLease=registry.Retain(source);
        actor=source;
        commands=&battle.Commands();
        kind=next;
        category=0;
        try {
            if(kind==Kind::item)LoadItemTypes();
            view=rmlui::CreateControlPageView(context,assetsRoot,reader,layouts.at(static_cast<unsigned>(kind)),
                    {},rmlui::RootSizing::source_maximum);
            view->SetAlwaysOnTop("Root",true);
            view->BindInput([this](const auto& event){Pointer(event);});
            view->SetPresented(true);
            pages.SetModal(view);
            const auto cost=kind==Kind::magic?0x134u:kind==Kind::stunt?0x2au:1u;
            const std::array<ControlListColumn,2> columns{{{db.game_strings.at(0),.6f},{db.game_strings.at(cost),.3f}}};
            view->SetListColumns("List",columns,true);
            const auto buttons=Buttons();
            for(unsigned index=0;index<buttons.size();++index) {
                if(CategoryEnabled(index)){category=index;break;}
            }
            Refresh();
        } catch(...) {
            Close();
            throw;
        }
        return true;
    }

    void Confirm() {
        if(hover<0 || rows[hover].display.dimmed)return;
        const auto id=rows[hover].display.key;
        const auto source=actor;
        const auto selectedKind=kind;
        auto& dispatch=*commands;
        if(!dispatch.CanUseResource(commandKinds.at(static_cast<unsigned>(kind)),source,id))return;
        if(kind==Kind::item)preferredItem[itemGroups[category]]=id;
        Close();
        switch(selectedKind) {
        case Kind::magic:dispatch.DispatchMagic(source,id);break;
        case Kind::stunt:dispatch.DispatchStunt(source,id);break;
        case Kind::item:dispatch.DispatchItem(source,id);break;
        }
    }

    void ChangeCategory(int direction) {
        const auto buttons=Buttons();
        for(int index=static_cast<int>(category)+direction;index>=0 && index<static_cast<int>(buttons.size());index+=direction) {
            if(!CategoryEnabled(static_cast<unsigned>(index)))continue;
            category=static_cast<unsigned>(index);
            Refresh();
            break;
        }
    }

    bool Key(std::uint32_t key) {
        if(!view)return false;
        switch(key) {
        case 1:Close();break;
        case 28:Confirm();break;
        case 200:SetHover(hover-1,true);break;
        case 208:SetHover(hover+1,true);break;
        case 203:ChangeCategory(-1);break;
        case 205:ChangeCategory(1);break;
        }
        // A visible selector is modal even for keys it does not use.
        return true;
    }

    void Pointer(const ControlPointerEvent& event) {
        if(event.kind==ControlPointerEvent::Kind::context){Close();return;}
        if(event.control=="List" && event.row>=0) {
            SetHover(event.row);
            if(event.kind==ControlPointerEvent::Kind::activate)Confirm();
            return;
        }
        if(event.kind!=ControlPointerEvent::Kind::activate)return;
        const auto buttons=Buttons();
        const auto button=std::find(buttons.begin(),buttons.end(),event.control);
        if(button==buttons.end())return;
        const auto index=static_cast<unsigned>(button-buttons.begin());
        if(CategoryEnabled(index)){category=index;Refresh();}
    }
};

RmlCombatSelectors::RmlCombatSelectors(Rml::Context& c,const std::string& assets,portable::UiReader reader,
    sdl_game::RmlCombatPages& pages,const OriginalDatabaseCatalogs& db,const OriginalCombatData& data,Inventory& inventory)
    :impl_(std::make_unique<Impl>(c,assets,std::move(reader),pages,db,data,inventory)){}
RmlCombatSelectors::~RmlCombatSelectors(){try{Close();}catch(...) {}}
bool RmlCombatSelectors::Open(std::string_view control,std::uint32_t actor,CombatActorRegistry& registry,
                             ChapterCombatBattleSession& battle) {
    const auto kind=SelectorKind(control);
    return kind && impl_->Open(*kind,actor,registry,battle);
}
bool RmlCombatSelectors::Key(std::uint32_t key){return impl_->Key(key);}
void RmlCombatSelectors::Close(){impl_->Close();}
bool RmlCombatSelectors::SelectorVisible() const {
    return impl_->view && impl_->view->Presented();
}
#ifdef __ANDROID__
void RmlCombatSelectors::ReadHud(sdl_game::BattleHud& hud) const {
    auto& p=*impl_;
    if(!SelectorVisible())return;
    using Hud=sdl_game::BattleHud;
    hud.mode=p.kind==Kind::magic ? Hud::magic : p.kind==Kind::stunt ? Hud::stunt : Hud::item;
    hud.selected=p.hover;
    hud.tab=p.category;
    hud.window=p.window;
}
ControlPageView& RmlCombatSelectors::Window() const { return *impl_->view; }
void RmlCombatSelectors::CacheWindow(std::shared_ptr<const sdl_game::BattleHud::Window> frame){
    impl_->window=std::move(frame);
}
void RmlCombatSelectors::HandleTap(const sdl_game::BattleTap& tap){
    using Tap=sdl_game::BattleTap;
    auto& p=*impl_;
    if(!SelectorVisible())return;
    if(tap.kind==Tap::scroll){
        p.SetHover(p.hover+std::clamp(tap.value,-5,5),true);
    }else if(tap.kind==Tap::pointer && tap.value>=0 && tap.value<10000 && tap.actor<10000){
        // Keep the view alive through activation, which can close the modal.
        auto view=p.view;
        const auto [x,y,w,h]=view->Rectangle("WinSelect");
        p.window.reset();
        view->PointerMove(x+w*tap.value/10000.f,y+h*tap.actor/10000.f);
        view->PointerDown();
        view->PointerUp();
    }
}
bool RmlCombatSelectors::SelectorOutsideTouch(TouchPhase phase,float x,float y){
    auto& p=*impl_;
    if(phase==TouchPhase::cancel){p.outsideTouch.Reset();return false;}
    if(phase!=TouchPhase::down && !p.outsideTouch.Captured())return false;
    bool outside=false;
    if(SelectorVisible()){
        // Root is a full-width presentation layer. WinSelect is the actual
        // visible panel, including the list, tabs, description and padding.
        const auto [left,top,width,height]=p.view->Rectangle("WinSelect");
        outside=width>0.f && height>0.f &&
            (x<left || y<top || x>=left+width || y>=top+height);
    }
    if(phase==TouchPhase::down)return p.outsideTouch.Down(outside,x,y);
    if(phase==TouchPhase::move)return p.outsideTouch.Move(outside,x,y);
    const auto release=p.outsideTouch.Up(outside,x,y);
    using Release=pal4::android::CombatItemOutsideTouch::Release;
    if(release==Release::dismiss)p.Close();
    return release!=Release::none;
}
#endif
sdl_game::CombatSelectorObservation RmlCombatSelectors::Observe()const{
    sdl_game::CombatSelectorObservation result;
    const auto& p=*impl_;if(!p.view)return result;
    result.visible=true;result.item=p.kind==Kind::item;result.selected=p.hover;
    for(const auto& row:p.rows)result.rows.push_back({row.display.key,row.display.dimmed});
    return result;
}
}
