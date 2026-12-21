package org.pal4.port;

import android.Manifest;
import android.app.Activity;
import android.app.ActivityOptions;
import android.app.AlertDialog;
import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageInstaller;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.provider.Settings;
import android.view.View;
import android.widget.CheckBox;
import android.widget.LinearLayout;

import java.io.IOException;
import java.util.UUID;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** The update installer always delegates the final decision to Android's installer. */
public final class AndroidLauncherActivity extends Activity {
    private static final String INSTALL_RESULT = "org.pal4.port.INSTALL_RESULT";
    private static final String UP_TO_DATE = "已是最新版本。";
    private static final ExecutorService WORKER = Executors.newSingleThreadExecutor();
    // A slow or offline mirror must not queue ahead of data checks, imports or starting a game.
    private static final ExecutorService INDEX_WORKER = Executors.newSingleThreadExecutor();
    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    private static final int INSTALL_PERMISSION = 41;
    private static final int PICK_USER_DATA = 42;
    private static final int UPDATE_NOTIFICATIONS = 43;
    private static final String DISPLAY_SETTINGS = "pal4_display_settings";
    private static final String SECOND_SCREEN = "secondary_screen";
    static final String SHOW_FPS = "show_fps";
    static final String MOBILE_UI = "mobile_ui";
    static final String COMBAT_TILT = "combat_tilt";
    static final String SHOW_FPS_GRAPH = "show_fps_graph";
    private static final String DEBUG_MENU = "debug_menu";
    private static final String SCENE_SAMPLES = "scene_samples";
    private static final String SAMPLE_MASK = "scene_sample_mask";

    static SharedPreferences displaySettings(Context context) {
        return context.getSharedPreferences(DISPLAY_SETTINGS, Context.MODE_PRIVATE);
    }

    static boolean secondaryScreenEnabled(Context context) {
        return displaySettings(context).getBoolean(SECOND_SCREEN, false);
    }

    static boolean showFps(Context context) {
        return displaySettings(context).getBoolean(SHOW_FPS, false);
    }

    static boolean debugMenuEnabled(Context context) {
        return displaySettings(context).getBoolean(DEBUG_MENU, false);
    }

    static int sceneSamples(Context context) {
        SharedPreferences prefs = displaySettings(context);
        return SceneSamples.selected(prefs.getInt(SAMPLE_MASK, SceneSamples.UNKNOWN),
            prefs.getInt(SCENE_SAMPLES, 0));
    }

    static void reportSceneSampleMask(Context context, int mask) {
        displaySettings(context).edit().putInt(SAMPLE_MASK, mask & SceneSamples.MASK).apply();
    }

    private void showDisplaySettings() {
        SharedPreferences prefs = displaySettings(this);
        launcher.showDisplaySettings(showFps(this), prefs.getBoolean(SHOW_FPS_GRAPH, false),
            debugMenuEnabled(this), prefs.getBoolean(COMBAT_TILT, true),
            prefs.getBoolean(MOBILE_UI, true), secondaryScreenEnabled(this), sceneSamples(this),
            prefs.getInt(SAMPLE_MASK, SceneSamples.UNKNOWN),
            (fps, graph, debug, tilt, mobile, secondary, samples) -> prefs.edit().putBoolean(SHOW_FPS, fps)
                .putBoolean(SHOW_FPS_GRAPH, graph).putBoolean(DEBUG_MENU, debug).putBoolean(COMBAT_TILT, tilt)
                .putBoolean(MOBILE_UI, mobile).putBoolean(SECOND_SCREEN, secondary)
                .putInt(SCENE_SAMPLES, samples).apply());
    }
    private static final String DATA_GUIDE = "1. 将制作器放到自己安装的原版《仙剑奇侠传四》根目录（旁边有 gamedata）。\n"
        + "2. 使用包含界面生成的新版制作器生成 .pal4data；需要带上旧档时，勾选「包含游戏存档」。\n"
        + "3. 将数据包传到手机，点「导入游戏数据」，在系统文件选择器中选中它。\n"
        + "导入一次即可；以后只更新程序，不必重新导入。";
    private State state;
    private AndroidLauncherView launcher;
    private AlertDialog updateDialog;

