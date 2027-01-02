#include "launcher/ports/windows/launcher.h"
#include "launcher/ports/windows/data_export.h"
#include "launcher/ports/windows/hd_ui.h"
#include "launcher/ports/windows/lan_page.h"
#include "launcher/ports/windows/jobs.h"
#include "launcher/core/update/update_sources.h"
#include "launcher/ports/windows/crash.h"
#include "launcher/ports/windows/paint.h"
#include "theme_profile.h"
#include <fstream>
#include <iostream>
#include <stdexcept>
namespace fs = std::filesystem;
using namespace pal4::sdl_game;
using namespace pal4::sdl_game::windows;

void TestExportGuards(const fs::path &root) {
    const auto source = root / L"原版游戏/gamedata";
    fs::create_directories(source);
    const auto target = root / L"保留.pal4data";
    std::ofstream(target, std::ios::binary).put('K');
    Worker worker;
    auto reject = [&](const fs::path &path, std::string_view reason) {
        try {
            ExportPackage({source, {}, path, false}, worker);
        } catch (const std::runtime_error &e) {
            if (std::string_view(e.what()).find(reason) != std::string_view::npos)
                return;
            throw;
        }
        throw std::runtime_error("unexpected export success");
    };
    reject(target, "文件已存在");
    reject(root / "wrong.zip", ".pal4data");
    worker.cancelled = true;
    reject(root / "cancel.pal4data", "已取消导出");
    if (std::ifstream(target, std::ios::binary).get() != 'K' || fs::exists(root / "cancel.pal4data"))
        throw std::runtime_error("export replaced or published a file");
    for (const auto &entry : fs::directory_iterator(root))
        if (entry.path().filename().wstring().starts_with(L".openpal4-"))
            throw std::runtime_error("leaked export stage");
    View view;
    view.exporting = true;
    if (Label(Exit, view) != L"取消导出")
        throw std::runtime_error("export cancel action missing");
    fs::remove(target);
    fs::remove(source);
    fs::remove(source.parent_path());
}

void TestLanPage() {
    const fs::path root = L"C:\\pal4 test\\仙剑四";
    const auto locations = LanLocations(root / L"GameData");
    if (locations.root != root || locations.saveDirectory != root / L"save")
        throw std::runtime_error("LAN locations must follow the selected VK install");
    bool rejected = false;
    try {
        (void)LanLocations(root / L"music");
    } catch (const std::runtime_error &) {
        rejected = true;
    }
    if (!rejected)
        throw std::runtime_error("LAN must not select a different sibling directory");
    // Hidden native controls, no socket or persistent profile.
    struct Host {
        HWND window =
            CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 1280, 720, nullptr, nullptr, nullptr, nullptr);
        ~Host() {
            if (window)
                DestroyWindow(window);
        }
    } host;
    if (!host.window)
        throw std::runtime_error("LAN test window");
    LanPage page;
    page.Create(host.window, nullptr, 1.f);
    page.Show(true);
    lan::State state;
    state.enabled = true;
    state.peers = {{"first", "One", "10.0.0.1", false}, {"second", "Two", "10.0.0.2", true}};
    page.Render(state);
    const auto enabled = [&](int id) { return IsWindowEnabled(page.Control(id)) != FALSE; };
    if (!enabled(LanPage::Pair) || enabled(LanPage::Sync) || enabled(LanPage::Fetch))
        throw std::runtime_error("unpaired peer transfer enabled");
    SendMessageW(page.Control(LanPage::Peers), CB_SETCURSEL, 1, 0);
    std::swap(state.peers.front(), state.peers.back());
    page.Render(state);
    if (!page.Selection() || page.Selection()->id != "second" || enabled(LanPage::Pair) ||
        !enabled(LanPage::Sync) || !enabled(LanPage::Fetch))
        throw std::runtime_error("LAN selection changed after discovery reordered peers");
    state.busy = true;
    state.done = 1;
    state.total = 4;
    page.Render(state);
    if (page.display.percent != 25 || !enabled(LanPage::Cancel) || enabled(LanPage::Sync) ||
        enabled(LanPage::Fetch))
        throw std::runtime_error("LAN cancellation or transfer exclusion failed");
    const auto shown = [&](int id) {
        return (GetWindowLongPtrW(page.Control(id), GWL_STYLE) & WS_VISIBLE) != 0;
    };
    state.pairingName = "Two";
    state.pairingCode = "012345";
    page.Render(state);
    if (page.display.code != L"012345" || !shown(LanPage::Accept) || !shown(LanPage::Reject) ||
        shown(LanPage::Cancel) || shown(LanPage::Address) || shown(LanPage::Fetch))
        throw std::runtime_error("LAN code confirmation must replace transfer controls");
    state.pairingCode.clear();
    state.busy = false;
    page.Render(state);
    if (shown(LanPage::Accept) || shown(LanPage::Reject) || !shown(LanPage::Forget) || shown(LanPage::Pair) ||
        !shown(LanPage::Fetch) || page.display.percent != -1)
        throw std::runtime_error("LAN expiry must restore the selected paired peer");
    page.Show(false);
    for (int id = LanPage::Enabled; id < LanPage::Last; ++id)
        if (GetWindowLongPtrW(page.Control(id), GWL_STYLE) & WS_VISIBLE)
            throw std::runtime_error("LAN controls remained visible");
}

