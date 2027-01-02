#include "ui/rmlui/equipment_display_text.h"
#include <iostream>

namespace {
void Check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
}

int main() try {
    using namespace pal4;
    using rmlui::EquipmentDisplayText;
    const std::string broken = "\xa1\x40";
    // Same failure as the original equipment UI: invalid UTF-8 followed by
    // a legal CP936 byte range with a zero entry in the strict mapping.
    bool unmapped = false;
    try {
        (void)portable::DecodeGbk(broken);
    } catch (const std::runtime_error& error) {
        unmapped = std::string_view(error.what()) == "unmapped CP936 pair";
    }
    Check(unmapped, "strict decoder must still reject the reproduction pair");

    portable::EquipmentCatalog catalog;
    auto& original = catalog.definitions[42];
    original.id = 42;
    original.fields = {{"EA_NAME", 2, std::string("base name")},
                       {"EA_DESCRIPTION", 2, std::string("base description")},
                       {"EA_MODEL", 2, std::string("model")},
                       {"EA_TEXTURE", 2, std::string("texture")},
                       {"EA_LING_INFO", 2, std::string("base enchantment")}};
    auto item = original;
    for (auto& field : item.fields) field.value = broken;
    Check(EquipmentDisplayText(catalog, item, "EA_NAME") == "base name", "list name fallback");
    Check(EquipmentDisplayText(catalog, 42, "EA_NAME", broken) == "base name", "sale row fallback");
    Check(EquipmentDisplayText(catalog, item, "EA_DESCRIPTION") == "base description", "description fallback");
    Check(EquipmentDisplayText(catalog, item, "EA_MODEL") == "model", "model fallback");
    Check(EquipmentDisplayText(catalog, item, "EA_TEXTURE") == "texture", "texture fallback");
    Check(EquipmentDisplayText(catalog, item, "EA_LING_INFO").empty(), "invented enchantment");
    for (const auto& field : item.fields)
        Check(std::get<std::string>(field.value) == broken, "mutated snapshot");
    Check(EquipmentDisplayText(catalog, 99, "EA_NAME", broken) == "#99", "wrong catalog record");
    const std::string utf8 = "\xe4\xba\x91\xe5\xa4\xa9\xe6\xb2\xb3";
    item.fields[0].value = std::string("\xd4\xc6\xcc\xec\xba\xd3");
    item.fields[1].value = utf8;
    Check(EquipmentDisplayText(catalog, item, "EA_NAME") == utf8, "legacy name lost");
    Check(EquipmentDisplayText(catalog, item, "EA_DESCRIPTION") == utf8, "modern description lost");
    Check(EquipmentDisplayText(catalog, 42, "EA_LING_INFO", "custom") == "custom", "enchantment lost");
    Check(EquipmentDisplayText(catalog, 42, "EA_DESCRIPTION", "").empty(), "empty field replaced");
    std::cout << "Equipment display text checks passed\n";
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
