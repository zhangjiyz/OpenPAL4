#include "crash.h"
#include "launcher/core/crash/crash_report.h"
#include <windows.h>
#include <bcrypt.h>
#include <shlobj.h>
#include <winhttp.h>
#include <cstdio>
#include <fstream>

namespace pal4::sdl_game::windows {
namespace fs = std::filesystem;
namespace {
// Prepare all path and ID information before entering the game. The exception
// handler writes a fixed-size record; JSON/network work happens next launch.
struct Record {
    std::uint64_t millis{};
    char version[48]{}, description[256]{};
};
struct CaptureState {
    LPTOP_LEVEL_EXCEPTION_FILTER previous{};
    LONG reported{};
    wchar_t file[MAX_PATH]{};
    Record record;
} state;

void Capture(EXCEPTION_RECORD *exception) noexcept {
    if (InterlockedExchange(&state.reported, 1))
        return;
    auto &record = state.record;
    FILETIME time{};
    GetSystemTimeAsFileTime(&time);
    record.millis =
        ((std::uint64_t(time.dwHighDateTime) << 32) | time.dwLowDateTime) / 10000 - 11644473600000ULL;
    if (exception) {
        MEMORY_BASIC_INFORMATION memory{};
        const auto address = exception->ExceptionAddress;
        wchar_t name[MAX_PATH]{};
        char module[MAX_PATH] = "unknown";
        if (VirtualQuery(address, &memory, sizeof(memory)) && memory.Type == MEM_IMAGE) {
            const DWORD length =
                GetModuleFileNameW(static_cast<HMODULE>(memory.AllocationBase), name, MAX_PATH);
            if (length && length < MAX_PATH) {
                const auto slash = wcsrchr(name, L'\\');
                const auto base = slash ? slash + 1 : name;
                for (unsigned i = 0; i < MAX_PATH; ++i) {
                    module[i] = base[i] > 127 ? '?' : static_cast<char>(base[i]);
                    if (!base[i])
                        break;
                }
            }
        }
        const auto offset =
            reinterpret_cast<ULONG_PTR>(address) - reinterpret_cast<ULONG_PTR>(memory.AllocationBase);
        std::snprintf(record.description, sizeof(record.description),
                      "Unhandled exception 0x%08lX at %.180s + 0x%llX", exception->ExceptionCode, module,
                      static_cast<unsigned long long>(offset));
    } else {
        std::snprintf(record.description, sizeof(record.description),
                      "Fatal exception caught by SDL player (exit 4)");
    }
    HANDLE file =
        CreateFileW(state.file, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        DWORD written{};
        WriteFile(file, &record, sizeof(record), &written, nullptr);
        CloseHandle(file);
    }
}
LONG WINAPI Filter(EXCEPTION_POINTERS *exception) {
    Capture(exception->ExceptionRecord);
    return state.previous ? state.previous(exception) : EXCEPTION_CONTINUE_SEARCH;
}
struct Http {
    HINTERNET handle;
    ~Http() {
        if (handle)
            WinHttpCloseHandle(handle);
    }
};
} // namespace

fs::path ReportDirectory() {
    wchar_t local[MAX_PATH]{};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, local)))
        return {};
    return fs::path(local) / L"OpenPAL4" / L"windows-vk" / L"reports";
}

CrashCapture::CrashCapture(bool enabled, const char *version, const fs::path &directory) noexcept {
    if (!enabled)
        return;
    try {
        const auto root = directory.empty() ? ReportDirectory() : directory;
        if (root.empty())
            return;
        fs::create_directories(root);
        unsigned char bytes[16]{};
        if (BCryptGenRandom(nullptr, bytes, sizeof(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0)
            return;
        std::wstring id;
        for (auto byte : bytes) {
            id += L"0123456789abcdef"[byte >> 4];
            id += L"0123456789abcdef"[byte & 15];
        }
        const auto path = root / (id + L".pending");
        if (path.native().size() >= MAX_PATH)
            return;
        state = {};
        wcscpy_s(state.file, path.c_str());
        std::snprintf(state.record.version, sizeof(state.record.version), "%s", version);
        state.previous = SetUnhandledExceptionFilter(Filter);
        active_ = true;
    } catch (...) {
        // A read-only profile must never block the game.
    }
}
CrashCapture::~CrashCapture() {
    if (active_)
        SetUnhandledExceptionFilter(state.previous);
}
void CrashCapture::RuntimeFailure() const noexcept {
    if (active_)
        Capture(nullptr);
}

std::optional<PendingCrash> FindCrash(const fs::path &directory) {
    if (directory.empty())
        return {};
    std::error_code ec;
    for (fs::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
        auto path = it->path();
        if (path.extension() != L".pending" || !fs::is_regular_file(it->symlink_status(ec)))
            continue;
        const auto stem = path.stem().wstring();
        if (stem.size() != 32 || stem.find_first_not_of(L"0123456789abcdef") != stem.npos)
            continue;
        const std::string id = path.stem().string();
        std::ifstream file(path, std::ios::binary);
        Record record{};
        if (!file.read(reinterpret_cast<char *>(&record), sizeof(record)) || file.peek() != EOF ||
            !record.millis || !record.version[0] || !record.description[0] ||
            record.version[sizeof(record.version) - 1] || record.description[sizeof(record.description) - 1])
            continue;
        return PendingCrash{path, id,
                            launcher::CrashPayload("windows", record.version, id, record.millis, "native",
                                                   record.description)};
    }
    return {};
}

bool Acknowledge(const PendingCrash &report, std::string_view receipt) {
    if (!launcher::CrashAccepted(receipt, report.id))
        return false;
    std::error_code ec;
    fs::remove(report.file, ec);
    return !ec;
}

bool UploadCrash(const PendingCrash &report) {
    Http session{WinHttpOpen(L"OpenPAL4 launcher", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0)};
    if (!session.handle || !WinHttpSetTimeouts(session.handle, 5000, 5000, 10000, 10000))
        return false;
    Http connection{WinHttpConnect(session.handle, L"pal4.pal4funs.top", INTERNET_DEFAULT_HTTPS_PORT, 0)};
    if (!connection.handle)
        return false;
    const std::wstring route(std::begin(launcher::crashRoute), std::end(launcher::crashRoute) - 1);
    Http request{WinHttpOpenRequest(connection.handle, L"POST", route.c_str(), nullptr, WINHTTP_NO_REFERER,
                                    WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)};
    DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    const auto size = static_cast<DWORD>(report.body.size());
    if (!request.handle ||
        !WinHttpSetOption(request.handle, WINHTTP_OPTION_REDIRECT_POLICY, &redirect, sizeof(redirect)) ||
        !WinHttpSendRequest(request.handle, L"Content-Type: application/json\r\n", -1L,
                            const_cast<char *>(report.body.data()), size, size, 0) ||
        !WinHttpReceiveResponse(request.handle, nullptr))
        return false;
    DWORD status{}, bytes = sizeof(status);
    if (!WinHttpQueryHeaders(request.handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr,
                             &status, &bytes, nullptr) ||
        status != 200)
        return false;
    std::string receipt;
    char block[512];
    do {
        if (!WinHttpReadData(request.handle, block, sizeof(block), &bytes))
            return false;
        receipt.append(block, bytes);
    } while (bytes && receipt.size() <= 4096);
    return receipt.size() <= 4096 && Acknowledge(report, receipt);
}
} // namespace pal4::sdl_game::windows
