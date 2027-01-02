package org.pal4.port;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.style.ForegroundColorSpan;
import android.text.style.RelativeSizeSpan;
import android.text.style.StyleSpan;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.text.InputType;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.Switch;
import android.widget.TextView;
import org.json.JSONArray;
import org.json.JSONObject;

import static android.view.ViewGroup.LayoutParams.MATCH_PARENT;
import static android.view.ViewGroup.LayoutParams.WRAP_CONTENT;

/** Native LAN controls, styled with the launcher palette and kept independent of network work. */
final class LauncherLanDialog {
    private static final class PaletteTag {
        final int role;
        PaletteTag(int role) { this.role = role; }
    }
    private static final class BoundedScrollView extends ScrollView {
        private int maxHeight;
        BoundedScrollView(Activity activity, int maxHeight) {
            super(activity);
            this.maxHeight = maxHeight;
        }
        void setMaxHeight(int value) { maxHeight = value; requestLayout(); }
        @Override protected void onMeasure(int widthSpec, int heightSpec) {
            int capped = MeasureSpec.makeMeasureSpec(maxHeight, MeasureSpec.AT_MOST);
            super.onMeasure(widthSpec, capped);
        }
    }
    private final Activity activity;
    private final AndroidLauncherView host;
    private final LauncherLan lan;
    private final Runnable changed;
    private AlertDialog dialog;
    private AlertDialog pairing;
    private LinearLayout rootView;
    private BoundedScrollView scrollContent;
    private TextView status, statusDetail, progressLabel, statePill;
    private ProgressBar progress;
    private TextView cancelTransfer;
    private LinearLayout peers, actions;
    private LinearLayout transferCard;
    private View pairingRoot;
    private TextView pairingTitle;
    private TextView discover, manual;
    private Switch enabled, share, sync;
    private String lastPeers = "";
    private int lastProgressValue = -1;
    private boolean configuring;
    private boolean lastBusy;
    private LauncherUi.Palette paintedPalette;
    private LauncherUi.Palette paintedPairingPalette;

    LauncherLanDialog(Activity activity, AndroidLauncherView host, LauncherLan lan, Runnable changed) {
        this.activity = activity;
        this.host = host;
        this.lan = lan;
        this.changed = changed;
    }

    private int dp(int n) { return host.dp(n); }
    private LauncherUi.Palette colors() { return host.palette(); }
    private int jade() { return colors().BACKGROUND == 0xfff5f3ef ? 0xff397864 : 0xff78b7a2; }

    private LinearLayout column() {
        LinearLayout view = new LinearLayout(activity);
        view.setOrientation(LinearLayout.VERTICAL);
        return view;
    }

    private TextView text(String value, int size, boolean bold, int color) {
        TextView view = new TextView(activity);
        view.setText(value);
        view.setTextSize(size);
        view.setTextColor(color);
        view.setIncludeFontPadding(false);
        if (bold) view.setTypeface(Typeface.DEFAULT, Typeface.BOLD);
        view.setTag(new PaletteTag(color == colors().MUTED ? 2 : color == colors().ACCENT ? 3 :
            color == colors().ON_PRIMARY ? 4 : color == colors().WARNING ? 5 : 1));
        return view;
    }

    private TextView dialogTitle(String value) {
        TextView title = text(value, 19, true, colors().TEXT);
        title.setPadding(dp(22), dp(18), dp(22), dp(4));
        if (android.os.Build.VERSION.SDK_INT >= 28) title.setAccessibilityHeading(true);
        return title;
    }

    private int availableScrollHeight() {
        return Math.max(dp(220), activity.getResources().getDisplayMetrics().heightPixels - dp(230));
    }

    private int dialogWidth(int maximumDp, int marginDp) {
        int screen = activity.getResources().getDisplayMetrics().widthPixels;
        return Math.max(dp(280), Math.min(screen - dp(marginDp), dp(maximumDp)));
    }

    private GradientDrawable shape(int fill, int edge, int stroke, int radius) {
        GradientDrawable drawable = new GradientDrawable();
        drawable.setColor(fill);
        drawable.setCornerRadius(dp(radius));
        if (stroke > 0) drawable.setStroke(dp(stroke), edge);
        return drawable;
    }

    private void styleWindow(Window window) {
        if (window == null) return;
        window.setBackgroundDrawable(shape(colors().BACKGROUND, 0, 0, 20));
        window.getDecorView().setClipToOutline(true);
    }

