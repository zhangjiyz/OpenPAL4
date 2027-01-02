package org.pal4.port;

import android.animation.ValueAnimator;
import android.app.AlertDialog;
import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.InsetDrawable;
import android.graphics.drawable.LayerDrawable;
import android.graphics.drawable.RippleDrawable;
import android.graphics.drawable.StateListDrawable;
import android.os.Build;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.style.RelativeSizeSpan;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.CompoundButton;
import android.widget.ImageButton;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;
import java.util.ArrayList;
import java.util.EnumMap;
import java.util.HashSet;
import java.util.Locale;
import java.util.Set;
import java.util.function.Consumer;
import java.util.function.ToIntFunction;

import static android.view.ViewGroup.LayoutParams.MATCH_PARENT;
import static android.view.ViewGroup.LayoutParams.WRAP_CONTENT;
import static org.pal4.port.LauncherUi.*;

/** Android native layout using the shared launcher theme, card order and copy. */
final class AndroidLauncherView extends LinearLayout {
    private static final String PORT_VERSION = "Android  " + BuildConfig.VERSION_NAME;

    final Button resumeGame, play, exit;
    final LauncherDataButton importData;
    private final Button storageButton;
    private final LinearLayout content, heading, identity, tools, primaryActions, footer;
    private final TextView title;
    private int arrangement = -1;
    private String selectedVolume;
    private long internalBytes, sdBytes;
    private final TextView operation;
    private final LinearLayout feedback;
    private final ProgressBar importProgress;
    final View updateIcon;
    private final AndroidThemeButton themeToggle;
    private final Set<AlertDialog> openDialogs = new HashSet<>();
    private Palette colors;
    Palette palette() { return colors; }
    private boolean light;
    private final LinearLayout crashPanel;
    private final TextView crashStatus;
    private final Button uploadCrash;
    private GradientDrawable crashBackground;
    private GradientDrawable uploadBackground;
    private GradientDrawable uploadFocusBackground;
    private ValueAnimator crashPulse;
    private boolean crashPending;

