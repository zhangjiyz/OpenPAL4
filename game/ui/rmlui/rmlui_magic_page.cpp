#include "rmlui_magic_page.h"
#include "rmlui_property_browser.h"
#include "rmlui_property_targets.h"
#include "core/resources/gameplay_database.h"

#include "../../app/sdl/magic_ui_catalog.h"
#include "core/session/game_session.h"
#include "ui/game/control_page_view.h"
#include "core/characters/player_magic_learning.h"
#include "ui/game/tutorial_assets.h"

#include <algorithm>
#include <array>
#include <bit>
#include <stdexcept>
#include <utility>
#include <vector>

namespace pal4::sdl_game {
namespace {
using namespace portable;

constexpr std::array<std::string_view,6> categoryButtons{
    "BtnStunt", "BtnMagicWater", "BtnMagicFire", "BtnMagicThunder", "BtnMagicAir", "BtnMagicEarth"
};
constexpr std::array<std::string_view,5> elementControls{"PicWater","PicFire","PicThurder","PicWind","PicEarth"};
constexpr std::array<std::string_view,5> elementImages{"5water","5fire","5thurder","5wind","5earth"};
constexpr std::array<std::string_view,4> roleImages{"yuntianhe","hanlingsha","liumengli","murongziying"};
constexpr std::array<std::string_view,6> pointLabels{"zia","zib","zi1","dianshuzi","dianshuzi1","dianshuzi12"};

std::string Row(std::string_view prefix, unsigned index) {
    return std::string(prefix) + std::to_string(index);
}

std::string PointLabel(const TextCatalog& strings, const MagicSkillActionPlan& action) {
    auto label = strings.at(action.trigger_id);
    if (action.format_value) {
        const auto argument = label.find("%d");
        if (argument == std::string::npos) throw std::runtime_error("Invalid original Magic point label");
        label.replace(argument, 2, std::to_string(*action.format_value));
    }
    return label;
}
}

struct RmlMagicPage::Impl {
    ChapterHost& host;
    std::shared_ptr<ControlPageView> view;
    DialogAssets assets;
    OriginalDatabaseCatalogs database;
    ChapterMagicUiCatalog magic;
    ChapterStuntUiCatalog stunts;
    PlayerMagicLearning learning;
    const SceneRecoveryActions& recovery;
    RmlPropertyTargets& targets;
    PopupMenuView& popup;
    std::function<void(std::string_view)> warning;
    std::array<bool,MagicWindowSkillCatalog::kVisibleLimit> castable{};
    std::vector<const MagicDbSkillRecord*> magicRows;
    std::vector<const MagicDbStuntRecord*> stuntRows;
    unsigned player{}, category{}, selectedRow{};

    Impl(ChapterHost& owner, std::shared_ptr<ControlPageView> page, UiReader reader,
         const SceneRecoveryActions& actions,RmlPropertyTargets& selector,PopupMenuView& menu,
         std::function<void(std::string_view)> message)
        : host(owner), view(std::move(page)), assets(std::move(reader)),
          database(ReadGameplayDatabasePackage(host.game_data)),
          magic(database.combat_tables.at("Magic")), stunts(database.combat_tables.at("Stunt")),
          learning(host.players),recovery(actions),targets(selector),popup(menu),warning(std::move(message)) {
        view->BindInput([this](const auto& event) { Pointer(event); });
        popup.BindInput([this](std::optional<unsigned> entry){
            popup.SetPresented(false);
            if(entry==0 && category==0 && selectedRow<stuntRows.size())
                SelectStuntTarget(stuntRows[selectedRow]->key);
        },[this](unsigned key){
            if(key==1)popup.SetPresented(false);
            else if(key==28)popup.Activate(0);
        });
    }

    bool CategoryEnabled(unsigned index) const {
        return host.game_entries.Get(index == 0 ? 19 : 20).value_or(0) != 0;
    }

    void Image(std::string_view control, std::string_view set, std::string_view image) {
        view->SetImage(control, ResolveTutorialImage(assets,set,image));
    }

