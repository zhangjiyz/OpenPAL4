#pragma once
#include "data_manifest.h"
#include <memory>

namespace pal4::launcher::data_sources {
// Keep the audio scratch lease alive until the last byte has been read.
struct AudioStage;
struct Prepared {
    std::map<std::string, std::filesystem::path> files;
    std::shared_ptr<AudioStage> audio;
    std::uint64_t total{};
};
enum class Purpose { sharing, package };
using Checkpoint = std::function<void(const char *)>;
Prepared Prepare(const DataLocations &, const std::filesystem::path &scratch, bool includeUi,
                 Purpose, const Checkpoint &checkpoint);
data_detail::Manifest Validate(const std::string &, const DataLocations &, Purpose);
void Cleanup(const std::filesystem::path &) noexcept;
#ifdef PAL4_LAN_TESTING
bool TestLease(const std::filesystem::path &);
#endif
} // namespace pal4::launcher::data_sources
