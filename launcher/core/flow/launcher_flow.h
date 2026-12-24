#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>

namespace pal4::launcher {
enum class Phase { Idle, Checking, Downloading, Importing, ReadyToInstall };
struct Update {
    std::string version, notes;
    std::uint64_t size{};
};
struct View {
    Phase phase{Phase::Idle};
    Update update;
    std::string message;
    std::uint64_t done{}, total{};
    bool available{}, details{}, includeSaves{};
};
// Main-thread state machine only. Platforms own workers and marshal snapshots.
class Flow {
    View view_;

  public:
    const View &State() const noexcept { return view_; }
    bool BeginCheck() {
        if (view_.phase != Phase::Idle || view_.details)
            return false;
        view_.phase = Phase::Checking;
        view_.message.clear();
        view_.details = false;
        return true;
    }
    bool FinishCheck(Update update, bool available, std::string error = {}) {
        if (view_.phase != Phase::Checking)
            return false;
        view_.phase = Phase::Idle;
        view_.message = std::move(error);
        if (view_.message.empty()) {
            view_.update = std::move(update);
            view_.available = available;
        }
        return true;
    }
    bool ShowUpdateDetails() {
        if (view_.phase != Phase::Idle || !view_.available)
            return false;
        view_.details = true;
        return true;
    }
    void DismissDetails() {
        if (view_.phase == Phase::Idle)
            view_.details = false;
    }
    bool BeginDownload() {
        if (view_.phase != Phase::Idle || !view_.available || !view_.details)
            return false;
        view_.details = false;
        view_.phase = Phase::Downloading;
        view_.done = 0;
        view_.total = view_.update.size;
        view_.message.clear();
        return true;
    }
    bool BeginImport(bool includeSaves) {
        if ((view_.phase != Phase::Idle && view_.phase != Phase::Checking) || view_.details)
            return false;
        view_.phase = Phase::Importing;
        view_.includeSaves = includeSaves;
        view_.done = view_.total = 0;
        view_.message.clear();
        return true;
    }
    bool ReportProgress(std::uint64_t done, std::uint64_t total) {
        if (view_.phase != Phase::Downloading && view_.phase != Phase::Importing)
            return false;
        view_.done = total ? std::min(done, total) : done;
        view_.total = total;
        return true;
    }
    bool FinishDownload(std::string error = {}) {
        if (view_.phase != Phase::Downloading)
            return false;
        view_.message = std::move(error);
        view_.phase = view_.message.empty() ? Phase::ReadyToInstall : Phase::Idle;
        return true;
    }
    bool FinishImport(std::string error = {}) {
        if (view_.phase != Phase::Importing)
            return false;
        view_.message = std::move(error);
        view_.phase = Phase::Idle;
        return true;
    }
    bool CancelInstall() {
        if (view_.phase != Phase::ReadyToInstall)
            return false;
        view_.phase = Phase::Idle;
        return true;
    }
};
} // namespace pal4::launcher