    void Open() {
        if (!host.players.Prepared()) throw std::logic_error("Magic requires a prepared party");
        const auto& slots = host.players.Slots();
        const auto active = std::find_if(slots.begin(), slots.end(), [](const auto& slot) {
            return slot.inventory_enabled;
        });
        if (active == slots.end()) throw std::logic_error("Magic requires an active party member");
        player = static_cast<unsigned>(active-slots.begin());
        category = selectedRow = 0;
        Refresh();
        view->SetPresented(true);
    }

    void Refresh() {
        const auto& slots = host.players.Slots();
        const auto& slot = slots.at(player);
        const auto activeCount = std::count_if(slots.begin(),slots.end(),[](const auto& member) {
            return member.inventory_enabled;
        });
        const auto portrait = slot.combat_source.Role().words[5];
        if (portrait < roleImages.size()) Image("StaticRoleName","zi0",roleImages[portrait]);
        view->SetText("StaticRoleName", slot.role.Text("RA_NAME"));
        view->SetVisible("BtnLeft", activeCount > 1);
        view->SetVisible("BtnRight", activeCount > 1);
        for (unsigned index = 0; index < categoryButtons.size(); ++index) {
            view->SetEnabled(categoryButtons[index],CategoryEnabled(index));
            view->SetSelected(categoryButtons[index],category == index);
        }
        for (unsigned index = 0; index < elementControls.size(); ++index)
            Image(elementControls[index],"maimai0",std::string(elementImages[index]) +
                  (category == index+1 ? "_l" : "_s"));
        view->SetVariant("zuozi",category == 0 ? 2u : 0u);
        view->SetVisible("PanelMagic",category != 0);
        view->SetVisible("PanelStunt",category == 0);
        for (const auto label : pointLabels) view->SetVisible(label,category != 0);
        if (category == 0) ShowStunts(slot);
        else ShowMagic(slot);
        Details(selectedRow);
    }

    void ShowMagic(const PlayerSlot& slot) {
        const auto element = category-1;
        const auto points = learning.Points(player,element);
        view->SetText("zia",std::to_string(points.available));
        view->SetText("zib",std::to_string(points.remaining));
        view->SetText("zi1",std::to_string(points.invested));
        const auto& records = magic.Records();
        const auto selection = MagicWindowSkillCatalog::Select(records,element);
        const auto& invested = slot.combat_source.Collections().properties.at(element);
        magicRows.clear();
        for (unsigned row = 0; row < MagicWindowSkillCatalog::kVisibleLimit; ++row) {
            const bool visible = row < selection.VisibleCount();
            const auto button = Row("BtnMagicPoint",row);
            const auto name = Row("StaticMagicName",row);
            const auto icon = Row("Magicpic",row);
            view->SetVisible(button,visible);
            view->SetVisible(name,visible);
            view->SetVisible(icon,visible);
            if (!visible) continue;
            const auto& record = records[selection.matching_indices.at(row)];
            magicRows.push_back(&record);
            const auto value = std::find_if(invested.begin(),invested.end(),[&](const auto& pair) {
                return pair[0] == record.key;
            });
            const auto current = value == invested.end() ? 0 : std::bit_cast<std::int32_t>((*value)[1]);
            const auto learned = MagicWindowSkillCatalog::MeetsThreshold(current,record);
            castable[row]=learned && recovery.supports_magic && recovery.cast &&
                          recovery.supports_magic(std::bit_cast<std::int32_t>(record.key));
            const auto action = MagicWindowSkillCatalog::ChooseAction(record,current,points.invested,points.remaining,castable[row]);
            const auto image = MagicWindowSkillCatalog::ButtonImages(learned);
            const auto sprite = [&](std::string_view name) {return ResolveTutorialImage(assets,"duihuakuang0",name);};
            view->SetButtonImages(button,{sprite(image.normal),sprite(image.highlight),sprite(image.disabled),sprite(image.pushed)});
            view->SetText(button,PointLabel(database.game_strings,action));
            view->SetEnabled(button,action.enabled);
            view->SetText(name,magic.Name(record.name_address));
            Image(icon,"gy0",MagicWindowSkillCatalog::IconForKind(record.kind));
        }
    }