void TestHomeCommands() {
    for (const auto &item : ui::homeItems) {
        const auto action = HomeCommand(item.action);
        const auto box = Bounds(action);
        if (action == End || Label(action, {}) != Wide(item.title) ||
            box.x != item.box.x || box.y != item.box.y || box.w != item.box.w || box.h != item.box.h)
            throw std::runtime_error("Windows launcher controls diverged from shared home layout");
    }
    if (Bounds(Data).w != ui::width - 2 * ui::margin)
        throw std::runtime_error("data and saves must use one full-width button");
}

// A progress-only paint must produce the same client pixels as a fresh page,
// even when the text shrinks or is replaced by the verification message.
void TestPaint() {
    PaintSession session;
    struct Canvas {
        HDC dc = CreateCompatibleDC(nullptr);
        void *pixels{};
        HBITMAP bitmap{};
        Canvas(int width, int height) {
            BITMAPINFO info{};
            info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
            bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
            if (!bitmap || !SelectObject(dc, bitmap))
                throw std::runtime_error("cannot create launcher canvas");
        }
        ~Canvas() { DeleteDC(dc); DeleteObject(bitmap); }
    };
    View view;
    view.page = Page::Update;
    view.heading = L"Windows · 更新说明";
    for (float scale : {0.8f, 1.f, 1.25f, 1.5f}) {
        view.scale = scale;
        const int width = int(ui::width * scale), height = int(ui::height * scale);
        const RECT full{0, 0, width, height}, dirty = ProgressBounds(view);
        if (dirty.top < int(502 * scale) || dirty.bottom > int(590 * scale))
            throw std::runtime_error("download paint includes static controls");
        Canvas actual(width, height), expected(width, height);
        for (int theme : {1, 2}) {
            view.theme = theme;
            View network = view;
            network.page = Page::Lan;
            LanDisplay lanView;
            lanView.percent = 50;
            lanView.busy = true;
            PaintBackground(actual.dc, network, full, &lanView);
            const auto accent = network.Colors().accent;
            if (GetPixel(actual.dc, int(125 * scale), int(560 * scale)) !=
                RGB(accent >> 16, accent >> 8, accent))
                throw std::runtime_error("LAN transfer track must follow theme and scale");
            lanView.code = L"012345";
            PaintBackground(actual.dc, network, full, &lanView);
            lanView.code = L"912345";
            PaintBackground(expected.dc, network, full, &lanView);
            GdiFlush();
            if (!memcmp(actual.pixels, expected.pixels, size_t(width) * height * 4))
                throw std::runtime_error("LAN confirmation did not render the leading digit");
            view.percent = 0;
            PaintBackground(actual.dc, view, full);
            for (int percent : {9, 71, 99, 100, 0}) {
                view.percent = percent;
                PaintBackground(actual.dc, view, dirty);
                PaintBackground(expected.dc, view, full);
                GdiFlush();
                if (memcmp(actual.pixels, expected.pixels, size_t(width) * height * 4))
                    throw std::runtime_error("incremental download paint differs from full repaint");
            }
            const auto lines = ui::homeVersions("9.8.7", "Windows", "1.2.3");
            View header;
            header.scale = scale;
            header.theme = theme;
            PaintButton(expected.dc, header, Version, 0, false);
            header.versions = {Wide(lines[0]), Wide(lines[1])};
            if (Label(Version, header) != header.versions[0] + L"\r\n" + header.versions[1])
                throw std::runtime_error("version button must expose both lines");
            PaintButton(actual.dc, header, Version, 0, false);
            GdiFlush();
            const size_t half = size_t(width) * 4 * size_t(ui::versionBox.h * scale / 2);
            for (int i = 0; i < 2; ++i)
                if (!memcmp(static_cast<char *>(actual.pixels) + i*half,
                            static_cast<char *>(expected.pixels) + i*half, half))
                    throw std::runtime_error("missing version line in Windows header");
        }
    }
}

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

