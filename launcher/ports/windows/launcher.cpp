#include "launcher.h"
#include "data_export.h"
#include "hd_ui.h"
#include "jobs.h"
#include "lan_page.h"
#include "crash.h"
#include "launcher/core/flow/launcher_flow.h"
#include "paint.h"
#include "theme.h"
#include "update_install.h"
#include "window_icon.h"
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shellapi.h>
#include <algorithm>
#include <stdexcept>
#include <thread>
#include <wrl/client.h>

namespace pal4::sdl_game {
namespace {
using namespace windows;

std::wstring SavedPath() {
    HKEY key{};
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\OpenPAL4\\Launcher", 0, KEY_QUERY_VALUE, &key) !=
        ERROR_SUCCESS)
        return {};
    DWORD type = 0, bytes = 0;
    std::wstring result;
    if (RegQueryValueExW(key, L"GameData", nullptr, &type, nullptr, &bytes) == ERROR_SUCCESS &&
        type == REG_SZ && bytes >= sizeof(wchar_t) && bytes <= 32768) {
        result.resize(bytes / sizeof(wchar_t));
        if (RegQueryValueExW(key, L"GameData", nullptr, &type, reinterpret_cast<BYTE *>(result.data()),
                             &bytes) != ERROR_SUCCESS)
            result.clear();
        while (!result.empty() && result.back() == L'\0')
            result.pop_back();
    }
    RegCloseKey(key);
    return result;
}
void SavePath(const std::wstring &path) {
    HKEY key{};
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\OpenPAL4\\Launcher", 0, nullptr, 0, KEY_SET_VALUE,
                        nullptr, &key, nullptr) == ERROR_SUCCESS) {
        RegSetValueExW(key, L"GameData", 0, REG_SZ, reinterpret_cast<const BYTE *>(path.c_str()),
                       DWORD((path.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(key);
    }
}

namespace fs = std::filesystem;
using Phase = launcher::Phase;
struct Window {
    HWND hwnd{}, notes{};
    HFONT font{};
    ThemePreferences preferences;
    View view;
    LanPage sharing;
    launcher::Flow flow;
    launcher::UpdateManifest manifest;
    std::shared_ptr<Worker> work;
    std::optional<PendingCrash> report;
    std::shared_ptr<std::atomic<int>> upload;
    std::optional<LauncherChoice> choice;
    fs::path directory, uiAssets;
    fs::path exportTarget;
    std::optional<Action> afterUiInstall;
    int uiPercent{-1};
    bool silent{};
    bool Importing() const { return flow.State().phase == Phase::Importing; }
    bool Downloading() const { return flow.State().phase == Phase::Downloading; }
    int Px(int n) const { return int(n * view.scale + .5f); }
    HWND Button(int id) const { return GetDlgItem(hwnd, id); }
    void ApplyTheme(int mode) {
        view.theme = mode;
        view.systemLight = preferences.SystemLight();
        SetWindowTextW(Button(Theme), Label(Theme, view).c_str());
        RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
    }
    void OnSystemThemeChange() {
        if (!view.theme && view.systemLight != preferences.SystemLight())
            ApplyTheme(0);
    }
    void RefreshData() {
        const auto missing = MissingWindowsData(directory);
        view.ready = missing.empty();
        view.path = directory.wstring();
        uiAssets = view.ready ? hd_ui::Find(directory.parent_path(), hd_ui::ProgramDirectory(), hd_ui::Cache())
                              : fs::path{};
        if (!view.ready)
            view.status = L"缺少 " + missing + L" · 请选择原版 gamedata 目录，或验证游戏文件完整性。";
        else
            view.status = uiAssets.empty() ? L"缺少高清界面包 · 点击开始游戏可下载安装" : L"游戏数据已就绪";
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    void Refresh() {
        const bool home = view.page == Page::Home;
        const auto versions = ui::homeVersions(PAL4_CORE_VERSION, "Windows", PAL4_LAUNCHER_VERSION);
        view.versions = {Wide(versions[0]), Wide(versions[1])};
        view.checking = !silent && flow.State().phase == Phase::Checking;
        sharing.Show(view.page == Page::Lan);
        for (int i = Play; i < End; ++i) {
            const auto id = static_cast<Action>(i);
            bool visible = home;
            if (id == Update)
                visible = home && flow.State().available;
            if (id == Crash)
                visible = home && report.has_value();
            if (id >= Github && id <= QQ)
                visible = view.page == Page::About;
            if (id == Back)
                visible = !home && !(view.page == Page::Lan && !sharing.shownCode.empty());
            if (id == Theme && view.page == Page::Lan)
                visible = true;
            if (id == Download)
                visible = view.page == Page::Update && !Downloading();
            const auto button = Button(id);
            SetWindowTextW(button, Label(id, view).c_str());
            EnableWindow(button, (id == Exit && view.exporting) ||
                                     (!Importing() && !Downloading() && !(id == Crash && upload)));
            ShowWindow(button, visible ? SW_SHOWNA : SW_HIDE);
            InvalidateRect(button, nullptr, FALSE);
        }
        ShowWindow(notes, home || view.page == Page::Lan ? SW_HIDE : SW_SHOWNA);
        if (work || upload || (home && report))
            SetTimer(hwnd, 1, 40, nullptr);
        else
            KillTimer(hwnd, 1);
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    void PageTo(Page page) {
        view.page = page;
        if (page == Page::Home) {
            flow.DismissDetails();
        } else if (page == Page::Lan) {
            view.heading = L"局域网共享";
        } else {
            const bool update = page == Page::Update;
            if (page == Page::About)
                view.heading = Wide(AboutHeading(PAL4_CORE_VERSION, PAL4_LAUNCHER_VERSION, PAL4_BUILD_DAY,
                                                 PAL4_BUILD_REV));
            else
                view.heading = update ? Wide(PlatformVersion(manifest.version)) + L" · 更新说明"
                                      : Wide(ui::helpLabel);
            const std::wstring text = update ? Wide(manifest.releaseNotes)
                                             : Wide(page == Page::About ? ui::about : ui::desktopHelp);
            std::wstring lines;
            for (wchar_t c : text) {
                if (c == L'\n')
                    lines += L'\r';
                if (c != L'\r')
                    lines += c;
            }
            MoveWindow(notes, Px(104), Px(222), Px(1070), Px(update ? 280 : 345), TRUE);
            SetWindowTextW(notes, lines.c_str());
        }
        Refresh();
        if (page == Page::Lan && !sharing.shownCode.empty())
            SetFocus(sharing.Control(LanPage::Reject));
        else
            SetFocus(page == Page::Lan && IsWindowEnabled(sharing.Control(LanPage::Enabled))
                         ? sharing.Control(LanPage::Enabled) : Button(page == Page::Home ? Play : Back));
    }
};

LRESULT CALLBACK Hover(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (msg == WM_MOUSEMOVE && !GetPropW(hwnd, L"Hover")) {
        TRACKMOUSEEVENT tracking{sizeof(TRACKMOUSEEVENT), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&tracking);
        SetPropW(hwnd, L"Hover", reinterpret_cast<HANDLE>(1));
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    if (msg == WM_MOUSELEAVE) {
        RemovePropW(hwnd, L"Hover");
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    if (msg == WM_SETCURSOR) {
        SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32649)));
        return TRUE;
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

void CreateControls(Window &w) {
    auto create = [&w](Action id) {
        const auto r = Bounds(id);
        auto button = CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_TABSTOP | BS_OWNERDRAW, w.Px(r.x),
                                      w.Px(r.y), w.Px(r.w), w.Px(r.h), w.hwnd,
                                      reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
        if (!button)
            throw std::runtime_error("Cannot create launcher controls");
        SetWindowSubclass(button, Hover, 1, 0);
    };
    // IsDialogMessage follows child creation order for Tab navigation.
    for (const auto &item : ui::homeItems)
        create(HomeCommand(item.action));
    for (int i = Version; i < End; ++i)
        create(static_cast<Action>(i));
    w.notes =
        CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_MULTILINE | ES_READONLY | WS_VSCROLL | WS_TABSTOP, 0,
                        0, 0, 0, w.hwnd, nullptr, nullptr, nullptr);
    w.font =
        CreateFontW(-w.Px(19), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                    CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    w.ApplyTheme(w.preferences.Load());
    SendMessageW(w.notes, WM_SETFONT, reinterpret_cast<WPARAM>(w.font), FALSE);
    w.sharing.Create(w.hwnd, w.font, w.view.scale);
    for (int i = LanPage::Enabled; i < LanPage::Last; ++i)
        if (i != LanPage::Address && i != LanPage::Peers)
            SetWindowSubclass(w.sharing.Control(i), Hover, 1, 0);
    w.sharing.Bind(w.directory);
    SetTimer(w.hwnd, 2, 300, nullptr);
    w.report = FindCrash(ReportDirectory());
    w.view.report = Wide(ui::upload);
    w.RefreshData();
    w.work = CheckAsync();
    w.flow.BeginCheck();
    w.silent = true;
    w.Refresh();
}

void BrowseFolder(Window &w) {
    IFileOpenDialog *picker{};
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&picker))))
        throw std::runtime_error("无法打开目录选择器");
    picker->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR);
    picker->SetTitle(L"选择原版 gamedata 目录");
    IShellItem *item{};
    if (SUCCEEDED(SHCreateItemFromParsingName(w.directory.c_str(), nullptr, IID_PPV_ARGS(&item)))) {
        picker->SetFolder(item);
        item->Release();
    }
    if (SUCCEEDED(picker->Show(w.hwnd)) && SUCCEEDED(picker->GetResult(&item))) {
        PWSTR path{};
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
            w.directory = path;
            CoTaskMemFree(path);
            w.sharing.Bind(w.directory);
            w.RefreshData();
            if (w.view.ready)
                SavePath(w.directory.wstring());
        }
        item->Release();
    }
    picker->Release();
}

