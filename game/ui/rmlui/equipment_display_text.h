#pragma once

#include "core/base/gbk.h"
#include "core/characters/player_equipment.h"
#include "ui/game/dialog_layout.h"
#include <stdexcept>

namespace pal4::rmlui {

inline std::string_view EquipmentStringField(const portable::EquipmentDefinition& item,
                                             std::string_view key) {
    for (const auto& field : item.fields)
        if (field.name == key)
            if (const auto* text = std::get_if<std::string>(&field.value))
                return *text;
    return {};
}

// Legacy saves preserve the original byte strings. Newer snapshots may use
// UTF-8 even alongside CP936 fields in the same save. Never rewrite the record.
inline std::string EquipmentDisplayText(const portable::EquipmentCatalog& catalog,
                                        std::uint32_t id, std::string_view key, std::string_view value) {
    try {
        (void)portable::DecodeDialogUtf8(value);
        return std::string(value);
    } catch (const std::invalid_argument&) {
        try {
            return portable::DecodeGbk(value);
        } catch (const std::runtime_error&) {
            // Only a malformed per-instance string may fall back. The original
            // table was decoded strictly at load time. A forge enchantment is
            // instance-specific: never claim the base item's enchantment.
            if (key == "EA_LING_INFO") return {};
            const auto original = catalog.definitions.find(id);
            if (original != catalog.definitions.end()) {
                const auto text = EquipmentStringField(original->second, key);
                if (!text.empty()) {
                    (void)portable::DecodeDialogUtf8(text);
                    return std::string(text);
                }
            }
            return key == "EA_NAME" ? "#" + std::to_string(id) : std::string{};
        }
    }
}

inline std::string EquipmentDisplayText(const portable::EquipmentCatalog& catalog,
                                        const portable::EquipmentDefinition& item, std::string_view key) {
    return EquipmentDisplayText(catalog, item.id, key, EquipmentStringField(item, key));
}

}  // namespace pal4::rmlui
