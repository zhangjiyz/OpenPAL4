#pragma once
#include "launcher/ports/windows/theme.h"
#include <stdexcept>
#include <string>

namespace pal4::sdl_game::windows::tests {
// All HKCU-relative paths below this disposable root are fixtures, including
// the simulated Windows personalization setting. No process-wide redirection.
class ThemeProfile {
    std::wstring name = L"Software\\OpenPAL4-ThemeTest-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                        std::to_wstring(GetTickCount64());
    HKEY root{};

  public:
    ThemeProfile() {
        DWORD disposition{};
        if (RegCreateKeyExW(HKEY_CURRENT_USER, name.c_str(), 0, nullptr, REG_OPTION_VOLATILE, KEY_ALL_ACCESS,
                            nullptr, &root, &disposition) != ERROR_SUCCESS)
            throw std::runtime_error("cannot create private registry root");
        if (disposition != REG_CREATED_NEW_KEY) {
            RegCloseKey(root);
            throw std::runtime_error("refusing existing registry root");
        }
    }
    ThemeProfile(const ThemeProfile &) = delete;
    ThemeProfile &operator=(const ThemeProfile &) = delete;
    ~ThemeProfile() {
        RegDeleteTreeW(root, nullptr);
        RegCloseKey(root);
        RegDeleteKeyW(HKEY_CURRENT_USER, name.c_str());
    }
    ThemePreferences Preferences() const {
        for (const auto *key : {ThemePreferences::launcherKey, ThemePreferences::systemKey}) {
            HKEY child{};
            if (RegCreateKeyExW(root, key, 0, nullptr, REG_OPTION_VOLATILE, KEY_ALL_ACCESS, nullptr, &child,
                                nullptr) != ERROR_SUCCESS)
                throw std::runtime_error("cannot create fixture settings");
            RegCloseKey(child);
        }
        return ThemePreferences{root};
    }
    void SetSystemLight(DWORD light) const {
        if (RegSetKeyValueW(root, ThemePreferences::systemKey, L"AppsUseLightTheme", REG_DWORD, &light,
                            sizeof(light)) != ERROR_SUCCESS)
            throw std::runtime_error("cannot change fixture theme");
    }
};
} // namespace pal4::sdl_game::windows::tests