    private RippleDrawable ripple(int fill, int edge, int radius) {
        LauncherUi.Palette p = colors();
        return new RippleDrawable(ColorStateList.valueOf((p.ACCENT & 0x00ffffff) | 0x38000000),
            shape(fill, edge, 1, radius), null);
    }

    private TextView action(String title, Runnable callback, boolean primary) {
        TextView view = text(title, 14, true, primary ? colors().ON_PRIMARY : colors().TEXT);
        view.setGravity(Gravity.CENTER);
        view.setMinHeight(dp(44));
        view.setPadding(dp(12), dp(10), dp(12), dp(10));
        view.setFocusable(true);
        view.setClickable(true);
        view.setBackground(ripple(primary ? colors().PRIMARY : colors().PANEL,
            primary ? colors().PRIMARY : colors().BORDER, 11));
        view.setOnClickListener(v -> run(callback));
        return view;
    }

    private LinearLayout card() {
        LinearLayout view = column();
        view.setPadding(dp(14), dp(12), dp(14), dp(12));
        view.setBackground(shape(colors().PANEL, colors().BORDER, 1, 14));
        view.setTag("card");
        return view;
    }

    private LinearLayout.LayoutParams rowParams(int width, int height, int start, int top, int end, int bottom) {
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(width, height);
        params.setMargins(dp(start), dp(top), dp(end), dp(bottom));
        return params;
    }

    private void run(Runnable action) {
        try {
            action.run();
            changed.run();
            refresh();
        } catch (RuntimeException e) {
            message("局域网操作失败", e.getLocalizedMessage() == null ? e.getClass().getSimpleName() : e.getLocalizedMessage());
        }
    }

    void show() {
        if (dialog != null && dialog.isShowing()) {
            dialog.getWindow().getDecorView().announceForAccessibility("局域网共享面板");
            return;
        }
        JSONObject state = lan.state();
        LinearLayout root = column();
        rootView = root;
        root.setPadding(dp(18), dp(14), dp(18), dp(10));
        root.setBackgroundColor(colors().BACKGROUND);

        LinearLayout heading = column();
        TextView title = text("局域网共享", 22, true, colors().TEXT);
        if (android.os.Build.VERSION.SDK_INT >= 28) title.setAccessibilityHeading(true);
        heading.addView(title);
        TextView intro = text("在同一网络中配对设备，安全传输游戏数据与存档。", 13, false, colors().MUTED);
        intro.setPadding(0, dp(6), 0, 0);
        heading.addView(intro);
        root.addView(heading, rowParams(MATCH_PARENT, WRAP_CONTENT, 0, 0, 0, 12));

        LinearLayout scrollBody = column();
        int availableHeight = availableScrollHeight();
        scrollContent = new BoundedScrollView(activity, availableHeight);
        ScrollView scroll = scrollContent;
        scroll.setFillViewport(false);
        scroll.setClipToPadding(false);
        scroll.addView(scrollBody, new ScrollView.LayoutParams(MATCH_PARENT, WRAP_CONTENT));
        root.addView(scroll, new LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT));

        LinearLayout options = card();
        TextView optionsTitle = text("共享设置", 15, true, colors().TEXT);
        options.addView(optionsTitle);
        enabled = switchRow("启用局域网", "允许本机发现和连接附近设备", state.optInt("enabled") != 0);
        share = switchRow("共享游戏数据", "仅允许已配对设备主动获取", state.optInt("share") != 0);
        sync = switchRow("自动同步存档", "配对设备间自动保持存档更新", state.optInt("auto") != 0);
        options.addView(enabled);
        options.addView(share);
        options.addView(sync);
        scrollBody.addView(options, rowParams(MATCH_PARENT, WRAP_CONTENT, 0, 0, 0, 10));

        LinearLayout summary = card();
        LinearLayout summaryTop = new LinearLayout(activity);
        summaryTop.setGravity(Gravity.CENTER_VERTICAL);
        status = text("", 14, true, colors().TEXT);
        summaryTop.addView(status, new LinearLayout.LayoutParams(0, WRAP_CONTENT, 1));
        statePill = pill(state.optInt("enabled") != 0 ? "已开启" : "未开启", state.optInt("enabled") != 0);
        summaryTop.addView(statePill);
        summary.addView(summaryTop);
        statusDetail = text("", 13, false, colors().MUTED);
        statusDetail.setPadding(0, dp(7), 0, 0);
        summary.addView(statusDetail);
        scrollBody.addView(summary, rowParams(MATCH_PARENT, WRAP_CONTENT, 0, 0, 0, 10));

