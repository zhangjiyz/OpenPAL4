package org.pal4.port;

import android.app.Presentation;
import android.content.Context;
import android.hardware.display.DisplayManager;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.Display;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowManager;
import android.widget.FrameLayout;
import org.libsdl.app.SDLSurface;

import java.io.File;
import java.nio.ByteBuffer;

// The Activity owns input focus in both layouts. Only the surface changes windows.
final class SecondaryScreen implements DisplayManager.DisplayListener {
    private static native int nativeEnable(boolean enabled, int movementMode);
    static native void nativeAction(int action);
    private native boolean nativePoll(int previousMap, int width, int height);

    private final VulkanActivity game;
    private final PlatformDisplay display;
    private final DisplayManager displays;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private Presentation window;
    private MapPanel panel;
    private BattlePanel battle;
    private boolean running;
    private boolean swap;
    private Runnable restoreSurface;
    // Keep the selected speed for the lifetime of this activity, across resume and hotplug.
    private int movementMode = 2;
    private final Runnable poll = new Runnable() {
        @Override public void run() {
            if (panel == null) return;
            try {
                if (nativePoll(panel.mapVersion, panel.getWidth(), panel.getHeight())) {
                    // Pick up the first menu frame before the next draw, then
                    // return to the normal map/menu polling cadence.
                    if (panel.openingMenu()) panel.postOnAnimation(this);
                    else ui.postDelayed(this, 32);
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

    void start(boolean swapped) {
        if (displays == null || (running && swap == swapped)) return;
        if (running) stop();
        swap = swapped;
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
        if (panel != null) panel.removeCallbacks(poll);
        if (window == null) return;
        movementMode = nativeEnable(false, movementMode);
        display.setHost(game, null);
        Presentation old = window;
        window = null;
        panel = null;
        battle = null;
        old.setOnDismissListener(null);
        if (restoreSurface != null) {
            restoreSurface.run();
            restoreSurface = null;
        }
        old.dismiss();
    }

    private void moveGame(FrameLayout external, FrameLayout controls) {
        SDLSurface surface = game.gameSurface();
        ViewGroup local = (ViewGroup) surface.getParent();
        int index = local.indexOfChild(surface);
        ViewGroup.LayoutParams params = surface.getLayoutParams();
        // The Presentation cannot take focus. Keep SDL's key and joystick
        // handlers on the handheld while each screen handles its own touches.
        controls.setFocusableInTouchMode(true);
        controls.setOnKeyListener(surface);
        controls.setOnGenericMotionListener((v, event) -> surface.dispatchGenericMotionEvent(event));
        local.removeView(surface);
        restoreSurface = () -> {
            external.removeView(surface);
            local.removeView(controls);
            local.addView(surface, index, params);
            surface.requestFocus();
        };
        local.addView(controls, index, params);
        external.addView(surface, new FrameLayout.LayoutParams(-1, -1));
        controls.requestFocus();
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
            File root = GameDataDirectory.root(game, game.getIntent().getStringExtra("storage"));
            Context context = swap ? game : next.getContext();
            MapPanel view = new MapPanel(context, root,
                visible -> display.setMenu(game, visible));
            FrameLayout host = new FrameLayout(context);
            host.addView(view, new FrameLayout.LayoutParams(-1,-1));
            BattlePanel battleView = new BattlePanel(context, root);
            host.addView(battleView, new FrameLayout.LayoutParams(-1,-1));
            FrameLayout external = swap ? new FrameLayout(next.getContext()) : host;
            next.setContentView(external);
            next.setOnDismissListener(dialog -> { if (window == next) close(); });
            next.show();
            window = next;
            if (swap) moveGame(external, host);
            panel = view;
            battle = battleView;
            display.setHost(game, host);
            nativeEnable(true, movementMode);
            ui.post(poll);
            Log.i("PAL4", "Game display " + (swap ? target : primary).getDisplayId() +
                ", controls display " + (swap ? primary : target).getDisplayId());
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
