#pragma once
#include "core/characters/player_equipment.h"

namespace pal4::portable {
class CombatSkillSystemOwner;
// The chapter SkillSystem must outlive the binding. Preview refreshes roll
// back its lazy construction and random stream even on success.
PlayerEquipment::SceneRefresh MakeScenePlayerEquipmentRefresh(CombatSkillSystemOwner&,bool preview=false);
class ScenePlayerSkillCollection;
void RefreshStagedScenePlayer(PlayerActorState&,std::uint32_t token,
    const std::array<std::uint32_t,6>&,std::span<const EquipmentInstance>,ScenePlayerSkillCollection*);
void SyncScenePlayerProgress(const PlayerActorState&,PlayerProgress&);
}
