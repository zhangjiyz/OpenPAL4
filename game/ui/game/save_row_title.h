#pragma once

#include "core/base/gbk.h"
#include "core/resources/original_database.h"
#include "core/saves/save_catalog.h"
#include <span>
#include <stdexcept>

namespace pal4::portable {
// The prefix label is presentation data, not the key used to load the arena.
// Keep the original C-string boundary; never reinterpret the rest of the DAT.
inline std::string SaveRowTitle(SaveSlotSummary& row,
                                std::span<const OriginalSceneDefinition> scenes) {
    const auto& summary=row.header.value();
    const std::string_view marker(summary.marker.c_str());
    try {
        return DecodeGbk(marker);
    } catch (const std::runtime_error&) {
        // A foreign or damaged label must not invalidate the other nine rows
        // or make a readable slot look empty (and eligible for overwrite).
        row.problem=SaveSlotProblem::invalid_title;
        for (const auto& scene : scenes)
            if (scene.id == summary.header.arena_record_id) return scene.title;
        return {};
    }
}
} // namespace pal4::portable
