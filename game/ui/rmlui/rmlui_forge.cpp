#include "rmlui_forge.h"
#include "ui/rmlui/views/control_page_view.h"
#include "ui/rmlui/views/prompt_view.h"
#include "core/session/game_session.h"
#include "core/characters/player_equipment.h"
#include "core/inventory/equipment_inventory.h"
#include "core/inventory/inventory.h"
#include "equipment_display_text.h"
#include "equipment_level.h"
#include "recipe_product_cells.h"
#include "media/audio/sound.h"
#include <algorithm>
#include <bit>
#include <optional>
#include <stdexcept>
#include <utility>

namespace pal4::sdl_game {
namespace {
using portable::ForgeStatus;
std::string StatusText(ForgeStatus status) {
    switch(status) {
    case ForgeStatus::ready: return {};
    case ForgeStatus::unknown_recipe: return "图谱不存在。";
    case ForgeStatus::wrong_type: return "此图谱不能用于铸造。";
    case ForgeStatus::not_learned: return "尚未习得此图谱。";
    case ForgeStatus::insufficient_money: return "金钱不足。";
    case ForgeStatus::missing_material: return "材料不足。";
    case ForgeStatus::product_limit: return "物品数量已达上限。";
    case ForgeStatus::missing_product: return "找不到铸造物品。";
    case ForgeStatus::material_selection_required: return "请在左侧选择装备材料。";
    case ForgeStatus::invalid_material: return "所选装备不能作为材料。";
    case ForgeStatus::material_owner_unavailable: return "穿戴该装备的队员不在队中。";
    }
    return "无法铸造。";
}
std::string StrengthStatusText(portable::StrengthenStatus status) {
    using S=portable::StrengthenStatus;
    switch(status) {
    case S::ready: return {};
    case S::success: return "锻冶成功。";
    case S::failed: return "锻冶失败。";
    case S::unknown_recipe: return "图谱不存在。";
    case S::not_learned: return "尚未习得此图谱。";
    case S::insufficient_money: return "金钱不足。";
    case S::missing_material: return "材料不足。";
    case S::invalid_material: return "材料无效。";
    case S::invalid_target: return "装备无效。";
    case S::equipped_target: return "请选择未穿戴的装备。";
    case S::no_potential: return "装备潜力不足。";
    case S::wrong_category: return "此装备不能使用该图谱。";
    }
    return "无法锻冶。";
}
std::string EnchantStatusText(portable::EnchantStatus status) {
    using S=portable::EnchantStatus;
    switch(status) {
    case S::ready: return {};
    case S::success: return "注灵完成。";
    case S::unknown_recipe: return "图谱不存在。";
    case S::not_learned: return "尚未习得此图谱。";
    case S::insufficient_money: return "金钱不足。";
    case S::missing_material: return "材料不足。";
    case S::invalid_material: return "材料无效。";
    case S::invalid_target: return "装备无效。";
    case S::equipped_target: return "请选择未穿戴的装备。";
    case S::wrong_category: return "此装备不能使用该图谱。";
    case S::insufficient_magic: return "装备灵蕴不足。";
    case S::same_skill: return "装备已有该技能。";
    }
    return "无法注灵。";
}
}

struct RmlForgePresentation::Impl {
    enum class Mode { foundry, strengthening, enchantment };
    enum class Modal { none, confirm_replace, confirm, result };
    portable::PortableForge& forge;
    portable::PortableStrengthening& strengthening;
    portable::PortableEnchantment& enchantment;
    Mode mode{Mode::foundry};
    std::vector<portable::StrengthenRecipe> strengthenRecipes;
    std::vector<portable::EnchantRecipe> enchantRecipes;
    ForgePresentationCallbacks callbacks;
    std::shared_ptr<portable::ControlPageView> page,shopFrame;
    std::shared_ptr<portable::PromptView> confirmation,result;
    portable::ForgeOrigin origin{portable::ForgeOrigin::system};
    std::vector<const portable::ForgeRecipe*> recipes;
    std::vector<ForgeMaterialChoice> materials;
    std::optional<std::size_t> selectedRecipe,selectedMaterial;
    std::optional<std::uint32_t> enchantOldSkill;
    std::optional<bool> lastEnabled;
    Modal modal{Modal::none};
    bool active{},dirty{},closePending{},recipesDirty{},materialsDirty{},materialFocus{};
    std::string message;
    std::uint64_t order{};

