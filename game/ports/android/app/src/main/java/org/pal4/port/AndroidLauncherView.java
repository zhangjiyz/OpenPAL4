package org.pal4.port;

import android.app.AlertDialog;
import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.InsetDrawable;
import android.graphics.drawable.RippleDrawable;
import android.graphics.drawable.StateListDrawable;
import android.os.Build;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.style.RelativeSizeSpan;
import android.view.Gravity;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.ImageButton;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.RadioButton;
import android.widget.RadioGroup;
import android.widget.ScrollView;
import android.widget.TextView;
import java.util.Locale;

import static android.view.ViewGroup.LayoutParams.MATCH_PARENT;
import static android.view.ViewGroup.LayoutParams.WRAP_CONTENT;

/** Android launcher presentation. The palette and focus treatment follow P4Dev. */
final class AndroidLauncherView extends ScrollView {
    private static final int PANEL = 0xff1e293b;
    private static final int BORDER = 0xff33435b;
    private static final int SELECTED = 0xff213b45;
    private static final int TEXT = 0xfff0f5fb;
    private static final int MUTED = 0xffadbace;
    private final int accent;

    final Button play, importData, importSaves, uploadCrash;
    final TextView version, status, crashStatus;
    final ProgressBar importProgress;
    final View updateIcon;