void ImportSaves(Window &w) {
    wchar_t file[32768]{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = w.hwnd;
    dialog.lpstrFilter = L"仙剑四存档包 (*.pal4save)\0*.pal4save\0\0";
    dialog.lpstrFile = file;
    dialog.nMaxFile = static_cast<DWORD>(std::size(file));
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&dialog)) {
        if (CommDlgExtendedError())
            throw std::runtime_error("无法打开文件选择窗口。");
        return;
    }
    if (w.directory.parent_path().empty())
        throw std::runtime_error("请先选择有效的资源目录。");
    const auto save = w.directory.parent_path() / L"save";
    const auto prompt =
        L"目标存档目录：\n" + save.wstring() +
        L"\n\n是否覆盖已有存档？\n是：先备份再覆盖。\n否：跳过已有存档（推荐）。\n取消：不导入。";
    const int answer =
        MessageBoxW(w.hwnd, prompt.c_str(), Wide(ui::importSaves).c_str(), MB_YESNOCANCEL | MB_DEFBUTTON2 | MB_ICONQUESTION);
    if (answer != IDYES && answer != IDNO)
        return;
    if (!w.flow.BeginImport(true))
        return;
    if (w.work)
        w.work->cancelled = true;
    try {
        if (w.sharing.service) w.sharing.service->pause();
        w.work = ImportAsync(file, save, answer == IDYES);
    } catch (...) {
        w.flow.FinishImport("worker unavailable");
        w.work.reset();
        if (w.sharing.service) w.sharing.service->resume();
        throw;
    }
    w.silent = false;
    w.view.status = L"正在导入存档，请稍候…";
    w.Refresh();
}

