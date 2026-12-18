#pragma once

#include "core/session/game_session.h"
#include "core/session/party_debug_actions.h"
#include "core/inventory/inventory.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>

namespace pal4::portable {

// HP floor used by the Android in-game debug menu. Dead actors are not revived
// by this helper, and a character already above the floor is never reduced.
[[nodiscard]] inline std::int32_t PartyDebugHealthTarget(
    const std::int32_t current, const std::int32_t maximum) noexcept {
    if (current <= 0 || maximum <= 0) return current;
    return std::max(current, std::min(100, maximum));
}

// flags are one-shot menu actions: bit 0 adds 100 HP, bit 1 adds 100 rage,
// and bit 2 adds 100 MP. CombatOwner may handle the live Combat copy and must
// return true only while it owns the active battle. In scene mode the real
// PlayerRoster remains authoritative and its normal capped property setters
// update the source records used by the next Combat.
[[nodiscard]] inline bool ApplyPartyDebugScene(ChapterHost& host,
                                                unsigned flags,
                                                bool lockHp) {
    flags &= 7u;
    if ((flags == 0u && !lockHp) || !host.players.Prepared() ||
        host.players.GraphicsSuspended())
        return false;

    const auto& slots = host.players.Slots();
    for (std::uint32_t index = 0u; index < slots.size(); ++index) {
        const auto& slot = slots[index];
        if (!slot.inventory_enabled) continue;
        if ((flags & 1u) != 0u) (void)host.players.AdjustHealth(index, 100);
        if ((flags & 2u) != 0u) (void)host.players.AdjustRage(index, 100);
        if ((flags & 4u) != 0u) (void)host.players.AdjustMana(index, 100);
        if (lockHp) {
            const auto maximum = std::bit_cast<std::int32_t>(
                slot.progress.effective.core[0]);
            const auto target = PartyDebugHealthTarget(slot.progress.hp, maximum);
            if (target > slot.progress.hp)
                (void)host.players.AdjustHealth(index, target - slot.progress.hp);
        }
    }
    return true;
}

template <class CombatOwner>
void ApplyPartyDebug(ChapterHost& host, const PartyDebugActions& actions, CombatOwner* combatOwner) {
    if (host.monster_scene_runtime)
        host.monster_scene_runtime->SetChaseDisabled(actions.no_chase);
    // The same inventory is authoritative in the field and in combat.
    if (actions.money && host.inventory && host.players.Prepared())
        host.inventory->AdjustMoney(actions.money);
    if (combatOwner && combatOwner->ApplyPartyDebug(actions.stats, actions.lock_health, actions.one_hit_kill))
        return;
    (void)ApplyPartyDebugScene(host, actions.stats, actions.lock_health);
}

}  // namespace pal4::portable
