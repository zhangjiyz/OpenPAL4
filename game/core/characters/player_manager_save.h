#pragma once

#include "core/inventory/equipment_inventory.h"
#include "core/characters/player.h"
#include "core/characters/player_manager_metadata_save.h"
#include "core/scene/native_arena_cache_save_section.h"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace pal4::portable {

struct PlayerHostServerSaveState {
    std::array<std::vector<std::uint32_t>, 5> values;
    std::array<std::vector<std::array<std::uint32_t, 2>>, 5> key_values;
    std::vector<std::uint32_t> trailing_values;
    bool operator==(const PlayerHostServerSaveState&) const = default;
};

struct PlayerManagerRoleSaveBindings {
    PlayerHostServerSaveState host_server;
    std::vector<std::int32_t> forbidden_skills;
};

struct PlayerManagerSaveBindings {
    std::array<std::optional<PlayerManagerRoleSaveBindings>, 4> roles;
    std::array<std::optional<std::uint32_t>, 4> valid_words;
};

struct PlayerRoleSaveState {
    std::vector<BinaryXmlAttribute> basic_fields;
    std::vector<BinaryXmlAttribute> player_fields;
    std::vector<std::int32_t> forbidden_skills;
    PlayerHostServerSaveState host_server;
    bool operator==(const PlayerRoleSaveState& other) const {
        const auto same_fields = [](const auto& left, const auto& right) {
            if (left.size() != right.size()) return false;
            for (std::size_t index = 0u; index < left.size(); ++index)
                if (left[index].name != right[index].name ||
                    left[index].type != right[index].type ||
                    left[index].value != right[index].value)
                    return false;
            return true;
        };
        return same_fields(basic_fields, other.basic_fields) &&
            same_fields(player_fields, other.player_fields) &&
            forbidden_skills == other.forbidden_skills &&
            host_server == other.host_server;
    }
};

struct PlayerManagerSaveState {
    std::array<PlayerRoleSaveState, 4> roles;
    PlayerManagerMetadataSaveState metadata;
    bool operator==(const PlayerManagerSaveState&) const = default;
};

// Remaining save payload after Inventory: the complete PlayerManager section,
// raw ArenaCache prefix, ARENA, CAM_MGR and final Actor-Controller XML.
struct GameSaveAfterInventoryState {
    PlayerManagerSaveState player_manager;
    NativeArenaCacheSection arena_cache;
    BinaryXmlNode arena;
    BinaryXmlNode camera_manager;
    BinaryXmlNode actor_control;
};

// Reads/writes a complete P_MGR_SERIALIZE_FLAG section at the current cursor.
// Each role and all metadata are staged before return or output append.
[[nodiscard]] PlayerManagerSaveState ReadPlayerManagerSaveSection(
    NativeGameSaveArchiveReader& input);
void WritePlayerManagerSaveSection(NativeGameSaveArchiveBuffer& output,
                                  const PlayerManagerSaveState& state);

// Semantic checks for loading a decoded archive, not a restriction on the
// format reader/writer used to inspect and round-trip standalone P_MGR data.
void ValidateSavedPlayerValues(const PlayerManagerSaveState& state);

// Applies all schema-backed BASIC/Player 84-word combat records to a prepared
// roster and mirrors represented values into PlayerProgress. Other Player
// fields remain with their equipment, skill, HostServer and role-data owners.
void RestorePlayerManagerProgress(const PlayerManagerSaveState& state,
                                  PlayerRoster& players);

// Captures the schema-backed PlayerRoster values and requires all other save
// owners explicitly through bindings. No absent HostServer/validity/mining
// state is replaced with an invented default.
[[nodiscard]] PlayerManagerSaveState CapturePlayerManagerSaveSection(
    const PlayerRoster& players, const EquipmentInventory& equipment,
    const PlayerManagerSaveBindings& bindings);

// Starts at P_MGR_SERIALIZE_FLAG, continues through the existing ArenaCache
// prefix parser and the three trailing typed documents, and must end at EOF.
[[nodiscard]] GameSaveAfterInventoryState ReadGameSaveAfterInventory(
    NativeGameSaveArchiveReader& input);
void WriteGameSaveAfterInventory(
    NativeGameSaveArchiveBuffer& output,
    const GameSaveAfterInventoryState& state);

}  // namespace pal4::portable