void ExportData(Window &w) {
    w.RefreshData();
    if (!w.view.ready) {
        BrowseFolder(w);
        if (!w.view.ready) return;
    }
    using Microsoft::WRL::ComPtr;
    ComPtr<IFileSaveDialog> picker;
    ComPtr<IFileDialogCustomize> options;
    constexpr DWORD includeSaves = 1;
    const COMDLG_FILTERSPEC types[] = {{L"开源仙剑四数据包", L"*.pal4data"}};
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&picker))) ||
        FAILED(picker.As(&options)) ||
        FAILED(picker->SetOptions(FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR | FOS_STRICTFILETYPES)) ||
        FAILED(picker->SetFileTypes(1, types)) || FAILED(picker->SetDefaultExtension(L"pal4data")) ||
        FAILED(picker->SetFileName(L"OpenPAL4.pal4data")) ||
        FAILED(picker->SetTitle(L"导出游戏数据包 · 仅支持正版 Steam / 方块游戏原始资源")) ||
        FAILED(picker->SetOkButtonLabel(L"开始导出")) ||
        FAILED(options->AddText(2, L"包含官方高清界面包，缺少时自动下载。请预留约 4 GB 空间。")) ||
        FAILED(options->AddCheckButton(includeSaves, L"同时打包当前游戏的存档和预览图", FALSE)))
        throw std::runtime_error("无法打开导出窗口。");
    const auto result = picker->Show(w.hwnd);
    if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED) || !IsWindow(w.hwnd)) return;
    ComPtr<IShellItem> item;
    BOOL saves{};
    PWSTR path{};
    if (FAILED(result) || FAILED(picker->GetResult(&item)) ||
        FAILED(options->GetCheckButtonState(includeSaves, &saves)) ||
        FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
        throw std::runtime_error("无法读取导出位置。");
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(path, CoTaskMemFree);
    const fs::path target(path);
    if (fs::exists(target)) throw std::runtime_error("文件已经存在，请换一个文件名，避免覆盖已有数据。");
    if (w.sharing.service && w.sharing.service->state().busy)
        throw std::runtime_error("请等待局域网传输完成后再导出。");
    if (!w.flow.BeginImport(saves != FALSE)) return;
    if (w.work) w.work->cancelled = true;
    try {
        if (w.sharing.service) w.sharing.service->pause();
        w.exportTarget = target;
        w.work = ExportAsync({w.directory, w.uiAssets, target, saves != FALSE});
    } catch (...) {
        w.flow.FinishImport("worker unavailable");
        w.work.reset();
        if (w.sharing.service) w.sharing.service->resume();
        throw;
    }
    w.view.exporting = true;
    w.view.status = L"正在准备游戏数据包…";
    w.view.path = target.wstring();
    w.Refresh();
}

