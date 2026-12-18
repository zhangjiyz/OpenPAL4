#pragma once
#include "core/characters/actor_playback.h"
#include "core/scene/arena_source.h"
#include "core/combat/combat_live_stats.h"
#include "core/combat/combat_skill_collection.h"
#include "core/characters/player.h"
#include "core/characters/player_equipment.h"
#include <memory>
#include <functional>
#include <source_location>

namespace pal4::portable {
class CombatPlayerModelCache;
class CombatActorRegistry;
class CombatModelPool;
class IPlayerCacheActivation;
// Owns a Combat model and a copy of the values currently exposed by the Scene
// player. It is not a registered Combat actor or the complete 336-byte image.
class CombatPlayerModel final {
public:
    // The event receiver must outlive this owner. Until live garb updates are
    // supported, the requested model must match the Scene-owned Role record.
    CombatPlayerModel(const PlayerSlot& player, std::span<const EquipmentInstance> inventory, std::string requested_model,
                      ICombatLiveStatEvents& events);
    ~CombatPlayerModel();
    CombatPlayerModel(const CombatPlayerModel&) = delete;
    CombatPlayerModel& operator=(const CombatPlayerModel&) = delete;
    [[nodiscard]] std::uint32_t RoleId() const noexcept;
    [[nodiscard]] const std::string& RequestedModel() const noexcept;
    void BindCache(CombatActorRegistry&,std::uint32_t,CombatModelPool&,IPlayerCacheActivation&);
    [[nodiscard]] bool HasModelChild() const;
    [[nodiscard]] CombatPlayerModelCache& Cache();
    [[nodiscard]] const CombatPlayerModelCache& Cache() const;
    [[nodiscard]] const PlayerProgress& SourceProgress() const noexcept;
    [[nodiscard]] const PlayerRoleState& RoleData() const noexcept;
    [[nodiscard]] const PlayerCollections& Collections() const noexcept;
    [[nodiscard]] const std::array<std::uint32_t,6>& Equipment() const noexcept;
    [[nodiscard]] const std::vector<EquipmentInstance>& EquipmentInstances() const noexcept;
    [[nodiscard]] const PlayerStats& BaseStats() const noexcept;
    [[nodiscard]] PlayerActorState ActorState() const;
    [[nodiscard]] std::uint32_t BasePropertyWord(std::uint32_t index) const;
    void SetBasePropertyWord(std::uint32_t index,std::uint32_t value);
    void SetElementRaw(std::uint32_t index,std::uint32_t value);
    [[nodiscard]] bool HasLearnedStunt(std::uint32_t id) const;
    void InsertLearnedStunt(std::uint32_t id);
    std::int32_t SetHealthState(std::uint32_t value);
    void SetDebugOneHitKill(bool enabled) noexcept;
    [[nodiscard]] bool DebugOneHitKill() const noexcept;
    void SetDebugHealthFloor(std::int32_t value);
    [[nodiscard]] std::uint32_t CurrentPropertyWord(std::uint32_t index) const;
    void SetCurrentPropertyWord(std::uint32_t index,std::uint32_t bits);
    void SetParameterRaw(std::uint32_t index,std::uint32_t bits);
    std::uint32_t SetMirroredStageSlot(std::uint32_t value);
    void WritePrimaryMotionRaw(std::uint32_t value);
    void WriteResetStateRaw(std::uint32_t index,std::uint32_t value);
    void WriteScalarRaw(std::uint32_t index,std::uint32_t value);
    [[nodiscard]] std::optional<std::uint32_t> TurnValue(std::uint32_t index) const;
    void SetTurnValue(std::uint32_t index,std::uint32_t value);
    [[nodiscard]] std::uint32_t FacetState() const noexcept;
    void SetFacetState(std::uint32_t state);
    [[nodiscard]] std::uint32_t TurnCount() const noexcept;
    void SetTurnCount(std::uint32_t value) noexcept;
    [[nodiscard]] CombatSkillCollection& Skills() noexcept;
    [[nodiscard]] const CombatSkillCollection& Skills() const noexcept;
    void CleanupSkills(ICombatSkillRemovalEvents& events);
    [[nodiscard]] std::int32_t Stat(std::uint32_t index) const;
    [[nodiscard]] std::int32_t CurrentStat(std::uint32_t index) const;
    [[nodiscard]] std::int32_t IndexedStat(std::uint32_t index) const;
    void SetIndexedStat(std::uint32_t index,std::int32_t value);
    std::int32_t SetCurrentStat(std::uint32_t index,std::int32_t value);
    void LockCurrentHealthForTest(std::int32_t value);
    std::int32_t AddCurrentStat(std::uint32_t index,std::int32_t delta);
    // 538BC0 with empty skill collections and equipment without skill effects.
    std::int32_t RebuildStats();
    // The callback processes this actor's actual skill collection at trigger 1.
    // Equipment skill effects still require their inventory owner.
    std::int32_t RebuildStats(const std::function<void()>& process_skills);
    [[nodiscard]] const Actor& Model() const;
    [[nodiscard]] ActorPlayback& Playback(std::source_location caller=std::source_location::current());
private:
    friend class CombatPlayerModelCache;
    void ClaimModelCache();
    void ReleaseModelCache() noexcept;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