    AndroidLauncherView(Context context, int mode, boolean systemLight, Runnable onPlay, Runnable onResumeGame,
                        Runnable onSettings, Runnable onImport, Consumer<String> onStorage, Runnable onUpload,
                        Runnable onUpdateDetails, Runnable onTheme, Runnable onExit, Runnable onLan) {
        super(context);
        colors = LauncherUi.palette(mode, systemLight);
        light = mode == 1 || (mode == 0 && systemLight);
        bindPalette(this, () -> setBackgroundColor(colors.BACKGROUND));
        setOrientation(VERTICAL);
        setOnApplyWindowInsetsListener((view, insets) -> {
            if (Build.VERSION.SDK_INT >= 28 && insets.getDisplayCutout() != null) {
                android.view.DisplayCutout cutout = insets.getDisplayCutout();
                setPadding(cutout.getSafeInsetLeft(), cutout.getSafeInsetTop(),
                    cutout.getSafeInsetRight(), cutout.getSafeInsetBottom());
            } else {
                setPadding(0, 0, 0, 0);
            }
            return insets;
        });

        content = column();
        ScrollView scroll = new ScrollView(context);
        scroll.setFillViewport(true);
        scroll.addView(content, new ScrollView.LayoutParams(MATCH_PARENT, WRAP_CONTENT));
        addView(scroll, new LayoutParams(MATCH_PARENT, 0, 1));

        heading = new LinearLayout(context);
        heading.setGravity(Gravity.CENTER_VERTICAL);
        identity = new LinearLayout(context);
        identity.setGravity(Gravity.CENTER_VERTICAL);
        heading.addView(identity, new LayoutParams(0, WRAP_CONTENT, 1));
        title = label(TITLE, 28, palette -> palette.TEXT);
        title.setTypeface(Typeface.DEFAULT, Typeface.BOLD);
        if (Build.VERSION.SDK_INT >= 28) title.setAccessibilityHeading(true);
        TextView version = label(homeVersions(BuildConfig.CORE_VERSION, "Android", BuildConfig.VERSION_NAME),
            13, palette -> palette.MUTED);
        version.setGravity(Gravity.START | Gravity.CENTER_VERTICAL);
        version.setLineSpacing(dp(1), 1);
        tools = new LinearLayout(context);
        tools.setGravity(Gravity.CENTER_VERTICAL);
        heading.addView(tools, new LayoutParams(WRAP_CONTENT, WRAP_CONTENT));
        storageButton = storageSelector(onStorage);
        themeToggle = new AndroidThemeButton(context);
        themeToggle.setMode(mode, systemLight);
        styleButton(themeToggle, false);
        themeToggle.setOnClickListener(view -> onTheme.run());
        LinearLayout.LayoutParams themeParams = new LinearLayout.LayoutParams(dp(48), dp(48));
        themeParams.setMarginStart(dp(8));
        ImageButton update = new ImageButton(context);
        update.setPadding(0, 0, 0, 0);
        update.setContentDescription("发现新版本，查看更新详情");
        update.setFocusable(true);
        update.setClickable(true);
        bindPalette(update, () -> {
            Drawable arrow = context.getDrawable(R.drawable.pal4_update).mutate();
            arrow.setTintList(new ColorStateList(
                new int[][]{{android.R.attr.state_pressed}, {android.R.attr.state_focused}, {}},
                new int[]{colors.ON_HOVER, colors.ON_HOVER, colors.ACCENT}));
            Drawable badge = context.getDrawable(R.drawable.pal4_update_badge).mutate();
            badge.setTint(colors.WARNING);
            update.setImageDrawable(new LayerDrawable(new Drawable[]{arrow, badge}));
            update.setBackground(new InsetDrawable(buttonBackground(
                panel(colors.PANEL, colors.BORDER, 1),
                panel(colors.HOVER, colors.ACCENT, 2), colors.ACCENT), dp(5)));
        });
        update.setOnClickListener(view -> onUpdateDetails.run());
        update.setVisibility(View.GONE);
        updateIcon = update;
        LinearLayout.LayoutParams updateParams = new LinearLayout.LayoutParams(dp(48), dp(48));
        updateParams.setMarginStart(dp(8));

        resumeGame = button(RESUME_GAME, RESUME_HINT, true, onResumeGame);
        resumeGame.setCompoundDrawablesRelativeWithIntrinsicBounds(android.R.drawable.ic_media_play, 0, 0, 0);
        resumeGame.setCompoundDrawablePadding(dp(10));
        resumeGame.setVisibility(GONE);
        play = card(Slot.PLAY, onPlay);
        Button settings = card(Slot.SETTINGS, onSettings);
        importData = new LauncherDataButton(this, onImport);
        primaryActions = new LinearLayout(context);

        feedback = column();
        bindPalette(feedback, () -> feedback.setBackground(panel(colors.PANEL, colors.BORDER, 1)));
        feedback.setPadding(dp(14), dp(8), dp(14), dp(8));
        operation = label("", 14, palette -> palette.MUTED);
        operation.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        feedback.addView(operation);
        importProgress = progressBar();
        append(feedback, importProgress, 4);
        Button lan = button("局域网共享与存档同步", "发现、配对并管理设备", false, onLan);
        // The feedback panel is already the card surface; keep LAN as a flat row inside it.
        bindPalette(lan, () -> {
            lan.setTextColor(new ColorStateList(
                new int[][]{{-android.R.attr.state_enabled}, {android.R.attr.state_pressed},
                    {android.R.attr.state_focused}, {}},
                new int[]{colors.MUTED, colors.ON_HOVER, colors.ON_HOVER, colors.TEXT}));
            lan.setBackgroundColor(android.graphics.Color.TRANSPARENT);
        });
        lan.setMinHeight(dp(52));
        append(feedback, lan, 8);

        // Urgent crash feedback remains visible even when the body must scroll.
        footer = column();
        append(this, footer, 0);
        crashPanel = new LinearLayout(context);
        crashPanel.setGravity(Gravity.CENTER_VERTICAL);
        bindPalette(crashPanel, () -> {
            crashBackground = panel(colors.PANEL, colors.BORDER, 1);
            crashPanel.setBackground(crashBackground);
        });
        crashPanel.setPadding(dp(12), dp(4), dp(6), dp(4));
        crashStatus = label("", 14, palette -> crashPending ? palette.WARNING : palette.MUTED);
        crashStatus.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        crashStatus.setPaddingRelative(0, 0, dp(8), 0);
        crashPanel.addView(crashStatus, new LayoutParams(0, WRAP_CONTENT, 1));
        uploadCrash = button(UPLOAD, "", false, onUpload);
        uploadCrash.setMinHeight(dp(48));
        uploadCrash.setTextSize(14);
        bindPalette(uploadCrash, () -> {
            uploadCrash.setTextColor(new ColorStateList(
                new int[][]{{-android.R.attr.state_enabled}, {android.R.attr.state_pressed},
                    {android.R.attr.state_focused}, {}},
                new int[]{colors.MUTED, colors.ON_HOVER, colors.ON_HOVER, colors.WARNING}));
            uploadBackground = panel(colors.WARNING_PANEL, colors.WARNING, 2);
            uploadFocusBackground = panel(colors.HOVER, colors.WARNING, 3);
            uploadCrash.setBackground(buttonBackground(uploadBackground, uploadFocusBackground, colors.WARNING));
        });
        crashPanel.addView(uploadCrash, new LayoutParams(WRAP_CONTENT, WRAP_CONTENT));

        exit = footerButton(Slot.EXIT, onExit);
        EnumMap<Slot, View> views = new EnumMap<>(Slot.class);
        views.put(Slot.TITLE, title);
        views.put(Slot.VERSION, version);
        views.put(Slot.STORAGE, storageButton);
        views.put(Slot.THEME, themeToggle);
        views.put(Slot.UPDATE, updateIcon);
        views.put(Slot.DISCLAIMER, label(DISCLAIMER, 14, palette -> palette.MUTED));
        views.put(Slot.RESUME, resumeGame);
        views.put(Slot.PLAY, play);
        views.put(Slot.SETTINGS, settings);
        views.put(Slot.DATA, importData);
        views.put(Slot.STATUS, feedback);
        views.put(Slot.CRASH, crashPanel);
        views.put(Slot.ABOUT, footerButton(Slot.ABOUT, this::showAbout));
        views.put(Slot.HELP, footerButton(Slot.HELP, () -> showHelp("", onImport)));
        views.put(Slot.EXIT, exit);
        // Only grouping for narrow screens and native widget behaviours belong here.
        for (HomeRow spec : HOME_ROWS) {
            View child;
            if (spec.slots[0] == Slot.TITLE) {
                for (Slot slot : spec.slots) {
                    View view = views.remove(slot);
                    switch (slot) {
                    case TITLE: identity.addView(view, new LayoutParams(0, WRAP_CONTENT, 1)); break;
                    case VERSION: identity.addView(view, new LayoutParams(WRAP_CONTENT, WRAP_CONTENT)); break;
                    case STORAGE: tools.addView(view, new LayoutParams(WRAP_CONTENT, WRAP_CONTENT)); break;
                    case THEME: tools.addView(view, themeParams); break;
                    case UPDATE: tools.addView(view, updateParams); break;
                    default: throw new IllegalStateException(slot.name());
                    }
                }
                child = heading;
            } else if (spec.slots.length == 1) {
                child = views.remove(spec.slots[0]);
            } else {
                LinearLayout group = spec.pinned ? new LinearLayout(context) : primaryActions;
                for (Slot slot : spec.slots) {
                    LayoutParams params = new LayoutParams(0, MATCH_PARENT, 1);
                    if (group.getChildCount() > 0) params.setMarginStart(dp(spec.spacing / 2));
                    group.addView(views.remove(slot), params);
                }
                child = group;
            }
            append(spec.pinned ? footer : content, child, spec.gap / 2);
        }
        if (!views.isEmpty()) throw new IllegalStateException("Unplaced home slots: " + views.keySet());
    }

