#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace pal4::portable {
struct ChapterHost;
struct TradeView;
struct TradeRow;
struct EquipmentDefinition;
} // namespace pal4::portable

namespace pal4::sdl_game {
struct StorePreview {
    unsigned type{};
    std::string model, texture;
    bool equipment{};
};
struct StoreRoleComparison {
    unsigned role{}, level{};
    bool eligible{};
    std::array<std::int32_t,5> difference{};
};
struct StoreSelection {
    std::string description, properties;
    StorePreview preview;
    std::array<StoreRoleComparison,4> party{};
    unsigned count{};
    bool alternate_portraits{};
};
StoreSelection DescribeStoreSelection(const portable::ChapterHost &, const portable::TradeView &, int row);

struct ItemDetails {
    std::string description, properties;
    // Borrowed for the current presentation pass only. Stock mutations can
    // invalidate the snapshot of a sold item.
    const portable::EquipmentDefinition *equipment{};
    std::string model, texture;
    unsigned type{};
};

ItemDetails DescribeEquipment(const portable::ChapterHost &, const portable::EquipmentDefinition &);
ItemDetails DescribeStoreItem(const portable::ChapterHost &, const portable::TradeView &,
                                   const portable::TradeRow &);
} // namespace pal4::sdl_game
