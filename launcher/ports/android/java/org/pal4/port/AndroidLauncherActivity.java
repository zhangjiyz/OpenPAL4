package org.pal4.port;

import android.Manifest;
import android.app.Activity;
import android.app.ActivityOptions;
import android.app.PendingIntent;
import android.content.ClipData;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageInstaller;
import android.content.res.Configuration;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.provider.Settings;
import android.view.View;

import java.io.IOException;
import java.util.UUID;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

import static org.pal4.port.AndroidGameSettings.*;

/** The update installer always delegates the final decision to Android's installer. */
public final class AndroidLauncherActivity extends Activity {
    private static final String INSTALL_RESULT = "org.pal4.port.INSTALL_RESULT";
    private static final ExecutorService WORKER = Executors.newSingleThreadExecutor();
    // A slow or offline mirror must not queue ahead of data checks, imports or starting a game.
    private static final ExecutorService INDEX_WORKER = Executors.newSingleThreadExecutor();
    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    private static final int INSTALL_PERMISSION = 41;
    private static final int PICK_USER_DATA = 42;
    private static final int UPDATE_NOTIFICATIONS = 43;
    private static final String LAUNCHER_PREFERENCES = "pal4_launcher";
    private static final String THEME_MODE = "theme_mode";
    private void showDisplaySettings() {
        SharedPreferences prefs = displaySettings(this);
        launcher.showDisplaySettings(showFps(this), prefs.getBoolean(SHOW_FPS_GRAPH, false),
            debugMenuEnabled(this), prefs.getBoolean(COMBAT_TILT, true),
            prefs.getBoolean(MOBILE_UI, true), sceneSamples(this),
            prefs.getInt(SAMPLE_MASK, SceneSamples.UNKNOWN), fpsLimit(this), anisotropy(this),
            (fps, graph, debug, tilt, mobile, samples, limit, anisotropy) -> prefs.edit().putBoolean(SHOW_FPS, fps)
                .putBoolean(SHOW_FPS_GRAPH, graph).putBoolean(DEBUG_MENU, debug).putBoolean(COMBAT_TILT, tilt)
                .putBoolean(MOBILE_UI, mobile).putInt(SCENE_SAMPLES, samples)
                .putInt(FPS_LIMIT, limit).putInt(ANISOTROPY, anisotropy).apply());
    }
    private State state;
    private AndroidLauncherView launcher;
    private AndroidLauncherView.UpdateDialog updateDialog;
    private int themeMode;

    private static final class State {
        volatile AndroidLauncherActivity owner;
        final LauncherFlow flow = new LauncherFlow();
        // After process death only Android can restore an already committed session.
        boolean busy() { return waitingPermission || committing || flow.busy(); }
        boolean waitingPermission;
        boolean waitingNotification;
        boolean committing;
        long nextAutoCheck;
        long checkGeneration;
        boolean showDetails;
        int targetVersion;
        int session = -1;
        Integer importPercent; // null: no import, -1: waiting for the package size
        int downloadPercent = -1;
        String downloadError = "";
        boolean downloading() { return downloadPercent >= 0; }
        String installToken;
        String message = "";
        AndroidUpdateClient.UpdateInfo update;
        volatile boolean scanningCrash = true;
        volatile boolean uploadingCrash;
        volatile boolean crashAvailable;
        volatile String crashMessage = "正在检查本地崩溃报告…";
        boolean initialGameFocus = true;
        boolean rescanAfterGame;
        String dataError; // null while unverified, empty when ready
        boolean dataCheckRunning;
        boolean waitingForDataFile;
        boolean importSaves; // optional content of a full game data package
        boolean savesOnly;
        boolean overwriteSaves;

        void show(String text) {
            message = text;
            refreshOwner();
        }

        void importFailed(String reason) {
            show("导入未完成：" + reason);
            AndroidLauncherActivity activity = owner;
            if (activity != null && !activity.isFinishing() && !activity.isDestroyed())
                activity.launcher.showImportFailure(reason);
        }

        void refreshOwner() {
            AndroidLauncherActivity activity = owner;
            if (activity != null) activity.runOnUiThread(() -> {
                if (owner != null) owner.refresh();
            });
        }
    }

