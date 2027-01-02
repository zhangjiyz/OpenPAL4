#pragma once

#include <cstdint>
#include <optional>
#include <span>

namespace pal4::portable {
class CombatSkillSystemOwner;
class Inventory;
class PlayerRoster;
struct EquipmentInstance;

enum class SceneStuntResult { unavailable, insufficient_rage, ready, applied };

// With no target this only checks the popup action. A target rechecks the
// live party and inventory before applying the skill, even for party effects.
SceneStuntResult UseSceneStunt(CombatSkillSystemOwner&,PlayerRoster&,Inventory&,
    std::span<const EquipmentInstance>,std::uint32_t key,unsigned caster,
    std::optional<unsigned> target);
}