        LinearLayout transfer = card();
        transferCard = transfer;
        progressLabel = text("", 13, true, colors().TEXT);
        transfer.addView(progressLabel);
        progress = new ProgressBar(activity, null, android.R.attr.progressBarStyleHorizontal);
        progress.setMax(100);
        progress.setProgressTintList(ColorStateList.valueOf(colors().ACCENT));
        progress.setProgressBackgroundTintList(ColorStateList.valueOf(colors().BORDER));
        LinearLayout.LayoutParams barParams = rowParams(MATCH_PARENT, dp(6), 0, 10, 0, 8);
        transfer.addView(progress, barParams);
        cancelTransfer = action("取消当前传输", () -> lan.command(7, ""), false);
        cancelTransfer.setContentDescription("取消当前局域网传输");
        LinearLayout.LayoutParams cancelParams = rowParams(WRAP_CONTENT, WRAP_CONTENT, 0, 2, 0, 0);
        cancelParams.gravity = Gravity.END;
        transfer.addView(cancelTransfer, cancelParams);
        scrollBody.addView(transfer, rowParams(MATCH_PARENT, WRAP_CONTENT, 0, 0, 0, 10));

        LinearLayout deviceHeader = new LinearLayout(activity);
        deviceHeader.setGravity(Gravity.CENTER_VERTICAL);
        TextView deviceTitle = text("附近设备", 16, true, colors().TEXT);
        deviceHeader.addView(deviceTitle, new LinearLayout.LayoutParams(0, WRAP_CONTENT, 1));
        scrollBody.addView(deviceHeader, rowParams(MATCH_PARENT, WRAP_CONTENT, 2, 3, 2, 8));

        actions = new LinearLayout(activity);
        actions.setOrientation(LinearLayout.HORIZONTAL);
        discover = action("搜索设备", () -> lan.command(0, ""), true);
        manual = action("输入 IP 地址", this::manual, false);
        actions.addView(discover, new LinearLayout.LayoutParams(0, WRAP_CONTENT, 1));
        LinearLayout.LayoutParams manualParams = new LinearLayout.LayoutParams(0, WRAP_CONTENT, 1);
        manualParams.setMarginStart(dp(8));
        actions.addView(manual, manualParams);
        scrollBody.addView(actions, rowParams(MATCH_PARENT, WRAP_CONTENT, 0, 0, 0, 10));

