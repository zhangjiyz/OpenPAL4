package org.pal4.port;

import android.view.View;
import android.widget.FrameLayout;
import android.widget.LinearLayout;

// The standard Android port keeps all controls in the game window.
final class PlatformDisplay {
    static String feedbackVersion() { return BuildConfig.VERSION_NAME; }
    static Runnable addSettings(LinearLayout content) { return () -> {}; }
    void resume(VulkanActivity game) {}
    void pause() {}
    boolean menuVisible() { return false; }
    int buttonColor() { return 0xD01C2028; }
    int ringColor() { return 0x55FFFFFF; }
    void moveOverlays(VulkanActivity game, View... overlays) {}
    void addOverlay(VulkanActivity game, View view, FrameLayout.LayoutParams params) {
        game.addContentView(view, params);
    }
}