    Impl(Rml::Context& context,std::string root,portable::UiReader reader,
         portable::PortableForge& owner,portable::PortableStrengthening& strength,
         portable::PortableEnchantment& enchant,ForgePresentationCallbacks ports)
        :forge(owner),strengthening(strength),enchantment(enchant),callbacks(std::move(ports)),
         page(rmlui::CreateControlPageView(context,root,reader,"SmithWindow")),
         shopFrame(rmlui::CreateControlPageView(context,root,reader,"frameToolbar")),
         confirmation(rmlui::CreatePromptView(context,root,reader,portable::PromptKind::common,[this]{return ++order;})),
         result(rmlui::CreatePromptView(context,std::move(root),std::move(reader),portable::PromptKind::common,[this]{return ++order;})) {
        if(!callbacks.products || !callbacks.material_choices || !callbacks.material_name || !callbacks.material_count || !callbacks.foundry_enabled || !callbacks.closed || !callbacks.strengthen_choices || !callbacks.strengthen_sound || !callbacks.enchant_choices)
            throw std::invalid_argument("Forge presentation requires inventory and close callbacks");
        // The shared centered layout moves BtOk along with BtYes/BtNo, so it
        // requires CommonDialog, even when OK is hidden for confirmation.
        confirmation->SetVisible(portable::PromptControl::ok,false);
        result->SetVisible(portable::PromptControl::yes,false);
        result->SetVisible(portable::PromptControl::no,false);
        result->SetVisible(portable::PromptControl::ok,true);
        // The system menu already owns its toolbar. A shop has no such parent.
        shopFrame->BindInput([this](const portable::ControlPointerEvent& event){
            if(active && modal==Modal::none && event.kind==portable::ControlPointerEvent::Kind::activate
                && event.control=="btnClose")closePending=true;
        });
        page->BindInput([this](const portable::ControlPointerEvent& event){
            if(!active || modal!=Modal::none || !callbacks.foundry_enabled(origin) || event.kind!=portable::ControlPointerEvent::Kind::activate)return;
            if(event.control=="ButtonFound") SetMode(Mode::foundry);
            else if(event.control=="ButtonSmithery") SetMode(Mode::strengthening);
            else if(event.control=="ButtonAddMagic") SetMode(Mode::enchantment);
            else if(event.control=="ListPrescription" && event.row>=0) SelectRecipe(static_cast<std::size_t>(event.row));
            else if(event.control=="ListEquipment" && event.row>=0) SelectMaterial(static_cast<std::size_t>(event.row));
            else if(event.control=="anniu1") Request();
        });
        confirmation->BindInput([this](bool key,std::uint32_t value){
            if(key && value==28u) Confirm(true);
            else if(key && value==1u) Confirm(false);
            else if(!key && value==static_cast<std::uint32_t>(portable::PromptControl::yes)) Confirm(true);
            else if(!key && value==static_cast<std::uint32_t>(portable::PromptControl::no)) Confirm(false);
        });
        result->BindInput([this](bool key,std::uint32_t value){
            if((key && (value==28u || value==1u)) || (!key && value==static_cast<std::uint32_t>(portable::PromptControl::ok))) {
                modal=Modal::none;dirty=true;
            }
        });
    }
    const portable::ForgeRecipe* Recipe()const {
        return selectedRecipe && *selectedRecipe<recipes.size()?recipes[*selectedRecipe]:nullptr;
    }
    const portable::StrengthenRecipe* StrengthRecipe()const {
        return selectedRecipe && *selectedRecipe<strengthenRecipes.size()?&strengthenRecipes[*selectedRecipe]:nullptr;
    }
    const portable::EnchantRecipe* EnchantRecipe()const {
        return selectedRecipe && *selectedRecipe<enchantRecipes.size()?&enchantRecipes[*selectedRecipe]:nullptr;
    }
    void ApplyModeVisuals() {
        page->SetSelected("ButtonFound",mode==Mode::foundry);
        page->SetSelected("ButtonSmithery",mode==Mode::strengthening);
        page->SetSelected("ButtonAddMagic",mode==Mode::enchantment);
        const auto variant=mode==Mode::foundry?0u:mode==Mode::strengthening?1u:2u;
        page->SetVariant("StaticPrescriptionCaption",variant);
        page->SetVariant("ListPrescription",variant);
        page->SetListRows("ListPrescription",{});
        if(mode==Mode::foundry){
            const std::array<portable::ControlListColumn,3> columns{{{"",.49f,{}},{"",.23f,{}},{"",.17f,{}}}};
            page->SetListColumns("ListPrescription",columns,true);
        }else{
            const std::array<portable::ControlListColumn,2> columns{{{"",.58f,{}},{"",.31f,{}}}};
            page->SetListColumns("ListPrescription",columns,true);
        }
        page->SetVariant("zuozi",variant);
    }
    void SetMode(Mode next) {
        if(mode==next)return;
        mode=next;selectedRecipe.reset();selectedMaterial.reset();materialFocus=false;
        ApplyModeVisuals();
        RefreshRecipes();
    }
    std::optional<std::uint32_t> Sequence()const {
        return selectedMaterial && *selectedMaterial<materials.size()?std::optional<std::uint32_t>{materials[*selectedMaterial].sequence}:std::nullopt;
    }
    void RefreshRecipes() {
        recipesDirty=true;
        if(mode==Mode::enchantment) {
            const auto old=EnchantRecipe()?std::optional<std::uint32_t>{EnchantRecipe()->id}:std::nullopt;
            enchantRecipes=enchantment.LearnedRecipes();selectedRecipe.reset();
            if(old)for(std::size_t i=0;i<enchantRecipes.size();++i)if(enchantRecipes[i].id==*old){selectedRecipe=i;break;}
            if(!selectedRecipe && !enchantRecipes.empty())selectedRecipe=0;
            RefreshMaterials();return;
        }
        if(mode==Mode::strengthening) {
            const auto old=StrengthRecipe()?std::optional<std::uint32_t>{StrengthRecipe()->id}:std::nullopt;
            strengthenRecipes=strengthening.LearnedRecipes();selectedRecipe.reset();
            if(old)for(std::size_t i=0;i<strengthenRecipes.size();++i)if(strengthenRecipes[i].id==*old){selectedRecipe=i;break;}
            if(!selectedRecipe && !strengthenRecipes.empty())selectedRecipe=0;
            RefreshMaterials();return;
        }
        const auto old=Recipe()?std::optional<std::uint32_t>{Recipe()->id}:std::nullopt;
        recipes.clear();
        for(const auto& recipe:forge.Recipes())
            if(forge.Evaluate(recipe.id,origin).status!=ForgeStatus::not_learned)recipes.push_back(&recipe);
        selectedRecipe.reset();
        if(old)for(std::size_t i=0;i<recipes.size();++i)if(recipes[i]->id==*old){selectedRecipe=i;break;}
        if(!selectedRecipe && !recipes.empty())selectedRecipe=0;
        RefreshMaterials();
    }
    void RefreshMaterials() {
        materialsDirty=true;
        materials.clear();selectedMaterial.reset();
        if(mode==Mode::enchantment) {
            if(const auto* recipe=EnchantRecipe())materials=callbacks.enchant_choices(*recipe);
        } else if(mode==Mode::strengthening) {
            if(const auto* recipe=StrengthRecipe())materials=callbacks.strengthen_choices(*recipe);
        } else if(const auto* recipe=Recipe())materials=callbacks.material_choices(*recipe);
        dirty=true;
    }
    void SelectRecipe(std::size_t index) {
        if(index>=(mode==Mode::enchantment?enchantRecipes.size():mode==Mode::strengthening?strengthenRecipes.size():recipes.size()))return;
        if(!selectedRecipe || *selectedRecipe!=index){selectedRecipe=index;RefreshMaterials();}
        materialFocus=false;dirty=true;
    }
    void SelectMaterial(std::size_t index) {
        if(index>=materials.size())return;
        selectedMaterial=index;materialFocus=true;dirty=true;
    }
    void Request() {
        if(mode==Mode::enchantment) {
            const auto* recipe=EnchantRecipe();if(!recipe || !callbacks.foundry_enabled(origin))return;
            const auto sequence=Sequence();
            if(!sequence){message="请选择未穿戴的装备。";modal=Modal::result;dirty=true;return;}
            const auto evaluation=enchantment.Evaluate(recipe->id,*sequence,origin);
            if(evaluation.status!=portable::EnchantStatus::ready){message=EnchantStatusText(evaluation.status);modal=Modal::result;dirty=true;return;}
            enchantOldSkill=evaluation.current_skill;
            if(evaluation.replacing){
                message="该装备已有技能（编号 "+std::to_string(evaluation.current_skill)+"），是否替换？";
                modal=Modal::confirm_replace;
            } else {
                message="确定为「"+materials[*selectedMaterial].name+"」注灵「"+recipe->name+"」吗？";
                if(evaluation.fee)message+="\n费用："+std::to_string(evaluation.fee);
                modal=Modal::confirm;
            }
            dirty=true;return;
        }
        if(mode==Mode::strengthening) {
            const auto* recipe=StrengthRecipe();if(!recipe || !callbacks.foundry_enabled(origin))return;
            if(!Sequence()){message="请选择未穿戴的装备。";modal=Modal::result;dirty=true;return;}
            const auto evaluation=strengthening.Evaluate(recipe->id,*Sequence(),origin);
            if(evaluation.status!=portable::StrengthenStatus::ready){message=StrengthStatusText(evaluation.status);modal=Modal::result;dirty=true;return;}
            message="确定锻冶「"+materials[*selectedMaterial].name+"」吗？\n成功率："+std::to_string(evaluation.chance)+"%";
            if(evaluation.fee)message+="\n费用："+std::to_string(evaluation.fee);
            modal=Modal::confirm;dirty=true;return;
        }
        const auto* recipe=Recipe();if(!recipe || !callbacks.foundry_enabled(origin))return;
        const auto evaluation=forge.Evaluate(recipe->id,origin,Sequence());
        if(evaluation.status!=ForgeStatus::ready){message=StatusText(evaluation.status);modal=Modal::result;dirty=true;return;}
        message="确定铸造「"+recipe->name+"」吗？";
        if(Sequence() && materials[*selectedMaterial].equipped)
            message+="\n将替换身上的「"+materials[*selectedMaterial].name+"」。";
        if(evaluation.fee)message+="\n费用："+std::to_string(evaluation.fee);
        modal=Modal::confirm;dirty=true;
    }
    void Confirm(bool yes) {
        if(modal==Modal::confirm_replace) {
            if(!yes || !callbacks.foundry_enabled(origin)){modal=Modal::none;dirty=true;return;}
            const auto* recipe=EnchantRecipe();const auto sequence=Sequence();
            if(!recipe || !sequence){modal=Modal::none;dirty=true;return;}
            const auto evaluation=enchantment.Evaluate(recipe->id,*sequence,origin);
            if(evaluation.status!=portable::EnchantStatus::ready){message=EnchantStatusText(evaluation.status);modal=Modal::result;dirty=true;return;}
            if(!enchantOldSkill || evaluation.current_skill!=*enchantOldSkill){message="装备技能已改变，请重新选择。";modal=Modal::result;dirty=true;return;}
            message="确定为「"+materials[*selectedMaterial].name+"」注灵「"+recipe->name+"」吗？";
            if(evaluation.fee)message+="\n费用："+std::to_string(evaluation.fee);
            modal=Modal::confirm;dirty=true;return;
        }
        if(modal!=Modal::confirm)return;
        if(!yes || !callbacks.foundry_enabled(origin)){modal=Modal::none;dirty=true;return;}
        if(mode==Mode::enchantment) {
            const auto* recipe=EnchantRecipe();const auto sequence=Sequence();
            if(!recipe || !sequence){modal=Modal::none;dirty=true;return;}
            const auto evaluation=enchantment.Evaluate(recipe->id,*sequence,origin);
            if(evaluation.status!=portable::EnchantStatus::ready){message=EnchantStatusText(evaluation.status);modal=Modal::result;dirty=true;return;}
            if(!enchantOldSkill || evaluation.current_skill!=*enchantOldSkill){message="装备技能已改变，请重新选择。";modal=Modal::result;dirty=true;return;}
            const auto outcome=enchantment.Apply(recipe->id,*sequence,origin);
            if(outcome.status==portable::EnchantStatus::success){message="注灵完成。";callbacks.strengthen_sound(true);}
            else message=EnchantStatusText(outcome.status);
            modal=Modal::result;RefreshRecipes();dirty=true;return;
        }
        if(mode==Mode::strengthening) {
            const auto* recipe=StrengthRecipe();const auto sequence=Sequence();
            if(!recipe || !sequence){modal=Modal::none;dirty=true;return;}
            const auto outcome=strengthening.Apply(recipe->id,*sequence,origin);
            if(outcome.status==portable::StrengthenStatus::success || outcome.status==portable::StrengthenStatus::failed) {
                const bool success=outcome.status==portable::StrengthenStatus::success;
                message=success?"锻冶成功。":"锻冶失败。";callbacks.strengthen_sound(success);
            } else message=StrengthStatusText(outcome.status);
            modal=Modal::result;RefreshRecipes();dirty=true;return;
        }
        const auto* recipe=Recipe();
        if(!recipe){modal=Modal::none;dirty=true;return;}
        const auto outcome=forge.Craft(recipe->id,origin,Sequence());
        if(outcome.status==ForgeStatus::ready)callbacks.strengthen_sound(true);
        message=outcome.status==ForgeStatus::ready?"铸造完成。":StatusText(outcome.status);
        modal=Modal::result;RefreshRecipes();dirty=true;
    }
    void Hide() {
        closePending=false;active=false;modal=Modal::none;
        page->PointerCancel();page->SetPresented(false);
        if(shopFrame->Presented()){shopFrame->PointerCancel();shopFrame->SetPresented(false);}
        confirmation->SetPresented(false);result->SetPresented(false);
    }
    void Sync() {
        if(closePending){Hide();callbacks.closed(origin);return;}
        if(!active)return;
        const bool enabled=callbacks.foundry_enabled(origin);
        if(!lastEnabled || *lastEnabled!=enabled){lastEnabled=enabled;dirty=true;}
        if(!dirty)return;
        dirty=false;
        // Replacing rows cancels pointer capture and resets the viewport.
        // A selection or dialog change alone does not invalidate the data.
        if(recipesDirty){
            recipesDirty=false;
            std::vector<portable::ControlListRow> rows;
            const auto requirementRow=[&](const auto& recipe,auto requirement){
                portable::ControlListRow row;row.key=recipe.id;row.text=recipe.name;
                row.cells={{recipe.id,recipe.name},{recipe.id,std::to_string(requirement)}};
                rows.push_back(std::move(row));
            };
            if(mode==Mode::enchantment) {
                for(const auto& recipe:enchantRecipes)requirementRow(recipe,recipe.required_magic);
            } else if(mode==Mode::strengthening) {
                for(const auto& recipe:strengthenRecipes)requirementRow(recipe,recipe.required_potential);
            } else for(const auto* recipe:recipes){
                portable::ControlListRow row;row.key=recipe->id;row.text=recipe->name;
                row.cells.push_back({recipe->id,recipe->name});
                rmlui::AppendRecipeProductCells(row,*callbacks.products,recipe->product);
                rows.push_back(std::move(row));
            }
            page->SetListRows("ListPrescription",rows);
        }
        if(materialsDirty){
            materialsDirty=false;
            std::vector<portable::ControlListRow> rows;
            for(const auto& material:materials){
                portable::ControlListRow row;row.key=material.sequence;
                row.text=material.name+(material.equipped?"（已装备）":"");
                row.cells.push_back({material.sequence,row.text});
                row.cells.push_back({material.sequence,material.level});
                rows.push_back(std::move(row));
            }
            page->SetListRows("ListEquipment",rows);
        }
        const auto select=[this](const char* list, std::optional<std::size_t> index){
            page->SetListSelected(list,index?static_cast<int>(*index):-1);
            if(index)page->ScrollListRow(list,static_cast<unsigned>(*index),false);
        };
        select("ListPrescription",selectedRecipe);
        select("ListEquipment",selectedMaterial);
        std::string description,details,equipmentDetails;
        if(mode==Mode::enchantment) {
            if(const auto* recipe=EnchantRecipe()){
                description=recipe->description;
                for(const auto& m:recipe->materials){if(!details.empty())details+='\n';details+=callbacks.material_name(m.id)+" ×"+std::to_string(m.quantity)+"（持有 "+std::to_string(callbacks.material_count(m.id))+"）";}
                details+="\n需要灵蕴："+std::to_string(recipe->required_magic);
            }
        } else if(mode==Mode::strengthening) {
            if(const auto* recipe=StrengthRecipe()){
                description=recipe->description;
                for(const auto& m:recipe->materials){if(!details.empty())details+='\n';details+=callbacks.material_name(m.id)+" ×"+std::to_string(m.quantity)+"（持有 "+std::to_string(callbacks.material_count(m.id))+"）";}
                details+="\n需要潜力："+std::to_string(recipe->required_potential);
            }
        } else if(const auto* recipe=Recipe()){
            description=recipe->description;
            for(const auto& m:recipe->materials){if(!details.empty())details+='\n';details+=callbacks.material_name(m.id)+" ×"+std::to_string(m.quantity);
                if(m.equipment)details+="（可用 "+std::to_string(materials.size())+"）";
                else details+="（持有 "+std::to_string(callbacks.material_count(m.id))+"）";}
        }
        page->SetEnabled("ListPrescription",enabled);
        page->SetEnabled("ListEquipment",enabled);
        page->SetVisible("ImgDisusedMask",!enabled);
        page->SetText("EditPrescriptionInfo",description);
        page->SetText("EditPrescriptionAttr",details);
        page->SetText("EditEquipmentInfo",selectedMaterial && *selectedMaterial<materials.size()?materials[*selectedMaterial].name:std::string{});
        if(mode==Mode::foundry)if(const auto* recipe=Recipe()){
            const auto evaluation=forge.Evaluate(recipe->id,origin,Sequence());
            equipmentDetails=StatusText(evaluation.status);
            if(evaluation.fee){
                if(!equipmentDetails.empty())equipmentDetails+='\n';
                equipmentDetails+="费用："+std::to_string(evaluation.fee);
            }
        }
        if(((mode==Mode::strengthening && StrengthRecipe()) || (mode==Mode::enchantment && EnchantRecipe())) && !Sequence())
            equipmentDetails="请选择未穿戴的装备。";
        if(mode==Mode::strengthening)if(const auto* recipe=StrengthRecipe())if(const auto sequence=Sequence()){
            const auto evaluation=strengthening.Evaluate(recipe->id,*sequence,origin);
            equipmentDetails="当前潜力："+std::to_string(evaluation.current_potential);
            if(evaluation.status==portable::StrengthenStatus::ready)
                equipmentDetails+="\n预计剩余潜力："+std::to_string(evaluation.result_potential)
                    +"\n成功率："+std::to_string(evaluation.chance)+"%";
            else equipmentDetails+="\n"+StrengthStatusText(evaluation.status);
            if(evaluation.fee)equipmentDetails+="\n费用："+std::to_string(evaluation.fee);
        }
        if(mode==Mode::enchantment)if(const auto* recipe=EnchantRecipe())if(const auto sequence=Sequence()){
            const auto evaluation=enchantment.Evaluate(recipe->id,*sequence,origin);
            equipmentDetails="当前灵蕴："+std::to_string(evaluation.current_magic);
            if(evaluation.fee)equipmentDetails+="\n费用："+std::to_string(evaluation.fee);
            if(evaluation.status!=portable::EnchantStatus::ready)equipmentDetails+="\n"+EnchantStatusText(evaluation.status);
            if(evaluation.current_skill)equipmentDetails+="\n已有技能编号："+std::to_string(evaluation.current_skill);
        }
        page->SetText("EditEquipmentAttr",equipmentDetails);
        const bool hasRecipe=mode==Mode::enchantment?EnchantRecipe()!=nullptr:mode==Mode::strengthening?StrengthRecipe()!=nullptr:Recipe()!=nullptr;
        page->SetVisible("anniu1",hasRecipe);page->SetEnabled("anniu1",enabled && hasRecipe);page->SetText("anniu1",mode==Mode::enchantment?"注灵":mode==Mode::strengthening?"锻冶":"铸造");
        if(modal==Modal::confirm || modal==Modal::confirm_replace){confirmation->SetText(message);portable::LayoutGamePrompt(*confirmation);confirmation->SetPresented(true);}else confirmation->SetPresented(false);
        if(modal==Modal::result){result->SetText(message);portable::LayoutGamePrompt(*result);result->SetPresented(true);}else result->SetPresented(false);
    }
    template<typename Dispatch> void Pointer(Dispatch dispatch){
        if(!active)return;
        if(auto* prompt=Prompt()){dispatch(*prompt);return;}
        if(shopFrame->Presented())dispatch(*shopFrame);
        dispatch(*page);
    }
    portable::PromptView* Prompt()const {return modal==Modal::confirm || modal==Modal::confirm_replace?confirmation.get():modal==Modal::result?result.get():nullptr;}
};

RmlForgePresentation::RmlForgePresentation(Rml::Context& c,std::string root,portable::UiReader reader,portable::PortableForge& forge,portable::PortableStrengthening& strengthening,portable::PortableEnchantment& enchantment,ForgePresentationCallbacks callbacks)
    :impl_(std::make_unique<Impl>(c,std::move(root),std::move(reader),forge,strengthening,enchantment,std::move(callbacks))){}
RmlForgePresentation::~RmlForgePresentation()=default;
void RmlForgePresentation::Open(portable::ForgeOrigin origin) {
    auto& p=*impl_;
    if(p.active)throw std::logic_error("Forge already active");
    p.origin=origin;
    p.mode=Impl::Mode::foundry;
    p.active=true;
    p.closePending=false;
    p.lastEnabled.reset();
    p.modal=Impl::Modal::none;
    p.materialFocus=false;
    if(origin==portable::ForgeOrigin::shop)p.shopFrame->SetPresented(true);
    p.page->SetPresented(true);
    p.page->SetVisible("ImgDisusedMask",false);
    p.page->SetEnabled("ButtonSmithery",true);
    p.page->SetEnabled("ButtonAddMagic",true);
    // SmithWindow paints its own headings. Reserve their band for drawing
    // and hit testing instead of placing the first item over the labels.
    const std::array<portable::ControlListColumn,2> columns{{{"",.50f,{}},{"",.39f,{}}}};
    p.page->SetListColumns("ListEquipment",columns,true);
    p.ApplyModeVisuals();
    p.RefreshRecipes();
}
void RmlForgePresentation::Close(){impl_->Hide();}
bool RmlForgePresentation::IsActive()const noexcept{return impl_->active;}
bool RmlForgePresentation::ModalActive()const noexcept{return impl_->active && impl_->modal!=Impl::Modal::none;}
bool RmlForgePresentation::Hit(float x,float y)const{if(!impl_->active)return false;if(impl_->Prompt())return true;const auto r=impl_->page->PhysicalRectangle("Root");return x>=r[0] && y>=r[1] && x<r[0]+r[2] && y<r[1]+r[3];}
void RmlForgePresentation::Update(float elapsed){
    auto& p=*impl_;p.Sync();
    if(!p.active)return;
    if(p.shopFrame->Presented())p.shopFrame->Update(elapsed);
    p.page->Update(elapsed);
}
void RmlForgePresentation::Draw(float elapsed){auto& p=*impl_;if(!p.active)return;if(auto* modal=p.Prompt())modal->Draw(elapsed);else p.page->Draw(elapsed);}
bool RmlForgePresentation::Key(std::uint32_t key){auto& p=*impl_;if(!p.active)return false;if(auto* modal=p.Prompt()){modal->Key(key);return true;}
    if(key==1u){p.closePending=true;return true;}if(key==28u){p.Request();return true;}
    if(key==2u || key==3u || key==4u || key==15u){
        const auto next=key==2u?Impl::Mode::foundry:key==3u?Impl::Mode::strengthening:key==4u?Impl::Mode::enchantment:
            p.mode==Impl::Mode::foundry?Impl::Mode::strengthening:p.mode==Impl::Mode::strengthening?Impl::Mode::enchantment:Impl::Mode::foundry;
        p.SetMode(next);return true;
    }
    if(!p.callbacks.foundry_enabled(p.origin))return false;
    if(key==203u || key==205u){p.materialFocus=key==203u;return true;}
    if(key==200u || key==208u){
        p.page->SetListHover(p.materialFocus?"ListEquipment":"ListPrescription",-1,false);
        const bool forward=key==208u;if(p.materialFocus){if(p.materials.empty())return true;if(!p.selectedMaterial){p.SelectMaterial(0);return true;}const auto i=*p.selectedMaterial;p.SelectMaterial(forward?std::min(i+1,p.materials.size()-1):(i?i-1:0));}else{const auto count=p.mode==Impl::Mode::enchantment?p.enchantRecipes.size():p.mode==Impl::Mode::strengthening?p.strengthenRecipes.size():p.recipes.size();if(!count)return true;const auto i=p.selectedRecipe.value_or(0);p.SelectRecipe(forward?std::min(i+1,count-1):(i?i-1:0));}return true;}return false;}
void RmlForgePresentation::PointerMove(float x,float y){impl_->Pointer([=](auto& view){view.PointerMove(x,y);});}
void RmlForgePresentation::PointerDown(){impl_->Pointer([](auto& view){view.PointerDown();});}
void RmlForgePresentation::PointerUp(){impl_->Pointer([](auto& view){view.PointerUp();});}
void RmlForgePresentation::PointerCancel(){impl_->Pointer([](auto& view){view.PointerCancel();});}
void RmlForgePresentation::Scroll(float steps){if(impl_->active && !impl_->Prompt())impl_->page->Scroll(-steps*30.f);}
namespace {
std::string EquipmentDisplayName(const portable::EquipmentDefinition& definition) {
    const auto it=std::find_if(definition.fields.begin(),definition.fields.end(),[](const auto& field){return field.name=="EA_NAME";});
    if(it==definition.fields.end())return "#"+std::to_string(definition.id);
    const auto* text=std::get_if<std::string>(&it->value);
    if(!text || text->empty())return "#"+std::to_string(definition.id);
    return rmlui::EquipmentDisplayText(*text);
}
}
std::unique_ptr<RmlForgePresentation> CreateRmlChapterForgePresentation(
    portable::ChapterHost& host,Rml::Context& context,std::string assets,portable::UiReader reader,
    std::function<void(portable::ForgeOrigin)> closed) {
    if(!host.player_equipment || !closed)
        throw std::invalid_argument("Forge requires live chapter equipment and close callback");
    auto& forge=portable::EnsureChapterForge(host);
    auto& strengthening=portable::EnsureChapterStrengthening(host);
    auto& enchantment=portable::EnsureChapterEnchantment(host);
    ForgePresentationCallbacks callbacks;
    callbacks.products=&host.equipment_catalog;
    callbacks.material_choices=[&host](const portable::ForgeRecipe& recipe){
        std::vector<ForgeMaterialChoice> choices;
        for(const auto& material:recipe.materials){
            if(!material.equipment)continue;
            for(const auto& instance:host.player_equipment->Instances())
                if(instance.definition==material.id && host.player_equipment->CanUseForgeMaterial(instance.sequence))
                    choices.push_back({instance.sequence,EquipmentDisplayName(instance.snapshot),
                                       host.player_equipment->IsEquipped(instance.sequence),
                                       rmlui::EquipmentLevel(instance.snapshot)});
        }
        return choices;
    };
    callbacks.material_name=[&host](std::uint32_t id){
        if(const auto it=host.property_catalog.find(id);it!=host.property_catalog.end())return it->second.name;
        const auto& definitions=host.player_equipment->Stock().Catalog().definitions;
        if(const auto it=definitions.find(id);it!=definitions.end())return EquipmentDisplayName(it->second);
        return std::string("#")+std::to_string(id);
    };
    callbacks.material_count=[&host](std::uint32_t id){return host.inventory->Count(id);};
    callbacks.strengthen_choices=[&host](const portable::StrengthenRecipe& recipe){
        std::vector<ForgeMaterialChoice> choices;
        for(const auto& instance:host.player_equipment->Stock().Instances()) {
            const auto category=instance.snapshot.type;
            if(category>=recipe.eligible_categories.size() || recipe.eligible_categories[category]<=0 || host.player_equipment->IsEquipped(instance.sequence))continue;
            choices.push_back({instance.sequence,EquipmentDisplayName(instance.snapshot),false,rmlui::EquipmentLevel(instance.snapshot)});
        }
        return choices;
    };
    callbacks.enchant_choices=[&host](const portable::EnchantRecipe& recipe){
        std::vector<ForgeMaterialChoice> choices;
        for(const auto& instance:host.player_equipment->Stock().Instances()) {
            const auto category=instance.snapshot.type;
            if(category>=recipe.eligible_categories.size() || recipe.eligible_categories[category]<=0 || host.player_equipment->IsEquipped(instance.sequence))continue;
            choices.push_back({instance.sequence,EquipmentDisplayName(instance.snapshot),false,rmlui::EquipmentLevel(instance.snapshot)});
        }
        return choices;
    };
    callbacks.strengthen_sound=[&host](bool success){
        if(!host.sound_services)throw std::logic_error("strengthening sound service is unavailable");
        (void)host.sound_services->PlayUiSound(success?"wa09":"wa09a",1u);
    };
    callbacks.foundry_enabled=[&host](portable::ForgeOrigin origin){
        if(origin==portable::ForgeOrigin::system)return true;
        return std::bit_cast<std::int32_t>(host.game_entries.Get(16).value_or(0u))>0;
    };
    callbacks.closed=std::move(closed);
    return std::make_unique<RmlForgePresentation>(context,std::move(assets),std::move(reader),forge,strengthening,enchantment,std::move(callbacks));
}
}
