#include "jobs.h"
#include "launcher/core/integrity/data_sha256.h"
#include <windows.h>
#include <winhttp.h>
#include <algorithm>
#include <array>
#include <cwctype>
#include <fstream>
#include <optional>
#include <regex>
#include <stdexcept>
#include <thread>
#include <vector>

#ifndef PAL4_WINDOWS_UPDATE_REPOSITORY
#define PAL4_WINDOWS_UPDATE_REPOSITORY ""
#endif
#ifndef PAL4_LAUNCHER_VERSION
#define PAL4_LAUNCHER_VERSION ""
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
bool ValidRepository(std::string_view s) {
    return !s.empty() && s.find('/') != s.npos && s.find("..") == s.npos &&
           std::all_of(s.begin(), s.end(), [](unsigned char c) {
               return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                      c == '/' || c == '-' || c == '_' || c == '.';
           });
}
std::wstring RegexQuote(std::wstring_view value) {
    std::wstring out;
    for (wchar_t c : value) {
        if (std::wstring_view(L"\\.^$|()[]{}*+?").find(c) != std::wstring_view::npos)
            out += L'\\';
        out += c;
    }
    return out;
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
Fetch(std::wstring_view path, std::uint64_t limit,
      const std::function<void(const unsigned char *, std::size_t)> &sink = {}) {
    Internet session(
        WinHttpOpen(L"OpenPAL4 launcher", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0));
    WinHttpSetTimeouts(session.h, 5000, 5000, 10000, 10000);
    std::wstring p(path), host = L"gitee.com";
    const auto repo = Wide(PAL4_WINDOWS_UPDATE_REPOSITORY);
    const bool index = path == ManifestPath(repo);
    const auto filename = p.substr(p.find_last_of(L'/') + 1);
    for (unsigned redirects = 0; redirects <= 3; ++redirects) {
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
            if (redirects == 3)
                throw std::runtime_error("too many update redirects");
            DWORD bytes = 0;
            WinHttpQueryHeaders(request.h, WINHTTP_QUERY_LOCATION, nullptr, nullptr, &bytes, nullptr);
            if (!bytes || bytes > 16384)
                throw std::runtime_error("invalid update redirect");
            std::wstring url(bytes / sizeof(wchar_t), L'\0');
            if (!WinHttpQueryHeaders(request.h, WINHTTP_QUERY_LOCATION, nullptr, url.data(), &bytes, nullptr))
                throw std::runtime_error("missing update redirect");
            while (!url.empty() && url.back() == L'\0')
                url.pop_back();
            URL_COMPONENTSW u{};
            u.dwStructSize = sizeof(u);
            u.dwHostNameLength = u.dwUrlPathLength = u.dwExtraInfoLength = u.dwUserNameLength =
                u.dwPasswordLength = DWORD(-1);
            if (!WinHttpCrackUrl(url.c_str(), DWORD(url.size()), 0, &u) ||
                u.nScheme != INTERNET_SCHEME_HTTPS || u.nPort != 443 || u.dwUserNameLength ||
                u.dwPasswordLength)
                throw std::runtime_error("untrusted update redirect");
            std::wstring nextHost(u.lpszHostName, u.dwHostNameLength),
                nextPath(u.lpszUrlPath, u.dwUrlPathLength),
                extra(u.lpszExtraInfo ? u.lpszExtraInfo : L"", u.dwExtraInfoLength);
            std::transform(nextHost.begin(), nextHost.end(), nextHost.begin(),
                           [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
            if (extra.find(L'#') != extra.npos)
                throw std::runtime_error("untrusted update redirect fragment");
            bool trusted = false;
            if (index)
                trusted = TrustedManifestRedirect(repo, nextHost, nextPath);
            else if (nextHost == L"gitee.com")
                trusted = extra.empty() &&
                          std::regex_match(nextPath, std::wregex(L"/" + RegexQuote(repo) +
                                                                 L"/attach_files/[0-9]+/download/" +
                                                                 RegexQuote(filename)));
            else if (nextHost == L"foruda.gitee.com")
                trusted =
                    std::regex_match(nextPath, std::wregex(L"/attach_file/[0-9]+/" + RegexQuote(filename),
                                                           std::regex_constants::icase));
            if (!trusted)
                throw std::runtime_error("untrusted update redirect target");
            host = std::move(nextHost);
            p = nextPath + extra;
            continue;
        }
        if (index && status == 404)
            return std::nullopt; // No published release for this channel yet.
        if (status != 200)
            throw std::runtime_error("更新服务器 HTTP " + std::to_string(status));
        std::vector<unsigned char> result;
        std::array<unsigned char, 65536> block{};
        DWORD got = 0;
        std::uint64_t total = 0;
        do {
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
Result CheckUpdate() {
    const std::string repo = PAL4_WINDOWS_UPDATE_REPOSITORY, portVersion = PAL4_LAUNCHER_VERSION;
    if (!ValidRepository(repo) || portVersion.empty())
        throw std::runtime_error("Windows update repository/version not configured");
    auto data = Fetch(ManifestPath(Wide(repo)), 4096);
    Result r;
    if (!data) {
        r.unpublished = true;
        return r;
    }
    r.manifest = pal4::launcher::ParseManifest(
        std::string_view(reinterpret_cast<const char *>(data->data()), data->size()),
        pal4::launcher::Platform::windows);
    r.available = pal4::launcher::NewerVersion(r.manifest.version, portVersion);
    return r;
}
Result Download(const pal4::launcher::UpdateManifest &m, Worker &worker) {
    wchar_t temp[MAX_PATH]{};
    if (!GetTempPathW(MAX_PATH, temp))
        throw std::runtime_error("temporary directory unavailable");
    const auto dir = std::filesystem::path(temp) / L"OpenPAL4-updates";
    std::filesystem::create_directories(dir);
    const auto target = dir / Wide(m.file);
    auto partial = target;
    partial += L"." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetCurrentThreadId()) +
               L".part";
    try {
        std::ofstream out(partial, std::ios::binary | std::ios::trunc);
        if (!out)
            throw std::runtime_error("cannot stage update");
        std::uint64_t count = 0;
        Fetch(L"/" + Wide(PAL4_WINDOWS_UPDATE_REPOSITORY) + L"/releases/download/" + Wide(m.tag) + L"/" +
                  Wide(m.file),
              m.size, [&](const unsigned char *bytes, std::size_t size) {
                  if (worker.cancelled)
                      throw std::runtime_error("download cancelled");
                  out.write(reinterpret_cast<const char *>(bytes), std::streamsize(size));
                  if (!out)
                      throw std::runtime_error("cannot write update");
                  count += size;
                  worker.done = count;
              });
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
            if (worker.cancelled)
                throw std::runtime_error("download cancelled");
            staged.read(block.data(), block.size());
            const auto size = staged.gcount();
            if (size > 0) {
                digest.Update(block.data(), static_cast<std::size_t>(size));
                verified += size;
            }
        }
        if (!staged.eof() || !pal4::launcher::VerifiedPayload(m, verified, digest.Finish()))
            throw std::runtime_error("update SHA-256 or size mismatch");
        staged.close();
        if (worker.cancelled)
            throw std::runtime_error("download cancelled");
        if (!MoveFileExW(partial.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("cannot finalize update");
        Result result;
        result.staged = target;
        return result;
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(partial, ignored);
        throw;
    }
}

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
    return Launch([](Worker &worker) { worker.result = CheckUpdate(); });
}
std::shared_ptr<Worker> DownloadAsync(const pal4::launcher::UpdateManifest &manifest) {
    return Launch([manifest](Worker &worker) { worker.result = Download(manifest, worker); });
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
