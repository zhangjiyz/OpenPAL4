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
enum CapturePhase : LONG { Empty, Writing, Retry, Saved };
struct CaptureState {
    LPTOP_LEVEL_EXCEPTION_FILTER previous{};
    LONG phase{};
    wchar_t file[MAX_PATH]{}, temporary[MAX_PATH]{};
    Record record;
} state;

// Do not send arbitrary exception text: it can include local paths or game data.
const char *FailureKind(std::string_view error) noexcept {
    // These labels describe the observed exception, not its underlying cause.
    // Standard-library messages are deliberately not attributed to game subsystems.
    if (error == "invalid map<K, T> key" || error == "map::at:  key not found" || error == "map::at")
        return "map at missing key";
    if (error == "invalid unordered_map<K, T> key" || error == "unordered_map::at: key not found" ||
        error == "unordered_map::at") return "unordered map at missing key";
    if (error.starts_with("OpenAL operation failed: alGenSources AL_OUT_OF_MEMORY "))
        return "OpenAL source allocation out of memory";
    if (error.starts_with("OpenAL operation failed: alGenSources ")) return "OpenAL source allocation";
    if (error == "Combat EAST_F zero requires skill cleanup") return "Combat EAST_F cleanup";
    if (error == "Combat game property is outside the live model state: CA_RAGE" ||
        error == "Combat script binding has no live model field: CA_RAGE" ||
        error == "Combat script binding is outside the live model state: CA_RAGE" ||
        error == "Combat script binding mutation is not bound: CA_RAGE") return "Combat CA_RAGE binding";
    if (error == "Combat script binding has no live model field: EAST_F" ||
        error == "Combat script binding is outside the live model state: EAST_F" ||
        error == "Combat script binding mutation is not bound: EAST_F") return "Combat EAST_F binding";
    if (error == "invalid Combat current stat" || error == "invalid Combat Player current stat" ||
        error == "invalid Combat monster current stat" || error == "unsupported Combat Player current-stat update" ||
        error == "unsupported Combat monster current-stat update") return "Combat current stat";
    if (error == "invalid or truncated CP936 lead" || error == "invalid CP936 trail" ||
        error == "unmapped CP936 pair" || error == "Unicode character is not representable in CP936")
        return "CP936 conversion";
    if (error == "original jump danger script unavailable" || error == "jump reset requires the original jump owner" ||
        error == "jump actor resource unavailable" || error == "jump actor sphere unavailable" ||
        error == "jump preview renderer is unavailable" || error == "jump audio retired" ||
        error == "jump scene spatial listener is not bound" || error == "jump landing spatial sample owner is not bound" ||
        error == "jump could not queue original danger script") return "jump runtime";
    if (error == "missing generated UI resource: sprites.txt") return "missing UI sprites.txt";
    if (error.starts_with("missing generated UI resource:")) return "missing UI resource";
    if (error.starts_with("invalid generated UI catalog:")) return "invalid UI catalog";
    if (error.starts_with("cannot open user ui.cpk")) return "cannot open ui.cpk";
    if (error.starts_with("cannot open Vulkan shader")) return "missing shader";
    if (error.starts_with("filesystem error:")) return "filesystem error";
    if (error.find("Vulkan") != error.npos || error.starts_with("vk")) return "Vulkan";
    if (error.find("CPK") != error.npos || error.find(".cpk") != error.npos ||
        error == "truncated package header") return "game archive";
    return "other";
}
void DescribeFailure(EXCEPTION_RECORD *exception, const char *error, bool presented, int code) noexcept {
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
        std::snprintf(record.description, sizeof(record.description), "SDL player %s (exit %d): %s",
                      presented ? "runtime" : "startup", code, FailureKind(error ? error : ""));
    }
}
bool SaveRecord() noexcept {
    HANDLE file = CreateFileW(state.temporary, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    DWORD written{};
    const bool complete = WriteFile(file, &state.record, sizeof(Record), &written, nullptr) && written == sizeof(Record);
    if (CloseHandle(file) && complete && MoveFileW(state.temporary, state.file))
        return true;
    DeleteFileW(state.temporary);
    return false;
}
void Capture(EXCEPTION_RECORD *exception, const char *error = nullptr, bool presented = false,
             int code = 4) noexcept {
    // Never wait in the exception filter. On an I/O failure the exit-code
    // fallback may retry, but must not replace the original sanitized reason.
    const LONG phase = InterlockedCompareExchange(&state.phase, Writing, Empty);
    if (phase == Empty)
        DescribeFailure(exception, error, presented, code);
    else if (phase != Retry || InterlockedCompareExchange(&state.phase, Writing, Retry) != Retry)
        return;
    InterlockedExchange(&state.phase, SaveRecord() ? Saved : Retry);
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
        const auto temporary = root / (id + L".tmp");
        if (path.native().size() >= MAX_PATH || temporary.native().size() >= MAX_PATH)
            return;
        state = {};
        wcscpy_s(state.file, path.c_str());
        wcscpy_s(state.temporary, temporary.c_str());
        std::snprintf(state.record.version, sizeof(state.record.version), "%s", version);
        state.previous = SetUnhandledExceptionFilter(Filter);
        active_ = true;
    } catch (...) {
        // A read-only profile must never block the game.
    }
}
CrashCapture::~CrashCapture() {
    if (active_) {
        SetUnhandledExceptionFilter(state.previous);
        // An exception caught in the host itself has no exit-code fallback.
        if (InterlockedCompareExchange(&state.phase, Writing, Retry) == Retry)
            InterlockedExchange(&state.phase, SaveRecord() ? Saved : Retry);
    }
}
void CrashCapture::RuntimeFailure(const char *error, bool presented, int code) const noexcept {
    if (active_)
        Capture(nullptr, error, presented, code);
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
