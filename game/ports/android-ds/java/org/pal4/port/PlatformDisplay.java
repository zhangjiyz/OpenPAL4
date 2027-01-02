package org.pal4.port;

import android.view.View;
import android.widget.FrameLayout;
import android.view.ViewGroup;
import android.widget.CompoundButton;
import android.content.SharedPreferences;

final class PlatformDisplay {
    private static final String ENABLED = "secondary_screen";
    private static final String SWAPPED = "secondary_screen_swapped";
    private SecondaryScreen screen;
    private FrameLayout host;
    private boolean menu;

    static String feedbackVersion() {
        // Keep the existing Android feedback schema and its 40-character version limit.
        String version = "ds-" + BuildConfig.VERSION_NAME;
        return version.length() <= 40 ? version : "ds-c" + BuildConfig.VERSION_CODE;
    }

    static Runnable addSettings(LauncherSettingsDialog dialog) {
        SharedPreferences prefs = AndroidGameSettings.displaySettings(dialog.getContext());
        CompoundButton option = dialog.toggle(LauncherSettings.MSAA.section, "双屏模式",
            "连接副屏后，分屏显示游戏画面和操作界面。", prefs.getBoolean(ENABLED, false));
        CompoundButton swap = dialog.toggle(LauncherSettings.MSAA.section, "交换双屏显示",
            "双屏模式下，在副屏显示游戏画面，本机显示地图、菜单和战斗操作。",
            prefs.getBoolean(SWAPPED, false));
        return () -> prefs.edit().putBoolean(ENABLED, option.isChecked())
            .putBoolean(SWAPPED, swap.isChecked()).apply();
    }

    void resume(VulkanActivity game) {
        SharedPreferences prefs = AndroidGameSettings.displaySettings(game);
        if (!prefs.getBoolean(ENABLED, false)) {
            pause();
            return;
        }
        if (screen == null) screen = new SecondaryScreen(game, this);
        screen.start(prefs.getBoolean(SWAPPED, false));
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