    @Override protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        Object savedTheme = themePreferences().getAll().get(THEME_MODE);
        themeMode = LauncherUi.themeMode(savedTheme instanceof Integer ? (Integer) savedTheme : 0);
        State retained = (State) getLastNonConfigurationInstance();
        state = retained != null ? retained : new State();
        state.owner = this;
        if (saved != null && retained == null) {
            state.session = saved.getInt("session", -1);
            state.waitingPermission = saved.getBoolean("permission", false);
            state.committing = saved.getBoolean("committing", false);
            state.installToken = saved.getString("installToken");
            state.targetVersion = saved.getInt("targetVersion");
            state.rescanAfterGame = saved.getBoolean("rescanAfterGame", false);
            state.waitingForDataFile = saved.getBoolean("waitingForDataFile", false);
            state.importSaves = saved.getBoolean("importSaves", false);
            state.savesOnly = saved.getBoolean("savesOnly", false);
            state.overwriteSaves = state.savesOnly && saved.getBoolean("overwriteSaves", false);
        }
        launcher = new AndroidLauncherView(this, themeMode, systemLight(getResources().getConfiguration()),
            this::launchGame,
            this::showDisplaySettings, () -> pickData(false), () -> pickData(true),
            this::uploadCrashReport, this::showUpdateDetails, this::cycleTheme, this::finish);
        setContentView(launcher);
        AndroidLauncherView.enterFullscreen(getWindow());
        launcher.styleSystemBars(getWindow());
        if (AndroidUpdateRestart.completed(this)) {
            updateCompleted();
        } else if (INSTALL_RESULT.equals(getIntent().getAction())) {
            handleResult(getIntent());
        } else if (state.committing &&
                   !AndroidUpdateRestart.ownsCallback(this, state.session, state.installToken)) {
            failInstall("安装已结束，请重新打开启动器查看更新。");
        }
        refresh();
        if (retained == null) {
            scanCrashReport();
            checkData(false);
        }
    }

    @Override protected void onResume() {
        super.onResume();
        AndroidUpdateRestart.dismissNotice(this);
        if (state.showDetails && updateDialog == null) showUpdateDetails();
        // A launcher resumed from Home need not go through onCreate again.
        if (!state.showDetails && !BuildConfig.GITEE_RELEASE_REPO.isEmpty()
                && SystemClock.elapsedRealtime() >= state.nextAutoCheck) checkForUpdate();
        if (state.rescanAfterGame) {
            state.rescanAfterGame = false;
            if (!state.scanningCrash) {
                state.scanningCrash = true;
                state.crashMessage = "正在检查本地崩溃报告…";
                scanCrashReport();
            }
        }
        refresh();
    }

    @Override public Object onRetainNonConfigurationInstance() { return state; }

    @Override public void onConfigurationChanged(Configuration configuration) {
        super.onConfigurationChanged(configuration);
        if (themeMode == 0) {
            launcher.setLauncherTheme(themeMode, systemLight(configuration));
            launcher.styleSystemBars(getWindow());
        }
    }

    private SharedPreferences themePreferences() {
        return getSharedPreferences(LAUNCHER_PREFERENCES, Context.MODE_PRIVATE);
    }

    private static boolean systemLight(Configuration configuration) {
        return (configuration.uiMode & Configuration.UI_MODE_NIGHT_MASK) == Configuration.UI_MODE_NIGHT_NO;
    }

    private void cycleTheme() {
        int next = LauncherUi.nextTheme(themeMode);
        themePreferences().edit().putInt(THEME_MODE, next).apply();
        themeMode = next;
        launcher.setLauncherTheme(themeMode, systemLight(getResources().getConfiguration()));
        launcher.styleSystemBars(getWindow());
    }

    @Override protected void onSaveInstanceState(Bundle out) {
        super.onSaveInstanceState(out);
        out.putInt("session", state.session);
        out.putBoolean("permission", state.waitingPermission);
        out.putBoolean("committing", state.committing);
        out.putString("installToken", state.installToken);
        out.putInt("targetVersion", state.targetVersion);
        out.putBoolean("rescanAfterGame", state.rescanAfterGame);
        out.putBoolean("waitingForDataFile", state.waitingForDataFile);
        out.putBoolean("importSaves", state.importSaves);
        out.putBoolean("savesOnly", state.savesOnly);
        out.putBoolean("overwriteSaves", state.overwriteSaves);
    }

    @Override public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            launcher.styleSystemBars(getWindow());
            AndroidLauncherView.hideSystemBars(getWindow());
        }
    }

    private void refresh() {
        if (isFinishing() || isDestroyed()) return;
        String dataStatus = state.dataError == null ? "正在检查游戏数据…"
            : state.dataError.isEmpty() ? "游戏数据已就绪。"
            : state.dataError;
        launcher.renderData(dataStatus, state.message, state.importPercent);
        refreshUpdateDialog();
        boolean canUpdate = !state.busy() && !state.waitingNotification && !state.waitingForDataFile && !state.dataCheckRunning;
        launcher.updateIcon.setVisibility(state.update == null ? View.GONE : View.VISIBLE);
        launcher.updateIcon.setEnabled(state.downloading() || (canUpdate && !state.flow.checking()));
        launcher.play.setEnabled(!state.busy() && !state.scanningCrash && !state.dataCheckRunning &&
            !state.waitingForDataFile);
        launcher.importData.setEnabled(canUpdate);
        launcher.importSaves.setEnabled(canUpdate);
        launcher.exit.setEnabled(!state.busy() && !state.uploadingCrash && !state.waitingForDataFile);
        launcher.renderCrash(state.crashMessage, state.crashAvailable, state.uploadingCrash || state.scanningCrash);
        if (state.initialGameFocus && launcher.play.isEnabled()) {
            state.initialGameFocus = false;
            launcher.play.requestFocus();
        }
    }

    private void scanCrashReport() {
        final State task = state;
        final Context context = getApplicationContext();
        WORKER.execute(() -> {
            try {
                task.crashAvailable = AndroidCrashReporter.prepare(context);
                task.crashMessage = task.crashAvailable
                    ? "检测到崩溃记录。仅在点击「上传崩溃记录」后提交设备品牌和型号、系统与游戏版本、运行日志、场景状态及可用的崩溃堆栈。" : "";
            } catch (IOException | RuntimeException e) {
                task.crashMessage = "无法检查崩溃报告：" + detail(e);
            } finally {
                task.scanningCrash = false;
                task.refreshOwner();
            }
        });
    }

    private void uploadCrashReport() {
        if (!state.crashAvailable || state.uploadingCrash || state.scanningCrash) return;
        final State task = state;
        final Context context = getApplicationContext();
        task.uploadingCrash = true;
        task.crashMessage = "正在上传崩溃报告…";
        refresh();
        WORKER.execute(() -> {
            try {
                String id = AndroidCrashReporter.upload(context);
                task.crashAvailable = false;
                task.crashMessage = "崩溃报告已上传，报告编号：" + id;
            } catch (IOException | RuntimeException e) {
                task.crashMessage = "崩溃记录上传失败，请重试：" + detail(e);
            } finally {
                task.uploadingCrash = false;
                task.refreshOwner();
            }
        });
    }

    private void checkForUpdate() {
        final State task = state;
        if (task.busy() || task.waitingForDataFile || !task.flow.beginCheck()) return;
        refresh();
        final long generation = ++task.checkGeneration;
        task.nextAutoCheck = SystemClock.elapsedRealtime() + 5 * 60_000L;
        INDEX_WORKER.execute(() -> {
            try {
                AndroidUpdateClient.UpdateInfo result = AndroidUpdateClient.check();
                MAIN.post(() -> finishCheck(task, generation, result, null));
            } catch (IOException | RuntimeException e) {
                MAIN.post(() -> finishCheck(task, generation, null, e));
            }
        });
    }

    private static void finishCheck(State task, long generation, AndroidUpdateClient.UpdateInfo result, Exception error) {
        if (generation != task.checkGeneration) return; // import superseded this check
        boolean newer = result != null && result.isNewerThan(BuildConfig.VERSION_CODE);
        if (!task.flow.finishCheck(error == null, newer, result == null ? 0 : result.size)) return;
        if (result != null) task.update = newer ? result : null;
        task.refreshOwner();
    }

    private void refreshUpdateDialog() {
        if (updateDialog != null)
            updateDialog.render(state.downloadPercent, state.waitingNotification, state.downloadError);
    }

    private void showUpdateDetails() {
        if (state.update == null || state.waitingForDataFile || updateDialog != null) return;
        // A hidden or recreated download dialog observes the same native transfer.
        if (!state.downloading() && (state.busy() || !state.flow.details(true))) return;
        state.showDetails = true;
        updateDialog = launcher.showUpdateDetails(state.update, this::requestUpdate, () -> {
            state.flow.details(false);
            state.showDetails = false;
            state.downloadError = "";
            updateDialog = null;
        });
        refreshUpdateDialog();
    }

    private void requestUpdate() {
        if (state.busy() || state.waitingNotification || state.update == null) return;
        if (!state.flow.download()) return;
        state.message = "";
        state.downloadPercent = 0;
        state.downloadError = "";
        if (Build.VERSION.SDK_INT >= 33 && AndroidUpdateRestart.needsNotificationPermission(this)
                && !displaySettings(this).getBoolean("asked_update_notifications", false)) {
            state.waitingNotification = true;
            refresh();
            displaySettings(this).edit().putBoolean("asked_update_notifications", true).apply();
            try {
                requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS}, UPDATE_NOTIFICATIONS);
                return;
            } catch (RuntimeException unavailable) {
                state.waitingNotification = false;
            }
        }
        downloadUpdate();
    }

    @Override public void onRequestPermissionsResult(int request, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(request, permissions, results);
        if (request != UPDATE_NOTIFICATIONS || !state.waitingNotification) return;
        state.waitingNotification = false;
        downloadUpdate(); // Delivery of the optional completion notice never gates installation.
    }

    private void downloadUpdate() {
        if (state.update == null) return;
        final State task = state;
        final Context context = getApplicationContext();
        final AndroidUpdateClient.UpdateInfo selected = task.update;
        task.targetVersion = selected.versionCode;
        refresh();
        WORKER.execute(() -> {
            try {
                int id = AndroidUpdateClient.download(context, selected, value -> MAIN.post(() -> {
                    int percent = task.flow.progress(value, 100);
                    if (percent < 0 || percent == task.downloadPercent) return;
                    task.downloadPercent = percent;
                    if (task.owner != null) task.owner.refreshUpdateDialog();
                }));
                MAIN.post(() -> {
                    task.downloadPercent = -1;
                    if (task.flow.finishDownload(task.owner != null) && task.owner != null) {
                        task.session = id;
                        task.showDetails = false;
                        if (task.owner.updateDialog != null) task.owner.updateDialog.window.dismiss();
                        task.owner.installDownloaded();
                    } else {
                        AndroidUpdateClient.abandon(context, id);
                        task.showDetails = false;
                        task.show("下载已取消，请重试。");
                    }
                });
            } catch (IOException | RuntimeException e) {
                MAIN.post(() -> {
                    task.flow.finishDownload(false);
                    task.downloadPercent = -1;
                    String error = "下载更新失败：" + detail(e);
                    if (task.showDetails && task.flow.details(true)) {
                        task.downloadError = error;
                        task.refreshOwner();
                    } else {
                        task.show(error);
                    }
                });
            }
        });
    }

    private void installDownloaded() {
        if (state.session < 0 || state.committing) return;
        if (!getPackageManager().canRequestPackageInstalls()) {
            state.waitingPermission = true;
            state.show("请允许此应用安装更新，返回后继续。");
            try {
                startActivityForResult(new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                    Uri.parse("package:" + getPackageName())), INSTALL_PERMISSION);
            } catch (RuntimeException e) { failInstall("无法打开安装授权：" + detail(e)); }
            return;
        }
        state.waitingPermission = false;
        state.committing = true;
        state.installToken = "pal4-install:" + UUID.randomUUID();
        state.show("请在系统界面确认安装。如未自动重开，请点完成通知或从桌面打开。");
        Intent callback = new Intent(this, AndroidLauncherActivity.class)
            .setAction(INSTALL_RESULT).setData(Uri.parse(state.installToken))
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_SINGLE_TOP);
        int flags = PendingIntent.FLAG_UPDATE_CURRENT;
        if (Build.VERSION.SDK_INT >= 31) flags |= PendingIntent.FLAG_MUTABLE;
        try {
            Bundle options = null;
            if (Build.VERSION.SDK_INT >= 35) {
                options = ActivityOptions.makeBasic().setPendingIntentCreatorBackgroundActivityStartMode(
                    ActivityOptions.MODE_BACKGROUND_ACTIVITY_START_ALLOWED).toBundle();
            }
            PendingIntent pending = PendingIntent.getActivity(this, state.session, callback, flags, options);
            if (!AndroidUpdateRestart.remember(this, state.session, state.targetVersion, state.installToken))
                throw new IOException("无法保存安装状态。");
            AndroidUpdateClient.commit(this, state.session, pending.getIntentSender());
        } catch (IOException | RuntimeException e) { failInstall("安装更新失败：" + detail(e)); }
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request == PICK_USER_DATA) {
            if (!state.waitingForDataFile) return;
            state.waitingForDataFile = false;
            if (result != RESULT_OK) {
                state.show("已取消选择文件。");
                return;
            }
            Uri uri = data == null ? null : data.getData();
            ClipData clip = data == null ? null : data.getClipData();
            if (uri == null && clip != null && clip.getItemCount() == 1)
                uri = clip.getItemAt(0).getUri();
            if (uri == null) state.importFailed("系统文件选择器未返回可读取的文件，请重新选择一个本地数据包。");
            else importSelectedData(uri);
            return;
        }
        if (request != INSTALL_PERMISSION || !state.waitingPermission) return;
        state.waitingPermission = false;
        if (getPackageManager().canRequestPackageInstalls()) installDownloaded();
        else failInstall("未获得安装授权，已取消更新。");
    }

    @Override protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        if (AndroidUpdateRestart.completed(this)) updateCompleted();
        else if (INSTALL_RESULT.equals(intent.getAction())) handleResult(intent);
        else if ((intent.hasExtra("storage") || getIntent().hasExtra("storage")) &&
                 !state.busy() && !state.waitingForDataFile) {
            // singleTop delivers a new storage selection without replacing getIntent().
            setIntent(intent);
            state.message = "";
            checkData(false);
        }
    }

    private void handleResult(Intent intent) {
        int result = intent.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE);
        int id = intent.getIntExtra(PackageInstaller.EXTRA_SESSION_ID, -1);
        if (!AndroidUpdateRestart.ownsCallback(this, id, intent.getDataString())) return;
        state.session = id;
        state.installToken = intent.getDataString();
        state.committing = true;
        if (result == PackageInstaller.STATUS_PENDING_USER_ACTION) {
            Intent confirm = intent.getParcelableExtra(Intent.EXTRA_INTENT);
            if (confirm == null) { failInstall("系统未提供安装确认界面。"); return; }
            try { startActivity(confirm); }
            catch (RuntimeException e) { failInstall("无法打开安装确认：" + detail(e)); }
        } else if (result == PackageInstaller.STATUS_SUCCESS) {
            // If this is still the old process, leave the marker for its replacement.
            state.show("更新已安装，正在重新打开启动器。");
        } else {
            String message = intent.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE);
            failInstall("安装未完成" + (message == null ? "。" : "：" + message));
        }
    }

    private void updateCompleted() {
        AndroidUpdateRestart.clear(this);
        state.session = -1;
        state.flow.endInstall();
        state.waitingPermission = state.committing = false;
        state.installToken = null;
        state.update = null;
        state.show("更新安装成功。");
    }

    private void failInstall(String message) {
        AndroidUpdateRestart.clear(this);
        if (state.session >= 0) AndroidUpdateClient.abandon(getApplicationContext(), state.session);
        state.session = -1; state.waitingPermission = false; state.committing = false;
        state.installToken = null;
        state.flow.endInstall();
        state.show(message);
    }

    private String requestedStorage() {
        Intent intent = getIntent();
        String requested = INSTALL_RESULT.equals(intent.getAction()) ? null : intent.getStringExtra("storage");
        return GameDataDirectory.selectedLocation(this, requested);
    }

    private static String dataReadinessError(Context context, String location, boolean remember) {
        try {
            String error = UserDataPackage.readinessError(GameDataDirectory.root(context, location).toPath());
            if (remember && error.isEmpty()) GameDataDirectory.remember(context, location);
            return error;
        } catch (IOException | RuntimeException error) {
            return "无法检查游戏数据：" + detail(error);
        }
    }

    private void checkData(boolean playWhenReady) {
        State task = state;
        if (task.dataCheckRunning) return;
        task.dataCheckRunning = true;
        task.dataError = null;
        refresh();
        Context context = getApplicationContext();
        String location = requestedStorage();
        WORKER.execute(() -> {
            String error = BundledGameData.hasBundle(context) ? "" :
                dataReadinessError(context, location, playWhenReady);
            MAIN.post(() -> {
                task.dataCheckRunning = false;
                AndroidLauncherActivity owner = task.owner;
                task.dataError = error;
                if (owner == null) return;
                if (!location.equals(owner.requestedStorage())) {
                    owner.checkData(false);
                    return;
                }
                owner.refresh();
                if (!playWhenReady || owner.isFinishing() || owner.isDestroyed()) return;
                if (error.isEmpty()) owner.openGame(location);
                else owner.launcher.showHelp(error, () -> owner.pickData(false));
            });
        });
    }

    private void pickData(boolean savesOnly) {
        if (state.busy() || state.waitingForDataFile || state.dataCheckRunning) return;
        launcher.showImportOptions(savesOnly, include -> {
            state.savesOnly = savesOnly;
            state.overwriteSaves = savesOnly && include;
            state.importSaves = !savesOnly && include;
            state.waitingForDataFile = true;
            refresh();
            Intent pick = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            pick.addCategory(Intent.CATEGORY_OPENABLE);
            pick.setType("*/*");
            pick.putExtra(Intent.EXTRA_LOCAL_ONLY, true);
            pick.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
            try { startActivityForResult(pick, PICK_USER_DATA); }
            catch (RuntimeException e) {
                state.waitingForDataFile = false;
                state.importFailed("无法打开系统文件选择器：" + detail(e));
            }
        });
    }

    private void importSelectedData(Uri uri) {
        State task = state;
        if (task.busy()) {
            task.importFailed("其他操作尚未完成，请稍后重新选择文件。");
            return;
        }
        Context context = getApplicationContext();
        String location = requestedStorage();
        boolean savesOnly = task.savesOnly;
        boolean overwrite = savesOnly && task.overwriteSaves;
        boolean wantSaves = savesOnly || task.importSaves;
        task.savesOnly = task.overwriteSaves = task.importSaves = false;
        if (!task.flow.beginImport(wantSaves)) {
            task.importFailed("当前无法开始导入，请关闭更新窗口后重试。");
            return;
        }
        ++task.checkGeneration;
        task.importPercent = -1;
        task.show(savesOnly ? "正在校验并导入存档，请勿关闭启动器。" : "正在校验并导入游戏数据，请勿关闭启动器。");
        WORKER.execute(() -> {
            String resultMessage;
            boolean success = false;
            try {
                int[] previous = {-1};
                UserDataPackage.Progress progress = (done, total) -> {
                    if (total <= 0) return;
                    int now = (int) Math.min(99, done * 100 / total);
                    if (now != previous[0]) {
                        previous[0] = now;
                        MAIN.post(() -> {
                            task.importPercent = Math.min(99, task.flow.progress(done, total));
                            task.refreshOwner();
                        });
                    }
                };
                UserDataPackage.Result result = savesOnly
                    ? UserDataPackage.installSaves(context, location, uri, overwrite, progress)
                    : UserDataPackage.install(context, location, uri, wantSaves, progress);
                success = true;
                resultMessage = savesOnly ? "存档包处理完成。" : "游戏数据已导入，可以开始游戏。";
                if (wantSaves) resultMessage += " 已导入 " + result.savedSlots + " 个存档槽，跳过 " +
                    result.skippedSlots + " 个已有或不完整的存档槽。";
            } catch (IOException | RuntimeException error) {
                resultMessage = detail(error);
            }
            String error = savesOnly ? null : dataReadinessError(context, location, success);
            if (success && !savesOnly && !error.isEmpty()) {
                success = false;
                resultMessage = "数据包已写入，但启动检查未通过：" + error;
            }
            String message = resultMessage;
            boolean imported = success;
            MAIN.post(() -> {
                if (!savesOnly) task.dataError = error;
                task.flow.finishImport(imported);
                task.importPercent = null;
                if (imported) task.show(message);
                else task.importFailed(message);
            });
        });
    }

    private void launchGame() {
        if (state.busy() || state.scanningCrash || state.waitingForDataFile) return;
        checkData(true);
    }

    private void openGame(String location) {
        Intent next = new Intent(this, BundledGameData.hasBundle(this)
            ? OfflineInstallActivity.class : VulkanActivity.class);
        if (!INSTALL_RESULT.equals(getIntent().getAction()) && getIntent().getExtras() != null)
            next.putExtras(getIntent().getExtras());
        next.putExtra("storage", location);
        launcher.play.setEnabled(false);
        state.rescanAfterGame = true;
        try { startActivity(next); }
        catch (RuntimeException e) {
            state.rescanAfterGame = false;
            state.show("无法启动游戏：" + detail(e));
        }
    }

    private static String detail(Exception e) {
        return e.getLocalizedMessage() == null ? e.getClass().getSimpleName() : e.getLocalizedMessage();
    }

    @Override protected void onDestroy() {
        if (launcher != null) launcher.dismissDialogs();
        updateDialog = null;
        if (state.owner == this) state.owner = null;
        if (isFinishing() && !isChangingConfigurations() && !state.committing && state.session >= 0) {
            AndroidUpdateClient.abandon(getApplicationContext(), state.session);
            state.session = -1;
        }
        if (!isChangingConfigurations()) state.flow.close();
        super.onDestroy();
    }
}