void ManageData(Window &w) {
    // One native popup for pointer and keyboard activation. The button's
    // screen rectangle already includes DPI scaling and monitor placement.
    struct Popup {
        HMENU handle = CreatePopupMenu();
        ~Popup() { if (handle) DestroyMenu(handle); }
    } menu;
    constexpr int browse = 1, saves = 2, network = 3, package = 4;
    RECT box{};
    if (!menu.handle || !GetWindowRect(w.Button(Data), &box))
        throw std::runtime_error("无法打开数据与存档菜单");
    for (const auto &entry : ui::dataChoices)
        if (!AppendMenuW(menu.handle, MF_STRING, entry.saves ? saves : browse,
                         Wide(entry.saves ? entry.title : ui::chooseData).c_str()))
            throw std::runtime_error("无法添加数据与存档选项");
    if (!AppendMenuW(menu.handle, MF_STRING, package, L"导出游戏数据包（.pal4data）") ||
        !AppendMenuW(menu.handle, MF_STRING, network, L"局域网共享与存档同步"))
        throw std::runtime_error("无法添加数据与存档选项");
    TPMPARAMS params{sizeof(TPMPARAMS), box};
    const auto choice = TrackPopupMenuEx(menu.handle, TPM_RETURNCMD | TPM_NONOTIFY | TPM_CENTERALIGN,
                                         box.left + (box.right-box.left)/2, box.bottom, w.hwnd, &params);
    if (!IsWindow(w.hwnd) || w.view.page != Page::Home || w.Importing() || w.Downloading())
        return;
    if (choice == network)
        w.PageTo(Page::Lan);
    else if (choice && w.sharing.service && w.sharing.service->state().busy)
        MessageBoxW(w.hwnd, L"请先等待局域网任务完成，或在局域网共享中取消传输。", L"数据与存档", MB_OK);
    else if (choice == browse)
        BrowseFolder(w);
    else if (choice == saves)
        ImportSaves(w);
    else if (choice == package)
        ExportData(w);
}

