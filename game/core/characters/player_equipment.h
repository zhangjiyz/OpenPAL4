#pragma once
#include "core/characters/player.h"
#include <unordered_map>
#include <vector>
#include <span>
#include <optional>
#include <functional>

namespace pal4::portable {
class EquipmentInventory;
struct OriginalTable;
struct EquipmentEnchantment;
struct EquipmentDefinition {
    std::uint32_t id{}, type{}, skill{};
    PlayerStats stats;
    std::vector<RoleField> fields; // 保留完整原表字段；文本已转UTF-8。
};
struct EquipmentCatalog {
    std::array<std::uint32_t,7> classes{};
    std::unordered_map<std::uint32_t,EquipmentDefinition> definitions;
};
// Legacy P4EQ reader retained for diagnostics/tests. Production catalogs come
// from ReadOriginalPlayerData and the user's original database.cpk in C++.
EquipmentCatalog ReadEquipment(std::istream& input);
struct EquipmentInstance {
    std::uint32_t sequence{},definition{};
    EquipmentDefinition snapshot; // 原4C44A0复制定义；每个实例拥有独立字段和属性。
};
enum class EquipmentSelectionStatus {
    allowed, invalid_player, unknown_instance, unavailable_player,
    role_restricted, level_too_low, already_equipped, unsupported_skill
};
struct EquipmentSelection {
    EquipmentSelectionStatus status{EquipmentSelectionStatus::invalid_player};
    std::uint32_t slot{};
};
// Applies the six actual equipped records to a current Player property image.
// Skill effects are processed separately by the live skill owner.
void ApplyPlayerEquipmentStats(std::array<std::uint32_t,84>& current,
    const std::array<std::uint32_t,6>& equipment,std::span<const EquipmentInstance> instances);
class PlayerEquipment {
public:
    using SceneRefresh = std::function<void(std::uint32_t,ScenePlayerCombatSource&,PlayerProgress&,
        const std::array<std::uint32_t,6>&,std::span<const EquipmentInstance>)>;
    PlayerEquipment(PlayerRoster& players,const EquipmentCatalog& catalog);
    ~PlayerEquipment();
    PlayerEquipment(const PlayerEquipment&)=delete;
    PlayerEquipment& operator=(const PlayerEquipment&)=delete;
    void Add(std::int32_t player,std::uint32_t equipment);
    void SetPlayerLevel(std::int32_t player,std::int32_t level,
        std::span<const UpgradeRecord> upgrades,const OriginalTable& stunts);
    void RestorePartyVital(bool health);
    void FillPartyRage();
    void SetPlayerAttributes(std::int32_t player,std::int32_t attribute,std::int32_t percent);
    // Original giPlayerInTeam/giPlayerOutTeam. Returns true for a change.
    bool ChangePartyMembership(std::int32_t player,bool adding);
    [[nodiscard]] bool OwnsRoster(const PlayerRoster&) const noexcept;
    [[nodiscard]] static std::array<std::array<std::uint32_t,6>,4>
        ParseSavedSlotTexts(
            const std::array<std::array<std::string,6>,4>& text);
    // Follows NativePlayerLoadFields: parse ERES with ScriptInventoryText and
    // write each bounded slot through InventoryItemSlots::SetIndexed.
    void RestoreSavedSlotTexts(
        const std::array<std::array<std::string,6>,4>& text);
    // Follows GameConfigLoader's final CA_HP then CA_MP setter sequence.
    void ReapplySavedVitals(
        const std::array<std::array<std::int32_t,2>,4>& hp_mp);
    // Original 4C44A0 acquisition, without equipping or refreshing a player.
    // Returns the new instance sequence, or zero for a missing definition/type.
    std::uint32_t Acquire(std::uint32_t equipment);
    // UI selection uses an existing stock sequence, never an equipment ID.
    [[nodiscard]] EquipmentSelection EvaluateEquip(std::uint32_t player,std::uint32_t sequence) const;
    // Recalculate on copies only: selecting a row must not install it or clamp live vitals.
    [[nodiscard]] std::optional<PlayerStats> PreviewStats(std::uint32_t player,std::uint32_t sequence) const;
    [[nodiscard]] EquipmentSelection EquipExisting(std::uint32_t player,std::uint32_t sequence);
    // Returns false for an invalid player/slot or an empty slot.
    bool UnequipSlot(std::uint32_t player,std::uint32_t slot);
    [[nodiscard]] bool IsEquipped(std::uint32_t sequence) const;
    [[nodiscard]] std::optional<std::uint32_t> FindScriptInventoryEquipment(std::uint32_t definition) const;
    // Ordinary foundry: an active wearer's material is replaced in its slot.
    [[nodiscard]] bool CanUseForgeMaterial(std::uint32_t sequence) const;
    bool ConsumeForgeMaterial(std::uint32_t sequence,std::uint32_t product);
    bool RemoveUnequipped(std::uint32_t sequence);
    bool SetUnequippedStrengthenedStats(std::uint32_t sequence,const PlayerStats&,std::uint32_t potential);
    bool SetUnequippedEnchantment(std::uint32_t sequence,const EquipmentEnchantment&);
    // Borrowed scene services must remain valid until explicitly cleared.
    void BindSceneRefresh(SceneRefresh refresh,SceneRefresh preview={});
    bool Seen(std::uint32_t equipment)const;
    std::span<const std::uint32_t> Recent()const;
    void WriteReport(std::ostream& output) const;
    const std::vector<EquipmentInstance>& Instances() const;
    // Machine rewards and player equipment share this actual stock owner.
    EquipmentInventory& Stock();
    const EquipmentInventory& Stock() const;
private:struct Impl;std::unique_ptr<Impl> impl_;
};
}
