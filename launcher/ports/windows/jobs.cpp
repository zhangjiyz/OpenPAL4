#include "jobs.h"
#include "data_export.h"
#include "update_install.h"
#include "launcher/core/update/update_sources.h"
#include "launcher/core/integrity/data_sha256.h"
#include "hd_ui.h"
#include <windows.h>
#include <winhttp.h>
#include <algorithm>
#include <array>
#include <exception>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <thread>
#include <vector>

#ifndef PAL4_LAUNCHER_VERSION
#define PAL4_LAUNCHER_VERSION ""
#endif
#ifndef PAL4_CORE_VERSION
#define PAL4_CORE_VERSION ""
#endif
namespace pal4::sdl_game::windows {
std::wstring Wide(std::string_view s) {
    if (s.empty())
        return {};
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), nullptr, 0);
    if (!n)
        throw std::runtime_error("invalid UTF-8");
    std::wstring out(n, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), out.data(), n);
    return out;
}
namespace {
void CheckCancelled(const Worker &worker) {
    if (worker.cancelled)
        throw std::runtime_error("download cancelled");
}
struct Internet {
    HINTERNET h{};
    explicit Internet(HINTERNET v) : h(v) {
        if (!h)
            throw std::runtime_error("network request failed");
    }
    ~Internet() {
        if (h)
            WinHttpCloseHandle(h);
    }
};
std::optional<std::vector<unsigned char>>
FetchUrl(const std::string &source, std::uint64_t limit, const update::Sink &sink, const Worker &worker) {
    CheckCancelled(worker);
    Internet session(
        WinHttpOpen(L"OpenPAL4 launcher", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0));
    WinHttpSetTimeouts(session.h, 5000, 5000, 10000, 10000);
    const auto origin = Wide(source);
    auto url = origin;
    for (unsigned redirects = 0; redirects <= 1; ++redirects) {
        CheckCancelled(worker);
        const auto slash = url.find(L'/', 8);
        if (!url.starts_with(L"https://") || slash == url.npos)
            throw std::runtime_error("invalid update source");
        const auto host = url.substr(8, slash - 8), p = url.substr(slash);
        Internet connection(WinHttpConnect(session.h, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0));
        Internet request(WinHttpOpenRequest(connection.h, L"GET", p.c_str(), nullptr, WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
        DWORD disabled = WINHTTP_DISABLE_REDIRECTS;
        if (!WinHttpSetOption(request.h, WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof(disabled)))
            throw std::runtime_error("cannot disable automatic redirects");
        if (!WinHttpSendRequest(request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0,
                                0) ||
            !WinHttpReceiveResponse(request.h, nullptr))
            throw std::runtime_error("HTTPS request failed");
        DWORD status = 0, size = sizeof(status);
        if (!WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr,
                                 &status, &size, nullptr))
            throw std::runtime_error("update server status missing");
        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            if (redirects)
                throw std::runtime_error("too many update redirects");
            DWORD bytes = 0;
            WinHttpQueryHeaders(request.h, WINHTTP_QUERY_LOCATION, nullptr, nullptr, &bytes, nullptr);
            if (!bytes || bytes > 16384)
                throw std::runtime_error("invalid update redirect");
            url.assign(bytes / sizeof(wchar_t), L'\0');
            if (!WinHttpQueryHeaders(request.h, WINHTTP_QUERY_LOCATION, nullptr, url.data(), &bytes, nullptr))
                throw std::runtime_error("missing update redirect");
            while (!url.empty() && url.back() == L'\0')
                url.pop_back();
            if (!update::TrustedRedirect(origin, url))
                throw std::runtime_error("untrusted update redirect");
            continue;
        }
        if (!sink && status == 404)
            return std::nullopt; // No published release for this channel yet.
        if (status != 200)
            throw std::runtime_error("更新服务器 HTTP " + std::to_string(status));
        std::vector<unsigned char> result;
        std::array<unsigned char, 65536> block{};
        DWORD got = 0;
        std::uint64_t total = 0;
        do {
            CheckCancelled(worker);
            if (!WinHttpReadData(request.h, block.data(), DWORD(block.size()), &got))
                throw std::runtime_error("update download failed");
            total += got;
            if (total > limit)
                throw std::runtime_error("update exceeds declared size");
            if (sink)
                sink(block.data(), got);
            else
                result.insert(result.end(), block.begin(), block.begin() + got);
        } while (got);
        return result;
    }
    throw std::runtime_error("update redirect failed");
}
} // namespace