void TestUpdateSources(const fs::path &root) {
    using update::TrustedRedirect;
#if defined(_M_ARM64) || defined(__aarch64__)
    const auto manifests = pal4::launcher::updates::Manifests("windows-arm64-release");
    const std::string json = R"({"platform":"windows-arm64","versionName":"1.0.0","tag":"windows-arm64-v1.0.0","file":"OpenPAL4-Windows-VK-1.0.0-arm64.zip","size":3,"sha256":"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"})";
    const std::string coreOnly = R"({"platform":"windows-arm64","versionName":"0.0.0","coreVersion":"1.0.0","portVersion":"0.0.0","tag":"R1","file":"OpenPAL4-Windows-arm64-C1.0.0-P0.0.0.zip","size":3,"sha256":"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"})";
#else
    const auto manifests = pal4::launcher::updates::Manifests("windows-release");
    const std::string json = R"({"platform":"windows","versionName":"1.0.0","tag":"windows-v1.0.0","file":"OpenPAL4-test.zip","size":3,"sha256":"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"})";
    const std::string coreOnly = R"({"platform":"windows","versionName":"0.0.0","coreVersion":"1.0.0","portVersion":"0.0.0","tag":"R1","file":"OpenPAL4-Windows-x64-C1.0.0-P0.0.0.zip","size":3,"sha256":"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"})";
#endif
    const auto cnb = Wide(manifests[0]);
    const auto github = L"https://github.com/betesla/OpenPAL4/releases/download/windows-v1.0.0/OpenPAL4-test.zip";
    const auto cdn = L"https://asset.cnb.cool/a?sig=test";
    const auto assets = L"https://release-assets.githubusercontent.com/a?sig=test";
    if (!TrustedRedirect(cnb, cdn) || !TrustedRedirect(github, assets) ||
        !TrustedRedirect(github, L"https://objects.githubusercontent.com/a") ||
        TrustedRedirect(cnb, assets) || TrustedRedirect(github, cdn) ||
        TrustedRedirect(Wide(manifests[1]), assets) ||
        TrustedRedirect(cnb, L"http://asset.cnb.cool/a") ||
        TrustedRedirect(cnb, L"https://asset.cnb.cool.evil.test/a") ||
        TrustedRedirect(cnb, L"https://user@asset.cnb.cool/a") ||
        TrustedRedirect(cnb, L"https://asset.cnb.cool/a#fragment") ||
        TrustedRedirect(cnb, L"https://asset.cnb.cool:444/a"))
        throw std::runtime_error("Windows redirect escaped the selected update origin");

    Worker worker;
    using Bytes = std::vector<unsigned char>;
    std::vector<std::string> calls;
    auto check = update::Check(worker, [&](const auto &url, auto, const auto &, const auto &) {
        calls.push_back(url);
        return calls.size() == 1 ? Bytes{'!'} : Bytes(json.begin(), json.end());
    });
    if (!check.available || calls != std::vector<std::string>(manifests.begin(), manifests.end()))
        throw std::runtime_error("invalid primary manifest did not fall back");
    Worker coreWorker;
    auto coreCheck = update::Check(coreWorker, [&](const auto &, auto, const auto &, const auto &) {
        return Bytes(coreOnly.begin(), coreOnly.end());
    });
    if (!coreCheck.available)
        throw std::runtime_error("Windows missed core-only update");
    const auto mirrors = pal4::launcher::updates::Assets(check.manifest.tag, check.manifest.file);
    calls.clear();
    auto download = update::Download(check.manifest, worker, [&](const auto &url, auto, const auto &sink, const auto &) {
        calls.push_back(url);
        if (worker.done)
            throw std::runtime_error("retry retained partial progress");
        sink(reinterpret_cast<const unsigned char *>(calls.size() == 1 ? "bad" : "abc"), 3);
        return Bytes{};
    }, root);
    if (calls != std::vector<std::string>(mirrors.begin(), mirrors.end()) ||
        download.staged != root / check.manifest.file || fs::file_size(download.staged) != 3)
        throw std::runtime_error("Windows update did not reverify mirror payload");
    fs::remove(download.staged);
    calls.clear();
    bool stopped = false;
    try {
        (void)update::Download(check.manifest, worker, [&](const auto &url, auto, const auto &sink, const auto &) {
            calls.push_back(url);
            worker.cancelled = true;
            sink(reinterpret_cast<const unsigned char *>("a"), 1);
            return Bytes{};
        }, root);
    } catch (const std::runtime_error &) {
        stopped = true;
    }
    if (!stopped || calls.size() != 1 || !fs::is_empty(root))
        throw std::runtime_error("cancelled Windows download retried or left a partial file");
}

