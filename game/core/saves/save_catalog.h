#pragma once
#include "core/saves/native_game_save_summary.h"
#include <array>
namespace pal4::portable {
enum class SaveSlotProblem { none, unreadable, invalid_title };
struct SaveSlotSummary {
    std::int32_t slot{};
    SaveSlotProblem problem{};
    // Marker retains original bytes (normally CP936); UI decodes at its boundary.
    std::optional<pal4::NativeGameSaveSummary> header;
    std::string error;
};
// Read-only metadata. A readable prefix does not prove full-load support.
class SaveCatalog {
public:
    static constexpr unsigned slots_per_page=10,pages=10;
    explicit SaveCatalog(std::filesystem::path game_root):root_(std::move(game_root)){}
    SaveSlotSummary ReadSlot(std::int32_t slot) const;
    std::array<SaveSlotSummary,slots_per_page> ReadPage(unsigned page) const;
private:std::filesystem::path root_;
};
}
