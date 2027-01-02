#pragma once
#include "launcher/core/update/update_manifest.h"
#include "launcher/core/import/data_import.h"
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace pal4::sdl_game::windows {
struct Result {
    pal4::launcher::UpdateManifest manifest;
    std::filesystem::path staged;
    bool available{}, unpublished{};
};
struct Worker {
    std::atomic<bool> finished{}, cancelled{};
    std::atomic<std::uint64_t> done{};
    Result result;
    pal4::launcher::DataImportResult imported;
    std::string error;
    std::mutex statusMutex;
    std::string status;
};

namespace update {
using Sink = std::function<void(const unsigned char *, std::size_t)>;
// An empty optional denotes a missing manifest (404); other failures throw.
using Fetch = std::function<std::optional<std::vector<unsigned char>>(
    const std::string &, std::uint64_t, const Sink &, const Worker &)>;
bool TrustedRedirect(std::wstring_view origin, std::wstring_view target);
Result Check(Worker &, const Fetch &);
Result Download(const pal4::launcher::UpdateManifest &, Worker &, const Fetch &,
                const std::filesystem::path &directory);
} // namespace update

std::wstring Wide(std::string_view text);
std::shared_ptr<Worker> CheckAsync();
std::shared_ptr<Worker> DownloadAsync(const pal4::launcher::UpdateManifest &manifest);
std::shared_ptr<Worker> InstallHdUiAsync(std::filesystem::path target);
std::shared_ptr<Worker> ImportAsync(std::filesystem::path package, std::filesystem::path save,
                                    bool overwrite);
} // namespace pal4::sdl_game::windows