        peers = column();
        scrollBody.addView(peers, new LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT));

        dialog = new AlertDialog.Builder(activity).setView(root).setNegativeButton("完成", null).create();
        dialog.setOnShowListener(d -> {
            Window window = dialog.getWindow();
            if (window != null) {
                styleWindow(window);
                window.setDimAmount(.56f);
                window.setLayout(dialogWidth(640, 28), WRAP_CONTENT);
            }
            styleDialogButtons(dialog);
        });
        dialog.setOnDismissListener(d -> {
            dialog = null;
            rootView = null;
            scrollContent = null;
            status = statusDetail = progressLabel = null;
            statePill = null;
            progress = null;
            transferCard = null;
            peers = null;
            paintedPalette = null;
            lastPeers = null;
            lastProgressValue = -1;
            cancelTransfer = discover = manual = null;
            actions = null;
            enabled = share = sync = null;
        });
        dialog.show();
        render(state);
    }

    private String BuildName() { return android.os.Build.MODEL; }

    private TextView pill(String label, boolean active) {
        TextView view = text(label, 12, true, active ? jade() : colors().MUTED);
        view.setGravity(Gravity.CENTER);
        view.setPadding(dp(10), dp(5), dp(10), dp(5));
        view.setBackground(shape(active ? colors().BACKGROUND : colors().PANEL,
            active ? jade() : colors().BORDER, 1, 20));
        view.setTag(active ? "pill-active" : "pill-idle");
        return view;
    }

    private void styleSwitchText(Switch row) {
        String label = row.getText().toString();
        int split = label.indexOf('\n');
        if (split < 0) return;
        SpannableString text = new SpannableString(label);
        text.setSpan(new StyleSpan(Typeface.BOLD), 0, split, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        text.setSpan(new RelativeSizeSpan(.9f), split + 1, label.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        text.setSpan(new ForegroundColorSpan(colors().MUTED), split + 1, label.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        row.setText(text);
    }

    private Switch switchRow(String title, String hint, boolean checked) {
        Switch row = new Switch(activity);
        row.setText(title + "\n" + hint);
        row.setTextSize(14);
        row.setTextColor(colors().TEXT);
        row.setMinHeight(dp(54));
        row.setPadding(0, dp(5), 0, dp(5));
        row.setChecked(checked);
        row.setThumbTintList(new ColorStateList(new int[][] {{android.R.attr.state_checked}, {}},
            new int[] {jade(), colors().MUTED}));
        row.setTrackTintList(new ColorStateList(new int[][] {{android.R.attr.state_checked}, {}},
            new int[] {withAlpha(jade(), 0x66), colors().BORDER}));
        row.setOnCheckedChangeListener((button, value) -> {
            if (configuring) return;
            if (button == enabled && value && !activity.getSharedPreferences("pal4_lan_ui", 0)
                    .getBoolean("configured", false)) {
                configuring = true;
                share.setChecked(false);
                sync.setChecked(true);
                configuring = false;
                activity.getSharedPreferences("pal4_lan_ui", 0).edit().putBoolean("configured", true).apply();
            }
            run(() -> lan.configure(enabled.isChecked(), share.isChecked(), sync.isChecked()));
        });
        return row;
    }

    private void styleDialogButtons(AlertDialog target) {
        if (target.getButton(AlertDialog.BUTTON_NEGATIVE) != null) {
            TextView close = target.getButton(AlertDialog.BUTTON_NEGATIVE);
            close.setTextColor(colors().ACCENT);
            close.setAllCaps(false);
        }
    }

    private void manual() {
        EditText address = new EditText(activity);
        address.setSingleLine(true);
        address.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        address.setHint("例如 192.168.1.8");
        address.setPadding(dp(14), dp(12), dp(14), dp(12));
        address.setTextColor(colors().TEXT);
        address.setHintTextColor(colors().MUTED);
        address.setBackground(shape(colors().PANEL, colors().BORDER, 1, 10));
        LinearLayout wrapper = column();
        wrapper.setPadding(dp(22), dp(8), dp(22), dp(8));
        wrapper.addView(address);
        AlertDialog input = new AlertDialog.Builder(activity).setCustomTitle(dialogTitle("手动发现设备"))
            .setView(wrapper).setNegativeButton("取消", null)
            .setPositiveButton("搜索", (d, w) -> run(() -> lan.command(0, address.getText().toString().trim())))
            .create();
        input.show();
        styleWindow(input.getWindow());
        input.getButton(AlertDialog.BUTTON_POSITIVE).setTextColor(colors().ACCENT);
        input.getButton(AlertDialog.BUTTON_NEGATIVE).setTextColor(colors().MUTED);
    }

    AlertDialog showPairing(String name, String code, Runnable accept, Runnable reject) {
        dismissPairing();
        LinearLayout content = column();
        content.setPadding(dp(24), dp(18), dp(24), dp(14));
        TextView intro = text("请对照另一台设备屏幕；只有两端六码相同才确认。", 14, false, colors().MUTED);
        intro.setGravity(Gravity.CENTER);
        content.addView(intro);

        TextView device = text(name == null || name.isEmpty() ? "另一台 OpenPAL4 设备" : name,
            17, true, colors().TEXT);
        device.setGravity(Gravity.CENTER);
        device.setPadding(0, dp(14), 0, dp(12));
        content.addView(device);

        LinearLayout codeCard = column();
        codeCard.setGravity(Gravity.CENTER);
        codeCard.setPadding(dp(18), dp(16), dp(18), dp(16));
        codeCard.setBackground(shape(colors().PANEL, colors().ACCENT, 2, 16));
        codeCard.setTag("code-card");
        TextView codeLabel = text("配对码", 12, true, colors().MUTED);
        codeCard.addView(codeLabel);
        TextView digits = text(groupCode(code), 30, true, colors().ACCENT);
        digits.setGravity(Gravity.CENTER);
        digits.setLetterSpacing(.12f);
        digits.setPadding(0, dp(8), 0, dp(4));
        digits.setContentDescription("配对码 " + spacedCode(code));
        codeCard.addView(digits);
        content.addView(codeCard);

        pairingTitle = dialogTitle("安全配对确认");
        pairing = new AlertDialog.Builder(activity).setCustomTitle(pairingTitle).setView(content)
            .setPositiveButton("确认配对", (d, w) -> accept.run())
            .setNegativeButton("拒绝", (d, w) -> reject.run())
            .setOnCancelListener(d -> reject.run()).create();
        pairing.setOnShowListener(d -> {
            Window window = pairing.getWindow();
            if (window != null) {
                styleWindow(window);
                window.setLayout(dialogWidth(440, 36), WRAP_CONTENT);
            }
            pairing.getButton(AlertDialog.BUTTON_POSITIVE).setTextColor(colors().ACCENT);
            pairing.getButton(AlertDialog.BUTTON_POSITIVE).setTypeface(Typeface.DEFAULT, Typeface.BOLD);
            pairing.getButton(AlertDialog.BUTTON_NEGATIVE).setTextColor(colors().MUTED);
            pairing.getButton(AlertDialog.BUTTON_NEGATIVE).setAllCaps(false);
        });
        pairing.setOnDismissListener(d -> {
            pairing = null;
            pairingRoot = null;
            pairingTitle = null;
            paintedPairingPalette = null;
        });
        pairingRoot = content;
        pairing.show();
        return pairing;
    }

    private String groupCode(String code) {
        if (code == null || code.length() != 6) return code == null ? "------" : code;
        return code.substring(0, 3) + " " + code.substring(3);
    }

    private String spacedCode(String code) {
        if (code == null) return "";
        StringBuilder spaced = new StringBuilder(code.length() * 2);
        for (int i = 0; i < code.length(); i++) {
            if (i != 0) spaced.append(' ');
            spaced.append(code.charAt(i));
        }
        return spaced.toString();
    }

    private void message(String title, String detail) {
        LinearLayout content = column();
        content.setPadding(dp(22), dp(12), dp(22), dp(4));
        content.addView(text(detail == null || detail.isEmpty() ? title : detail, 14, false, colors().TEXT));
        AlertDialog alert = new AlertDialog.Builder(activity).setCustomTitle(dialogTitle(title)).setView(content)
            .setPositiveButton("知道了", null).create();
        alert.show();
        styleWindow(alert.getWindow());
        alert.getButton(AlertDialog.BUTTON_POSITIVE).setTextColor(colors().ACCENT);
    }

    void refresh() {
        if (lan == null) return;
        JSONObject state;
        try { state = lan.state(); }
        catch (RuntimeException error) { return; }
        if (dialog != null && dialog.isShowing()) render(state);
        if (pairing != null && pairing.isShowing() && paintedPairingPalette != colors()) {
            repaint(pairingRoot);
            if (pairingTitle != null) pairingTitle.setTextColor(colors().TEXT);
            Window window = pairing.getWindow();
            styleWindow(window);
            pairing.getButton(AlertDialog.BUTTON_POSITIVE).setTextColor(colors().ACCENT);
            pairing.getButton(AlertDialog.BUTTON_NEGATIVE).setTextColor(colors().MUTED);
            paintedPairingPalette = colors();
        }
    }

    private void render(JSONObject state) {
        if (status == null) return;
        LauncherUi.Palette p = colors();
        if (rootView != null) rootView.setBackgroundColor(p.BACKGROUND);
        if (rootView != null && paintedPalette != p) {
            if (dialog != null && dialog.isShowing()) {
                styleWindow(dialog.getWindow());
                styleDialogButtons(dialog);
            }
            repaint(rootView);
            cancelTransfer.setBackground(ripple(p.PANEL, p.BORDER, 11));
            cancelTransfer.setTextColor(p.TEXT);
            paintedPalette = p;
        }
        status.setTextColor(p.TEXT);
        statusDetail.setTextColor(p.MUTED);
        progressLabel.setTextColor(p.TEXT);
        if (statePill != null) {
            boolean active = state.optInt("enabled") != 0;
            setText(statePill, active ? "已开启" : "未开启");
            statePill.setTextColor(active ? jade() : p.MUTED);
            statePill.setBackground(shape(active ? p.BACKGROUND : p.PANEL,
                active ? jade() : p.BORDER, 1, 20));
        }
        if (enabled != null) {
            configuring = true;
            enabled.setChecked(state.optInt("enabled") != 0);
            share.setChecked(state.optInt("share") != 0);
            sync.setChecked(state.optInt("auto") != 0);
            configuring = false;
            enabled.setTextColor(p.TEXT);
            share.setTextColor(p.TEXT);
            sync.setTextColor(p.TEXT);
            enabled.setThumbTintList(new ColorStateList(new int[][] {{android.R.attr.state_checked}, {}},
            new int[] {jade(), p.MUTED}));
            share.setThumbTintList(enabled.getThumbTintList());
            sync.setThumbTintList(enabled.getThumbTintList());
            enabled.setTrackTintList(new ColorStateList(new int[][] {{android.R.attr.state_checked}, {}},
            new int[] {withAlpha(jade(), 0x66), p.BORDER}));
            share.setTrackTintList(enabled.getTrackTintList());
            sync.setTrackTintList(enabled.getTrackTintList());
        }
        boolean on = state.optInt("enabled") != 0;
        setText(status, "本机  ·  " + state.optString("name", BuildName()));
        String detail = state.optString("address", "");
        String message = state.optString("message", "");
        boolean busy = state.optInt("busy") != 0;
        String address = !on ? "启用局域网后可发现附近设备" : detail.isEmpty() ? "等待网络连接" : "IP  " + detail;
        setText(statusDetail, address + (!on || busy || message.isEmpty() ? "" : "\n" + message));
        transferCard.setVisibility(busy ? View.VISIBLE : View.GONE);
        progress.setVisibility(busy ? View.VISIBLE : View.GONE);
        progressLabel.setVisibility(busy ? View.VISIBLE : View.GONE);
        cancelTransfer.setVisibility(busy ? View.VISIBLE : View.GONE);
        if (busy) {
            long done = Math.max(0, state.optLong("done")), total = Math.max(0, state.optLong("total"));
            if (total > 0) done = Math.min(done, total);
            int percent = total > 0 ? (int) (100.0 * done / total) : 0;
            String phase = message.isEmpty() ? "正在处理传输" : message;
            String doneText = amount(done), totalText = amount(total);
            if (done < total && doneText.equals(totalText)) {
                doneText = done + " B";
                totalText = total + " B";
            }
            String label = total > 0 ? phase + "  ·  " + percent + "%  ·  " + doneText + " / " + totalText
                : phase + "  ·  请稍候";
            setText(progressLabel, label);
            boolean waiting = total == 0;
            if (progress.isIndeterminate() != waiting) progress.setIndeterminate(waiting);
            if (waiting) lastProgressValue = -1;
            else if (lastProgressValue != percent) {
                progress.setProgress(percent);
                lastProgressValue = percent;
            }
            progress.setProgressTintList(ColorStateList.valueOf(p.ACCENT));
            progress.setProgressBackgroundTintList(ColorStateList.valueOf(p.BORDER));
            progress.setIndeterminateTintList(ColorStateList.valueOf(p.ACCENT));
            progress.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_NONE);
            progressLabel.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_NONE);
        } else {
            lastProgressValue = -1;
        }
        if (discover != null) {
            discover.setEnabled(on && !busy);
            manual.setEnabled(on && !busy);
            discover.setTextColor(on ? p.ON_PRIMARY : p.MUTED);
            manual.setTextColor(p.TEXT);
            discover.setBackground(ripple(p.PRIMARY, p.PRIMARY, 11));
            manual.setBackground(ripple(p.PANEL, p.BORDER, 11));
        }
        if (actions != null) {
            boolean compact = activity.getResources().getConfiguration().screenWidthDp < 380;
            actions.setOrientation(compact ? LinearLayout.VERTICAL : LinearLayout.HORIZONTAL);
            LinearLayout.LayoutParams first = (LinearLayout.LayoutParams) discover.getLayoutParams();
            LinearLayout.LayoutParams second = (LinearLayout.LayoutParams) manual.getLayoutParams();
            if (compact) {
                first.width = MATCH_PARENT; first.weight = 0;
                second.width = MATCH_PARENT; second.weight = 0; second.setMarginStart(0); second.topMargin = dp(6);
            } else {
                first.width = 0; first.weight = 1;
                second.width = 0; second.weight = 1; second.setMarginStart(dp(8)); second.topMargin = 0;
            }
            discover.setLayoutParams(first);
            manual.setLayoutParams(second);
        }
        JSONArray list = state.optJSONArray("peers");
        String signature = list == null ? "" : list.toString();
        if (!signature.equals(lastPeers) || busy != lastBusy) {
            lastPeers = signature;
            lastBusy = busy;
            renderPeers(list, busy);
        }
    }

    private void setText(TextView target, String value) {
        if (target != null && !value.contentEquals(target.getText())) target.setText(value);
    }

    private void repaint(View view) {
        if (view == null) return;
        LauncherUi.Palette p = colors();
        Object tag = view.getTag();
        if (tag instanceof PaletteTag && view instanceof TextView) {
            int role = ((PaletteTag) tag).role;
            ((TextView) view).setTextColor(role == 2 ? p.MUTED : role == 3 ? p.ACCENT :
                role == 4 ? p.ON_PRIMARY : role == 5 ? p.WARNING : p.TEXT);
        } else if ("card".equals(tag) && view instanceof LinearLayout) {
            view.setBackground(shape(p.PANEL, p.BORDER, 1, 14));
        } else if ("code-card".equals(tag)) {
            view.setBackground(shape(p.PANEL, p.ACCENT, 2, 16));
        } else if (tag instanceof Boolean && view instanceof TextView) {
            stylePeerAction((TextView) view, (Boolean) tag);
        } else if ("pill-active".equals(tag)) {
            ((TextView) view).setTextColor(jade());
            view.setBackground(shape(p.BACKGROUND, jade(), 1, 20));
        } else if ("pill-idle".equals(tag)) {
            ((TextView) view).setTextColor(p.MUTED);
            view.setBackground(shape(p.PANEL, p.BORDER, 1, 20));
        }
        if (view instanceof Switch) {
            Switch toggle = (Switch) view;
            styleSwitchText(toggle);
            toggle.setThumbTintList(new ColorStateList(new int[][] {{android.R.attr.state_checked}, {}},
                new int[] {jade(), p.MUTED}));
            toggle.setTrackTintList(new ColorStateList(new int[][] {{android.R.attr.state_checked}, {}},
                new int[] {withAlpha(jade(), 0x66), p.BORDER}));
        }
        if (view instanceof ViewGroup) {
            ViewGroup group = (ViewGroup) view;
            for (int i = 0; i < group.getChildCount(); i++) repaint(group.getChildAt(i));
        }
    }

    private String amount(long value) {
        if (value < 1024) return value + " B";
        if (value < 1024 * 1024) return String.format(java.util.Locale.ROOT, "%.1f KB", value / 1024.0);
        if (value < 1024L * 1024 * 1024) return String.format(java.util.Locale.ROOT, "%.1f MB", value / (1024.0 * 1024));
        return String.format(java.util.Locale.ROOT, "%.2f GB", value / (1024.0 * 1024 * 1024));
    }

    private static int withAlpha(int color, int alpha) { return (color & 0x00ffffff) | (alpha << 24); }

    private void renderPeers(JSONArray list, boolean busy) {
        if (peers == null) return;
        peers.removeAllViews();
        if (list == null || list.length() == 0) {
            LinearLayout empty = card();
            empty.setGravity(Gravity.CENTER);
            TextView hint = text("附近暂时没有设备", 14, true, colors().TEXT);
            empty.addView(hint);
            TextView detail = text("确保两台设备连接同一局域网，再搜索或输入对方 IP。", 12, false, colors().MUTED);
            detail.setPadding(0, dp(6), 0, 0);
            empty.addView(detail);
            peers.addView(empty, rowParams(MATCH_PARENT, WRAP_CONTENT, 0, 0, 0, 8));
            return;
        }
        for (int i = 0; i < list.length(); i++) {
            JSONObject peer = list.optJSONObject(i);
            if (peer == null) continue;
            String id = peer.optString("id"), name = peer.optString("name", "未知设备"), address = peer.optString("address", "");
            boolean paired = peer.optInt("paired") != 0;
            LinearLayout item = card();
            LinearLayout top = new LinearLayout(activity);
            top.setGravity(Gravity.CENTER_VERTICAL);
            LinearLayout identity = column();
            TextView deviceName = text(name, 15, true, colors().TEXT);
            identity.addView(deviceName);
            TextView ip = text(address.isEmpty() ? "正在获取地址" : address, 12, false, colors().MUTED);
            ip.setPadding(0, dp(5), 0, 0);
            identity.addView(ip);
            top.addView(identity, new LinearLayout.LayoutParams(0, WRAP_CONTENT, 1));
            top.addView(pill(paired ? "已配对" : "新设备", paired));
            item.addView(top);

            LinearLayout quick = new LinearLayout(activity);
            quick.setGravity(Gravity.CENTER_VERTICAL);
            quick.setPadding(0, dp(10), 0, 0);
            if (paired) {
                quick.addView(cardAction("获取游戏数据", () -> lan.command(5, id), busy),
                    new LinearLayout.LayoutParams(0, WRAP_CONTENT, 1));
                quick.addView(cardAction("同步存档", () -> lan.command(6, id), busy),
                    marginWeight(dp(6)));
                quick.addView(cardAction("解除配对", () -> forget(id, name), busy),
                    marginWeight(dp(6)));
            } else {
                quick.addView(cardAction("配对设备", () -> lan.command(1, id), busy, true),
                    new LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT));
            }
            item.addView(quick);
            peers.addView(item, rowParams(MATCH_PARENT, WRAP_CONTENT, 0, 0, 0, 8));
        }
    }

    private LinearLayout.LayoutParams marginWeight(int margin) {
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(0, WRAP_CONTENT, 1);
        params.setMarginStart(margin);
        return params;
    }

    private TextView cardAction(String label, Runnable callback, boolean busy) {
        return cardAction(label, callback, busy, false);
    }

    private TextView cardAction(String label, Runnable callback, boolean busy, boolean primary) {
        TextView view = text(label, 12, true, primary ? colors().ON_PRIMARY : colors().TEXT);
        view.setGravity(Gravity.CENTER);
        view.setMinHeight(dp(40));
        view.setPadding(dp(6), dp(8), dp(6), dp(8));
        view.setFocusable(true);
        view.setEnabled(!busy);
        stylePeerAction(view, primary);
        view.setTag(primary);
        view.setOnClickListener(v -> run(callback));
        return view;
    }

    private void stylePeerAction(TextView view, boolean primary) {
        view.setTextColor(primary ? colors().ON_PRIMARY : colors().TEXT);
        view.setBackground(ripple(primary ? colors().PRIMARY : colors().BACKGROUND,
            primary ? colors().PRIMARY : colors().BORDER, 9));
        view.setAlpha(view.isEnabled() ? 1f : .55f);
    }

    private void forget(String id, String name) {
        TextView prompt = text("解除后，需要重新核对六码才能恢复信任。", 14, false, colors().TEXT);
        prompt.setPadding(dp(22), dp(14), dp(22), dp(8));
        AlertDialog confirm = new AlertDialog.Builder(activity)
            .setCustomTitle(dialogTitle("解除配对 · " + name)).setView(prompt)
            .setNegativeButton("保留配对", null)
            .setPositiveButton("解除配对", (d, w) -> run(() -> lan.command(4, id))).create();
        confirm.show();
        styleWindow(confirm.getWindow());
        confirm.getButton(AlertDialog.BUTTON_POSITIVE).setTextColor(colors().WARNING);
        confirm.getButton(AlertDialog.BUTTON_NEGATIVE).setTextColor(colors().MUTED);
    }

    void dismissPairing() {
        if (pairing != null) pairing.dismiss();
    }

    void onConfigurationChanged() {
        if (scrollContent != null) scrollContent.setMaxHeight(availableScrollHeight());
        if (rootView != null) rootView.requestLayout();
        if (dialog != null && dialog.isShowing()) {
            Window window = dialog.getWindow();
            if (window != null) {
                window.setLayout(dialogWidth(640, 28), WRAP_CONTENT);
                window.getDecorView().requestLayout();
            }
        }
        if (pairing != null && pairing.isShowing()) {
            Window window = pairing.getWindow();
            if (window != null) {
                window.setLayout(dialogWidth(440, 36), WRAP_CONTENT);
                window.getDecorView().requestLayout();
            }
        }
        paintedPalette = null;
        paintedPairingPalette = null;
        refresh();
    }

    void dismiss() {
        dismissPairing();
        if (dialog != null) dialog.dismiss();
    }
}