void TestUiDiscovery(const fs::path &root) {
    const auto program = root / L"开源仙剑四", cache = root / "cache";
    const auto mod = root / "mods/openpal4/gamedatas/ui", local = program / "ui/rmlui";
    const auto populate = [](const fs::path &dir) {
        fs::create_directories(dir / "layouts");
        for (auto marker : pal4::launcher::data_detail::markers)
            std::ofstream(dir / marker).put('1');
    };
    populate(mod);
    fs::remove(mod / "sprites.txt");
    if (!hd_ui::Find(root, program, cache).empty())
        throw std::runtime_error("incomplete mod selected");
    populate(cache);
    if (hd_ui::Find(root, program, cache) != cache)
        throw std::runtime_error("standalone UI not found");
    populate(local);
    if (hd_ui::Find(root, program, cache) != local)
        throw std::runtime_error("program UI ignored");
    populate(mod);
    if (!fs::equivalent(hd_ui::Find(root, program, cache), mod))
        throw std::runtime_error("installed UI displaced");
    fs::remove_all(root);
}

int wmain(int argc, wchar_t **argv) {
    // Optional real-install round trip. Never write to a player's install.
    if ((argc == 5 || argc == 6) && std::wstring_view(argv[1]) == L"--export-data") {
        const auto target = fs::absolute(argv[4]);
        if (fs::exists(target) || (argc == 6 && std::wstring_view(argv[5]) != L"--with-saves")) return 2;
        auto work = ExportAsync({fs::absolute(argv[2]), fs::absolute(argv[3]), target, argc == 6});
        std::string last;
        while (!work->finished.load(std::memory_order_acquire)) {
            Sleep(250);
            std::lock_guard lock(work->statusMutex);
            if (work->status != last) std::cout << (last = work->status) << std::endl;
        }
        if (!work->error.empty()) std::cerr << work->error << '\n';
        return work->error.empty() && fs::is_regular_file(target) ? 0 : 1;
    }
    if (argc == 4 && std::wstring_view(argv[1]) == L"--verify-data") {
        auto root = fs::absolute(argv[3]);
        if (!fs::create_directory(root)) return 2;
        pal4::launcher::DataLocations where{root, root / "save"};
        std::ifstream input(fs::path(argv[2]), std::ios::binary);
        try {
            const auto result = pal4::launcher::ImportDataPackage(where, input, true);
            std::cout << "slots=" << result.savedSlots << '\n';
            return pal4::launcher::DataReady(where) ? 0 : 1;
        } catch (const std::exception &error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
    // Optional online smoke test, never invoked by the offline CTest suite.
    if (argc == 3 && std::wstring_view(argv[1]) == L"--download-hd-ui") {
        const auto target = fs::absolute(argv[2]);
        if (fs::exists(target)) return 2;
        const auto work = InstallHdUiAsync(target);
        while (!work->finished.load(std::memory_order_acquire)) Sleep(100);
        if (!work->error.empty()) std::cerr << work->error << '\n';
        return work->error.empty() && hd_ui::Complete(target) ? 0 : 1;
    }
    TestLanPage();
    TestHomeCommands();
    TestPaint();
    TestThemePreferences();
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
    TestUpdateSources(root);
    TestExportGuards(root);
    TestUiDiscovery(root / "ui-test");
    if (MissingWindowsData(root) != L"PALActor.cpk、script.cpk、ui.cpk、database.cpk、2d.cpk")
        throw std::runtime_error("missing data");
    for (auto file : {"ui.cpk", "database.cpk", "2d.cpk"})
        std::ofstream(root / file).put('1');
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
        on.RuntimeFailure("missing generated UI resource: sprites.txt");
        on.RuntimeFailure("later failure", true);
    }
    const auto report = FindCrash(root);
    if (!report || report->body.find("startup (exit 4): missing UI sprites.txt") == std::string::npos ||
        report->body.find("\"platform\":\"windows\"") == std::string::npos ||
        report->body.find("1.2.3") == std::string::npos || Acknowledge(*report, "{\"reportId\":\"wrong\"}"))
        throw std::runtime_error("invalid report or receipt accepted");
    const auto retry = FindCrash(root);
    if (!retry || retry->body != report->body ||
        !Acknowledge(*retry, "{\"reportId\":\"" + retry->id + "\"}") || FindCrash(root))
        throw std::runtime_error("report retry or acknowledgement failed");
    {
        const auto dir = root / "interrupted";
        CrashCapture runtime(true, "1.2.3", dir);
        // The location goes away after registration but before the first failure.
        fs::remove(dir);
        std::ofstream(dir).put('x');
        runtime.RuntimeFailure("filesystem error: C:/private/save", true);
        fs::remove(dir);
        fs::create_directory(dir);
        runtime.RuntimeFailure(); // host fallback after the player returns exit 4
        const auto saved = FindCrash(dir);
        if (!saved || saved->body.find("runtime (exit 4): filesystem error") == std::string::npos ||
            saved->body.find("private") != std::string::npos)
            throw std::runtime_error("lost sanitized first failure after temporary write failure");
        fs::remove(saved->file);
        runtime.RuntimeFailure();
        if (!fs::is_empty(dir))
            throw std::runtime_error("acknowledged report recreated");
        fs::remove(dir);
    }
    {
        const auto dir = root / "host-only";
        {
            CrashCapture host(true, "1.2.3", dir);
            fs::remove(dir);
            host.RuntimeFailure("missing generated UI resource: sprites.txt", false, 1);
            fs::create_directory(dir);
        }
        const auto saved = FindCrash(dir);
        if (!saved || saved->body.find("startup (exit 1): missing UI sprites.txt") == std::string::npos)
            throw std::runtime_error("host-only failure lost at shutdown");
        fs::remove(saved->file);
        fs::remove(dir);
    }
    {
        CrashCapture runtime(true, "1.2.3", root);
        runtime.RuntimeFailure("filesystem error: C:/private/save", true);
        const auto pending = FindCrash(root);
        if (!pending || pending->body.find("runtime (exit 4): filesystem error") == std::string::npos ||
            pending->body.find("private") != std::string::npos)
            throw std::runtime_error("unsafe runtime report");
        fs::remove(pending->file);
    }
    {
        // Exercise the real persisted record and payload, not just the classifier.
        const struct { const char *error; const char *category; } cases[] = {
            {"invalid map<K, T> key", "map at missing key"},
            {"map::at:  key not found", "map at missing key"},
            {"invalid unordered_map<K, T> key", "unordered map at missing key"},
            {"unordered_map::at: key not found", "unordered map at missing key"},
            {"OpenAL operation failed: alGenSources AL_OUT_OF_MEMORY (0xA005) voices=256 member=C:/private/voice.wav", "OpenAL source allocation out of memory"},
            {"OpenAL operation failed: alGenSources AL_INVALID_VALUE (0xA003) voices=1", "OpenAL source allocation"},
            {"Combat script binding mutation is not bound: CA_RAGE", "Combat CA_RAGE binding"},
            {"Combat EAST_F zero requires skill cleanup", "Combat EAST_F cleanup"},
            {"unsupported Combat Player current-stat update", "Combat current stat"},
            {"invalid CP936 trail", "CP936 conversion"},
            {"jump landing spatial sample owner is not bound", "jump runtime"},
            {"map::at private C:/private/save", "other"},
            {"unrecognized private C:/private/save", "other"},
        };
        for (const auto &item : cases) {
            CrashCapture capture(true, "1.2.3", root);
            capture.RuntimeFailure(item.error, true);
            capture.RuntimeFailure("missing generated UI resource: sprites.txt", false);
            const auto pending = FindCrash(root);
            const auto expected = std::string("runtime (exit 4): ") + item.category;
            if (!pending || pending->body.find(expected) == std::string::npos ||
                pending->body.find("private") != std::string::npos ||
                pending->body.find("sprites.txt") != std::string::npos)
                throw std::runtime_error("crash classification, redaction or first-error retention failed");
            fs::remove(pending->file);
        }
    }
    for (auto file : {"ui.cpk", "database.cpk", "2d.cpk"})
        fs::remove(root / file);
    fs::remove(root / "PALActor.cpk");
    fs::remove(root / "script.cpk");
    fs::remove(root);
}