void CopyGroup(HWND hwnd) {
    const auto group = Wide(ui::qq);
    const auto size = (group.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!memory)
        return;
    auto dest = GlobalLock(memory);
    if (dest) {
        memcpy(dest, group.c_str(), size);
        GlobalUnlock(memory);
        if (OpenClipboard(hwnd)) {
            const bool copied = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory);
            CloseClipboard();
            if (copied) {
                MessageBoxW(hwnd, L"已复制 QQ 群号。", L"关于", MB_OK);
                return;
            }
        }
    }
    GlobalFree(memory);
}
void Close(Window &w) {
    if (w.view.exporting) {
        w.work->cancelled = true;
        w.view.status = L"正在取消导出，清理暂存文件…";
        EnableWindow(w.Button(Exit), FALSE);
        InvalidateRect(w.hwnd, nullptr, FALSE);
        return;
    }
    if (w.Importing() && !w.afterUiInstall)
        return;
    if (w.work)
        w.work->cancelled = true;
    DestroyWindow(w.hwnd);
}
void LaunchGame(Window &w, bool settings) {
    if (w.sharing.service) w.sharing.service->pause();
    SavePath(w.directory.wstring());
    w.choice = LauncherChoice{w.directory, settings, w.uiAssets};
    Close(w);
}

void OfferHdUi(Window &w, Action action) {
    const auto prompt = L"运行游戏需要独立的高清界面包。现在下载并安装（约 " +
                        std::to_wstring((hd_ui::pin.size + 1048575) / 1048576) +
                        L" MB）？安装后会自动继续。\n\n也可将界面包解压到程序旁的 ui\\rmlui 目录。";
    if (MessageBoxW(w.hwnd, prompt.c_str(), L"缺少高清界面包", MB_YESNO | MB_ICONQUESTION) != IDYES ||
        !IsWindow(w.hwnd) || w.view.page != Page::Home || !w.flow.BeginImport(false))
        return;
    if (w.work) w.work->cancelled = true;
    try {
        if (w.sharing.service) w.sharing.service->pause();
        w.work = InstallHdUiAsync(hd_ui::Cache());
        w.afterUiInstall = action;
        w.uiPercent = -1;
    } catch (...) {
        w.flow.FinishImport("worker unavailable");
        w.work.reset();
        if (w.sharing.service) w.sharing.service->resume();
        throw;
    }
    w.view.status = L"正在下载高清界面包…";
    w.Refresh();
}

void Command(Window &w, int id) {
    if (w.view.exporting && (id == Exit || id == IDCANCEL)) {
        Close(w);
        return;
    }
    if (w.Importing() || w.Downloading())
        return;
    if (w.view.page == Page::Lan && !w.sharing.shownCode.empty() && id != Theme) {
        if (id == IDCANCEL || id == Back) id = LanPage::Reject;
        if (id != LanPage::Accept && id != LanPage::Reject) return;
    }
    if (id >= LanPage::Enabled && id < LanPage::Last) {
        w.sharing.Command(id);
        return;
    }
    switch (id) {
    case Play:
    case Settings:
        w.RefreshData();
        if (!w.view.ready) {
            MessageBoxW(w.hwnd, (w.view.path + L"\n\n" + w.view.status).c_str(), L"游戏数据",
                        MB_OK | MB_ICONWARNING);
            break;
        }
        if (w.uiAssets.empty())
            OfferHdUi(w, static_cast<Action>(id));
        else
            LaunchGame(w, id == Settings);
        break;
    case Data:
        ManageData(w);
        break;
    case About:
        w.PageTo(Page::About);
        break;
    case Help:
        w.PageTo(Page::Help);
        break;
    case Github:
    case Cnb:
        ShellExecuteW(w.hwnd, L"open", Wide(id == Github ? ui::github : ui::cnb).c_str(), nullptr, nullptr,
                      SW_SHOWNORMAL);
        break;
    case QQ:
        CopyGroup(w.hwnd);
        break;
    case Back:
        w.PageTo(Page::Home);
        break;
    case IDCANCEL:
    case Exit:
        if (w.view.page == Page::Home)
            Close(w);
        else
            w.PageTo(Page::Home);
        break;
    case Theme:
        w.ApplyTheme(ui::nextTheme(w.view.theme));
        if (!w.preferences.Save(w.view.theme))
            MessageBoxW(w.hwnd, L"主题已切换，但无法保存到当前用户，下次启动时可能恢复原设置。", L"主题",
                        MB_OK | MB_ICONWARNING);
        break;
    case Version:
        if (!w.work) {
            w.work = CheckAsync();
            w.flow.BeginCheck();
        }
        w.silent = false;
        w.Refresh();
        break;
    case Update:
        if (!w.work && w.flow.ShowUpdateDetails())
            w.PageTo(Page::Update);
        break;
    case Download:
        if (!w.work && w.flow.State().details) {
            w.work = DownloadAsync(w.manifest);
            w.flow.BeginDownload();
            w.view.percent = 0;
            w.Refresh();
        }
        break;
    case Crash:
        if (w.report && !w.upload) {
            auto job = std::make_shared<std::atomic<int>>(0);
            std::thread([job, report = *w.report] {
                try {
                    *job = UploadCrash(report) ? 1 : -1;
                } catch (...) {
                    *job = -1;
                }
            }).detach();
            w.upload = job;
            w.view.uploading = true;
            w.view.report = L"正在上传崩溃记录…";
            w.Refresh();
        }
        break;
    }
}

