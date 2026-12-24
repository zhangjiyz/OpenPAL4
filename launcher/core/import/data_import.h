#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <istream>
#include <string>
#include <string_view>

namespace pal4::launcher {
struct DataLocations {
    std::filesystem::path root;          // contains gamedata and mods
    std::filesystem::path saveDirectory; // actual save/ (not necessarily under root)
    // Optional platform NFC check + case fold for non-ASCII components.
    // Existing disk names may need normalizing for matching; new names must
    // already be NFC. Return an empty key for invalid input.
    std::function<std::string(std::string_view, bool fromDisk)> pathKey{};
    // Optional no-replace move for volumes without link/renameat2 support.
    std::function<void(const std::filesystem::path &, const std::filesystem::path &)> publish{};
};
struct DataImportResult {
    unsigned savedSlots{}, skippedSlots{};
};
using DataProgress = std::function<bool(std::uint64_t done, std::uint64_t total)>;

// Checks presence only. Never hashes all installed data on startup.
// Empty iff launchable. Keep diagnostics consistent with the actual gate.
std::string DataReadinessError(const DataLocations &);
bool DataReady(const DataLocations &) noexcept;
// Synchronous, forward-only (e.g. content URI pipe). Returning false from the
// progress callback cancels before publishing. Failure throws std::runtime_error.
DataImportResult ImportDataPackage(const DataLocations &, std::istream &package, bool wantSaves,
                                   const DataProgress &progress = {});
// Standalone .pal4save packages only. No game data or UI is required.
// Existing slots are skipped unless overwrite is explicitly selected.
DataImportResult ImportSavePackage(const DataLocations &, std::istream &package, bool overwrite,
                                   const DataProgress &progress = {});
} // namespace pal4::launcher