    private static final class State {
        volatile AndroidLauncherActivity owner;
        final LauncherFlow flow = new LauncherFlow();
        // After process death only Android can restore an already committed session.
        boolean busy() { return waitingPermission || committing || flow.busy(); }
        boolean waitingPermission;
        boolean waitingNotification;
        boolean committing;
        long nextAutoCheck;
        boolean manualCheck;
        long checkGeneration;
        boolean showDetails;
        int targetVersion;
        int session = -1;
        int percent = -1;
        String installToken;
        String message = "";
        AndroidUpdateClient.UpdateInfo update;
        volatile boolean scanningCrash = true;
        volatile boolean uploadingCrash;
        volatile boolean crashAvailable;
        volatile String crashMessage = "正在检查本地崩溃报告…";
        boolean initialGameFocus = true;
        boolean rescanAfterGame;
        Boolean dataReady;
        boolean dataCheckRunning;
        boolean waitingForDataFile;
        boolean importSaves; // optional content of a full game data package
        boolean savesOnly;
        boolean overwriteSaves;

        void show(String text) {
            message = text;
            refreshOwner();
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
        launcher = new AndroidLauncherView(this, this::launchGame, this::checkForUpdate,
            this::showDisplaySettings, () -> pickData(false), () -> pickData(true),
            this::uploadCrashReport, this::showUpdateDetails);
        setContentView(launcher);
        AndroidLauncherView.enterFullscreen(getWindow());
        launcher.version.setText("版本 " + BuildConfig.VERSION_NAME);
        if (AndroidUpdateRestart.completed(this)) {
            updateCompleted();
        } else if (INSTALL_RESULT.equals(getIntent().getAction())) {
            handleResult(getIntent());
        } else if (state.committing &&
                   !AndroidUpdateRestart.ownsCallback(this, state.session, state.installToken)) {
            failInstall("安装已结束，请重新检查更新。");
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
                && SystemClock.elapsedRealtime() >= state.nextAutoCheck) checkForUpdate(false);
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
        if (hasFocus) AndroidLauncherView.hideSystemBars(getWindow());
    }