    @Override protected void onMeasure(int widthSpec, int heightSpec) {
        // Use the actual safe width: portrait phones, split-screen and folding
        // windows may all be narrower than the Activity's display metrics.
        int width = MeasureSpec.getSize(widthSpec) - getPaddingLeft() - getPaddingRight();
        float scale = Math.max(1f, getResources().getConfiguration().fontScale);
        int next = homeArrangement(width / (getResources().getDisplayMetrics().density * scale));
        if (arrangement != next) {
            arrangement = next;
            boolean narrow = next != 0;
            int gutter = dp(homeInset(next));
            content.setPadding(gutter, dp(14), gutter, dp(8));
            footer.setPadding(gutter, 0, gutter, dp(12));
            title.setTextSize(next == 2 ? 22 : 28);
            heading.setOrientation(narrow ? VERTICAL : HORIZONTAL);
            identity.setLayoutParams(new LayoutParams(narrow ? MATCH_PARENT : 0, WRAP_CONTENT, narrow ? 0 : 1));
            LayoutParams controls = new LayoutParams(narrow ? MATCH_PARENT : WRAP_CONTENT, WRAP_CONTENT);
            controls.setMarginStart(narrow ? 0 : dp(10));
            controls.topMargin = narrow ? dp(8) : 0;
            tools.setLayoutParams(controls);
            storageButton.setLayoutParams(new LayoutParams(narrow ? 0 : WRAP_CONTENT, WRAP_CONTENT, narrow ? 1 : 0));
            primaryActions.setOrientation(narrow ? VERTICAL : HORIZONTAL);
            for (int i = 0; i < primaryActions.getChildCount(); ++i) {
                LayoutParams params = narrow ? new LayoutParams(MATCH_PARENT, WRAP_CONTENT)
                    : new LayoutParams(0, MATCH_PARENT, 1);
                if (i > 0) {
                    if (narrow) params.topMargin = dp(ROW_GAP / 2);
                    else params.setMarginStart(dp(COLUMN_GAP / 2));
                }
                primaryActions.getChildAt(i).setLayoutParams(params);
            }
            importData.setCompact(narrow);
        }
        super.onMeasure(widthSpec, heightSpec);
    }

