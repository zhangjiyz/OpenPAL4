#pragma once
#include "launcher/ui/home.h"
#include <windows.h>

namespace pal4::sdl_game::windows {
// Kept separate from GameData: changing appearance must never commit the
// current folder or write Windows' own theme setting.
struct ThemePreferences {
    HKEY user{HKEY_CURRENT_USER};
    static constexpr auto launcherKey = L"Software\\OpenPAL4\\Launcher";
    static constexpr auto systemKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
    int Load() const {
        DWORD mode{}, size = sizeof(mode);
        return RegGetValueW(user, launcherKey, L"Theme", RRF_RT_REG_DWORD, nullptr, &mode, &size) ==
                       ERROR_SUCCESS
                   ? launcher::ui::themeMode(static_cast<int>(mode))
                   : 0;
    }
    bool SystemLight() const {
        DWORD light{}, size = sizeof(light);
        const auto status = RegGetValueW(user, systemKey, L"AppsUseLightTheme", RRF_RT_REG_DWORD,
                                         nullptr, &light, &size);
        // Windows defaults to light when the setting has never been created.
        // An unreadable or invalid value is not a system preference.
        if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND)
            return true;
        return status == ERROR_SUCCESS && size == sizeof(light) && light == 1;
    }
    bool Save(int mode) const {
        const auto value = static_cast<DWORD>(mode);
        return launcher::ui::themeMode(mode) == mode &&
               RegSetKeyValueW(user, launcherKey, L"Theme", REG_DWORD, &value, sizeof(value)) ==
                   ERROR_SUCCESS;
    }
};

// WM_SETTINGCHANGE handles normal desktop changes. Also observe direct writes
// to AppsUseLightTheme while the window is idle, without a polling timer.
class ThemeWatch {
    HKEY key{};
    HANDLE event{};

  public:
    explicit ThemeWatch(const ThemePreferences &preferences) {
        if (RegOpenKeyExW(preferences.user, ThemePreferences::systemKey, 0, KEY_NOTIFY, &key) ==
            ERROR_SUCCESS) {
            event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            Arm();
        }
    }
    ThemeWatch(const ThemeWatch &) = delete;
    ThemeWatch &operator=(const ThemeWatch &) = delete;
    ~ThemeWatch() {
        if (key)
            RegCloseKey(key);
        if (event)
            CloseHandle(event);
    }
    void Arm() {
        if (event &&
            RegNotifyChangeKeyValue(key, FALSE, REG_NOTIFY_CHANGE_LAST_SET, event, TRUE) != ERROR_SUCCESS) {
            CloseHandle(event);
            event = nullptr;
        }
    }
    HANDLE Event() const { return event; }
};
} // namespace pal4::sdl_game::windows
