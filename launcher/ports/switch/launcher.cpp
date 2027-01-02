#include "launcher.h"
#include "launch_policy.h"
#include "launcher_tap.h"
#include "ports/switch/touch_screen.h"
#include "ports/switch/https_trust.h"
#include "pages.h"
#include "lan_page.h"
#include "settings_page.h"
#include "package_selection.h"
#include "pending_crash.h"
#include "theme.h"
#include "switch_update.h"
#include "switch_data_import.h"
#include "launcher/core/flow/launcher_flow.h"
#include <switch.h>
#include <future>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#ifndef PAL4_SWITCH_UPDATES
#define PAL4_SWITCH_UPDATES 0
#endif

namespace pal4::switch_game {
namespace {
const PackageStore storage{"sdmc:/"};
std::optional<bool> SystemLight() {
    if (R_FAILED(setsysInitialize())) return {};
    ColorSetId id{};
    const auto rc = setsysGetColorSetId(&id);
    setsysExit();
    if (R_FAILED(rc) || (id != ColorSetId_Light && id != ColorSetId_Dark)) return {};
    return id == ColorSetId_Light;
}
struct ThemeMonitor {
    LauncherTheme theme;
    AppletHookCookie cookie{};
    ThemeMonitor() {
        appletHook(&cookie, [](AppletHookType type, void *context) {
            if (type == AppletHookType_OnResume || type == AppletHookType_OnFocusState)
                static_cast<LauncherTheme *>(context)->invalidate();
        }, &theme);
    }
    ~ThemeMonitor() { appletUnhook(&cookie); }
};
struct Worker {
    std::thread thread;
    std::mutex mutex;
    std::atomic<std::uint64_t> done{}, total{};
    std::atomic<bool> complete{}, cancelled{};
    std::string error;
    DataImportResult result{};
    ~Worker() {
        cancelled = true;
        if (thread.joinable())
            thread.join();
    }
    void start(std::filesystem::path path, bool savesOnly, bool option) {
        complete = false;
        cancelled = false;
        done = 0;
        total = 0;
        {
            std::lock_guard lock(mutex);
            error.clear();
            result = {};
        }
        thread = std::thread([this, path = std::move(path), savesOnly, option] {
            try {
                const auto progress = [this](auto a, auto b) {
                    done = a;
                    total = b;
                    return !cancelled.load();
                };
                auto r = savesOnly ? storage.ImportSavePackage(path, option, progress)
                                   : storage.ImportDataPackage(path, option, progress);
                std::lock_guard lock(mutex);
                result = r;
            } catch (const std::exception &e) {
                std::lock_guard lock(mutex);
                error = e.what();
            }
            complete = true;
        });
    }
};
} // namespace
int RunLauncher(bool network, bool &performanceMode, const char *executable, bool &romfsMounted) {
    Screen screen;
    if (!screen.ready()) {
        BootLog("font or framebuffer unavailable");
        consoleInit(nullptr);
        std::printf("PAL4 launcher: system font unavailable.\n%s\nA: start game    B: exit\n",
                    storage.DataReady() ? "Game data found." : "Game data missing; import on another device.");
        PadState pad;
        padConfigureInput(1, HidNpadStyleSet_NpadStandard);
        padInitializeDefault(&pad);
        int choice = 1;
        while (appletMainLoop()) {
            padUpdate(&pad);
            const auto keys = padGetButtonsDown(&pad);
            if (keys & HidNpadButton_B)
                break;
            if ((keys & HidNpadButton_A) && storage.DataReady()) {
                choice = 0;
                break;
            }
            consoleUpdate(nullptr);
        }
        consoleExit(nullptr);
        return choice;
    }
    BootLog("framebuffer ready");
    std::filesystem::create_directories("sdmc:/switch/pal4-vulkan");
    ThemeMonitor monitor;
    auto &theme = monitor.theme;
    SettingsPage settings;
    performanceMode = settings.Performance();
    // Only replace the exact NRO that launched us. NSP and unknown argv paths
    // may check releases, but must not overwrite an unrelated installation.
    const std::string actual = executable ? executable : "";
    launcher::Flow flow;
    switch_update::Client updater(PAL4_SWITCH_VERSION,
                                  actual == playerPath ? actual : std::string{}, PAL4_CORE_VERSION);
    Worker worker;
    LanPage sharing(network, storage.Locations());
    bool checking = false, downloading = false;
    StartupUpdate automatic(settings.AutoUpdate(), actual);
    Item focus = Item::play;
    Page page = Page::home;
    int scroll = 0;
    bool more = false;
    auto crash = PendingCrash::Read();
    std::future<std::string> upload;
    auto missing = storage.ReadinessError();
    if (!missing.empty()) focus = Item::data;
    Extras extras;
    PackageSelection packages;
    int manageIndex = 0;
    bool showedModal = false;
    std::string status;
    PadState pad;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    // Never treat the press that opened the HOME icon / old Play button
    // as a second confirmation of the first item on the new screen.
    padUpdate(&pad);
    bool presented = false;
    auto check = [&] {
        if (!network || !PAL4_SWITCH_UPDATES)
            status = "网络不可用或更新仓库未配置";
        else if (flow.BeginCheck()) {
            checking = updater.startCheck();
            if (!checking) {
                status = "无法启动检查";
                flow.FinishCheck({}, false, status);
            }
        }
    };
    auto download = [&] {
        if (!flow.BeginDownload()) return;
        status = automatic.active ? "正在自动更新至 " + flow.State().update.version + "，校验通过后重启" : "";
        downloading = updater.startDownload();
        if (!downloading) {
            status = "无法开始下载";
            flow.FinishDownload(status);
        }
        page = Page::home;
    };
    auto install = [&] {
        // libnx keeps the running NRO open for its RomFS. Release that
        // handle before renaming, and restore it if installation fails.
        romfsExit();
        romfsMounted = false;
        status = updater.installAndRestart();
        if (status.empty()) return 2;
        romfsMounted = R_SUCCEEDED(romfsInit());
        flow.CancelInstall();
        page = Page::home;
        return romfsMounted ? 0 : 1;
    };
    TouchScreen touchscreen;
    while (appletMainLoop()) {
        padUpdate(&pad);
        auto keys = presented ? padGetButtonsDown(&pad) : 0;
        auto tap = touchscreen.poll();
        const auto busy = flow.State().phase == launcher::Phase::Importing ||
                          flow.State().phase == launcher::Phase::Downloading;
        if (!busy && sharing.Poll()) {
            missing = storage.ReadinessError();
            if (missing.empty() && focus == Item::data) focus = Item::play;
        }
        if (!busy && !upload.valid() && (page == Page::lan || sharing.Modal() || showedModal)) {
            automatic.active = false;
            // Consume the transition frame: an expired request must not forward
            // the confirmation press to Play or the previously focused action.
            if (showedModal == sharing.Modal() && !(keys & HidNpadButton_Y) &&
                !(tap && Contains(ui::themeBox,*tap)) && sharing.Input(keys,tap))
                page = Page::manage;
            keys &= HidNpadButton_Y;
            if (tap && !Contains(ui::themeBox,*tap)) tap.reset();
        }
        // Hit-test the page actually displayed, before asynchronous completion
        // can switch to a new page. Physical buttons take priority.
        if (upload.valid()) keys &= HidNpadButton_Y;
        if (checking && (keys || tap)) automatic.active = false;
        if (presented && tap && !keys && !(page == Page::settings && settings.Tap(*tap))) {
            const auto hit = LauncherTap(*tap, page, busy, !packages.Empty(), extras);
            if (!upload.valid() && hit.item != Item::none) {
                if (page == Page::manage) {
                    for (int i=0;i<ManageCount;++i) if (ManageItem(i)==hit.item) manageIndex=i;
                }
                else focus = hit.item;
            }
            switch (upload.valid() && hit.action != TapAction::theme ? TapAction::none : hit.action) {
            case TapAction::confirm: keys = HidNpadButton_A; break;
            case TapAction::back: keys = HidNpadButton_B; break;
            case TapAction::toggle: keys = HidNpadButton_X; break;
            case TapAction::previous: keys = HidNpadButton_Up; break;
            case TapAction::next: keys = HidNpadButton_Down; break;
            case TapAction::theme: keys = HidNpadButton_Y; break;
            case TapAction::none: break;
            }
        }
        if ((keys & HidNpadButton_Y) ||
            (!busy && page == Page::home && focus == Item::theme && (keys & HidNpadButton_A))) {
            if (!theme.cycle()) status = "无法保存主题，请检查 SD 卡";
            keys = 0;
        }
        // Cancel before sampling completion: a B press on the last chunk
        // must win against automatic installation, including a ready file.
        if (busy && (keys & HidNpadButton_B)) {
            if (downloading) {
                automatic.active = false;
                updater.cancel();
            } else worker.cancelled = true;
            status = "正在取消…";
        }
        if (busy) keys = 0;
        const auto snap = updater.snapshot();
        if (checking && snap.phase != switch_update::Phase::checking &&
            flow.State().phase != launcher::Phase::Importing) {
            // Import may temporarily have superseded a background check.
            const bool deferred = flow.State().phase == launcher::Phase::Idle;
            if (deferred) flow.BeginCheck();
            checking = false;
            const bool applied = flow.FinishCheck({snap.versionName, snap.releaseNotes, snap.total},
                                                  snap.updateAvailable, snap.error);
            if (automatic.Begin(flow, applied && snap.error.empty() && snap.updateAvailable,
                                !deferred && page == Page::home && !upload.valid()))
                download();
            else if (applied && !deferred && page != Page::crash)
                status = !snap.error.empty()
                             ? snap.error
                             : (snap.updateAvailable ? "发现新版本，可查看更新说明" : "已是最新版本 · " + snap.source);
        } else if (downloading) {
            flow.ReportProgress(snap.received, snap.total);
            if (snap.phase == switch_update::Phase::ready_to_install) {
                downloading = false;
                flow.FinishDownload();
                if (automatic.active) {
                    automatic.active = false;
                    if (int choice = install()) return choice;
                } else page = Page::install;
                keys = 0;
            } else if (snap.phase == switch_update::Phase::available) {
                downloading = false;
                status = "下载已取消";
                flow.FinishDownload(status);
                page = Page::home;
                keys = 0;
            } else if (snap.phase == switch_update::Phase::error) {
                downloading = false;
                flow.FinishDownload(snap.error);
                status = snap.error + "，按 X 重新检查更新";
                page = Page::home;
                keys = 0;
            }
        }
        if (worker.complete && flow.State().phase == launcher::Phase::Importing) {
            worker.thread.join();
            std::lock_guard lock(worker.mutex);
            flow.FinishImport(worker.error);
            sharing.Resume();
            status = worker.error.empty() ? ("导入完成，存档导入 " + std::to_string(worker.result.savedSlots) +
                                             "，保留 " + std::to_string(worker.result.skippedSlots))
                                          : worker.error;
            worker.error.clear();
            worker.complete = false;
            missing = storage.ReadinessError();
            if (missing.empty()) focus = Item::play;
            page = Page::home;
            keys = 0;
        } else if (flow.State().phase == launcher::Phase::Importing)
            flow.ReportProgress(worker.done, worker.total);
        if (upload.valid() && upload.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            try {
                status = upload.get();
                if (status.empty()) {
                    status = "崩溃记录已上传，报告编号：" + crash->id;
                    crash.reset();
                }
            } catch (...) {
                status = "上传失败，已保留崩溃记录";
            }
            page = Page::home;
        }
        const int dx = bool(keys & HidNpadButton_AnyRight) - bool(keys & HidNpadButton_AnyLeft);
        const int dy = bool(keys & HidNpadButton_AnyDown) - bool(keys & HidNpadButton_AnyUp);
        if (page == Page::home && (dx || dy))
            focus = Move(focus, dx, dy, extras);
        if (page == Page::manage && dy) {
            manageIndex = ManageStep(manageIndex,dy);
            keys &= ~HidNpadButton_A;
        }
        if (Scrollable(page)) {
            if (dy < 0) scroll = std::max(0, scroll-1);
            if (dy > 0 && more) ++scroll;
        }
        if (Files(page) && !packages.Empty()) {
            // Never confirm or opt into a different package before displaying it.
            if (packages.Step(dy))
                keys &= ~(HidNpadButton_A | HidNpadButton_X);
            if (keys & HidNpadButton_X) {
                packages.Toggle();
                keys &= ~HidNpadButton_A;
            }
        }
        if (page == Page::settings) {
            settings.Input(dx, dy, bool(keys & HidNpadButton_A));
            keys &= ~HidNpadButton_A;
            performanceMode = settings.Performance();
        }
        if (keys & HidNpadButton_B) {
            if (page == Page::details) flow.DismissDetails();
            if (page == Page::install) {
                updater.cancel();
                flow.CancelInstall();
                status = "已取消安装";
            }
            page = page == Page::replace ? Page::saves : Files(page) ? Page::manage : Page::home;
        } else if (keys & HidNpadButton_A) {
            if (page == Page::home) {
                scroll = 0;
                switch (focus) {
                case Item::play:
                    missing = storage.ReadinessError();
                    if (missing.empty()) { sharing.Pause(); return 0; }
                    status = "请先打开「数据与存档」导入游戏数据。";
                    focus = Item::data;
                    break;
                case Item::update:
                    if (extras.update && flow.ShowUpdateDetails()) page = Page::details;
                    break;
                case Item::data:
                    manageIndex = 0;
                    page = Page::manage;
                    break;
                case Item::settings: settings.Open(); page = Page::settings; break;
                case Item::about: page = Page::about; break;
                case Item::help: page = Page::help; break;
                case Item::exit: return 1;
                case Item::crash:
                    if (crash) page = Page::crash;
                    break;
                case Item::theme:
                case Item::lan:
                case Item::manageSaves:
                case Item::none: break;
                }
            } else if (page == Page::manage) {
                if (ManageItem(manageIndex)==Item::lan) page = Page::lan;
                else {
                    const bool saves = ManageItem(manageIndex)==Item::manageSaves;
                    page = saves ? Page::saves : Page::data;
                    packages.Reset(saves ? storage.FindSavePackages() : storage.FindDataPackages());
                }
            } else if (page == Page::details) {
                automatic.active = false;
                download();
            } else if (page == Page::saves && packages.OptedIn()) {
                page = Page::replace;
            } else if ((Files(page) || page == Page::replace) && !packages.Empty()) {
                const bool savesOnly = page != Page::data;
                const bool option = packages.OptedIn() && (!savesOnly || page == Page::replace);
                if (flow.BeginImport(option)) {
                    status.clear();
                    sharing.Pause();
                    worker.start(packages.Current(), savesOnly, option);
                    page = Page::home;
                }
            } else if (page == Page::install) {
                if (int choice = install()) return choice;
            } else if (page == Page::crash && crash) {
                if (!network) {
                    status = "网络不可用，已保留崩溃记录";
                    page = Page::home;
                } else {
                    try {
                        upload = std::async(std::launch::async, [report = *crash] {
                            auto response = switch_https::PostReport(switch_https::Report::crash, report.body);
                            return report.accept(response.status, response.body);
                        });
                    } catch (...) {
                        status = "无法启动上传，已保留崩溃记录";
                        page = Page::home;
                    }
                }
            }
        } else if (page == Page::home && (keys & HidNpadButton_X) && !checking) {
            automatic.active = false;
            check();
        }

        const auto &view = flow.State();
        extras = {view.available && !checking && updater.snapshot().phase == switch_update::Phase::available,
                  crash.has_value()};
        if ((focus == Item::update && !extras.update) || (focus == Item::crash && !extras.crash))
            focus = missing.empty() ? Item::play : Item::data;
        screen.colors = theme.colors(armTicksToNs(armGetSystemTick()) / 1000000, SystemLight);
        Header(screen, theme.mode(),
               page == Page::home && !busy && focus == Item::theme);
        showedModal = !upload.valid() && view.phase != launcher::Phase::Downloading &&
                      view.phase != launcher::Phase::Importing && sharing.Modal();
        if (view.phase == launcher::Phase::Downloading || view.phase == launcher::Phase::Importing)
            Progress(screen, view, status);
        else if (showedModal || page == Page::lan)
            sharing.Draw(screen);
        else if (page == Page::home)
            Home(screen, focus, extras, missing, sharing.Busy() ? "局域网任务进行中 · 打开「数据与存档」查看或取消"
                                                               : checking ? "正在检查更新…" : status);
        else if (Scrollable(page))
            more = InfoPage(screen, page, view.update, scroll);
        else if (page == Page::manage)
            ManageData(screen, manageIndex);
        else if (page == Page::settings)
            settings.Draw(screen);
        else
            Options(screen, page, packages.Label(), packages.OptedIn(),
                    packages.Multiple(), upload.valid());
        if (screen.present() && !presented) {
            presented = true;
            std::ofstream("sdmc:/switch/pal4-vulkan/boot.log", std::ios::app)
                << "Chinese launcher " PAL4_SWITCH_VERSION " presented; Core " PAL4_CORE_VERSION "; path=" << actual << '\n';
            if (settings.AutoUpdate() && network && PAL4_SWITCH_UPDATES) check();
        }
        svcSleepThread(33000000);
    }
    return 1;
}
} // namespace pal4::switch_game