    AndroidLauncherView(Context context, Runnable onPlay,
                        Runnable onSettings, Runnable onImport, Runnable onSaves, Runnable onUpload,
                        Runnable onUpdateDetails) {
        super(context);
        accent = context.getColor(R.color.pal4_launcher_accent);
        setBackgroundColor(context.getColor(R.color.pal4_launcher_background));
        setFillViewport(true);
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

        LinearLayout content = column();
        content.setPadding(dp(26), dp(18), dp(26), dp(18));
        addView(content, new LayoutParams(MATCH_PARENT, WRAP_CONTENT));

        LinearLayout heading = new LinearLayout(context);
        heading.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout name = column();
        TextView title = label("仙剑奇侠传四", 28, TEXT);
        title.setTypeface(Typeface.DEFAULT, Typeface.BOLD);
        name.addView(title);
        name.addView(label("VULKAN", 12, accent));
        heading.addView(name, new LinearLayout.LayoutParams(0, WRAP_CONTENT, 1));
        version = label("", 14, MUTED);
        version.setGravity(Gravity.END);
        heading.addView(version, new LinearLayout.LayoutParams(WRAP_CONTENT, WRAP_CONTENT));
        ImageButton update = new ImageButton(context);
        update.setImageResource(R.drawable.pal4_update);
        update.setPadding(0, 0, 0, 0);
        update.setContentDescription("发现新版本，查看更新详情");
        update.setFocusable(true);
        update.setClickable(true);
        StateListDrawable updateStates = new StateListDrawable();
        updateStates.addState(new int[]{android.R.attr.state_focused}, panel(SELECTED, accent, 2));
        updateStates.addState(new int[]{}, panel(PANEL, BORDER, 1));
        update.setBackground(new InsetDrawable(
            new RippleDrawable(ColorStateList.valueOf(0x3066e4cb), updateStates, null), dp(5)));
        update.setOnClickListener(view -> onUpdateDetails.run());
        update.setVisibility(View.GONE);
        updateIcon = update;
        LinearLayout.LayoutParams updateParams = new LinearLayout.LayoutParams(dp(48), dp(48));
        updateParams.setMarginStart(dp(8));
        heading.addView(updateIcon, updateParams);
        append(content, heading, 0);

        play = action("启动游戏", "进入游戏主菜单", onPlay);
        Button settings = action("设置", "移动端 UI、画质、陀螺仪与调试", onSettings);
        importData = action("导入游戏数据", "从本机选择 .pal4data", onImport);
        importSaves = action("单独导入存档", "从本机选择 .pal4save，不改动游戏数据", onSaves);
        append(content, pair(play, settings), 14);
        append(content, pair(importData, importSaves), 8);

        LinearLayout feedback = column();
        feedback.setBackground(panel(PANEL, BORDER, 1));
        feedback.setPadding(dp(14), dp(8), dp(14), dp(8));
        status = label("", 14, TEXT);
        status.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        feedback.addView(status);
        importProgress = progressBar();
        append(feedback, importProgress, 4);
        append(content, feedback, 12);

        crashStatus = label("", 14, MUTED);
        crashStatus.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        append(content, crashStatus, 8);
        uploadCrash = action("上传崩溃报告", "", onUpload);
        append(content, uploadCrash, 8);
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
            window.getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN |
                View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY |
                View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION |
                View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
        }
    }

    interface SaveDisplaySettings {
        void save(boolean fps, boolean graph, boolean debug, boolean tilt, boolean mobile, int samples);
    }

    private ProgressBar progressBar() {
        ProgressBar bar = new ProgressBar(getContext(), null, android.R.attr.progressBarStyleHorizontal);
        bar.setMax(100);
        bar.setProgressTintList(ColorStateList.valueOf(accent));
        bar.setIndeterminateTintList(ColorStateList.valueOf(accent));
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

    UpdateDialog showUpdateDetails(AndroidUpdateClient.UpdateInfo update, Runnable onDownload) {
        Context context = getContext();
        LinearLayout content = column();
        content.setPadding(dp(22), dp(8), dp(22), dp(12));
        TextView info = label("版本 " + update.versionName + "  ·  " +
            String.format(Locale.ROOT, "%.1f MiB", update.size / (1024.0 * 1024.0)), 16, TEXT);
        info.setTypeface(Typeface.DEFAULT, Typeface.BOLD);
        append(content, info, 0);
        if (AndroidUpdateRestart.needsNotificationPermission(context)) {
            append(content, label("允许通知后，如系统未自动重开，可点通知返回。拒绝不影响更新。", 13, MUTED), 8);
        }
        TextView heading = label("更新说明", 15, accent);
        heading.setTypeface(Typeface.DEFAULT, Typeface.BOLD);
        append(content, heading, 16);
        String notes = update.releaseNotes;
        TextView description = label(notes == null || notes.trim().isEmpty() ? "暂无更新说明" : notes, 14, TEXT);
        description.setTextIsSelectable(true);
        description.setLineSpacing(dp(3), 1f);
        append(content, description, 6);
        ScrollView scroll = new ScrollView(context);
        scroll.setFillViewport(false);
        scroll.addView(content, new ScrollView.LayoutParams(MATCH_PARENT, WRAP_CONTENT));
        // Only the notes scroll. Reserve room for progress above the dialog buttons.
        LinearLayout body = column();
        body.addView(scroll, new LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT, 1));
        TextView downloadStatus = label("", 14, TEXT);
        downloadStatus.setPadding(dp(22), dp(4), dp(22), dp(4));
        downloadStatus.setMaxLines(2);
        downloadStatus.setEllipsize(android.text.TextUtils.TruncateAt.END);
        append(body, downloadStatus, 0);
        ProgressBar progress = progressBar();
        progress.setPaddingRelative(dp(22), 0, dp(22), 0);
        append(body, progress, 0);
        AlertDialog dialog = new AlertDialog.Builder(context).setTitle("发现新版本")
            .setView(body).setNegativeButton("稍后", null)
            .setPositiveButton("更新", null).create();
        dialog.show();
        // AlertDialog's standard positive listener dismisses immediately.
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> onDownload.run());
        return new UpdateDialog(dialog, downloadStatus, progress);
    }

    void showDisplaySettings(boolean showFps, boolean showGraph, boolean debugMenu, boolean combatTilt, boolean mobileUi, int samples, int mask, SaveDisplaySettings save) {
        Context context = getContext();
        ScrollView scroll = new ScrollView(context);
        LinearLayout content = column();
        content.setPadding(dp(22), dp(4), dp(22), dp(8));
        scroll.addView(content, new LayoutParams(MATCH_PARENT, WRAP_CONTENT));
        CheckBox fps = new CheckBox(context);
        fps.setText("显示帧率（FPS）");
        fps.setChecked(showFps);
        fps.setMinHeight(dp(48));
        append(content, fps, 0);
        CheckBox graph = new CheckBox(context);
        graph.setText("显示帧率曲线");
        graph.setChecked(showGraph);
        graph.setMinHeight(dp(48));
        append(content, graph, 0);
        Runnable savePlatform = PlatformDisplay.addSettings(content);
        CheckBox mobile = new CheckBox(context);
        mobile.setText("移动端 UI 优化");
        mobile.setChecked(mobileUi);
        mobile.setMinHeight(dp(48));
        append(content, mobile, 0);
        append(content, label("加粗游戏文字，扩大按钮和滑条的触摸范围。下次启动游戏时生效。", 14, MUTED), 0);
        CheckBox tilt = new CheckBox(context);
        tilt.setText("陀螺仪切换战斗目标");
        tilt.setChecked(combatTilt);
        tilt.setMinHeight(dp(48));
        append(content, tilt, 0);
        append(content, label("选目标时左右倾斜手机，回正后可再次切换。仍需手动确认。", 14, MUTED), 0);
        CheckBox debug = new CheckBox(context);
        debug.setText("在悬浮箭头中启用调试功能");
        debug.setChecked(debugMenu);
        debug.setMinHeight(dp(48));
        append(content, debug, 0);
        append(content, label("场景抗锯齿（MSAA）", 16, TEXT), 8);
        RadioGroup choices = new RadioGroup(context);
        choices.setOrientation(RadioGroup.HORIZONTAL);
        for (int count : new int[]{0, 2, 4}) {
            RadioButton option = new RadioButton(context);
            option.setId(View.generateViewId());
            option.setText(count == 0 ? "关闭" : count + "×");
            option.setEnabled(SceneSamples.supported(mask, count));
            option.setMinHeight(dp(48));
            option.setTag(count);
            choices.addView(option, new RadioGroup.LayoutParams(0, WRAP_CONTENT, 1));
            if (samples == count) choices.check(option.getId());
        }
        append(content, choices, 0);
        String hint = mask == 0 ? "当前设备不支持 2× 或 4× 抗锯齿。"
            : "下次启动游戏时生效。倍数越高，耗电越多；若帧率下降，请降低倍数或关闭。";
        if (mask == SceneSamples.UNKNOWN) hint += "首次启动时将根据设备支持情况调整。";
        append(content, label(hint, 14, MUTED), 2);
        new AlertDialog.Builder(context).setTitle("设置").setView(scroll)
            .setNegativeButton("取消", null)
            .setPositiveButton("确定", (dialog, which) -> {
                View selected = choices.findViewById(choices.getCheckedRadioButtonId());
                savePlatform.run();
                save.save(fps.isChecked(), graph.isChecked(), debug.isChecked(), tilt.isChecked(), mobile.isChecked(), (Integer)selected.getTag());
            }).show();
    }

    private LinearLayout column() {
        LinearLayout layout = new LinearLayout(getContext());
        layout.setOrientation(LinearLayout.VERTICAL);
        return layout;
    }

    private TextView label(String text, int size, int color) {
        TextView view = new TextView(getContext());
        view.setText(text);
        view.setTextSize(size);
        view.setTextColor(color);
        return view;
    }

    private void append(LinearLayout layout, View view, int gap) {
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT);
        params.topMargin = dp(gap);
        layout.addView(view, params);
    }

    private LinearLayout pair(Button left, Button right) {
        LinearLayout row = new LinearLayout(getContext());
        LinearLayout.LayoutParams leftParams = new LinearLayout.LayoutParams(0, MATCH_PARENT, 1);
        leftParams.setMarginEnd(dp(10));
        row.addView(left, leftParams);
        row.addView(right, new LinearLayout.LayoutParams(0, MATCH_PARENT, 1));
        return row;
    }

    private Button action(String title, String subtitle, Runnable click) {
        Button button = new Button(getContext());
        button.setAllCaps(false);
        button.setGravity(Gravity.START | Gravity.CENTER_VERTICAL);
        button.setTextSize(17);
        button.setMinHeight(dp(60));
        button.setPadding(dp(14), dp(8), dp(14), dp(8));
        SpannableString text = new SpannableString(subtitle.isEmpty() ? title : title + "\n" + subtitle);
        if (!subtitle.isEmpty()) {
            text.setSpan(new RelativeSizeSpan(0.77f), title.length() + 1, text.length(),
                Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        }
        button.setText(text);
        int[] disabled = {-android.R.attr.state_enabled};
        int[] focused = {android.R.attr.state_focused};
        int[] normal = {};
        button.setTextColor(new ColorStateList(new int[][]{disabled, focused, normal},
            new int[]{MUTED, accent, TEXT}));
        StateListDrawable states = new StateListDrawable();
        states.addState(disabled, panel(0xff172131, BORDER, 1));
        states.addState(focused, panel(SELECTED, accent, 2));
        states.addState(normal, panel(PANEL, BORDER, 1));
        button.setBackground(new RippleDrawable(ColorStateList.valueOf(0x3066e4cb), states, null));
        button.setStateListAnimator(null);
        button.setOnClickListener(view -> click.run());
        return button;
    }

    private GradientDrawable panel(int fill, int edge, int stroke) {
        GradientDrawable drawable = new GradientDrawable();
        drawable.setColor(fill);
        drawable.setCornerRadius(dp(12));
        drawable.setStroke(dp(stroke), edge);
        return drawable;
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}
