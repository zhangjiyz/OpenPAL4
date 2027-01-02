#include "core/inventory/portable_strengthening.h"
#include "core/characters/player_equipment.h"
#include "core/combat/native_skill_numeric.h"
#include "core/inventory/inventory.h"
#include "core/inventory/item_use_effects.h"
#include "core/resources/game_database_static_text.h"
#include "core/resources/original_database.h"
#include "core/session/game_data_parameter_field_names.h"
#include "core/session/game_data_parameter_registry.h"
#include "core/session/game_data_resource_names.h"
#include "core/session/gameplay_crt_random.h"
#include <algorithm>
#include <bit>
#include <map>
#include <stdexcept>
#include <utility>

namespace pal4::portable {
namespace {
class Schema final : public IGameDataParameterRegistryRuntime {
public:
    void InitializeGlobalStorage() override {}
    void RegisterGlobalCleanup() override {}
    void CleanupGlobalStorage() override {}
    std::string ErrorSuffix() override {return {};}
    std::string SourceName(std::uint32_t address) override {
        auto name=GameDataParameterFieldNames::NameAt(address);
        if(!name)name=GameDatabaseStaticText::NameAt(address);
        if(!name)name=GameDataResourceNames::NameAt(address);
        if(!name)throw std::logic_error("unbound original Prescription field name");
        return std::string(*name);
    }
    void AppendField(std::vector<GameDataFieldDescriptor>& fields,GameDataFieldDescriptor value) override {fields.push_back(std::move(value));}
    void Sort(std::vector<GameDataFieldDescriptor>& fields) override {std::sort(fields.begin(),fields.end(),[](const auto& a,const auto& b){return a.name<b.name;});}
    std::uint8_t ProcessCollection(std::uint32_t,const std::vector<GameDataFieldDescriptor>&) override {throw std::logic_error("not a Prescription event runtime");}
};
constexpr std::uint32_t recipe_base=0x1000, item_base=0x2000, game_base=0x3000, inventory_base=0x4000;
std::array<std::uint32_t,98> Encode(const EquipmentInstance& item){
    std::array<std::uint32_t,98> words{};const auto& s=item.snapshot.stats;
    for(std::size_t i=0;i<8;++i)words[1+i]=s.core[i];
    for(std::size_t i=0;i<4;++i)words[9+i]=std::bit_cast<std::uint32_t>(s.rates[i]);
    for(std::size_t i=0;i<6;++i){words[13+i]=s.attack[i];words[19+i]=std::bit_cast<std::uint32_t>(s.react[i]);words[25+i]=std::bit_cast<std::uint32_t>(s.extract[i]);}
    for(std::size_t i=0;i<5;++i)words[31+i]=s.elements[i];
    const auto field=std::find_if(item.snapshot.fields.begin(),item.snapshot.fields.end(),[](const auto& f){return f.name=="EA_FORGE_POTENTIAL";});
    if(field==item.snapshot.fields.end() || field->type!=1 || !std::holds_alternative<std::uint32_t>(field->value))throw std::logic_error("missing equipment forge potential");
    words[0x184/4]=std::get<std::uint32_t>(field->value);return words;
}
PlayerStats Decode(const std::array<std::uint32_t,98>& words){
    PlayerStats s;for(std::size_t i=0;i<8;++i)s.core[i]=words[1+i];
    for(std::size_t i=0;i<4;++i)s.rates[i]=std::bit_cast<float>(words[9+i]);
    for(std::size_t i=0;i<6;++i){s.attack[i]=words[13+i];s.react[i]=std::bit_cast<float>(words[19+i]);s.extract[i]=std::bit_cast<float>(words[25+i]);}
    for(std::size_t i=0;i<5;++i)s.elements[i]=words[31+i];
    return s;
}
class Runtime final : public IItemUseEffectsRuntime {
public:
    Runtime(const std::array<std::uint32_t,82>& recipe,std::array<std::uint32_t,98>& item,portable::Inventory& inventory,GameplayCrtRandom& random,bool system)
        :recipe_(recipe),item_(item),inventory_(inventory),random_(random),system_(system){}
    std::uint32_t GameDb() override{return game_base;}
    std::uint32_t FindRecipe(std::uint32_t collection,std::uint32_t) override {if(collection!=game_base+0x80)throw std::logic_error("invalid strengthening recipe collection");return recipe_base;}
    std::uint32_t ReadWord(std::uint32_t address) override {
        if(address>=recipe_base && address<recipe_base+recipe_.size()*4 && !(address%4))return recipe_.at((address-recipe_base)/4);
        if(address>=item_base && address<item_base+item_.size()*4 && !(address%4))return item_.at((address-item_base)/4);
        throw std::out_of_range("strengthening word address");
    }
    void WriteWord(std::uint32_t address,std::uint32_t value) override {if(address<item_base || address>=item_base+item_.size()*4 || address%4)throw std::out_of_range("strengthening write address");item_.at((address-item_base)/4)=value;}
    std::uint8_t ReadByte(std::uint32_t address) override {if(address!=1)throw std::logic_error("strengthening origin address");return system_?1:0;}
    bool IsDirectItem(std::uint32_t,std::uint32_t id) override{return inventory_.HasDefinition(id);}
    void FindOrLogDirectItem(std::uint32_t,std::uint32_t id) override {if(!inventory_.HasDefinition(id))throw std::logic_error("missing strengthening material");}
    std::uint32_t Inventory() override{return inventory_base;}
    void RemoveDirectItem(std::uint32_t,std::uint32_t id,std::uint32_t quantity) override {inventory_.Remove(id,static_cast<std::int32_t>(quantity));}
    std::uint32_t FindInventoryEntry(std::uint32_t collection,std::uint32_t,std::uint32_t kind) override {if(collection!=inventory_base+0x7c || kind!=7)throw std::logic_error("invalid strengthening inventory collection");return item_base;}
    std::uint32_t CurrentTime() override{return random_.Time();}
    void SetRandomSeed(std::uint32_t seed) override{random_.Seed(seed,CrtRandomSite::game);}
    std::int32_t Random() override{return random_.Next15(CrtRandomSite::game);}
    std::int32_t FloatToInt(double value) override{return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(TruncateSkillFloat(value)));}
    void PlayMusic(std::string_view,std::uint32_t) override {} // Result identifies which original cue to play.
    void UpdateAndClampCounter(std::uint32_t,std::int32_t delta) override{(void)inventory_.AdjustMoney(delta);}
private:
    const std::array<std::uint32_t,82>& recipe_;std::array<std::uint32_t,98>& item_;
    portable::Inventory& inventory_;GameplayCrtRandom& random_;bool system_;
};
}