void Tick(Window &w) {
    if (w.upload && w.upload->load()) {
        const bool ok = w.upload->load() > 0;
        w.upload.reset();
        w.view.uploading = false;
        if (ok) {
            w.view.report = L"崩溃记录已上传，报告编号：" + Wide(w.report->id);
            w.report.reset();
            w.view.uploaded = true;
        } else {
            w.view.report = L"崩溃记录上传失败 · 点击重试";
        }
        w.Refresh();
    }
    if (w.report && !w.upload && w.view.page == Page::Home && !IsIconic(w.hwnd))
        InvalidateRect(w.Button(Crash), nullptr, FALSE);
    if (!w.work)
        return;
    if (w.view.exporting && !w.work->cancelled) {
        std::lock_guard lock(w.work->statusMutex);
        if (!w.work->status.empty()) {
            auto status = Wide(w.work->status);
            if (status != w.view.status) {
                w.view.status = std::move(status);
                InvalidateRect(w.hwnd, nullptr, FALSE);
            }
        }
    }
    if (w.afterUiInstall) {
        const int percent = int(w.work->done.load() * 100 / hd_ui::pin.size);
        if (percent != w.uiPercent) {
            w.uiPercent = percent;
            w.view.status = percent < 100 ? L"正在下载高清界面包 " + std::to_wstring(percent) + L"%"
                                           : L"正在校验并安装高清界面包…";
            InvalidateRect(w.hwnd, nullptr, FALSE);
        }
    }
    if (w.Downloading() && w.manifest.size) {
        w.flow.ReportProgress(w.work->done.load(), w.manifest.size);
        const auto percent = int(w.flow.State().done * 100 / w.manifest.size);
        if (w.view.percent != percent) {
            w.view.percent = percent;
            const auto area = ProgressBounds(w.view);
            InvalidateRect(w.hwnd, &area, FALSE);
        }
    }
    if (!w.work->finished.load(std::memory_order_acquire))
        return;
    auto job = std::move(w.work);
    std::wstring notice;
    const bool failed = !job->error.empty();
    if (w.view.exporting) {
        w.view.exporting = false;
        w.flow.FinishImport(job->error);
        if (w.sharing.service) w.sharing.service->resume();
        w.RefreshData();
        if (!failed)
            notice = L"游戏数据包已导出：\n" + w.exportTarget.wstring();
        else if (!job->cancelled) {
            notice = L"导出失败：" + Wide(job->error);
            if (job->error.find("CPK") != std::string::npos || job->error.find("音频") != std::string::npos)
                notice += L"\n仅支持正版 Steam / 方块游戏原始资源，请先验证或修复游戏文件再重试。";
        }
        w.exportTarget.clear();
    } else if (w.afterUiInstall) {
        const auto action = *w.afterUiInstall;
        w.afterUiInstall.reset();
        w.flow.FinishImport(job->error);
        w.RefreshData();
        if (w.view.ready && !w.uiAssets.empty()) {
            LaunchGame(w, action == Settings);
            return;
        }
        if (w.sharing.service) w.sharing.service->resume();
        w.Refresh();
        notice = L"未能完成高清界面安装。请重试，或将官方高清界面包解压到程序旁的 ui\\rmlui 目录。";
        if (failed) notice += L"\n" + Wide(job->error);
    } else if (w.Importing()) {
        w.flow.FinishImport(job->error);
        if (w.sharing.service) w.sharing.service->resume();
        w.RefreshData();
        notice = failed ? L"存档导入失败：" + Wide(job->error)
                        : L"已导入 " + std::to_wstring(job->imported.savedSlots) + L" 个存档，跳过 " +
                              std::to_wstring(job->imported.skippedSlots) + L" 个。";
    } else if (w.Downloading()) {
        w.flow.FinishDownload(job->error);
        w.view.percent = -1;
        if (failed) {
            w.flow.ShowUpdateDetails();
            notice = L"下载失败，可重试：" + Wide(job->error);
        } else {
            try {
                StartUpdateInstall(job->result.staged, w.manifest);
                Close(w);
                return;
            } catch (const std::exception &error) {
                w.flow.CancelInstall();
                w.flow.ShowUpdateDetails();
                w.Refresh();
                const auto message = Wide(error.what()) + L"\n已校验的更新包保留在：\n" + job->result.staged.wstring();
                MessageBoxW(w.hwnd, message.c_str(), L"自动安装失败", MB_OK | MB_ICONWARNING);
                return;
            }
        }
    } else {
        if (!failed)
            w.manifest = job->result.manifest;
        w.flow.FinishCheck({w.manifest.version, w.manifest.releaseNotes, w.manifest.size},
                           job->result.available, job->error);
        if (!w.silent) {
            if (failed)
                notice = L"更新检查失败，可重试：" + Wide(job->error);
            else if (job->result.unpublished)
                notice = L"Windows 更新频道尚未发布。";
            else if (!job->result.available)
                notice = L"当前已是最新版本。";
            else if (w.view.page == Page::Home && w.flow.ShowUpdateDetails())
                w.PageTo(Page::Update);
        }
    }
    w.Refresh();
    if (!notice.empty())
        MessageBoxW(w.hwnd, notice.c_str(), Wide(ui::title).c_str(),
                    MB_OK | (failed ? MB_ICONWARNING : MB_ICONINFORMATION));
}

