#pragma once
#include <cstdint>
#include <memory>
#include <string>
namespace pal4::switch_update {
enum class Phase {
    idle,
    checking,
    available,
    up_to_date,
    downloading,
    ready_to_install,
    installing,
    installed,
    error
};
struct Snapshot {
    Phase phase{Phase::idle};
    std::string versionName, releaseNotes, error, source;
    std::uint64_t received{}, total{};
    bool updateAvailable{};
};
class Client {
  public:
    Client(std::string currentVersion, std::string targetNro, std::string currentCore);
    ~Client();
    Client(const Client &) = delete;
    Client &operator=(const Client &) = delete;
    bool startCheck();
    bool startDownload();
    Snapshot snapshot() const;
    void cancel() noexcept;
    // Empty means install and next-load were scheduled. A nonempty message may
    // also report a successful install that requires a manual restart.
    std::string installAndRestart();

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace pal4::switch_update