PortableStrengthening::PortableStrengthening(const OriginalTable& table,Inventory& inventory,PlayerEquipment& equipment,GameplayCrtRandom& random)
    :inventory_(inventory),equipment_(equipment),random_(random){
    Schema schema;GameDataParameterRegistry registry;const auto& fields=registry.Initialize(schema);
    for(const auto& row:table.rows){
        if(row.size()!=table.fields.size())throw std::invalid_argument("invalid Prescription row");
        Recipe recipe{};
        for(const auto& field:fields){
            if(field.kind==GameDataFieldKind::text)continue;
            const auto column=std::find_if(table.fields.begin(),table.fields.end(),[&](const auto& f){return f.name==field.name;});
            if(column==table.fields.end() || field.offset%4 || field.offset>=328)throw std::invalid_argument("invalid Prescription schema");
            const auto& value=row.at(column-table.fields.begin());
            if(field.kind==GameDataFieldKind::hit_extra){if(column->type!=3)throw std::invalid_argument("invalid Prescription float");recipe.words[field.offset/4]=std::bit_cast<std::uint32_t>(std::get<float>(value));}
            else {if(column->type!=1)throw std::invalid_argument("invalid Prescription integer");recipe.words[field.offset/4]=std::get<std::uint32_t>(value);}
        }
        if(recipe.words[100/4]!=1)continue;
        recipe.id=recipe.words[0];
        if(std::any_of(recipes_.begin(),recipes_.end(),[&](const auto& r){return r.id==recipe.id;}))throw std::invalid_argument("duplicate strengthening recipe");
        const auto text=[&](std::string_view name){const auto field=std::find_if(table.fields.begin(),table.fields.end(),[&](const auto& f){return f.name==name;});
            if(field==table.fields.end() || field->type!=2)throw std::invalid_argument("missing Prescription text field");
            return std::get<std::string>(row.at(field-table.fields.begin()));};
        recipe.view.id=recipe.id;recipe.view.name=text("PRA_NAME");recipe.view.description=text("PRA_DESCRIPTION");
        recipe.view.property=text("PRA_PROPERTY");
        recipe.view.required_potential=std::bit_cast<std::int32_t>(recipe.words[0x6c/4]);
        for(std::size_t i=0;i<7;++i)recipe.view.eligible_categories[i]=std::bit_cast<std::int32_t>(recipe.words[0x7c/4+i]);
        std::map<std::uint32_t,std::uint32_t> materials;
        for(std::size_t i=0;i<4;++i){const auto count=recipe.words[0xa8/4+i];if(std::bit_cast<std::int32_t>(count)>0)materials.emplace(recipe.words[0x98/4+i],count);}
        for(const auto& [id,count]:materials)recipe.view.materials.push_back({id,count,false});
        recipes_.push_back(recipe);
    }
}
std::vector<StrengthenRecipe> PortableStrengthening::LearnedRecipes() const {
    std::vector<StrengthenRecipe> result;
    for(const auto& recipe:recipes_)if(inventory_.HasPrescription(1,recipe.id))result.push_back(recipe.view);
    std::sort(result.begin(),result.end(),[](const auto& a,const auto& b){return std::bit_cast<std::int32_t>(a.id)<std::bit_cast<std::int32_t>(b.id);});
    return result;
}
StrengthenEvaluation PortableStrengthening::Evaluate(std::uint32_t id,std::uint32_t sequence,ForgeOrigin origin) const {
    if(origin!=ForgeOrigin::shop && origin!=ForgeOrigin::system)throw std::invalid_argument("invalid foundry origin");
    StrengthenEvaluation result;result.fee=origin==ForgeOrigin::shop?80u:0u;
    const auto recipe=std::find_if(recipes_.begin(),recipes_.end(),[&](const auto& r){return r.id==id;});
    if(recipe==recipes_.end())return result;
    if(!inventory_.HasPrescription(1,id)){result.status=StrengthenStatus::not_learned;return result;}
    if(origin==ForgeOrigin::shop && inventory_.Money()<80){result.status=StrengthenStatus::insufficient_money;return result;}
    const auto& instances=equipment_.Instances();
    const auto target=std::find_if(instances.begin(),instances.end(),[&](const auto& item){return item.sequence==sequence;});
    if(target==instances.end()){result.status=StrengthenStatus::invalid_target;return result;}
    if(equipment_.IsEquipped(sequence)){result.status=StrengthenStatus::equipped_target;return result;}
    if(target->snapshot.type>=7 || recipe->view.eligible_categories[target->snapshot.type]<=0){result.status=StrengthenStatus::wrong_category;return result;}
    const auto item=Encode(*target);const auto potential=item[0x184/4];
    result.current_potential=std::bit_cast<std::int32_t>(potential);
    const auto difference=potential-recipe->words[0x6c/4];
    result.result_potential=std::bit_cast<std::int32_t>(difference);
    result.chance=(difference&0x80000000u)==0?100u:difference==0xffffffffu?10u:difference==0xfffffffeu?9u:difference==0xfffffffdu?8u:difference==0xfffffffcu?7u:6u;
    if(result.current_potential<=0){result.status=StrengthenStatus::no_potential;return result;}
    for(const auto& material:recipe->view.materials){
        if(!inventory_.HasDefinition(material.id)){result.status=StrengthenStatus::invalid_material;return result;}
        if(inventory_.Count(material.id)<material.quantity){result.status=StrengthenStatus::missing_material;return result;}
    }
    result.status=StrengthenStatus::ready;return result;
}
StrengthenResult PortableStrengthening::Apply(std::uint32_t id,std::uint32_t sequence,ForgeOrigin origin){
    const auto evaluation=Evaluate(id,sequence,origin);
    if(evaluation.status!=StrengthenStatus::ready)return {evaluation.status};
    const auto recipe=std::find_if(recipes_.begin(),recipes_.end(),[&](const auto& r){return r.id==id;});
    const auto& instances=equipment_.Instances();
    const auto target=std::find_if(instances.begin(),instances.end(),[&](const auto& item){return item.sequence==sequence;});
    auto item=Encode(*target);
    const auto before=inventory_.CaptureSaveState();
    try {
        Runtime runtime(recipe->words,item,inventory_,random_,origin==ForgeOrigin::system);
        const auto result=ItemUseEffects::Apply(1,id,sequence,runtime);
        if(result!=0 && result!=-1)throw std::logic_error("unexpected strengthening result");
        if(!equipment_.SetUnequippedStrengthenedStats(sequence,Decode(item),item[0x184/4]))throw std::logic_error("strengthening target changed");
        return {result==0?StrengthenStatus::success:StrengthenStatus::failed,item[0x184/4]};
    } catch (...) {inventory_.RestoreSaveState(before);throw;}
}
}
