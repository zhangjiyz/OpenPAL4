#pragma once
#include "launcher/core/import/data_manifest.h"
#include "launcher/core/update/update_manifest.h"
#include <windows.h>
#include <shlobj.h>

namespace pal4::sdl_game::windows {
namespace hd_ui {
namespace fs = std::filesystem;

struct Pin {
    const char *version;
    std::uint64_t size;
    const char *sha256;
    const char *indexSha256;
};
inline constexpr Pin pin{
#include "hd_ui_pin.inc"
};

inline launcher::UpdateManifest Manifest() {
    launcher::UpdateManifest m;
    m.version = pin.version;
    m.file = "OpenPAL4-HD-UI-" + m.version + ".zip";
    m.tag = "hd-ui-v" + m.version;
    m.size = pin.size;
    m.sha256 = pin.sha256;
    return m;
}

inline fs::path Cache() {
    wchar_t local[MAX_PATH]{};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, local)))
        return {};
    return fs::path(local) / L"OpenPAL4/windows-vk/ui" / ("hd-ui-" + std::string(pin.version));
}

inline fs::path ProgramDirectory() {
    std::wstring exe(32768, 0);
    const auto length = GetModuleFileNameW(nullptr, exe.data(), DWORD(exe.size()));
    if (!length || length >= exe.size())
        return {};
    exe.resize(length);
    return fs::path(exe).parent_path();
}

inline bool Complete(const fs::path &root) {
    if (root.empty())
        return false;
    for (auto marker : launcher::data_detail::markers) {
        std::error_code ec;
        if (!fs::is_regular_file(root / marker, ec))
            return false;
    }
    return true;
}

// Do not let an incomplete mod hide a usable standalone pack.
inline fs::path Find(const fs::path &gameRoot, const fs::path &program, const fs::path &cache) {
    for (const auto &root : {gameRoot, program}) {
        if (root.empty())
            continue;
        for (const auto &path : {root / launcher::data_detail::ui, root / "ui/rmlui",
                                 root / ("OpenPAL4-HD-UI-" + std::string(pin.version))})
            if (Complete(path))
                return path;
    }
    return Complete(cache) ? cache : fs::path{};
}
} // namespace hd_ui
} // namespace pal4::sdl_game::windows