LRESULT CALLBACK Procedure(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto *p = reinterpret_cast<Window *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        p = static_cast<Window *>(reinterpret_cast<CREATESTRUCTW *>(lp)->lpCreateParams);
        p->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(p));
    }
    if (!p)
        return DefWindowProcW(hwnd, msg, wp, lp);
    try {
        switch (msg) {
        case WM_CREATE:
            CreateControls(*p);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            const auto dc = BeginPaint(hwnd, &ps);
            PaintBackground(dc, p->view, ps.rcPaint, &p->sharing.display);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_DRAWITEM: {
            const auto &item = *reinterpret_cast<DRAWITEMSTRUCT *>(lp);
            if (item.CtlID >= LanPage::Enabled && item.CtlID < LanPage::Last) {
                PaintLanControl(item, p->view, p->sharing.display,
                                GetPropW(item.hwndItem, L"Hover") != nullptr);
                return TRUE;
            }
            PaintButton(item.hDC, p->view, static_cast<Action>(item.CtlID), item.itemState,
                        GetPropW(item.hwndItem, L"Hover") != nullptr);
            return TRUE;
        }
        case WM_SETTINGCHANGE:
        case WM_THEMECHANGED:
        case WM_SYSCOLORCHANGE:
            p->OnSystemThemeChange();
            break;
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX:
        case WM_CTLCOLORSTATIC: {
            auto dc = reinterpret_cast<HDC>(wp);
            const auto &palette = p->view.Colors();
            const auto panel = RGB(palette.panel >> 16, palette.panel >> 8, palette.panel);
            SetTextColor(dc, RGB(palette.text >> 16, palette.text >> 8, palette.text));
            SetBkColor(dc, panel);
            SetDCBrushColor(dc, panel);
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        }
        case WM_COMMAND:
            if (!HIWORD(wp) || (LOWORD(wp)==LanPage::Peers && HIWORD(wp)==CBN_SELCHANGE))
                Command(*p, LOWORD(wp));
            return 0;
        case WM_TIMER:
            if (wp == 2) {
                if (!p->Importing()) {
                    const auto wasBusy = p->sharing.busy;
                    if (p->sharing.Poll()) {
                        p->RefreshData();
                        if (p->view.ready) SavePath(p->directory.wstring());
                    } else if (!wasBusy && p->sharing.busy) {
                        p->view.status = L"局域网任务进行中 · 打开「数据与存档」查看或取消";
                        InvalidateRect(p->hwnd, nullptr, FALSE);
                    }
                    if (p->sharing.requested && p->view.page != Page::Lan && !p->Downloading() &&
                        IsWindowEnabled(hwnd))
                        p->PageTo(Page::Lan);
                    if (p->view.page == Page::Lan &&
                        bool(GetWindowLongPtrW(p->Button(Back), GWL_STYLE) & WS_VISIBLE) != p->sharing.shownCode.empty())
                        ShowWindow(p->Button(Back), p->sharing.shownCode.empty() ? SW_SHOWNA : SW_HIDE);
                }
                return 0;
            }
            Tick(*p);
            return 0;
        case WM_CLOSE:
            Close(*p);
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd, 1);
            KillTimer(hwnd, 2);
            DeleteObject(p->font);
            PostQuitMessage(0);
            return 0;
        }
    } catch (const std::exception &error) {
        try {
            MessageBoxW(hwnd, Wide(error.what()).c_str(), L"OpenPAL4", MB_OK | MB_ICONWARNING);
        } catch (...) {
            MessageBoxW(hwnd, L"操作失败，请重试。", L"OpenPAL4", MB_OK | MB_ICONWARNING);
        }
        return msg == WM_CREATE ? -1 : 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
} // namespace

