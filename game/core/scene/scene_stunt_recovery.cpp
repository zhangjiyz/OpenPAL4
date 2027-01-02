#include "core/scene/scene_stunt_recovery.h"
#include "core/scene/scene_player_skill_execution.h"
#include "core/characters/player.h"
#include "core/characters/player_equipment.h"
#include "core/combat/magic_window_cost_processor.h"
#include "core/combat/magic_window_requirements.h"
#include "core/combat/original_combat_data.h"
#include "core/inventory/inventory.h"
#include <algorithm>
#include <bit>
#include <limits>
#include <string>

namespace pal4::portable {
namespace {
struct StuntRuntime final:IMagicWindowRequirementsRuntime,IMagicWindowCostRuntime {
    const PlayerSlot& slot;
    Inventory& items;
    StuntRuntime(const PlayerSlot& caster,Inventory& inventory):slot(caster),items(inventory){}
    std::uint32_t GetPlayer(std::int32_t index) override{return PlayerRoster::ActorIdentityValue(index);}
    bool ConditionContains(std::uint32_t,std::uint32_t key) override{
        const auto& ids=slot.combat_source.Collections().forbidden;
        return std::find(ids.begin(),ids.end(),std::bit_cast<std::int32_t>(key))!=ids.end();
    }
    bool SortedContains(std::uint32_t,std::uint32_t key) override{
        const auto& ids=slot.combat_source.Collections().learned;
        return std::find(ids.begin(),ids.end(),key)!=ids.end();
    }
    std::int32_t PlayerValue(std::uint32_t,std::uint32_t) override{return slot.progress.rage;}
    bool HasCondition(std::uint32_t,std::uint32_t key) override{
        const auto& state=slot.combat_source.State();
        const auto matches=[key](const auto& entry){return entry.skill_id==std::bit_cast<std::int32_t>(key);};
        return std::any_of(state.timed.begin(),state.timed.end(),matches) ||
               std::any_of(state.permanent.begin(),state.permanent.end(),matches);
    }
    std::optional<MagicItemDefinition> LookupItem(std::uint32_t key) override{
        if(!items.HasDefinition(key))return {};
        return MagicItemDefinition{key,0};
    }
    std::optional<std::int32_t> InventoryCount(const MagicItemDefinition& item) override{
        const auto count=items.Count(item.item_id);
        if(!count)return {};
        return static_cast<std::int32_t>(count);
    }
    void AdjustCounter(std::int32_t delta) override{items.AdjustMoney(delta);}
    void RemoveItem(std::uint32_t id,std::int32_t count) override{items.Remove(id,count);}
};
}

SceneStuntResult UseSceneStunt(CombatSkillSystemOwner& system,PlayerRoster& players,Inventory& items,
    std::span<const EquipmentInstance> equipment,std::uint32_t key,unsigned caster,std::optional<unsigned> target){
    using Result=SceneStuntResult;
    if(!players.Prepared() || players.GraphicsSuspended() || caster>=players.Slots().size())return Result::unavailable;
    const auto& slot=players.Slots()[caster];
    if(!slot.inventory_enabled || !slot.combat_source.Ready())return Result::unavailable;
    const auto& table=system.OriginalData().stunt;
    const auto it=table.find(std::bit_cast<std::int32_t>(key));
    if(it==table.end())return Result::unavailable;
    // Unlike Magic, field eligibility is Stunt.AI_CMD_TYPE, not Skill.TYPE.
    const auto field=[&](std::string_view name){
        const auto* value=it->second.Find(name);
        const auto* word=value?std::get_if<std::uint32_t>(value):nullptr;
        return word?*word:std::numeric_limits<std::uint32_t>::max();
    };
    MagicDbStuntRecord record;
    record.key=key;
    record.kind=field("AI_CMD_TYPE");
    record.effect_id=field("ATTACHED_SKILL");
    record.required_stat=std::bit_cast<std::int32_t>(field("CONSUMED_RAGE"));
    record.counter_cost=std::bit_cast<std::int32_t>(field("CONSUMED_MONEY"));
    record.condition_key=field("SKILL_DEPENDED");
    record.special_item_id=field("NEED_PROP_ID");
    const auto skill=std::bit_cast<std::int32_t>(record.effect_id);
    const auto scope=field("TARGET");
    if(record.kind!=2 || record.required_stat<0 || record.counter_cost<0 ||
       (scope!=1 && scope!=3) || !CanUseSceneRecovery(system,skill))return Result::unavailable;
    if(slot.progress.rage<record.required_stat)return Result::insufficient_rage;
    for(std::size_t i=0;i<record.item_ids.size();++i){
        const auto name="SCP_ID_"+std::to_string(i+1);
        const auto id=field(name);
        if(!id)continue;
        const auto count=std::bit_cast<std::int32_t>(field(name+"_NUMBER"));
        if(count<=0 || !items.HasDefinition(id))return Result::unavailable;
        record.item_ids[i]=id;
        record.item_counts[i]=count;
    }
    StuntRuntime runtime(slot,items);
    MagicWindowState window;
    window.selected_character_index=static_cast<std::int32_t>(caster);
    if(!MagicWindowRequirements::Check(window,record,runtime))return Result::unavailable;
    if(!target)return Result::ready;
    if(!ApplySceneRecovery(system,players,skill,*target,scope==3,equipment,
                           SceneRageCost{caster,record.required_stat}))return Result::unavailable;
    MagicWindowCostProcessor::Apply(record,runtime);
    return Result::applied;
}
}
