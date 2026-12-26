package org.pal4.port;

import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

import static android.view.ViewGroup.LayoutParams.WRAP_CONTENT;

/** One focus target for touch, TalkBack and gamepad; the current volume owns the status. */
final class LauncherDataButton extends LinearLayout {
    static final String TITLE = "数据与存档";
    private final AndroidLauncherView host;
    private final TextView title, hint, status, arrow;
    private boolean ready, waiting;

    LauncherDataButton(AndroidLauncherView host, Runnable open) {
        super(host.getContext());
        this.host = host;
        setGravity(Gravity.CENTER_VERTICAL);
        setPadding(host.dp(14), host.dp(9), host.dp(14), host.dp(9));
        setMinimumHeight(host.dp(60));
        setFocusable(true);
        setOnClickListener(v -> open.run());
        setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        LinearLayout labels = new LinearLayout(getContext());
        labels.setOrientation(VERTICAL);
        labels.setDuplicateParentStateEnabled(true);
        title = text(17);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setText(TITLE);
        hint = text(13);
        hint.setText(BuildConfig.STEAM_DATA ? "Steam 下载、导入与导出存档" : "本地导入、云存档与导出存档");
        labels.addView(title);
        labels.addView(hint);
        addView(labels, new LayoutParams(0, WRAP_CONTENT, 2));
        status = text(14);
        status.setGravity(Gravity.END);
        addView(status, new LayoutParams(0, WRAP_CONTENT, 3));
        arrow = text(23);
        arrow.setText("›");
        arrow.setPaddingRelative(host.dp(12), 0, 0, 0);
        addView(arrow);
        host.bindPalette(this, () -> {
            LauncherUi.Palette p = host.palette();
            setBackground(host.buttonBackground(host.panel(p.PANEL, p.BORDER, 1),
                host.panel(p.HOVER, p.ACCENT, 2), p.ACCENT));
            title.setTextColor(ink(p.TEXT));
            hint.setTextColor(ink(p.MUTED));
            arrow.setTextColor(ink(p.MUTED));
            tintStatus();
        });
    }

    @Override public CharSequence getAccessibilityClassName() { return Button.class.getName(); }

    private TextView text(int size) {
        TextView view = new TextView(getContext());
        view.setTextSize(size);
        view.setDuplicateParentStateEnabled(true);
        view.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        return view;
    }

    private ColorStateList ink(int normal) {
        LauncherUi.Palette p = host.palette();
        return new ColorStateList(new int[][]{{-android.R.attr.state_enabled}, {android.R.attr.state_pressed},
            {android.R.attr.state_focused}, {}}, new int[]{p.MUTED, p.ON_HOVER, p.ON_HOVER, normal});
    }

    private void tintStatus() {
        LauncherUi.Palette p = host.palette();
        status.setTextColor(ink(waiting ? p.MUTED : ready ? p.ACCENT : p.WARNING));
    }

    void render(String volume, String error, Integer percent, boolean exporting) {
        String state;
        if (percent != null) state = (exporting ? "正在导出" : "正在导入") + (percent < 0 ? "…" : " " + percent + "%");
        else if (error == null) state = "正在检查游戏数据…";
        else if (error.isEmpty()) state = "游戏数据已就绪";
        else if (error.startsWith("尚未导入游戏数据")) state = "尚未导入游戏数据";
        else state = error;
        String line = GameDataDirectory.label(volume) + "  ·  " + state;
        if (line.contentEquals(status.getText())) return;
        waiting = percent != null || error == null;
        ready = "".equals(error);
        status.setText(line);
        tintStatus();
        setContentDescription(TITLE + "，" + hint.getText() + "，" + line);
    }
}