std::optional<LauncherChoice> ShowWindowsLauncher(const std::filesystem::path &initial) {
    struct ComScope {
        HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        ~ComScope() {
            if (SUCCEEDED(result))
                CoUninitialize();
        }
    } com;
    PaintSession session;
    WNDCLASSEXW cls{};
    cls.cbSize = sizeof(cls);
    cls.lpfnWndProc = Procedure;
    cls.hInstance = GetModuleHandleW(nullptr);
    cls.lpszClassName = L"OpenPAL4WindowsLauncher";
    cls.hIcon = WindowIcon(false);
    cls.hIconSm = WindowIcon(true);
    cls.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    if (!RegisterClassExW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        throw std::runtime_error("launcher window class failed");
    Window state;
    ThemeWatch themeWatch(state.preferences);
    const auto saved = SavedPath();
    state.directory = fs::absolute(saved.empty() ? initial : fs::path(saved)).lexically_normal();
    if (!state.directory.has_filename())
        state.directory = state.directory.parent_path();
    const auto dc = GetDC(nullptr);
    const float scale = float(GetDeviceCaps(dc, LOGPIXELSX)) / 96.f;
    ReleaseDC(nullptr, dc);
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    state.view.scale = (std::min)({scale, float(work.right - work.left - 40) / ui::width,
                                   float(work.bottom - work.top - 80) / ui::height});
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    RECT bounds{0, 0, state.Px(ui::width), state.Px(ui::height)};
    AdjustWindowRect(&bounds, style, FALSE);
    const auto width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
    auto window = CreateWindowExW(0, cls.lpszClassName, Wide(ui::title).c_str(), style,
                                  (work.left + work.right - width) / 2, (work.top + work.bottom - height) / 2,
                                  width, height, nullptr, nullptr, cls.hInstance, &state);
    if (!window)
        throw std::runtime_error("launcher window failed");
    ShowWindow(window, SW_SHOW);
    MSG msg{};
    for (;;) {
        if (!PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            const HANDLE changed = themeWatch.Event();
            const auto result = MsgWaitForMultipleObjectsEx(changed ? 1 : 0, &changed, INFINITE, QS_ALLINPUT,
                                                            MWMO_INPUTAVAILABLE);
            if (result == WAIT_FAILED)
                throw std::runtime_error("launcher message wait failed");
            if (changed && result == WAIT_OBJECT_0) {
                themeWatch.Arm();
                state.OnSystemThemeChange();
            }
            continue;
        }
        if (msg.message == WM_QUIT)
            break;
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN && msg.hwnd != state.notes) {
            if (msg.hwnd == state.sharing.Control(LanPage::Peers)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
                continue;
            }
            if (msg.hwnd == state.sharing.Control(LanPage::Address)) {
                SendMessageW(state.sharing.Control(LanPage::Discover), BM_CLICK, 0, 0);
                continue;
            }
            SendMessageW(msg.hwnd == window ? state.Button(Play) : msg.hwnd, BM_CLICK, 0, 0);
            continue;
        }
        if (!IsDialogMessageW(window, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    return state.choice;
}
} // namespace pal4::sdl_game