    private Button storageSelector(Consumer<String> change) {
        Button button = button("", "", false, () ->
            new ImportGuide(this, selectedVolume, internalBytes, sdBytes).chooseStorage(change));
        button.setGravity(Gravity.CENTER);
        button.setTextSize(14);
        button.setMinHeight(dp(48));
        button.setPadding(dp(10), 0, dp(10), 0);
        return button;
    }

    void renderStorage(String selected, long internal, long sd, boolean enabled) {
        selectedVolume = selected;
        internalBytes = internal;
        sdBytes = sd;
        storageButton.setEnabled(enabled);
        String text = "存储：" + GameDataDirectory.label(selected) + "  ▾";
        if (!text.contentEquals(storageButton.getText())) storageButton.setText(text);
    }

    void showImportOptions(Consumer<ImportGuide.Choice> accept, Consumer<String> export) {
        new ImportGuide(this, selectedVolume, internalBytes, sdBytes).showImport(accept, export);
    }

    void renderData(String dataError, String message, Integer percent, String exportStorage) {
        boolean starting = percent != null && importProgress.getVisibility() != VISIBLE;
        importData.render(exportStorage != null ? exportStorage : selectedVolume, dataError, percent, exportStorage != null);
        // The LAN entry is always available, including when no operation runs.
        feedback.setVisibility(VISIBLE);
        operation.setText(message);
        operation.setVisibility(message.isEmpty() ? GONE : VISIBLE);
        importProgress.setVisibility(percent == null ? GONE : VISIBLE);
        if (percent == null) return;
        importProgress.setIndeterminate(percent < 0);
        if (percent >= 0) importProgress.setProgress(percent);
        // The feedback panel can be below the fold on a short landscape screen.
        if (starting) importProgress.post(() -> importProgress.requestRectangleOnScreen(
            new android.graphics.Rect(0, 0, importProgress.getWidth(), importProgress.getHeight())));
    }

    void showDataFailure(String title, String reason) {
        TextView description = label(reason, 15, palette -> palette.TEXT);
        showDialog(dialogBuilder(title).setView(dialogText(description))
            .setPositiveButton("知道了", null).create(), null);
    }

    void showInstallFailure(String reason, String action, Runnable retry) {
        TextView description = label(reason + "\n\n" + InstallFailure.MANUAL, 15, palette -> palette.TEXT);
        AlertDialog.Builder dialog = dialogBuilder("更新未安装").setView(dialogText(description));
        if (retry == null) dialog.setPositiveButton("知道了", null);
        else dialog.setNegativeButton("稍后", null).setPositiveButton(action, (window, which) -> retry.run());
        showDialog(dialog.create(), null);
    }

    void renderCrash(String message, boolean pending, boolean uploading) {
        crashPanel.setVisibility(message.isEmpty() ? GONE : VISIBLE);
        crashStatus.setText(message);
        crashStatus.setTextColor(pending ? colors.WARNING : colors.MUTED);
        uploadCrash.setVisibility(pending ? VISIBLE : GONE);
        uploadCrash.setEnabled(pending && !uploading);
        crashPending = pending;
        updatePulse();
    }

    void setLauncherTheme(int mode, boolean systemLight) {
        themeToggle.setMode(mode, systemLight);
        Palette next = LauncherUi.palette(mode, systemLight);
        if (colors == next) return;
        stopPulse();
        colors = next;
        light = mode == 1 || (mode == 0 && systemLight);
        applyPalette(this);
        for (AlertDialog dialog : openDialogs) styleDialog(dialog);
        if (settingsDialog != null) {
            settingsDialog.setLight(light);
            applyPalette(settingsDialog.getWindow().getDecorView());
        }
        updatePulse();
    }

    void bindPalette(View view, Runnable tint) {
        view.setTag(R.id.pal4_launcher_palette, tint);
        tint.run();
    }

    private void applyPalette(View view) {
        Runnable tint = (Runnable) view.getTag(R.id.pal4_launcher_palette);
        if (tint != null) tint.run();
        if (view instanceof ViewGroup) {
            ViewGroup group = (ViewGroup) view;
            for (int i = 0; i < group.getChildCount(); ++i) applyPalette(group.getChildAt(i));
        }
    }

