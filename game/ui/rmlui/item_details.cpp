#include "item_details.h"
#include "equipment_display_text.h"
#include "equipment_level.h"
#include "core/characters/player_equipment.h"
#include "core/inventory/portable_trade.h"
#include "core/resources/original_database.h"
#include "core/session/game_data_equipment_attribute_description.h"
#include "core/session/game_session.h"
#include <algorithm>
#include <stdexcept>
#include <string_view>

namespace pal4::sdl_game {
namespace {
using namespace portable;

// The trade page uses plain labels, not the original FormatEditbox. Preserve
// its line breaks and visible text without exposing OIRAMLOOK style commands.
std::string Plain(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    while (!text.empty()) {
        const auto start = text.find('<');
        result += text.substr(0, start);
        if (start == text.npos)
            break;
        text.remove_prefix(start);
        const auto end = text.find('>');
        if (end == text.npos) {
            result += text;
            break;
        }
        const auto token = text.substr(1, end - 1);
        const auto tag = token.substr(0, token.find_first_of(" /\t\r\n"));
        if (tag == "br")
            result += '\n';
        else if (token.empty() || (token.front() != '/' && (token.front() < 'a' || token.front() > 'z'))) {
            result += '<';
            text.remove_prefix(1);
            continue;
        }
        text.remove_prefix(end + 1);
    }
    return result;
}

template <class T> T Field(const EquipmentDefinition &item, std::string_view name) {
    const auto it =
        std::find_if(item.fields.begin(), item.fields.end(), [&](const auto &f) { return f.name == name; });
    if (it != item.fields.end())
        if (auto value = std::get_if<T>(&it->value))
            return *value;
    return {};
}

// Supply the original 0x4d2d20 formatter with the typed equipment image, not
// with a live 32-bit pointer or a second copy of its label/percentage rules.
class Attributes final : public IGameDataEquipmentAttributeDescriptionRuntime {
    const ChapterHost &host;
    const EquipmentDefinition &item;
    std::string result;
    std::uint32_t IndexedValue(std::uint32_t, std::uint32_t index) override {
        return item.stats.core.at(index);
    }
    std::uint32_t ReadWord(std::uint32_t offset) override {
        if (offset == 380)
            return Field<std::uint32_t>(item, "EA_LING_CAPACITY");
        if (offset == 388)
            return Field<std::uint32_t>(item, "EA_FORGE_POTENTIAL");
        const auto i = offset / 4;
        if (i >= 31)
            return item.stats.elements.at(i - 31);
        return item.stats.attack.at(i - 13);
    }
    std::uint8_t ReadByte(std::uint32_t offset) override { return static_cast<std::uint8_t>(ReadWord(offset)); }
    float ReadFloat(std::uint32_t offset) override {
        const auto i = offset / 4;
        if (i >= 25)
            return item.stats.extract.at(i - 25);
        if (i >= 19)
            return item.stats.react.at(i - 19);
        return item.stats.rates.at(i - 9);
    }
    std::string Label(std::uint32_t key) override { return host.interaction_text.at(key); }
    void CopyDescription(std::uint32_t, const std::string &text) override { result = Plain(text); }