    void ShowStunts(const PlayerSlot& slot) {
        stuntRows.clear();
        for (const auto key : slot.combat_source.Collections().learned) {
            if (const auto* record = stunts.Find(key)) stuntRows.push_back(record);
            if (stuntRows.size() == 7) break;
        }
        for (unsigned row = 0; row < 7; ++row) {
            const auto button = Row("BtnStunt",row);
            const auto icon = Row("Stuntpic",row);
            const bool visible = row < stuntRows.size();
            view->SetVisible(button,visible);
            view->SetVisible(icon,visible);
            if (!visible) continue;
            const auto& record = *stuntRows[row];
            view->SetText(button,stunts.Name(record.name_address));
            Image(icon,"gy0",MagicWindowSkillCatalog::IconForKind(record.kind));
        }
    }

    unsigned RowCount() const {
        return static_cast<unsigned>(category == 0 ? stuntRows.size() : magicRows.size());
    }

    void Details(unsigned row) {
        const auto count = RowCount();
        selectedRow = count == 0 ? 0 : std::min(row,count-1);
        const auto rowLabel = category == 0 ? "BtnStunt" : "StaticMagicName";
        for (unsigned index = 0; index < count; ++index)
            view->SetSelected(Row(rowLabel,index),selectedRow == index);
        if (count == 0) {
            view->SetText("EditInfo","");
            view->SetText("EditProp","");
        } else if (category == 0) {
            const auto key = stuntRows[selectedRow]->key;
            view->SetText("EditInfo",stunts.Description(key));
            view->SetText("EditProp",stunts.Property(key));
        } else {
            const auto key = magicRows[selectedRow]->key;
            view->SetText("EditInfo",magic.Description(key));
            view->SetText("EditProp",magic.Property(key));
        }
    }

    void SelectStuntTarget(std::uint32_t key) {
        if(!recovery.stunt)return;
        const auto status=recovery.stunt(key,player,std::nullopt);
        if(status!=SceneStuntResult::ready){
            warning(database.game_strings.at(status==SceneStuntResult::insufficient_rage?0x6cu:0x3bu));
            return;
        }
        targets.Open([this,key,caster=player](unsigned selected){
            const auto result=recovery.stunt(key,caster,selected);
            const bool applied=result==SceneStuntResult::applied;
            if(host.sound_services)(void)host.sound_services->PlayUiSound(applied?"wd001":"wa05",1);
            if(!applied)warning(database.game_strings.at(result==SceneStuntResult::insufficient_rage?0x6cu:0x3bu));
            targets.Refresh();
        });
    }

    void Activate(unsigned row,const ControlPointerEvent* pointer=nullptr) {
        if(category==0){
            if(row>=stuntRows.size())return;
            Details(row);
            const bool enabled=recovery.stunt &&
                recovery.stunt(stuntRows[row]->key,player,std::nullopt)==SceneStuntResult::ready;
            popup.SetEntries({{database.game_strings.at(0x16u),enabled,enabled}});
            const auto button=popup.SourceRectangle("BtnModel");
            const auto bounds=view->Rectangle(Row("BtnStunt",row));
            popup.SetHeight(button[1]*2+button[3]);
            popup.SetPosition(pointer?pointer->x:bounds[0]+bounds[2]*.5f,
                              pointer?pointer->y:bounds[1]+bounds[3]*.5f);
            popup.SetPresented(true);
            return;
        }
        if (row >= magicRows.size() || !view->IsEnabled(Row("BtnMagicPoint",row))) return;
        if(castable[row]){
            Details(row);
            targets.Open([this,record=magicRows[row]](unsigned target){
                if(host.players.Slots().at(player).progress.mp<record->cast_cost){
                    if(host.sound_services)(void)host.sound_services->PlayUiSound("wa05",1);
                    warning(database.game_strings.at(0x6bu));
                    return;
                }
                if(!recovery.cast(std::bit_cast<std::int32_t>(record->key),player,target))return;
                if(host.sound_services)(void)host.sound_services->PlayUiSound("wd001",1);
                targets.Refresh();
            });
            return;
        }
        if (!learning.Learn(player,*magicRows[row])) return;
        if (host.sound_services) (void)host.sound_services->PlayUiSound("wa08",1);
        Refresh();
        Details(row);
    }