    @Override protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        updatePulse();
    }

    @Override protected void onDetachedFromWindow() {
        stopPulse();
        super.onDetachedFromWindow();
    }

    @Override protected void onWindowVisibilityChanged(int visibility) {
        super.onWindowVisibilityChanged(visibility);
        updatePulse();
    }

    private void updatePulse() {
        if (!crashPending || !isAttachedToWindow() || getWindowVisibility() != VISIBLE) {
            stopPulse();
            return;
        }
        if (crashPulse != null) return;
        crashBackground.setColor(colors.WARNING_PANEL);
        crashBackground.setStroke(dp(2), colors.WARNING);
        uploadBackground.setStroke(dp(2), colors.WARNING);
        uploadFocusBackground.setStroke(dp(3), colors.WARNING);
        if (!ValueAnimator.areAnimatorsEnabled()) return;
        crashPulse = ValueAnimator.ofArgb(colors.WARNING, colors.WARNING_PULSE, colors.WARNING);
        crashPulse.setDuration(PULSE_MS);
        crashPulse.setRepeatCount(ValueAnimator.INFINITE);
        crashPulse.addUpdateListener(value -> {
            int color = (Integer) value.getAnimatedValue();
            crashBackground.setStroke(dp(2), color);
            uploadBackground.setStroke(dp(2), color);
            uploadFocusBackground.setStroke(dp(3), color);
        });
        crashPulse.start();
    }

    private void stopPulse() {
        if (crashPulse != null) {
            crashPulse.cancel();
            crashPulse = null;
        }
        if (crashBackground != null) {
            crashBackground.setColor(crashPending ? colors.WARNING_PANEL : colors.PANEL);
            crashBackground.setStroke(dp(1), crashPending ? colors.WARNING : colors.BORDER);
        }
    }

    static void enterFullscreen(Window window) {
        if (Build.VERSION.SDK_INT >= 28) {
            WindowManager.LayoutParams attributes = window.getAttributes();
            attributes.layoutInDisplayCutoutMode =
                WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            window.setAttributes(attributes);
        }
        if (Build.VERSION.SDK_INT >= 30) window.setDecorFitsSystemWindows(false);
        hideSystemBars(window);
    }

    @SuppressWarnings("deprecation")
    static void hideSystemBars(Window window) {
        if (Build.VERSION.SDK_INT >= 30) {
            WindowInsetsController controller = window.getDecorView().getWindowInsetsController();
            if (controller != null) {
                controller.setSystemBarsBehavior(
                    WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                controller.hide(WindowInsets.Type.systemBars());
            }
        } else {
            int lightBars = window.getDecorView().getSystemUiVisibility() &
                (View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR | View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR);
            window.getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN |
                View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY |
                View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION |
                View.SYSTEM_UI_FLAG_LAYOUT_STABLE | lightBars);
        }
    }

    @SuppressWarnings("deprecation")
    void styleSystemBars(Window window) {
        window.setStatusBarColor(colors.BACKGROUND);
        window.setNavigationBarColor(colors.BACKGROUND);
        if (Build.VERSION.SDK_INT >= 30) {
            WindowInsetsController controller = window.getInsetsController();
            if (controller == null) return;
            int mask = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS |
                WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS;
            controller.setSystemBarsAppearance(light ? mask : 0, mask);
        } else {
            View decor = window.getDecorView();
            int mask = View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR | View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR;
            int flags = decor.getSystemUiVisibility();
            decor.setSystemUiVisibility(light ? flags | mask : flags & ~mask);
        }
    }

    private LauncherSettingsDialog settingsDialog;

    interface SaveDisplaySettings {
        void save(boolean fps, boolean graph, boolean debug, boolean hideArrow, AndroidGameSettings.Tilt tilt, boolean mobile, boolean forcePad, int samples,
                  int fpsLimit, int anisotropy, int renderDistance, int renderScalePercent);
    }

    private ProgressBar progressBar() {
        ProgressBar bar = new ProgressBar(getContext(), null, android.R.attr.progressBarStyleHorizontal);
        bar.setMax(100);
        bindPalette(bar, () -> {
            ColorStateList accent = ColorStateList.valueOf(colors.ACCENT);
            bar.setProgressTintList(accent);
            bar.setIndeterminateTintList(accent);
            bar.setProgressBackgroundTintList(ColorStateList.valueOf(colors.BORDER));
        });
        bar.setVisibility(GONE);
        return bar;
    }

    static final class UpdateDialog {
        final AlertDialog window;
        private final TextView status;
        private final ProgressBar progress;

        UpdateDialog(AlertDialog window, TextView status, ProgressBar progress) {
            this.window = window;
            this.status = status;
            this.progress = progress;
        }

        void render(int percent, boolean waitingNotification, String error) {
            boolean running = percent >= 0;
            Button action = window.getButton(AlertDialog.BUTTON_POSITIVE);
            action.setVisibility(running ? GONE : VISIBLE);
            action.setText(error.isEmpty() ? "更新" : "重试");
            window.getButton(AlertDialog.BUTTON_NEGATIVE).setText(running ? "隐藏" : "稍后");
            status.setVisibility(running || !error.isEmpty() ? VISIBLE : GONE);
            status.setText(waitingNotification ? "等待通知授权…" : !running ? error :
                percent == 100 ? "校验完成，准备安装…" : "正在下载并校验更新：" + percent + "%");
            progress.setVisibility(running && !waitingNotification ? VISIBLE : GONE);
            if (running) progress.setProgress(percent);
        }
    }

    UpdateDialog showUpdateDetails(AndroidUpdateClient.UpdateInfo update, Runnable onDownload, Runnable onDismiss) {
        Context context = getContext();
        LinearLayout content = column();
        content.setPadding(dp(22), dp(8), dp(22), dp(12));
        TextView info = label("Android(" + update.versionName + ")  ·  " +
            String.format(Locale.ROOT, "%.1f MiB", update.size / (1024.0 * 1024.0)), 16, palette -> palette.TEXT);
        info.setTypeface(Typeface.DEFAULT, Typeface.BOLD);
        append(content, info, 0);
        if (!update.coreVersion.isEmpty()) {
            append(content, label("核心版本 " + update.coreVersion, 13, palette -> palette.MUTED), 4);
        }
        if (AndroidUpdateRestart.needsNotificationPermission(context)) {
            append(content, label("允许通知后，如系统未自动重开，可点通知返回。拒绝不影响更新。",
                13, palette -> palette.MUTED), 8);
        }
        TextView heading = label("更新说明", 15, palette -> palette.ACCENT);
        heading.setTypeface(Typeface.DEFAULT, Typeface.BOLD);
        append(content, heading, 16);
        String notes = update.releaseNotes;
        TextView description = label(notes == null || notes.trim().isEmpty() ? "暂无更新说明" : notes,
            14, palette -> palette.TEXT);
        description.setTextIsSelectable(true);
        description.setLineSpacing(dp(3), 1f);
        append(content, description, 6);
        ScrollView scroll = new ScrollView(context);
        scroll.setFillViewport(false);
        scroll.addView(content, new ScrollView.LayoutParams(MATCH_PARENT, WRAP_CONTENT));
        // Only the notes scroll. Reserve room for progress above the dialog buttons.
        LinearLayout body = column();
        body.addView(scroll, new LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT, 1));
        TextView downloadStatus = label("", 14, palette -> palette.TEXT);
        downloadStatus.setPadding(dp(22), dp(4), dp(22), dp(4));
        downloadStatus.setMaxLines(2);
        downloadStatus.setEllipsize(android.text.TextUtils.TruncateAt.END);
        append(body, downloadStatus, 0);
        ProgressBar progress = progressBar();
        progress.setPaddingRelative(dp(22), 0, dp(22), 0);
        append(body, progress, 0);
        AlertDialog dialog = dialogBuilder("发现新版本")
            .setView(body).setNegativeButton("稍后", null)
            .setPositiveButton("更新", null).create();
        showDialog(dialog, onDismiss);
        // AlertDialog's standard positive listener dismisses immediately.
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> onDownload.run());
        return new UpdateDialog(dialog, downloadStatus, progress);
    }

    void showDisplaySettings(boolean showFps, boolean showGraph, boolean debugMenu, boolean hideArrow,
                             AndroidGameSettings.Tilt combatTilt, boolean mobileUi, boolean forceVirtualPad, int samples,
                             int mask, int fpsLimit, int anisotropy, int renderDistance, int renderScalePercent, SaveDisplaySettings save) {
        if (settingsDialog != null) return;
        LauncherSettingsDialog dialog = new LauncherSettingsDialog(this, light);
        settingsDialog = dialog;
        dialog.setOnDismissListener(ignored -> settingsDialog = null);

        dialog.bind(showFps, showGraph, debugMenu, hideArrow, combatTilt, mobileUi, forceVirtualPad,
            samples, mask, fpsLimit, anisotropy, renderDistance, renderScalePercent, save);
        dialog.show();
    }

    CheckBox checkBox(String text, boolean checked) {
        CheckBox box = new CheckBox(getContext());
        box.setText(text);
        box.setChecked(checked);
        box.setMinHeight(dp(48));
        tintToggle(box);
        return box;
    }

    private void tintToggle(CompoundButton toggle) {
        bindPalette(toggle, () -> {
            toggle.setTextColor(new ColorStateList(new int[][]{{-android.R.attr.state_enabled}, {}},
                new int[]{colors.MUTED, colors.TEXT}));
            toggle.setButtonTintList(new ColorStateList(
                new int[][]{{-android.R.attr.state_enabled}, {android.R.attr.state_checked}, {}},
                new int[]{colors.BORDER, colors.ACCENT, colors.MUTED}));
            if (toggle.getBackground() instanceof RippleDrawable) {
                ((RippleDrawable) toggle.getBackground()).setColor(ripple());
            }
        });
    }

    private LinearLayout column() {
        LinearLayout layout = new LinearLayout(getContext());
        layout.setOrientation(LinearLayout.VERTICAL);
        return layout;
    }

    TextView label(String text, int size, ToIntFunction<Palette> color) {
        TextView view = new TextView(getContext());
        view.setText(text);
        view.setTextSize(size);
        bindPalette(view, () -> {
            view.setTextColor(color.applyAsInt(colors));
            view.setLinkTextColor(colors.ACCENT);
            view.setHighlightColor((colors.ACCENT & 0x00ffffff) | 0x50000000);
        });
        return view;
    }

    private void append(LinearLayout layout, View view, int gap) {
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT);
        params.topMargin = dp(gap);
        layout.addView(view, params);
    }

    private Button card(Slot slot, Runnable click) {
        HomeItem item = homeItem(slot);
        Button button = button(item.title, item.hint, slot == Slot.PLAY, click);
        button.setMinHeight(dp(item.height / 2));
        return button;
    }

    private Button footerButton(Slot slot, Runnable click) {
        Button button = button(homeItem(slot).title, "", false, click);
        button.setGravity(Gravity.CENTER);
        button.setPadding(dp(4), dp(6), dp(4), dp(6));
        button.setMinHeight(dp(48));
        button.setTextSize(14);
        return button;
    }

    Button button(String title, String subtitle, boolean primary, Runnable click) {
        Button button = new Button(getContext());
        button.setAllCaps(false);
        button.setGravity(Gravity.START | Gravity.CENTER_VERTICAL);
        button.setTextSize(17);
        button.setPadding(dp(14), dp(8), dp(14), dp(8));
        SpannableString text = new SpannableString(subtitle.isEmpty() ? title : title + "\n" + subtitle);
        if (!subtitle.isEmpty()) {
            text.setSpan(new RelativeSizeSpan(0.77f), title.length() + 1, text.length(),
                Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        }
        button.setText(text);
        styleButton(button, primary);
        button.setStateListAnimator(null);
        button.setOnClickListener(view -> click.run());
        return button;
    }

    private void styleButton(Button button, boolean primary) {
        bindPalette(button, () -> {
            button.setTextColor(new ColorStateList(
                new int[][]{{-android.R.attr.state_enabled}, {android.R.attr.state_pressed},
                    {android.R.attr.state_focused}, {}},
                new int[]{colors.MUTED, colors.ON_HOVER, colors.ON_HOVER,
                    primary ? colors.ON_PRIMARY : colors.TEXT}));
            if (primary) button.setCompoundDrawableTintList(button.getTextColors());
            button.setBackground(buttonBackground(
                panel(primary ? colors.PRIMARY : colors.PANEL, colors.BORDER, 1),
                panel(colors.HOVER, colors.ACCENT, 2), colors.ACCENT, button instanceof AndroidThemeButton));
        });
    }

    RippleDrawable buttonBackground(GradientDrawable resting, GradientDrawable focused, int accent) {
        return buttonBackground(resting, focused, accent, false);
    }

    private RippleDrawable buttonBackground(GradientDrawable resting, GradientDrawable focused, int accent, boolean round) {
        GradientDrawable disabled = panel(colors.BACKGROUND, colors.BORDER, 1);
        GradientDrawable pressed = panel(colors.PRESSED, accent, 1);
        if (round) {
            for (GradientDrawable shape : new GradientDrawable[]{disabled, pressed, focused, resting})
                shape.setShape(GradientDrawable.OVAL);
        }
        StateListDrawable states = new StateListDrawable();
        states.addState(new int[]{-android.R.attr.state_enabled}, disabled);
        states.addState(new int[]{android.R.attr.state_pressed}, pressed);
        states.addState(new int[]{android.R.attr.state_focused}, focused);
        states.addState(new int[]{}, resting);
        return new RippleDrawable(ripple(), states, null);
    }

    private static String importHint(String reason) {
        return reason.startsWith("尚未导入游戏数据") ? "尚未导入游戏数据，请打开「数据与存档」。" : reason;
    }

    void showHelp(String missing, Runnable onImport) {
        boolean needsData = !missing.isEmpty();
        String direct = (BuildConfig.STEAM_DATA
            ? "选择「游戏数据 → 从 Steam 下载」，登录拥有本游戏的账号。已安装数据校验通过会跳过下载；首次安装建议预留 7 GB。\n" : "")
            + "选择「仅存档 → Steam 云存档」可单独下载存档，默认跳过已有槽位。";
        String help = "打开「数据与存档」，先选存储位置，再选导入内容和方式。首页顶部「存储」可切换位置，不会搬移或删除原有文件。\n\n"
            + direct + "\n\n本地文件导入\n" + HELP.replace("「导入游戏数据」", "「数据与存档 → 游戏数据 → 本地导入」");
        TextView description = label(needsData ? importHint(missing) + "\n\n" + help : help, 15, palette -> palette.TEXT);
        AlertDialog dialog = dialogBuilder(needsData ? "需要导入游戏数据" : HELP_LABEL)
            .setView(dialogText(description))
            .setNegativeButton("关闭", null)
            .setPositiveButton(LauncherDataButton.TITLE, (window, which) -> onImport.run())
            .create();
        showDialog(dialog, null);
    }

    private void showAbout() {
        new LauncherAbout(this).showAbout(PORT_VERSION);
    }

    private AlertDialog.Builder dialogBuilder(String title) {
        TextView heading = label(title, 20, palette -> palette.TEXT);
        heading.setTypeface(Typeface.DEFAULT, Typeface.BOLD);
        heading.setPadding(dp(22), dp(18), dp(22), dp(10));
        if (Build.VERSION.SDK_INT >= 28) heading.setAccessibilityHeading(true);
        int theme = light ? android.R.style.Theme_Material_Light_Dialog_Alert
            : android.R.style.Theme_Material_Dialog_Alert;
        return new AlertDialog.Builder(getContext(), theme).setCustomTitle(heading);
    }

    void showDialog(AlertDialog dialog, Runnable onDismiss) {
        dialog.setOnDismissListener(window -> {
            openDialogs.remove(dialog);
            if (onDismiss != null) onDismiss.run();
        });
        dialog.show();
        openDialogs.add(dialog);
        styleDialog(dialog);
    }

    private void styleDialog(AlertDialog dialog) {
        Window window = dialog.getWindow();
        window.setBackgroundDrawable(new InsetDrawable(panel(colors.PANEL, colors.BORDER, 1), dp(8)));
        applyPalette(window.getDecorView());
        for (int action : new int[]{AlertDialog.BUTTON_POSITIVE, AlertDialog.BUTTON_NEGATIVE,
                AlertDialog.BUTTON_NEUTRAL}) {
            Button button = dialog.getButton(action);
            if (button == null) continue;
            button.setTextColor(new ColorStateList(new int[][]{{-android.R.attr.state_enabled}, {}},
                new int[]{colors.MUTED, colors.ACCENT}));
            if (button.getBackground() instanceof RippleDrawable) {
                ((RippleDrawable) button.getBackground()).setColor(ripple());
            }
        }
    }

    void dismissDialogs() {
        if (settingsDialog != null) {
            settingsDialog.dismiss();
            settingsDialog = null;
        }
        for (AlertDialog dialog : new ArrayList<>(openDialogs)) {
            dialog.setOnDismissListener(null);
            dialog.dismiss();
        }
        openDialogs.clear();
    }

    private ScrollView dialogText(TextView description) {
        ScrollView scroll = new ScrollView(getContext());
        description.setPadding(dp(22), dp(6), dp(22), dp(12));
        description.setLineSpacing(dp(3), 1f);
        scroll.addView(description, new ScrollView.LayoutParams(MATCH_PARENT, WRAP_CONTENT));
        return scroll;
    }

    private ColorStateList ripple() {
        return ColorStateList.valueOf((colors.ACCENT & 0x00ffffff) | 0x30000000);
    }

    GradientDrawable panel(int fill, int edge, int stroke) {
        GradientDrawable drawable = new GradientDrawable();
        drawable.setColor(fill);
        drawable.setCornerRadius(dp(12));
        drawable.setStroke(dp(stroke), edge);
        return drawable;
    }

    int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}
