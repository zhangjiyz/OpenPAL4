#include "core/characters/player_manager_equipment_restore.h"

#include "core/characters/native_player_field_schema.h"
#include "core/characters/player_manager_owned_state_restore.h"
#include "core/saves/save_validation.h"

#include <algorithm>
#include <set>
#include <stdexcept>

namespace pal4::portable {
namespace {

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void ValidatePlayerFields(const PlayerRoleSaveState& role,
                          const std::vector<NativePlayerBasicField>& schema) {
    Require(role.player_fields.size() == schema.size(),
            "saved Player equipment field set is incomplete");
    std::set<std::string> names;
    for (const auto& value : role.player_fields)
        Require(names.insert(value.name).second,
                "saved Player equipment fields have duplicate names");
    for (const auto& descriptor : schema) {
        const auto found = std::find_if(role.player_fields.begin(),
            role.player_fields.end(), [&](const auto& value) {
                return value.name == descriptor.name;
            });
        Require(found != role.player_fields.end() &&
                    found->type == descriptor.type,
                "saved Player equipment field differs from its schema");
        if (descriptor.type == 1u)
            Require(std::holds_alternative<std::int32_t>(found->value),
                    "saved Player integer has invalid storage");
        else if (descriptor.type == 2u)
            Require(std::holds_alternative<float>(found->value),
                    "saved Player float has invalid storage");
        else if (descriptor.type == 3u)
            Require(std::holds_alternative<std::string>(found->value),
                    "saved Player string has invalid storage");
        else
            throw std::runtime_error("saved Player field has an unsupported type");
    }
}

const BinaryXmlAttribute& FindField(
    const PlayerRoleSaveState& role, const std::string_view name,
    const std::uint32_t type) {
    const auto found = std::find_if(role.player_fields.begin(),
        role.player_fields.end(), [name](const auto& value) {
            return value.name == name;
        });
    Require(found != role.player_fields.end() && found->type == type,
            "saved ERES/vital field is missing or mistyped");
    return *found;
}

struct EquipmentBindings {
    std::array<std::array<std::string,6>,4> slot_text;
    std::array<std::array<std::int32_t,2>,4> hp_mp{};
    std::array<std::uint32_t,4> party_priority{};
};

EquipmentBindings ReadEquipmentBindings(
    const PlayerManagerSaveState& state, const std::vector<EquipmentInstance>& stock) {
    const auto schema = NativePlayerFieldSchema::Build();
    EquipmentBindings bindings;
    const auto priority_field = std::find_if(schema.begin(), schema.end(),
        [](const auto& field) { return field.slot_offset == 0x8f0u; });
    Require(priority_field != schema.end() && priority_field->type == 1u,
            "Player party-priority field is absent from the shared schema");
    for (std::size_t player = 0u; player < state.roles.size(); ++player) {
        const auto& role = state.roles[player];
        ValidatePlayerFields(role, schema);
        const auto priority = std::get<std::int32_t>(
            FindField(role, priority_field->name, 1u).value);
        Require(priority >= 0 && priority < 4,
                "saved Player party priority is outside the four-slot roster");
        bindings.party_priority[player] = static_cast<std::uint32_t>(priority);
        for (std::uint32_t slot = 0u; slot < 6u; ++slot) {
            const auto offset = 0x920u + slot * 4u;
            const auto descriptor = std::find_if(schema.begin(), schema.end(),
                [offset](const auto& field) {
                    return field.slot_offset == offset;
                });
            Require(descriptor != schema.end() && descriptor->type == 3u,
                    "ERES slot is absent from the shared Player schema");
            bindings.slot_text[player][slot] = std::get<std::string>(
                FindField(role, descriptor->name, 3u).value);
        }
        bindings.hp_mp[player][0] = std::get<std::int32_t>(
            FindField(role, "CA_HP", 1u).value);
        bindings.hp_mp[player][1] = std::get<std::int32_t>(
            FindField(role, "CA_MP", 1u).value);
    }

    // The native ERES callback uses atoi and ignores the EA_NAME suffix. Keep
    // that contract, then require each nonzero sequence to belong to the
    // already-restored inventory owner before changing any Player state.
    const auto sequences = PlayerEquipment::ParseSavedSlotTexts(bindings.slot_text);
    for (const auto& role : sequences)
        for (const auto sequence : role)
            if (sequence != 0u && std::none_of(stock.begin(), stock.end(),
                    [sequence](const auto& item) { return item.sequence == sequence; }))
                throw SaveValidationError(SaveIssue::equipment,
                                          "saved ERES sequence is missing from restored Inventory");
    return bindings;
}

}  // namespace

void ValidatePlayerManagerEquipmentLinks(
    const PlayerManagerSaveState& state, const EquipmentInventory& inventory) {
    (void)ReadEquipmentBindings(state, inventory.Instances());
}

void RestorePlayerManagerEquipmentState(
    const PlayerManagerSaveState& state, PlayerRoster& players,
    PlayerEquipment& equipment) {
    if (!players.Prepared() || players.GraphicsSuspended() ||
        !equipment.OwnsRoster(players))
        throw std::logic_error(
            "ERES restore requires its live prepared PlayerEquipment owner");

    const auto bindings = ReadEquipmentBindings(state, equipment.Instances());
    RestorePlayerManagerProgress(state, players);
    for (std::uint32_t player = 0u; player < bindings.party_priority.size(); ++player)
        players.SetPartyOrder(player, bindings.party_priority[player]);
    RestorePlayerManagerRoleState(state, players);
    equipment.RestoreSavedSlotTexts(bindings.slot_text);
    equipment.ReapplySavedVitals(bindings.hp_mp);
    RestorePlayerManagerCollections(state, players);
}

}  // namespace pal4::portable
