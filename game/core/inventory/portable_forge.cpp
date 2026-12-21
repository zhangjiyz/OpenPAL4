#include "core/inventory/portable_forge.h"
#include "core/characters/player_equipment.h"
#include "core/inventory/equipment_inventory.h"
#include "core/inventory/inventory.h"
#include "core/resources/original_database.h"
#include <algorithm>
#include <array>
#include <bit>
#include <map>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace pal4::portable {
namespace {
std::size_t Column(const OriginalTable& table,std::string_view name,std::uint32_t type) {
    const auto it=std::find_if(table.fields.begin(),table.fields.end(),
        [&](const auto& field){return field.name==name && field.type==type;});
    if(it==table.fields.end())throw std::invalid_argument("missing original Prescription field: "+std::string(name));
    return static_cast<std::size_t>(it-table.fields.begin());
}
std::uint32_t Number(const std::vector<RoleValue>& row,std::size_t index) {
    if(index>=row.size() || !std::holds_alternative<std::uint32_t>(row[index]))
        throw std::invalid_argument("invalid numeric Prescription field");
    return std::get<std::uint32_t>(row[index]);
}
std::string Text(const std::vector<RoleValue>& row,std::size_t index) {
    if(index>=row.size() || !std::holds_alternative<std::string>(row[index]))
        throw std::invalid_argument("invalid text Prescription field");
    return std::get<std::string>(row[index]);
}
}
PortableForge::PortableForge(const OriginalTable& table,Inventory& inventory,PlayerEquipment& equipment)
    :inventory_(inventory),equipment_(equipment) {
    const auto id=Column(table,"ID",1),type=Column(table,"TYPE",1);
    const auto name=Column(table,"PRA_NAME",2),description=Column(table,"PRA_DESCRIPTION",2);
    const auto product=Column(table,"PRA_PRODUCT_ID",1);
    std::array<std::size_t,4> material{},quantity{};
    for(unsigned i=0;i<4;++i){const auto prefix="P_MAT_"+std::to_string(i+1);
        material[i]=Column(table,prefix,1);quantity[i]=Column(table,prefix+"_NUMBER",1);}
    std::set<std::uint32_t> ids;
    for(const auto& row:table.rows){
        if(row.size()!=table.fields.size())throw std::invalid_argument("invalid Prescription row width");
        const auto key=Number(row,id),kind=Number(row,type);
        if(!ids.insert(key).second)throw std::invalid_argument("duplicate Prescription ID");
        if(kind>2)throw std::invalid_argument("invalid Prescription type");
        if(kind!=0){other_types_.push_back(key);continue;}
        ForgeRecipe recipe;recipe.id=key;recipe.product=Number(row,product);
        recipe.name=Text(row,name);recipe.description=Text(row,description);
        // 590FB0 inserts positive quantities into an unsigned-key map; the
        // first duplicate material wins, and iteration follows key order.
        std::map<std::uint32_t,std::uint32_t> unique;
        for(unsigned i=0;i<4;++i){const auto count=Number(row,quantity[i]);
            if(std::bit_cast<std::int32_t>(count)>0)unique.emplace(Number(row,material[i]),count);}
        for(const auto& [item,count]:unique){
            const bool is_equipment=equipment_.Stock().Catalog().definitions.contains(item);
            recipe.materials.push_back({item,count,is_equipment});
        }
        recipes_.push_back(std::move(recipe));
    }
}
ForgeEvaluation PortableForge::Evaluate(std::uint32_t id,ForgeOrigin origin,
                                         std::optional<std::uint32_t> selected)const {
    if(origin!=ForgeOrigin::shop && origin!=ForgeOrigin::system)
        throw std::invalid_argument("invalid foundry origin");
    const auto fee=origin==ForgeOrigin::shop?80u:0u;
    const auto it=std::find_if(recipes_.begin(),recipes_.end(),[&](const auto& r){return r.id==id;});
    if(it==recipes_.end())return {std::find(other_types_.begin(),other_types_.end(),id)!=other_types_.end()
        ?ForgeStatus::wrong_type:ForgeStatus::unknown_recipe,nullptr,fee};
    const auto result=[&](ForgeStatus status){return ForgeEvaluation{status,&*it,fee};};
    if(!inventory_.HasPrescription(0,id))return result(ForgeStatus::not_learned);
    if(inventory_.Money()<static_cast<std::int32_t>(fee))return result(ForgeStatus::insufficient_money);
    if(!equipment_.Stock().Catalog().definitions.contains(it->product))return result(ForgeStatus::missing_product);
    const auto& instances=equipment_.Instances();
    if(std::count_if(instances.begin(),instances.end(),[&](const auto& x){return x.definition==it->product;})>=99)
        return result(ForgeStatus::product_limit);
    bool needs_equipment=false;
    for(const auto& item:it->materials){
        if(item.equipment){
            // Original foundry selects one equipment instance, not a quantity.
            if(needs_equipment || item.quantity!=1)return result(ForgeStatus::invalid_material);
            needs_equipment=true;
            if(!selected){
                const auto available=std::ranges::any_of(instances,[&](const auto& instance){
                    return instance.definition==item.id && equipment_.CanUseForgeMaterial(instance.sequence);
                });
                return result(available?ForgeStatus::material_selection_required:ForgeStatus::missing_material);
            }
            const auto found=std::find_if(instances.begin(),instances.end(),[&](const auto& x){return x.sequence==*selected;});
            if(found==instances.end() || found->definition!=item.id)return result(ForgeStatus::invalid_material);
            if(!equipment_.CanUseForgeMaterial(*selected))return result(ForgeStatus::material_owner_unavailable);
        } else {
            if(!inventory_.HasDefinition(item.id))return result(ForgeStatus::invalid_material);
            if(inventory_.Count(item.id)<item.quantity)return result(ForgeStatus::missing_material);
        }
    }
    if(selected && !needs_equipment)return result(ForgeStatus::invalid_material);
    return result(ForgeStatus::ready);
}
ForgeResult PortableForge::Craft(std::uint32_t id,ForgeOrigin origin,
                                  std::optional<std::uint32_t> selected) {
    const auto evaluation=Evaluate(id,origin,selected);
    if(evaluation.status!=ForgeStatus::ready)return {evaluation.status,0};
    const auto before_inventory=inventory_.CaptureSaveState();
    const auto before_equipment=equipment_.Stock().CaptureSaveState();
    try {
        for(const auto& material:evaluation.recipe->materials)
            if(!material.equipment)inventory_.Remove(material.id,static_cast<std::int32_t>(material.quantity));
        const auto created=equipment_.Acquire(evaluation.recipe->product);
        if(!created)throw std::runtime_error("foundry product acquisition failed");
        if(evaluation.fee)inventory_.AdjustMoney(-static_cast<std::int32_t>(evaluation.fee));
        // Commit the slot mutation last so no later failure can strand a worn sequence.
        if(selected && !equipment_.ConsumeForgeMaterial(*selected,created))
            throw std::runtime_error("foundry material instance changed");
        return {ForgeStatus::ready,created};
    } catch(...) {
        equipment_.Stock().RestoreSaveState(before_equipment);
        inventory_.RestoreSaveState(before_inventory);
        throw;
    }
}
}
