#pragma once

#include "launcher/core/import/data_import.h"
#include "progress.h"
#include <map>

namespace pal4::launcher::lan {
// One serialized launcher session. The game and manual imports must be paused.
// Call pull in both directions, refreshing the manifest after the first commit.
class Saves {
  public:
    using Write = std::function<void(const char *, std::size_t)>;
    using Fetch = std::function<void(const std::string &, const Write &)>;
    Saves(const DataLocations &, const std::filesystem::path &stateDir, std::string localDeviceId,
          Progress progress = {});
    std::string manifest();
    // Only files advertised by the most recent manifest() can be requested.
    void send(const std::string &key, const Write &write);
    unsigned pull(const std::string &peerId, const std::string &peerManifest, const Fetch &fetch);

  private:
    struct Offer {
        std::filesystem::path path, dat;
        std::string extension;
        std::uint64_t size;
    };
    std::map<std::string, Offer> offers_;
    Progress progress_;
    DataLocations locations_;
    std::filesystem::path history_;
    std::string id_;
};
} // namespace pal4::launcher::lan
