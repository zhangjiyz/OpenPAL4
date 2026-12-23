package org.pal4.port;

import android.view.View;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.view.ViewGroup;
import android.widget.CheckBox;
import android.content.SharedPreferences;

final class PlatformDisplay {
    private static final String ENABLED = "secondary_screen";
    private SecondaryScreen screen;
    private FrameLayout host;
    private boolean menu;

    static String feedbackVersion() {
        // Keep the existing Android feedback schema and its 40-character version limit.
        String version = "ds-" + BuildConfig.VERSION_NAME;
        return version.length() <= 40 ? version : "ds-c" + BuildConfig.VERSION_CODE;
    }

    static Runnable addSettings(LinearLayout content) {
        SharedPreferences prefs = AndroidLauncherActivity.displaySettings(content.getContext());
        CheckBox option = new CheckBox(content.getContext());
        option.setText("双屏模式（副屏显示地图和队伍）");
        option.setChecked(prefs.getBoolean(ENABLED, false));
        option.setMinHeight(Math.round(48 * content.getResources().getDisplayMetrics().density));
        content.addView(option, -1, -2);
        return () -> prefs.edit().putBoolean(ENABLED, option.isChecked()).apply();
    }

    void resume(VulkanActivity game) {
        if (!AndroidLauncherActivity.displaySettings(game).getBoolean(ENABLED, false)) {
            pause();
            return;
        }
        if (screen == null) screen = new SecondaryScreen(game, this);
        screen.start();
    }

    void pause() {
        if (screen != null) screen.stop();
    }

    boolean menuVisible() { return menu; }
    int buttonColor() { return host != null ? 0xeb143b38 : 0xD01C2028; }
    int ringColor() { return host != null ? 0xffe6c382 : 0x55FFFFFF; }

    void setMenu(VulkanActivity game, boolean visible) {
        if (menu == visible) return;
        menu = visible;
        game.refreshOverlays(false);
    }

    void setHost(VulkanActivity game, FrameLayout next) {
        if (host == next) return;
        host = next;
        menu = false;
        game.refreshOverlays(true);
    }

    void addOverlay(VulkanActivity game, View view, FrameLayout.LayoutParams params) {
        if (host != null) host.addView(view, params);
        else game.addContentView(view, params);
    }

    void moveOverlays(VulkanActivity game, View... overlays) {
        for (View view : overlays) {
            if (view == null) continue;
            FrameLayout.LayoutParams params = (FrameLayout.LayoutParams) view.getLayoutParams();
            if (view.getParent() instanceof ViewGroup)
                ((ViewGroup) view.getParent()).removeView(view);
            addOverlay(game, view, params);
            view.requestApplyInsets();
        }
    }
}