    void ChangePlayer(int direction) {
        const auto& slots = host.players.Slots();
        const int size = static_cast<int>(slots.size());
        int next = static_cast<int>(player);
        do { next = (next+direction+size)%size; }
        while (!slots.at(static_cast<unsigned>(next)).inventory_enabled);
        player = static_cast<unsigned>(next);
        selectedRow = 0;
        Refresh();
    }

    void ChangeCategory(unsigned index) {
        if (!CategoryEnabled(index)) return;
        category = index;
        selectedRow = 0;
        Refresh();
    }

    bool Key(unsigned key) {
        if (!view->Presented()) return false;
        if (key >= 2 && key <= 7) { ChangeCategory(key-2); return true; }

        switch (key) {
        case 28: Activate(selectedRow); return true;
        case 200: Details(selectedRow == 0 ? 0 : selectedRow-1); return true;
        case 208: Details(selectedRow+1); return true;
        case 203: ChangePlayer(-1); return true;
        case 205: ChangePlayer(1); return true;
        default: return false;
        }
    }

    void Pointer(const ControlPointerEvent& event) {
        if (event.kind == ControlPointerEvent::Kind::activate) {
            const auto categoryHit = std::find(categoryButtons.begin(),categoryButtons.end(),event.control);
            if (categoryHit != categoryButtons.end()) {
                ChangeCategory(static_cast<unsigned>(categoryHit-categoryButtons.begin()));
                return;
            }
            if (event.control == "BtnLeft") { ChangePlayer(-1); return; }
            if (event.control == "BtnRight") { ChangePlayer(1); return; }
        }
        for (unsigned row = 0; row < RowCount(); ++row) {
            if (event.kind == ControlPointerEvent::Kind::move &&
                event.control == Row(category == 0 ? "BtnStunt" : "StaticMagicName",row)) {
                Details(row);
                return;
            }
            if (event.kind == ControlPointerEvent::Kind::activate &&
                event.control == Row(category==0?"BtnStunt":"BtnMagicPoint",row)) {
                Activate(row,&event);
                return;
            }
        }
    }
};

RmlMagicPage::RmlMagicPage(ChapterHost& host, std::shared_ptr<ControlPageView> view, UiReader reader,
                           const SceneRecoveryActions& actions,RmlPropertyTargets& targets,PopupMenuView& popup,
                           std::function<void(std::string_view)> warning)
    : impl_(std::make_unique<Impl>(host,std::move(view),std::move(reader),actions,targets,popup,std::move(warning))) {}
RmlMagicPage::~RmlMagicPage() { impl_->popup.BindInput({},{});impl_->view->BindInput({}); }
void RmlMagicPage::Open() { impl_->Open(); }
void RmlMagicPage::Close() { impl_->popup.SetPresented(false);impl_->targets.Close();impl_->view->SetPresented(false); }
bool RmlMagicPage::Key(unsigned key) { return impl_->Key(key); }
bool RmlMagicPage::CycleCategory(int direction) {
    if(!impl_->view->Presented() || (direction!=-1 && direction!=1))return false;
    auto next=impl_->category;
    for(unsigned i=0;i<6;++i){next=unsigned((int(next)+direction+6)%6);if(impl_->CategoryEnabled(next)){impl_->ChangeCategory(next);break;}}
    return true;
}
RmlMagicObservation RmlMagicPage::Observe() const {
    if (!impl_->view->Presented()) return {};
    const bool first = impl_->category != 0 && !impl_->magicRows.empty() &&
        impl_->view->IsVisible("BtnMagicPoint0",true);
    const auto snapshot=impl_->view->Snapshot();
    return {true,impl_->view->IsSelected("BtnMagicWater"),first,first ? impl_->magicRows.front()->key : 0u,
            snapshot.controls.at("StaticRoleName").text.value_or("")};
}
}
