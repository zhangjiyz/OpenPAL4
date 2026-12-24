#include "launcher/ports/windows/launcher.h"
#include "launcher/ports/windows/jobs.h"
#include "launcher/ports/windows/crash.h"
#include "launcher/ports/windows/paint.h"
#include "theme_profile.h"
#include <fstream>
#include <stdexcept>
namespace fs = std::filesystem;
using namespace pal4::sdl_game;
using namespace pal4::sdl_game::windows;

void TestThemePreferences() {
    tests::ThemeProfile fixture;
    auto preferences = fixture.Preferences();
    View view;
    if (preferences.Load() != 0 || !preferences.SystemLight() || &view.Colors() != &ui::lightPalette)
        throw std::runtime_error("unexpected initial appearance");
    fixture.SetSystemLight(2);
    if (preferences.SystemLight())
        throw std::runtime_error("invalid system setting did not fall back to dark");
    const wchar_t invalid[] = L"1";
    if (RegSetKeyValueW(preferences.user, ThemePreferences::systemKey, L"AppsUseLightTheme", REG_SZ,
                        invalid, sizeof(invalid)) != ERROR_SUCCESS || preferences.SystemLight())
        throw std::runtime_error("incorrect registry type did not fall back to dark");
    ThemeWatch watch(preferences);
    for (const auto systemLight : {false, true}) {
        fixture.SetSystemLight(systemLight);
        if (!watch.Event() || WaitForSingleObject(watch.Event(), 1000) != WAIT_OBJECT_0)
            throw std::runtime_error("no theme change event");
        watch.Arm();
        view.systemLight = preferences.SystemLight();
        if (view.systemLight != systemLight)
            throw std::runtime_error("system theme not loaded");
        for (const auto intended : {1, 2, 0}) {
            view.theme = ui::nextTheme(view.theme);
            const bool light = intended == 0 ? systemLight : intended == 1;
            if (view.theme != intended || !preferences.Save(view.theme) ||
                fixture.Preferences().Load() != intended || preferences.SystemLight() != systemLight ||
                &view.Colors() != (light ? &ui::lightPalette : &ui::darkPalette))
                throw std::runtime_error("theme cycle, palette or preference isolation failed");
        }
    }
    if (preferences.Save(3) || preferences.Save(-1) || preferences.Load() != 0)
        throw std::runtime_error("invalid preference saved");
}

int main() {
    TestThemePreferences();
    const std::wstring repo = L"test/OpenPAL4", host = L"raw.giteeusercontent.com";
    const auto path = ManifestPath(repo);
    if (path != L"/test/OpenPAL4/raw/updates/windows.json" || !TrustedManifestRedirect(repo, host, path) ||
        TrustedManifestRedirect(repo, L"example.com", path) ||
        TrustedManifestRedirect(repo, host, L"/test/OpenPAL4/raw/updates/ios.json") ||
        TrustedManifestRedirect(repo, host, ManifestPath(L"other/OpenPAL4")))
        throw std::runtime_error("Windows update manifest must stay on its repository and channel");
    const auto about = AboutHeading("9.8.7", "1.2.3", "2026-12-23", "deadbeef");
    if (PlatformVersion("1.2.3") != "Windows(1.2.3)" || about.find("核心 9.8.7") == std::string::npos ||
        about.find("Windows(1.2.3)") == std::string::npos)
        throw std::runtime_error("Windows and core versions must remain independent");
    if (BypassWindowsLauncher(1))
        throw std::runtime_error("normal launch bypassed");
    if (!BypassWindowsLauncher(2))
        throw std::runtime_error("command launch opened UI");
    const auto root =
        fs::temp_directory_path() / ("openpal4-contract-" + std::to_string(GetCurrentProcessId()));
    if (!fs::create_directory(root))
        throw std::runtime_error("cannot isolate contract");
    if (MissingWindowsData(root) != L"PALActor.cpk、script.cpk")
        throw std::runtime_error("missing data");
    std::ofstream(root / "PALActor.cpk").put('1');
    if (MissingWindowsData(root) != L"script.cpk")
        throw std::runtime_error("one missing file");
    std::ofstream(root / "script.cpk").put('1');
    if (!MissingWindowsData(root).empty())
        throw std::runtime_error("ready data");
    {
        CrashCapture off(false, "1.2.3", root);
        off.RuntimeFailure();
        if (FindCrash(root))
            throw std::runtime_error("command line created pending report");
    }
    {
        CrashCapture on(true, "1.2.3", root);
        if (FindCrash(root))
            throw std::runtime_error("normal session created report");
        on.RuntimeFailure();
        on.RuntimeFailure();
    }
    const auto report = FindCrash(root);
    if (!report || report->body.find("\"platform\":\"windows\"") == std::string::npos ||
        report->body.find("1.2.3") == std::string::npos || Acknowledge(*report, "{\"reportId\":\"wrong\"}"))
        throw std::runtime_error("invalid report or receipt accepted");
    const auto retry = FindCrash(root);
    if (!retry || retry->body != report->body ||
        !Acknowledge(*retry, "{\"reportId\":\"" + retry->id + "\"}") || FindCrash(root))
        throw std::runtime_error("report retry or acknowledgement failed");
    fs::remove(root / "PALActor.cpk");
    fs::remove(root / "script.cpk");
    fs::remove(root);
}