    private void refresh() {
        if (isFinishing() || isDestroyed()) return;
        String message = state.message;
        if (message.isEmpty()) {
            if (state.dataReady == null) message = "正在检查游戏数据…";
            else message = state.dataReady ? "游戏数据已就绪。" : "尚未导入完整的游戏数据和界面文件。";
        }
        launcher.status.setText(message);
        launcher.progress.setVisibility(state.busy() && !state.committing && !state.waitingPermission && !state.waitingNotification
            ? View.VISIBLE : View.GONE);
        launcher.progress.setIndeterminate(state.percent < 0);
        if (state.percent >= 0) launcher.progress.setProgress(state.percent);
        boolean canUpdate = !state.busy() && !state.waitingNotification && !state.waitingForDataFile && !state.dataCheckRunning;
        launcher.updateIcon.setVisibility(state.update == null ? View.GONE : View.VISIBLE);
        launcher.updateIcon.setEnabled(canUpdate && !state.flow.checking());
        launcher.check.setEnabled(canUpdate && !state.manualCheck);
        launcher.play.setEnabled(!state.busy() && !state.scanningCrash && !state.dataCheckRunning &&
            !state.waitingForDataFile);
        launcher.importData.setEnabled(canUpdate);
        launcher.importSaves.setEnabled(canUpdate);
        launcher.uploadCrash.setVisibility(state.crashAvailable ? View.VISIBLE : View.GONE);
        launcher.uploadCrash.setEnabled(state.crashAvailable && !state.uploadingCrash);
        launcher.crashStatus.setText(state.crashMessage);
        launcher.crashStatus.setVisibility(state.crashMessage.isEmpty() ? View.GONE : View.VISIBLE);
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
                    ? "可手动上传 PAL4 诊断信息至项目服务器。" : "";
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
                task.crashMessage = "上传失败，请重试：" + detail(e);
            } finally {
                task.uploadingCrash = false;
                task.refreshOwner();
            }
        });
    }

    private void checkForUpdate() {
        checkForUpdate(true);
    }

    private void checkForUpdate(boolean manual) {
        final State task = state;
        if (task.busy() || task.waitingForDataFile) return;
        if (manual) {
            task.manualCheck = true;
            task.show("正在检查更新…");
        }
        if (task.flow.checking()) return; // Join the silent startup check.
        if (!task.flow.beginCheck()) return;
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
        boolean manual = task.manualCheck;
        task.manualCheck = false;
        boolean newer = result != null && result.versionCode > BuildConfig.VERSION_CODE;
        if (!task.flow.finishCheck(error == null, newer, result == null ? 0 : result.size)) return;
        if (result != null) task.update = newer ? result : null;
        if (manual && !task.busy()) {
            task.message = error != null ? "检查更新失败：" + detail(error) : task.update == null
                ? UP_TO_DATE : "发现新版本 " + task.update.versionName + "，点右上角图标查看详情。";
        } else if (task.update != null && UP_TO_DATE.equals(task.message)) {
            task.message = "";
        }
        task.refreshOwner();
    }

    private void showUpdateDetails() {
        if (state.update == null || state.busy() || state.waitingForDataFile || updateDialog != null) return;
        if (!state.flow.details(true)) return;
        state.showDetails = true;
        updateDialog = launcher.showUpdateDetails(state.update, this::requestUpdate);
        updateDialog.setOnDismissListener(dialog -> {
            state.flow.details(false);
            state.showDetails = false;
            updateDialog = null;
        });
    }

    private void requestUpdate() {
        if (state.busy() || state.waitingNotification || state.update == null) return;
        if (!state.flow.download()) return;
        if (Build.VERSION.SDK_INT >= 33 && AndroidUpdateRestart.needsNotificationPermission(this)
                && !displaySettings(this).getBoolean("asked_update_notifications", false)) {
            state.waitingNotification = true;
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
        task.percent = 0; task.show("正在下载更新…");
        WORKER.execute(() -> {
            try {
                int id = AndroidUpdateClient.download(context, selected, value -> MAIN.post(() -> {
                    task.percent = task.flow.progress(value, 100);
                    task.show("正在下载并校验更新：" + task.percent + "%");
                }));
                MAIN.post(() -> {
                    if (task.flow.finishDownload(task.owner != null) && task.owner != null) {
                        task.session = id;
                        task.owner.installDownloaded();
                    } else {
                        AndroidUpdateClient.abandon(context, id);
                        task.show("下载已取消，请重试。");
                    }
                });
            } catch (IOException | RuntimeException e) {
                MAIN.post(() -> {
                    task.flow.finishDownload(false);
                    task.show("下载更新失败：" + detail(e));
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
            if (result == RESULT_OK && data != null && data.getData() != null)
                importSelectedData(data.getData());
            else refresh();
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
        return getIntent().getStringExtra("storage");
    }

    private void checkData(boolean playWhenReady) {
        State task = state;
        if (task.dataCheckRunning) return;
        task.dataCheckRunning = true;
        refresh();
        Context context = getApplicationContext();
        String location = requestedStorage();
        WORKER.execute(() -> {
            boolean ready = BundledGameData.hasBundle(context) || UserDataPackage.isReady(context, location);
            AndroidLauncherActivity current = task.owner;
            Runnable completed = () -> {
                task.dataCheckRunning = false;
                task.dataReady = ready;
                AndroidLauncherActivity owner = task.owner;
                if (owner == null) return;
                owner.refresh();
                if (!playWhenReady || owner.isFinishing() || owner.isDestroyed()) return;
                if (ready) owner.openGame();
                else owner.showDataRequired();
            };
            if (current != null) current.runOnUiThread(completed);
            else completed.run();
        });
    }

    private void showDataRequired() {
        new AlertDialog.Builder(this).setTitle("需要导入游戏数据")
            .setMessage(DATA_GUIDE)
            .setNegativeButton("稍后", null)
            .setPositiveButton("导入游戏数据", (dialog, which) -> pickData(false)).show();
    }

    private void pickData(boolean savesOnly) {
        if (state.busy() || state.waitingForDataFile || state.dataCheckRunning) return;
        CheckBox saves = new CheckBox(this);
        saves.setText(savesOnly ? "覆盖同编号存档（先备份旧档和预览图）"
                               : "同时导入数据包里的游戏存档（不会覆盖现有存档）");
        saves.setChecked(false);
        LinearLayout options = new LinearLayout(this);
        options.setOrientation(LinearLayout.VERTICAL);
        int pad = Math.round(24 * getResources().getDisplayMetrics().density);
        options.setPadding(pad, pad / 2, pad, 0);
        options.addView(saves);
        new AlertDialog.Builder(this).setTitle(savesOnly ? "单独导入存档" : "导入游戏数据")
            .setMessage(savesOnly
                ? "请选择制作器生成的 .pal4save 存档包。默认跳过已有槽位，不改动游戏资源。"
                : "请选择自己制作的 .pal4data 文件。若只需要游戏资源，保持下方选项关闭。")
            .setView(options).setNegativeButton("取消", null)
            .setPositiveButton("选择文件", (dialog, which) -> {
                state.savesOnly = savesOnly;
                state.overwriteSaves = savesOnly && saves.isChecked();
                state.importSaves = !savesOnly && saves.isChecked();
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
                    state.show("无法打开系统文件选择器：" + detail(e));
                }
            }).show();
    }

    private void importSelectedData(Uri uri) {
        State task = state;
        if (task.busy()) return;
        Context context = getApplicationContext();
        String location = requestedStorage();
        boolean savesOnly = task.savesOnly;
        boolean overwrite = savesOnly && task.overwriteSaves;
        boolean wantSaves = savesOnly || task.importSaves;
        task.savesOnly = task.overwriteSaves = task.importSaves = false;
        if (!task.flow.beginImport(wantSaves)) return;
        ++task.checkGeneration;
        task.manualCheck = false;
        task.percent = -1;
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
                            task.percent = Math.min(99, task.flow.progress(done, total));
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
                resultMessage = "导入未完成：" + detail(error);
            }
            boolean ready = !savesOnly && (BundledGameData.hasBundle(context) || UserDataPackage.isReady(context, location));
            String message = resultMessage;
            boolean imported = success;
            MAIN.post(() -> {
                if (!savesOnly) task.dataReady = ready;
                task.flow.finishImport(imported);
                task.percent = -1;
                task.show(message);
            });
        });
    }

    private void launchGame() {
        if (state.busy() || state.scanningCrash || state.waitingForDataFile) return;
        checkData(true);
    }

    private void openGame() {
        Intent next = new Intent(this, BundledGameData.hasBundle(this)
            ? OfflineInstallActivity.class : VulkanActivity.class);
        if (!INSTALL_RESULT.equals(getIntent().getAction()) && getIntent().getExtras() != null)
            next.putExtras(getIntent().getExtras());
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
        if (updateDialog != null) {
            updateDialog.setOnDismissListener(null);
            updateDialog.dismiss();
            updateDialog = null;
        }
        if (state.owner == this) state.owner = null;
        if (isFinishing() && !isChangingConfigurations() && !state.committing && state.session >= 0) {
            AndroidUpdateClient.abandon(getApplicationContext(), state.session);
            state.session = -1;
        }
        if (!isChangingConfigurations()) state.flow.close();
        super.onDestroy();
    }
}
