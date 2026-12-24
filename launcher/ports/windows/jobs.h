#pragma once
#include "launcher/core/update/update_manifest.h"
#include "launcher/core/import/data_import.h"
#include <atomic>
#include <memory>

namespace pal4::sdl_game::windows {
inline std::wstring ManifestPath(const std::wstring &repository) {
    return L"/" + repository + L"/raw/updates/windows.json";
}
inline bool TrustedManifestRedirect(const std::wstring &repository, std::wstring_view host,
                                    std::wstring_view path) {
    return host == L"raw.giteeusercontent.com" && path == ManifestPath(repository);
}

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
};

std::wstring Wide(std::string_view text);
std::shared_ptr<Worker> CheckAsync();
std::shared_ptr<Worker> DownloadAsync(const pal4::launcher::UpdateManifest &manifest);
std::shared_ptr<Worker> ImportAsync(std::filesystem::path package, std::filesystem::path save,
                                    bool overwrite);
} // namespace pal4::sdl_game::windows
