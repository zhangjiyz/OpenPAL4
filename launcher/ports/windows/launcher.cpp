#include "launcher.h"
#include "jobs.h"
#include "crash.h"
#include "launcher/core/flow/launcher_flow.h"
#include "paint.h"
#include "theme.h"
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shellapi.h>
#include <algorithm>
#include <stdexcept>
#include <thread>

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
    launcher::Flow flow;
    launcher::UpdateManifest manifest;
    std::shared_ptr<Worker> work;
    std::optional<PendingCrash> report;
    std::shared_ptr<std::atomic<int>> upload;
    std::optional<LauncherChoice> choice;
    fs::path directory;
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
        view.status = view.ready
                          ? L"游戏数据已就绪"
                          : L"缺少 " + missing + L" · 请选择原版 gamedata 目录，或验证游戏文件完整性。";
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    void Refresh() {
        const bool home = view.page == Page::Home;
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
                visible = !home;
            if (id == Download)
                visible = view.page == Page::Update && !Downloading();
            const auto button = Button(id);
            SetWindowTextW(button, Label(id, view).c_str());
            EnableWindow(button, !Importing() && !Downloading() && !(id == Crash && upload));
            ShowWindow(button, visible ? SW_SHOWNA : SW_HIDE);
            InvalidateRect(button, nullptr, FALSE);
        }
        ShowWindow(notes, home ? SW_HIDE : SW_SHOWNA);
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
        SetFocus(Button(page == Page::Home ? Play : Back));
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
    for (int i = Play; i < End; ++i) {
        const auto id = static_cast<Action>(i);
        const auto r = Bounds(id);
        auto button = CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_TABSTOP | BS_OWNERDRAW, w.Px(r.x),
                                      w.Px(r.y), w.Px(r.w), w.Px(r.h), w.hwnd,
                                      reinterpret_cast<HMENU>(static_cast<INT_PTR>(i)), nullptr, nullptr);
        if (!button)
            throw std::runtime_error("Cannot create launcher controls");
        SetWindowSubclass(button, Hover, 1, 0);
    }
    w.notes =
        CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_MULTILINE | ES_READONLY | WS_VSCROLL | WS_TABSTOP, 0,
                        0, 0, 0, w.hwnd, nullptr, nullptr, nullptr);
    w.font =
        CreateFontW(-w.Px(19), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                    CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    w.ApplyTheme(w.preferences.Load());
    SendMessageW(w.notes, WM_SETFONT, reinterpret_cast<WPARAM>(w.font), FALSE);
    w.report = FindCrash(ReportDirectory());
    w.view.report = Wide(ui::upload);
    w.view.version = Wide(PlatformVersion(PAL4_LAUNCHER_VERSION));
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
        MessageBoxW(w.hwnd, prompt.c_str(), L"导入存档", MB_YESNOCANCEL | MB_DEFBUTTON2 | MB_ICONQUESTION);
    if (answer != IDYES && answer != IDNO)
        return;
    if (!w.flow.BeginImport(true))
        return;
    if (w.work)
        w.work->cancelled = true;
    try {
        w.work = ImportAsync(file, save, answer == IDYES);
    } catch (...) {
        w.flow.FinishImport("worker unavailable");
        w.work.reset();
        throw;
    }
    w.silent = false;
    w.view.status = L"正在导入存档，请稍候…";
    w.Refresh();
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
    if (w.Importing())
        return;
    if (w.work)
        w.work->cancelled = true;
    DestroyWindow(w.hwnd);
}
void Command(Window &w, int id) {
    if (w.Importing() || w.Downloading())
        return;
    switch (id) {
    case Play:
    case Settings:
        w.RefreshData();
        if (!w.view.ready) {
            MessageBoxW(w.hwnd, (w.view.path + L"\n\n" + w.view.status).c_str(), L"游戏数据",
                        MB_OK | MB_ICONWARNING);
            break;
        }
        SavePath(w.directory.wstring());
        w.choice = LauncherChoice{w.directory, id == Settings};
        Close(w);
        break;
    case Browse:
        BrowseFolder(w);
        break;
    case Import:
        ImportSaves(w);
        break;
    case About:
        w.PageTo(Page::About);
        break;
    case Help:
        w.PageTo(Page::Help);
        break;
    case Github:
    case Gitee:
        ShellExecuteW(w.hwnd, L"open", Wide(id == Github ? ui::github : ui::gitee).c_str(), nullptr, nullptr,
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
        w.view.version = L"正在检查更新…";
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
    if (w.Downloading() && w.manifest.size) {
        w.flow.ReportProgress(w.work->done.load(), w.manifest.size);
        const auto percent = int(w.flow.State().done * 100 / w.manifest.size);
        if (w.view.percent != percent) {
            w.view.percent = percent;
            InvalidateRect(w.hwnd, nullptr, FALSE);
        }
    }
    if (!w.work->finished.load(std::memory_order_acquire))
        return;
    auto job = std::move(w.work);
    std::wstring notice;
    const bool failed = !job->error.empty();
    if (w.Importing()) {
        w.flow.FinishImport(job->error);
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
            w.flow.CancelInstall();
            notice = L"更新已下载并校验：\n" + job->result.staged.wstring() + L"\n请退出游戏后手动安装。";
            w.PageTo(Page::Home);
        }
    } else {
        w.view.version = Wide(PlatformVersion(PAL4_LAUNCHER_VERSION));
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
            PaintBackground(dc, p->view);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_DRAWITEM: {
            const auto &item = *reinterpret_cast<DRAWITEMSTRUCT *>(lp);
            PaintButton(item.hDC, p->view, static_cast<Action>(item.CtlID), item.itemState,
                        GetPropW(item.hwndItem, L"Hover") != nullptr);
            return TRUE;
        }
        case WM_SETTINGCHANGE:
        case WM_THEMECHANGED:
        case WM_SYSCOLORCHANGE:
            p->OnSystemThemeChange();
            break;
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
            if (!HIWORD(wp))
                Command(*p, LOWORD(wp));
            return 0;
        case WM_TIMER:
            Tick(*p);
            return 0;
        case WM_CLOSE:
            Close(*p);
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd, 1);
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
    WNDCLASSW cls{};
    cls.lpfnWndProc = Procedure;
    cls.hInstance = GetModuleHandleW(nullptr);
    cls.lpszClassName = L"OpenPAL4WindowsLauncher";
    cls.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    if (!RegisterClassW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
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