  public:
    Attributes(const ChapterHost &h, const EquipmentDefinition &definition) : host(h), item(definition) {}
    std::string Build() {
        (void)GameDataEquipmentAttributeDescription::Build(0, 0, *this);
        if (result.ends_with(' '))
            result.pop_back();
        return std::move(result);
    }
};

const EquipmentDefinition *Equipment(const ChapterHost &host, const TradeView &view, const TradeRow &row) {
    if (view.buying) {
        const auto it = host.equipment_catalog.definitions.find(row.id);
        return it == host.equipment_catalog.definitions.end() ? nullptr : &it->second;
    }
    if (!host.player_equipment)
        return nullptr;
    for (const auto &item : host.player_equipment->Instances())
        if (item.sequence == row.sequence && item.definition == row.id)
            return &item.snapshot;
    return nullptr;
}

void Recipe(ItemDetails &out, const ChapterHost &host, const TradeRow &row) {
    if (!host.forge_prescriptions || row.subtype >= 3)
        return;
    const auto &table = *host.forge_prescriptions;
    const auto column = [&](std::string_view name) {
        const auto found = std::find_if(table.fields.begin(), table.fields.end(),
                                        [&](const auto &field) { return field.name == name; });
        return static_cast<std::size_t>(found - table.fields.begin());
    };
    const auto id = column("ID");
    for (const auto &record : table.rows) {
        if (id >= record.size() || std::get<std::uint32_t>(record[id]) != row.id)
            continue;
        const auto text = [&](std::string_view name) {
            const auto index = column(name);
            return index < record.size() ? Plain(std::get<std::string>(record[index])) : std::string{};
        };
        out.description = text("PRA_DESCRIPTION");
        if (row.subtype == 0) {
            const auto product = host.equipment_catalog.definitions.find(row.product_id);
            if (product != host.equipment_catalog.definitions.end())
                out.properties = Attributes(host, product->second).Build();
        } else
            out.properties = text("PRA_PROPERTY");
        out.type = row.subtype;
        out.model = "zza";
        out.texture = "ZZA" + std::to_string(row.subtype + 1);
        return;
    }
}
} // namespace

ItemDetails DescribeEquipment(const portable::ChapterHost &host, const portable::EquipmentDefinition &item) {
    ItemDetails out;
    out.equipment = &item;
    const auto text = [&](std::string_view key) {
        return rmlui::EquipmentDisplayText(host.equipment_catalog, item, key);
    };
    out.description = Plain(text("EA_DESCRIPTION"));
    out.properties = Attributes(host, item).Build();
    const auto extra = Plain(text("EA_LING_INFO"));
    if (!extra.empty())
        out.properties += "\n(" + extra + ")";
    out.model = text("EA_MODEL");
    out.texture = text("EA_TEXTURE");
    out.type = item.type;
    return out;
}

ItemDetails DescribeStoreItem(const portable::ChapterHost &host, const portable::TradeView &view,
                                   const portable::TradeRow &row) {
    ItemDetails out;
    if (view.category == 0) {
        const auto *item = Equipment(host, view, row);
        if (!item)
            return out;
        return DescribeEquipment(host, *item);
    } else if (view.category == 1) {
        if (!view.buying) {
            if (!host.inventory)
                return out;
            const auto record = host.inventory->FindSequence(row.sequence);
            if (!record || record->id != row.id)
                return out;
        }
        const auto item = host.property_catalog.find(row.id);
        if (item == host.property_catalog.end())
            return out;
        const auto &property = item->second;
        out.description = Plain(property.description);
        out.properties = Plain(property.property);
        out.model = property.model;
        out.texture = property.texture;
        out.type = property.category;
    } else if (view.category == 2 && view.buying)
        Recipe(out, host, row);
    return out;
}
StoreSelection DescribeStoreSelection(const portable::ChapterHost &host, const portable::TradeView &view, int row) {
    StoreSelection out;
    ItemDetails info;
    if (row >= 0 && static_cast<std::size_t>(row) < view.rows.size())
        info = DescribeStoreItem(host, view, view.rows[row]);
    out.description = std::move(info.description);
    out.properties = std::move(info.properties);
    out.preview = {info.type, std::move(info.model), std::move(info.texture), info.equipment != nullptr};
    if (view.category != 0 || !host.players.Prepared())
        return out;
    const auto &players = host.players.Slots();
    out.alternate_portraits = players[0].name == "102";
    for (unsigned role = 0; role < players.size(); ++role) {
        const auto &player = players[role];
        if (!player.inventory_enabled)
            continue;
        auto &member = out.party[out.count++];
        member.role = role;
        member.level = player.progress.level;
        if (!info.equipment || info.type >= host.equipment_catalog.classes.size())
            continue;
        const auto required = rmlui::RequiredLevel(*info.equipment, role);
        const auto category = host.equipment_catalog.classes[info.type];
        if (required <= 0 || player.progress.level < required || category > 4)
            continue;
        member.eligible = true;
        // Match PlayerEquipment's replacement rule. Core 武/防/速/运/灵 are
        // additive; unchanged slots and base stats cancel without an equip.
        const auto slot = category < 4 ? category : (player.equipment[4] && !player.equipment[5] ? 5u : 4u);
        const auto old = player.equipment[slot];
        const portable::EquipmentDefinition *previous = nullptr;
        if (old && host.player_equipment)
            for (const auto &instance : host.player_equipment->Instances())
                if (instance.sequence == old) {
                    previous = &instance.snapshot;
                    break;
                }
        for (unsigned i = 0; i < member.difference.size(); ++i) {
            const auto before = previous ? previous->stats.core[3+i] : 0u;
            member.difference[i] = std::bit_cast<std::int32_t>(info.equipment->stats.core[3+i] - before);
        }
    }
    return out;
}
} // namespace pal4::sdl_game
