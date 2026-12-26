package org.pal4.port;

import android.app.AlertDialog;
import android.content.Context;
import android.graphics.Typeface;
import android.os.Build;
import android.view.Gravity;
import android.view.View;
import android.view.Window;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import static android.view.ViewGroup.LayoutParams.MATCH_PARENT;
import static android.view.ViewGroup.LayoutParams.WRAP_CONTENT;

/** Landscape dialogs keep the heading and actions accessible while the contents scroll. */
abstract class LauncherSheet {
    final AndroidLauncherView host;
    final Context context;
    final AlertDialog dialog;
    final TextView heading, detail;
    final LinearLayout body, actions;
    private final LinearLayout frame;
    final ScrollView scroll;
    final Button back, primary;

    LauncherSheet(AndroidLauncherView host) {
        this.host = host;
        context = host.getContext();
        frame = column();
        frame.setPadding(dp(22), dp(15), dp(22), dp(14));
        LinearLayout header = row();
        heading = title("", 20);
        if (Build.VERSION.SDK_INT >= 28) heading.setAccessibilityHeading(true);
        detail = accent("", 14);
        weight(header, heading, 0);
        header.addView(detail);
        add(frame, header, 0);
        body = column();
        body.setPadding(0, dp(8), 0, dp(6));
        scroll = new ScrollView(context);
        scroll.setClipToPadding(false);
        scroll.addView(body, new ScrollView.LayoutParams(MATCH_PARENT, WRAP_CONTENT));
        frame.addView(scroll, new LinearLayout.LayoutParams(MATCH_PARENT, 0, 1));
        actions = row();
        actions.setGravity(Gravity.CENTER_VERTICAL | Gravity.END);
        back = action("取消", false);
        primary = action("下一步", true);
        actions.addView(back);
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(WRAP_CONTENT, WRAP_CONTENT);
        params.setMarginStart(dp(10));
        actions.addView(primary, params);
        add(frame, actions, 4);
        dialog = new AlertDialog.Builder(context, android.R.style.Theme_Material_Dialog_Alert).create();
        back.setOnClickListener(v -> dialog.dismiss());
    }

    void open() {
        host.showDialog(dialog, null);
        Window window = dialog.getWindow();
        if (window == null) return;
        // AlertDialog's standard custom panel wraps short pages, moving Next
        // under the user's finger when the selected method changes.
        window.setContentView(frame, new android.view.ViewGroup.LayoutParams(MATCH_PARENT, MATCH_PARENT));
        AndroidLauncherView.hideSystemBars(window);
        int width = host.getWidth() - host.getPaddingLeft() - host.getPaddingRight();
        window.setLayout(Math.min(dp(752), width - dp(8)), Math.min(dp(360), host.getHeight() - dp(8)));
    }

    int dp(int n) { return host.dp(n); }

    LinearLayout row() {
        LinearLayout result = new LinearLayout(context);
        result.setGravity(Gravity.CENTER_VERTICAL);
        return result;
    }

    LinearLayout column() {
        LinearLayout result = new LinearLayout(context);
        result.setOrientation(LinearLayout.VERTICAL);
        return result;
    }

    void add(LinearLayout parent, View child, int gap) {
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT);
        p.topMargin = dp(gap);
        parent.addView(child, p);
    }

    void weight(LinearLayout parent, View child, int gap) {
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(0, WRAP_CONTENT, 1);
        p.setMarginStart(dp(gap));
        parent.addView(child, p);
    }

    TextView title(String value, int size) {
        TextView label = host.label(value, size, p -> p.TEXT);
        label.setTypeface(Typeface.DEFAULT_BOLD);
        return label;
    }

    TextView muted(String value) { return host.label(value, 14, p -> p.MUTED); }
    TextView accent(String value, int size) { return host.label(value, size, p -> p.ACCENT); }

    Button action(String text, boolean main) {
        Button button = host.button(text, "", main, () -> {});
        button.setGravity(Gravity.CENTER);
        button.setTextSize(15);
        button.setMinHeight(dp(46));
        return button;
    }
}
