#pragma once

#include "core/saves/game_data_save.h"
#include "core/saves/recovery_runtime.h"
#include "core/characters/player_manager_save.h"
#include "core/inventory/inventory.h"
#include "core/inventory/equipment_inventory.h"
#include <filesystem>
#include <span>

namespace pal4::portable {
// A fully decoded original archive. No live game owner is changed while
// validating a slot; trailing subsystem payloads remain typed, not disk caches.
struct GameSaveSnapshot {
    std::string marker;
    GameSaveHeader header;
    GameDataSaveState game_data;
    InventorySaveState inventory;
    EquipmentInventorySaveState equipment;
    GameSaveAfterInventoryState after_inventory;
};
GameSaveSnapshot ReadGameSaveSnapshot(const std::filesystem::path& game_root,
    std::int32_t slot, const PropertyCatalog&, const EquipmentCatalog&);
// Includes staging files beside the target which must not be visible as slots.
GameSaveSnapshot ReadGameSaveSnapshotFile(const std::filesystem::path& file,
    const PropertyCatalog&,const EquipmentCatalog&);
// Single game-thread publisher. This private archive never occupies a menu slot.
// Throws for archive failure. False means only the optional runtime overlay failed.
bool PublishRecoveryArchive(const std::filesystem::path& game_root,
    std::span<const std::byte>,const PropertyCatalog&,const EquipmentCatalog&,const RecoveryRuntime&);
}
