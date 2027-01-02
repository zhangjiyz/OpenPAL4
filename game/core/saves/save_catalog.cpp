#include "core/saves/save_catalog.h"
#include <stdexcept>
namespace pal4::portable {
SaveSlotSummary SaveCatalog::ReadSlot(std::int32_t slot) const {
    if(slot<0 || slot>=static_cast<std::int32_t>(slots_per_page*pages))
        throw std::out_of_range("save slot outside menu range");
    pal4::NativeGameSaveSummaryReader reader;SaveSlotSummary result;result.slot=slot;
    result.header=reader.ReadSlot(root_,slot);
    if(!result.header){
        result.error=reader.LastError();
        // A missing slot is normal; a present but unreadable file still
        // belongs to the player and must not be treated as a free slot.
        std::error_code error;
        if(std::filesystem::exists(root_/"save"/(std::to_string(slot)+".dat"),error) || error)
            result.problem=SaveSlotProblem::unreadable;
    }
    return result;
}
std::array<SaveSlotSummary,SaveCatalog::slots_per_page> SaveCatalog::ReadPage(unsigned page) const {
    if(page>=pages)throw std::out_of_range("save page outside menu range");
    std::array<SaveSlotSummary,slots_per_page> rows;
    // Same slot mapping as LoadWindowSaveList::Populate (IDA447AB0).
    for(unsigned row=0;row<rows.size();++row)rows[row]=ReadSlot(static_cast<std::int32_t>(page*slots_per_page+row));
    return rows;
}
}
