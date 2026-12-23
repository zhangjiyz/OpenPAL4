package org.pal4.port;

import android.widget.FrameLayout;
import java.nio.ByteBuffer;
import android.app.Presentation;
import android.hardware.display.DisplayManager;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.Display;
import android.view.View;
import android.view.Window;
import android.view.WindowManager;
import java.io.File;

// A touchable, non-focusable window keeps SDL and the controller on the game screen.
final class SecondaryScreen implements DisplayManager.DisplayListener {
    private static native int nativeEnable(boolean enabled, int movementMode);
    static native void nativeAction(int action);
    private native boolean nativePoll(int previousMap, int menuUnits);

    private final VulkanActivity game;
    private final PlatformDisplay display;
    private final DisplayManager displays;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private Presentation window;
    private MapPanel panel;
    private BattlePanel battle;
    private boolean running;
    // Keep the selected speed for the lifetime of this activity, across resume and hotplug.
    private int movementMode = 2;
    private final Runnable poll = new Runnable() {
        @Override public void run() {
            if (panel == null) return;
            // Largest integer 4:3 canvas inside the actual Presentation, in pixels.
            try {
                if (nativePoll(panel.mapVersion, Math.min(panel.getWidth()/4, panel.getHeight()/3))) {
                    ui.postDelayed(this, 32);
                    return;
                }
            } catch (RuntimeException error) {
                Log.w("PAL4", "Secondary UI failed", error);
            }
            // Native rendering has stopped. Restore the main window and all overlays.
            close();
        }
    };

    SecondaryScreen(VulkanActivity game, PlatformDisplay display) {
        this.display = display;
        this.game = game;
        displays = game.getSystemService(DisplayManager.class);
    }

    void start() {
        if (running || displays == null) return;
        running = true;
        displays.registerDisplayListener(this, ui);
        refresh();
    }

    void stop() {
        if (!running) return;
        running = false;
        displays.unregisterDisplayListener(this);
        close();
    }

    private void close() {
        ui.removeCallbacks(poll);
        if (window == null) return;
        movementMode = nativeEnable(false, movementMode);
        display.setHost(game, null);
        Presentation old = window;
        window = null;
        panel = null;
        battle = null;
        old.setOnDismissListener(null);
        old.dismiss();
    }

    private void refresh() {
        if (!running || game.isFinishing() || game.isDestroyed()) return;
        Display primary = game.getWindow().getDecorView().getDisplay();
        if (primary == null) primary = game.getWindowManager().getDefaultDisplay();
        Display target = null;
        for (Display d : displays.getDisplays(DisplayManager.DISPLAY_CATEGORY_PRESENTATION)) {
            if (!d.isValid() || d.getDisplayId() == primary.getDisplayId() ||
                d.getState() != Display.STATE_ON || (d.getFlags() & Display.FLAG_PRIVATE) != 0) continue;
            if (window != null && window.getDisplay().getDisplayId() == d.getDisplayId()) return;
            if (target == null) target = d;
        }
        close();
        if (target == null) return;
        try {
            Presentation next = new Presentation(game, target, android.R.style.Theme_Material_NoActionBar_Fullscreen);
            Window w = next.getWindow();
            w.addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
            w.getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY |
                View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_FULLSCREEN);
            File root = GameDataDirectory.saveRoot(game, game.getIntent().getStringExtra("storage"));
            MapPanel view = new MapPanel(next.getContext(), root,
                visible -> display.setMenu(game, visible));
            FrameLayout host = new FrameLayout(next.getContext());
            host.addView(view, new FrameLayout.LayoutParams(-1,-1));
            BattlePanel battleView = new BattlePanel(next.getContext(), root);
            host.addView(battleView, new FrameLayout.LayoutParams(-1,-1));
            next.setContentView(host);
            next.setOnDismissListener(dialog -> { if (window == next) close(); });
            next.show();
            window = next;
            panel = view;
            battle = battleView;
            display.setHost(game, host);
            nativeEnable(true, movementMode);
            ui.post(poll);
            Log.i("PAL4", "Secondary UI on display " + target.getDisplayId());
        } catch (WindowManager.InvalidDisplayException | WindowManager.BadTokenException |
                 SecurityException | IllegalStateException error) {
            Log.w("PAL4", "Secondary screen unavailable", error);
            close();
        }
    }

    // Called synchronously by nativePoll on the main looper. Pixels are sent only on change.
    private void receive(String title, int leader, int x, int y, float rotation,
                         int version, int width, int height, int[] pixels, int[] symbols, int actions, int speed) {
        closeBattle();
        if (panel != null) panel.update(title, leader, x, y, rotation, version, width, height, pixels, symbols, actions, speed);
    }

    private void receiveBattle(int[] data, String[] labels, ByteBuffer window) {
        if (battle == null) return;
        if (battle.getVisibility() != View.VISIBLE) panel.setBattleVisible(true);
        battle.update(new BattlePanel.Frame(data, labels), window);
    }

    private void closeBattle() {
        if (battle == null || battle.getVisibility() != View.VISIBLE) return;
        battle.clear();
        panel.setBattleVisible(false);
    }

    private void receiveUi(int width, int height, ByteBuffer rgba) {
        closeBattle();
        if (panel != null) panel.showUi(width, height, rgba);
    }

    @Override public void onDisplayAdded(int id) { refresh(); }
    @Override public void onDisplayRemoved(int id) { refresh(); }
    @Override public void onDisplayChanged(int id) { refresh(); }
}
