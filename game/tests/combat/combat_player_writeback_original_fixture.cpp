#include "core/combat/combat_player_writeback.h"
#include "core/combat/combat_roster.h"
#include "core/characters/player_equipment.h"
#include <stdexcept>

namespace pal4::portable {
// Called after action tests on the live original-data roster.
void TestOriginalPlayerWriteback(CombatRoster& combat,PlayerRoster& players,
                                 std::span<const EquipmentInstance> inventory) {
    if(combat.Players().empty()) throw std::logic_error("writeback fixture has no Player");
    const auto& entry=combat.Players().front();
    const auto index=entry.source_index;
    {
        const auto& original=players.Slots().at(index);
        auto altered=original.combat_source;
        auto base=altered.State().base;auto current=altered.State().current;
        base[40]^=0x10203040u;current[40]^=0x10203040u;
        base[83]=current[83]=0xffffffffu;
        altered.RestoreSavedRecords(base,current);
        auto role=altered.Role();auto collections=altered.Collections();
        role.words[0]^=0x10203040u;role.texts[0]+=" writeback fixture";
        role.sounds[0]+=" writeback fixture";
        for(auto& list:collections.indexed)list.push_back(0x10203040u);
        for(auto& list:collections.properties)list.push_back({0x1234u,0x5678u});
        collections.learned.push_back(0x10203040u);collections.forbidden.push_back(-12345);
        altered.RestoreSavedRoleAndCollections(role,collections);
        players.ApplyCombatResult(index,std::move(altered),original.equipment,original.progress);
    }
    const auto before=players.Slots().at(index).combat_source.State();
    const auto before_source=players.Slots().at(index).combat_source;
    const auto priority=before.current[82];
    const auto role=entry.model->RoleData();
    const auto collections=entry.model->Collections();
    const auto equipment=entry.model->Equipment();
    const auto combat_base=entry.model->ActorState().base;
    if(!entry.model->Skills().Empty()) throw std::logic_error("writeback fixture requires empty initial skill contexts");
    struct RemoveSynthetic final:ICombatSkillRemovalEvents { void SkillRemoved(const CombatOwnedSkill&) override {} } remove;
    entry.model->Skills().Adopt({1,1,false,0});
    entry.model->Skills().Adopt({2,2,false,7});
    entry.model->Skills().Adopt({3,3,true,0});
    entry.model->Skills().Adopt({4,4,true,0});
    try { SyncCombatPlayers(combat,players,inventory); }
    catch(...) { entry.model->Skills().Cleanup(remove);throw; }
    entry.model->Skills().Cleanup(remove);
    const auto& cleaned=players.Slots().at(index).combat_source;
    if(cleaned.State().base[83]!=0u || cleaned.State().current[83]!=0u)
        throw std::logic_error("Player writeback lost the Combat entry AI type");
    if(cleaned.State().base[40]!=combat_base[40] || !cleaned.State().timed.empty() || !cleaned.State().permanent.empty() ||
       cleaned.Role()!=role || cleaned.Collections()!=collections)
        throw std::logic_error("Player writeback did not clean the copied skill contexts");
    const auto& partial_slot=players.Slots().at(index);
    players.ApplyCombatResult(index,before_source,partial_slot.equipment,partial_slot.progress);
    entry.model->SetTurnValue(0,0x12345678u);
    entry.model->SetTurnValue(1,0x87654321u);
    (void)entry.model->SetCurrentStat(7,0);
    SyncCombatPlayers(combat,players,inventory);
    const auto& slot=players.Slots().at(index);
    const auto& after=slot.combat_source.State();
    if(after.current[82]!=priority || after.base[82]!=priority || after.base[40]!=combat_base[40] ||
       after.turn_values[0]!=0x12345678u || after.turn_values[1]!=0x87654321u ||
       slot.progress.hp!=1 || slot.progress.dead || after.current[58]!=1 ||
       slot.combat_source.Role()!=role || slot.combat_source.Collections()!=collections ||
       slot.equipment!=equipment)
        throw std::logic_error("original Player writeback differs from expected result");
}
}