namespace update {
bool TrustedRedirect(std::wstring_view origin, std::wstring_view target) {
    if (target.find_first_of(L"#\\") != target.npos ||
        std::any_of(target.begin(), target.end(), [](wchar_t c) { return c <= 32 || c == 127; }))
        return false;
    // Compare the entire authority, including the final slash. Signed CDN
    // queries are opaque and must never become another mirror's input.
    return (origin.starts_with(L"https://cnb.cool/") && target.starts_with(L"https://asset.cnb.cool/")) ||
           (origin.starts_with(L"https://github.com/") &&
            (target.starts_with(L"https://release-assets.githubusercontent.com/") ||
             target.starts_with(L"https://objects.githubusercontent.com/")));
}

Result Check(Worker &worker, const Fetch &fetch) {
    const std::string_view portVersion = PAL4_LAUNCHER_VERSION;
    if (portVersion.empty())
        throw std::runtime_error("Windows update version not configured");
    std::exception_ptr failure;
#if defined(_M_ARM64) || defined(__aarch64__)
    constexpr auto channel = "windows-arm64";
    constexpr auto platform = pal4::launcher::Platform::windows_arm64;
#else
    constexpr auto channel = "windows";
    constexpr auto platform = pal4::launcher::Platform::windows;
#endif
    for (const auto &url : pal4::launcher::updates::Manifests(std::string(channel) + "-release")) {
        CheckCancelled(worker);
        try {
            auto data = fetch(url, 4096, {}, worker);
            CheckCancelled(worker);
            if (!data)
                continue;
            if (data->empty())
                throw std::runtime_error("empty update manifest");
            Result result;
            result.manifest = pal4::launcher::ParseManifest(
                {reinterpret_cast<const char *>(data->data()), data->size()}, platform);
            result.available = pal4::launcher::UpdateAvailable(result.manifest, portVersion, PAL4_CORE_VERSION);
            return result;
        } catch (const std::exception &) {
            CheckCancelled(worker);
            failure = std::current_exception();
        }
    }
    if (failure)
        std::rethrow_exception(failure);
    Result result;
    result.unpublished = true;
    return result;
}

Result Download(const pal4::launcher::UpdateManifest &m, Worker &worker, const Fetch &fetch,
                const std::filesystem::path &dir) {
    std::filesystem::create_directories(dir);
    const auto target = dir / Wide(m.file);
    auto partial = target;
    partial += L"." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetCurrentThreadId()) +
               L".part";
    const auto sources = pal4::launcher::updates::Assets(m.tag, m.file);
    for (std::size_t attempt = 0; attempt < sources.size(); ++attempt) {
        CheckCancelled(worker);
        worker.done = 0;
        bool retryable = false;
        try {
            std::ofstream out(partial, std::ios::binary | std::ios::trunc);
            if (!out)
                throw std::runtime_error("cannot stage update");
            std::uint64_t count = 0;
            retryable = true;
            fetch(sources[attempt], m.size, [&](const unsigned char *bytes, std::size_t size) {
                CheckCancelled(worker);
                out.write(reinterpret_cast<const char *>(bytes), std::streamsize(size));
                if (!out) {
                    retryable = false;
                    throw std::runtime_error("cannot write update");
                }
                count += size;
                worker.done = count;
            }, worker);
            retryable = false;
            out.flush();
            if (!out)
                throw std::runtime_error("cannot flush update");
            out.close();
            std::ifstream staged(partial, std::ios::binary);
            if (!staged)
                throw std::runtime_error("cannot read staged update");
            pal4::launcher::DataSha256 digest;
            std::array<char, 65536> block{};
            std::uint64_t verified = 0;
            while (staged) {
                CheckCancelled(worker);
                staged.read(block.data(), block.size());
                const auto size = staged.gcount();
                if (size > 0) {
                    digest.Update(block.data(), static_cast<std::size_t>(size));
                    verified += size;
                }
            }
            if (!staged.eof() || staged.bad())
                throw std::runtime_error("cannot verify staged update");
            if (!pal4::launcher::VerifiedPayload(m, verified, digest.Finish())) {
                retryable = true;
                throw std::runtime_error("update SHA-256 or size mismatch");
            }
            staged.close();
            CheckCancelled(worker);
            if (!MoveFileExW(partial.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
                throw std::runtime_error("cannot finalize update");
            Result result;
            result.staged = target;
            return result;
        } catch (...) {
            std::error_code ignored;
            std::filesystem::remove(partial, ignored);
            CheckCancelled(worker);
            if (!retryable || attempt + 1 == sources.size())
                throw;
        }
    }
    throw std::runtime_error("no update source");
}
} // namespace update
namespace {

template <class T> std::shared_ptr<Worker> Launch(T task) {
    auto worker = std::make_shared<Worker>();
    std::thread([worker, task = std::move(task)] {
        try {
            task(*worker);
        } catch (const std::exception &e) {
            worker->error = e.what();
        }
        worker->finished.store(true, std::memory_order_release);
    }).detach();
    return worker;
}
} // namespace

std::shared_ptr<Worker> CheckAsync() {
    return Launch([](Worker &worker) { worker.result = update::Check(worker, FetchUrl); });
}
std::shared_ptr<Worker> DownloadAsync(const pal4::launcher::UpdateManifest &manifest) {
    return Launch([manifest](Worker &worker) {
        const auto dir = std::filesystem::temp_directory_path() / L"OpenPAL4-updates";
        worker.result = update::Download(manifest, worker, FetchUrl, dir);
    });
}
void DownloadHdUi(const std::filesystem::path &target, Worker &worker) {
    namespace fs = std::filesystem;
    if (target.empty())
        throw std::runtime_error("无法定位当前用户的高清界面目录");
    if (fs::exists(target))
        throw std::runtime_error("高清界面目录不完整，请先移走该目录后重试。");
    const auto manifest = hd_ui::Manifest();
    const auto dir = target.parent_path();
    const auto staged = update::Download(manifest, worker, FetchUrl, dir).staged;
    std::error_code ignored;
    try {
        CheckCancelled(worker);
        InstallHdUi(staged, manifest, target);
    } catch (...) {
        fs::remove(staged, ignored);
        throw;
    }
    fs::remove(staged, ignored);
}

std::shared_ptr<Worker> InstallHdUiAsync(std::filesystem::path target) {
    return Launch([target = std::move(target)](Worker &worker) { DownloadHdUi(target, worker); });
}
std::shared_ptr<Worker> ExportAsync(ExportRequest request) {
    return Launch([request = std::move(request)](Worker &worker) { ExportPackage(request, worker); });
}
std::shared_ptr<Worker> ImportAsync(std::filesystem::path package, std::filesystem::path save,
                                    bool overwrite) {
    return Launch([package = std::move(package), save = std::move(save), overwrite](Worker &worker) {
        std::ifstream input(package, std::ios::binary);
        if (!input)
            throw std::runtime_error("无法打开存档包");
        pal4::launcher::DataLocations locations;
        locations.root = save.parent_path();
        locations.saveDirectory = save;
        worker.imported = pal4::launcher::ImportSavePackage(locations, input, overwrite);
    });
}
} // namespace pal4::sdl_game::windows
