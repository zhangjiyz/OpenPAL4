#pragma once
#include "progress.h"
#include "session.h"
#include "launcher/core/import/data_import.h"

namespace pal4::launcher::lan {
void cleanupAudioStages(const std::filesystem::path &) noexcept;
#ifdef PAL4_LAN_TESTING
bool audioStageSurvivesConcurrentCleanup(const std::filesystem::path &);
#endif
void serveData(Session &, const DataLocations &, const std::filesystem::path &privateDirectory, const Progress &);
void receiveData(Session &, const DataLocations &, const Progress &);
} // namespace pal4::launcher::lan
