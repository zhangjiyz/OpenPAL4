package org.pal4.port;

import android.app.AlertDialog;
import android.os.Bundle;
import android.os.SystemClock;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.content.res.ColorStateList;
import android.content.SharedPreferences;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.ViewConfiguration;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.content.pm.ApplicationInfo;
import android.os.Build;
import android.system.ErrnoException;
import android.system.Os;
import android.util.Log;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import org.libsdl.app.SDLActivity;
import org.libsdl.app.Pal4JoystickHandler;
import org.libsdl.app.SDLSurface;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;

public final class VulkanActivity extends SDLActivity {
    // JNI (I)V. Cache the supported sample bits, never the temporary launch choice.
    public void reportSceneSampleMaskFromNative(int mask) {
        AndroidGameSettings.reportSceneSampleMask(this, mask);
    }

    private static native void nativeFeedbackTextResult(long token, byte[] text);
    public void editFeedbackTextFromNative(long token, int field, byte[] initial) {
        FeedbackTextDialog.show(this, field, new String(initial, StandardCharsets.UTF_8),
                text -> nativeFeedbackTextResult(token, text == null ? null : text.getBytes(StandardCharsets.UTF_8)));
    }

    public String feedbackDeviceIdFromNative() { return GameFeedbackUpload.deviceId(this); }
    public String uploadGameFeedbackFromNative(byte[] body) { return GameFeedbackUpload.upload(body); }
    private static final int HOLD_BUTTON_SIZE_DP = 64;
    private static final String[] SHADERS = {
        "atomic_basic.vert.spv", "atomic_basic.frag.spv", "combat_oldtv.frag.spv",
        "scene_invert.frag.spv", "scene_blur.frag.spv"
    };
    private String[] nativeArguments = {};
    private String startupError;
    private final PlatformDisplay platformDisplay = new PlatformDisplay();
    private MovieHoldButton movieHoldButton;
    private StoryHoldButton storyHoldButton;
    private DebugMenu debugMenu;
    private AlertDialog returnToTitleDialog;
    private static native void nativeRequestReturnToTitle();
    private boolean allowMenu, feedbackVisible, librariesLoaded;
    private static final String STORY_AUTO_ADVANCE = "story_auto_advance";
    private static final String STORY_AUTO_SPEED = "story_auto_speed";
    private static native void nativeSetMobileUi(boolean enabled);
    private static native void nativeSetForceVirtualPad(boolean enabled);
    private static native void nativeEnableCustomPad(boolean enabled);
    private static native void nativeVirtualAction(int generation, String action, boolean down);
    private VirtualPadLayout padLayout;
    private VirtualPadOverlay customPad;

    public void presentVirtualPad(int page, int generation, boolean jump, int hint) {
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed() || padLayout == null || !padLayout.enabled()) return;
            if (customPad == null) customPad = new VirtualPadOverlay(this, padLayout, (token, action, down) -> {
                if ("f8".equals(action)) {
                    if (down) VirtualPadScreenshot.capture(this, getNativeSurface());
                } else nativeVirtualAction(token, action, down);
            });
            customPad.show(page, generation, jump, hint);
            syncMovieSkipVisibility();
        });
    }
    private static native void nativeRequestBackgroundSave();
    private static native void nativeSetRenderSettings(int fpsLimit, int anisotropy, int distance, int scale);

    public boolean saveForceVirtualPad(boolean enabled) {
        return AndroidGameSettings.displaySettings(this).edit()
            .putBoolean(AndroidGameSettings.FORCE_VIRTUAL_PAD, enabled).commit();
    }

    // Called on the SDL thread when applying the shared in-game display page.
    // Keep the active Surface and samplers unchanged until the next launch.
    public boolean saveRenderSettings(int fps, int anisotropy, int distance, int scale) {
        return AndroidGameSettings.displaySettings(this).edit()
            .putInt(AndroidGameSettings.FPS_LIMIT, RenderSettings.fpsLimit(fps))
            .putInt(AndroidGameSettings.ANISOTROPY, RenderSettings.anisotropy(anisotropy))
            .putInt(AndroidGameSettings.RENDER_DISTANCE, RenderSettings.renderDistance(distance))
            .putInt(AndroidGameSettings.RENDER_SCALE_PERCENT, RenderSettings.renderScalePercent(scale))
            .commit();
    }
    private int frameRateLimit;
    private static native void nativeSurfaceSize(int width, int height);

    SDLSurface gameSurface() { return mSurface; }

    @Override
    protected SDLSurface createSDLSurface(android.content.Context context) {
        nativeSurfaceSize(0, 0);
        return new SDLSurface(context) {
            @Override
            public void surfaceCreated(android.view.SurfaceHolder holder) {
                // SDL caches the Activity display at construction. The surface can
                // reattach to a window with different metrics and refresh rate.
                if (getDisplay() != null) mDisplay = getDisplay();
                super.surfaceCreated(holder);
                // A display hint, not the actual limit. Reapply on surface recreation.
                if (Build.VERSION.SDK_INT >= 30 && frameRateLimit > 0) {
                    try {
                        holder.getSurface().setFrameRate(frameRateLimit, android.view.Surface.FRAME_RATE_COMPATIBILITY_DEFAULT);
                    } catch (IllegalArgumentException | IllegalStateException error) {
                        Log.w("PAL4", "Display rejected refresh-rate hint", error);
                    }
                }
            }

            @Override
            protected void onSizeChanged(int w, int h, int oldW, int oldH) {
                super.onSizeChanged(w, h, oldW, oldH);
                nativeSurfaceSize(w, h);
            }

            @Override
            public boolean onTouch(View view, MotionEvent event) {
                // SDL normalizes MotionEvent using the last buffer size. During
                // immersive/inset changes that buffer can lag behind the view.
                if (getWidth() <= 0 || getHeight() <= 0) return true;
                mWidth = getWidth();
                mHeight = getHeight();
                return super.onTouch(view, event);
            }
        };
    }
    static native void nativeCombatTilt(long session, int direction);
    private CombatTiltSensor combatTilt;
    private long combatTiltSession;

    // The game thread sends transitions only. Sensor callbacks and registration
    // share the UI thread, including pause/focus-loss cancellation.
    public void updateCombatTiltFromNative(long session) {
        runOnUiThread(() -> {
            combatTiltSession = session;
            syncCombatTilt();
        });
    }

    private void syncCombatTilt() {
        if (combatTilt != null) combatTilt.select(movieActivityResumed && hasWindowFocus()
            && !isFinishing() && !isDestroyed() ? combatTiltSession : 0);
    }

    private static native void nativeSetStoryAutoAdvance(boolean enabled);
    private static native void nativeSetStoryAutoSpeed(boolean enabled);
    private static final String DEBUG_EXPANDED = "debug.expanded";
    private static final String DEBUG_LOCKED = "debug.locked";
    private static final String DEBUG_NO_CHASE = "debug.no_chase", DEBUG_LETHAL = "debug.lethal";
    private boolean noChase, oneHit;
    private boolean debugExpanded, healthLocked, restoreLock, hideDebugArrow;
    private static native void nativeDebugAction(int action);
    private long displayedStorySpeedToken;
    private static native void nativeSetStorySpeedHeld(long token, boolean held);
    private long displayedMovieId;
    private boolean movieActivityResumed;
    private FrameRateOverlay fpsView;
    // RmlUi provides viewport fractions, not Android density-independent pixels.
    private float hudWidth, hudHeight;

    public void reserveHudCornerFromNative(float width, float height) {
        runOnUiThread(() -> {
            hudWidth = width;
            hudHeight = height;
            positionFps();
        });
    }

    private void positionFps() {
        if (fpsView != null && fpsView.getParent() instanceof View) {
            View parent = (View) fpsView.getParent();
            float right = hudWidth * parent.getWidth() + dp(6);
            fpsView.setTranslationX(hudWidth > 0 ? Math.max(0, right - fpsView.getLeft()) : 0);
        }
        if (debugMenu != null) debugMenu.position();
    }

    private boolean showFps, showGraph;
    private boolean fpsSampling;
    private static native int nativePresentedFrameCount();
    private final Runnable sampleFps = new Runnable() {
        @Override public void run() {
            if (!fpsSampling || fpsView == null) return;
            fpsView.sample(nativePresentedFrameCount(), SystemClock.elapsedRealtime());
            fpsView.postDelayed(this, FrameRateHistory.SAMPLE_MS);
        }
    };
    private static native void nativeRequestMovieSkip(long movieId);
    private static final int LEGACY_IMMERSIVE_FLAGS =
        View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN |
        View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_FULLSCREEN |
        View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY;
    private final Runnable reapplyImmersive = this::applyImmersive;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        AndroidCrashReporter.markGameStart(this);
        try {
            final File gameData = GameDataDirectory.open(this, getIntent().getStringExtra("storage"));
            stageShaders();
            final ArrayList<String> args = new ArrayList<>();
            final String parity = (getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0
                ? getIntent().getStringExtra("parity_case") : null;
            if ("cave_memory".equals(parity)) {
                final File fixture = new File(getFilesDir(), "vk-cave-memory");
                Collections.addAll(args, "--data", gameData.getAbsolutePath(), "--save-root", fixture.getAbsolutePath(),
                    "--logs", new File(fixture, "logs").getAbsolutePath(), "--hidden", "--width", "800", "--height", "600",
                    "--load-slot", "0", "--test-loaded-story", "10600", "--test-position", "440.653", "-50.54", "-780.273",
                    "--test-position-scene", "M01/1", "--route", new File(fixture, "inputs.txt").getAbsolutePath(),
                    "--route-waypoints", new File(fixture, "waypoints.txt").getAbsolutePath(), "--test-route-camera-relative",
                    "--test-stop-story", "10602", "--test-target-scene", "M01/1",
                    "--audio-backend", "null", "--no-shadows", "--test-seconds", "120");
            } else if ("title".equals(parity) || "load".equals(parity)) {
                final File parityRoot = new File(getFilesDir(), "vk-parity");
                final File parityData = new File(gameData.getParentFile(), "vk-parity/gamedata");
                final File saveRoot = new File(parityRoot, "saves");
                final File logs = new File(new File(parityRoot, parity), "logs");
                final File ui = new File(getFilesDir(), "ui/rmlui");
                Collections.addAll(args, "--data", parityData.getAbsolutePath(), "--save-root", saveRoot.getAbsolutePath(),
                    "--logs", logs.getAbsolutePath(), "--rmlui-data", ui.getAbsolutePath(),
                    "--hidden", "--width", "800", "--height", "600", "--no-shadows",
                    "--audio-backend", "null", "--test-seconds", "load".equals(parity) ? "28" : "8");
                if ("load".equals(parity)) Collections.addAll(args, "--test-title-load", "M01/1");
            } else {
                allowMenu = true;
                final boolean feedbackTest = "feedback".equals(parity);
                final File saveRoot = feedbackTest ? new File(gameData.getParentFile(), "vk-feedback") : gameData.getParentFile();
                Collections.addAll(args, "--data", gameData.getAbsolutePath(), "--save-root", saveRoot.getAbsolutePath(),
                    "--logs", new File(getFilesDir(), "vulkan-logs").getAbsolutePath());
                if (feedbackTest) Collections.addAll(args, "--test-live-teleport");
                else args.add("--background-save");
                if (getIntent().getBooleanExtra("continueBackground", false)) {
                    args.add("--continue-background");
                } else {
                    final int slot = getIntent().getIntExtra("loadSlot", -1);
                    if (slot >= 0 && slot <= 99) Collections.addAll(args, "--load-slot", Integer.toString(slot));
                }
                SceneSamples.appendArguments(args, AndroidGameSettings.sceneSamples(this),
                    getIntent().getIntExtra("sceneSamples", SceneSamples.UNKNOWN));
            }
            Collections.addAll(args, "--feedback-version", PlatformDisplay.feedbackVersion());
            nativeArguments = args.toArray(new String[0]);
        } catch (RuntimeException | IOException | ErrnoException error) {
            Log.e("PAL4", "Vulkan startup preparation failed", error);
            startupError = error.toString();
        }
        Pal4JoystickHandler.install();
        super.onCreate(savedInstanceState);
        if (savedInstanceState != null) {
            debugExpanded = savedInstanceState.getBoolean(DEBUG_EXPANDED);
            restoreLock = savedInstanceState.getBoolean(DEBUG_LOCKED);
            noChase = savedInstanceState.getBoolean(DEBUG_NO_CHASE);
            oneHit = savedInstanceState.getBoolean(DEBUG_LETHAL);
        }
        scheduleImmersive();
    }

    @Override
    protected void onSaveInstanceState(Bundle state) {
        state.putBoolean(DEBUG_EXPANDED, debugExpanded);
        state.putBoolean(DEBUG_LOCKED, healthLocked || restoreLock);
        state.putBoolean(DEBUG_NO_CHASE, noChase);
        state.putBoolean(DEBUG_LETHAL, oneHit);
        super.onSaveInstanceState(state);
    }

    @Override
    protected void onResume() {
        super.onResume();
        movieActivityResumed = true;
        syncCombatTilt();
        showFps = AndroidGameSettings.showFps(this);
        showGraph = AndroidGameSettings.displaySettings(this)
            .getBoolean(AndroidGameSettings.SHOW_FPS_GRAPH, false);
        if (allowMenu && librariesLoaded && !isFinishing()) {
            if (debugMenu == null) {
                debugMenu = new DebugMenu();
                addContentView(debugMenu, new FrameLayout.LayoutParams(-1, -1));
                debugMenu.requestApplyInsets();
            }
            hideDebugArrow = AndroidGameSettings.hideDebugArrow(this);
            if (hideDebugArrow) debugExpanded = false;
            debugMenu.setDebugEnabled(AndroidGameSettings.debugMenuEnabled(this));
            platformDisplay.resume(this);
        }
        syncMovieSkipVisibility();
        syncFpsVisibility();
        scheduleImmersive();
    }

    @Override
    protected void onPause() {
        // Signal the game thread before SDL can suspend it; never serialize on the UI thread.
        if (allowMenu && librariesLoaded && !isFinishing()) nativeRequestBackgroundSave();
        platformDisplay.pause();
        movieActivityResumed = false;
        syncCombatTilt();
        if (returnToTitleDialog != null) returnToTitleDialog.dismiss();
        syncMovieSkipVisibility();
        syncFpsVisibility();
        super.onPause();
    }

    void refreshOverlays(boolean move) {
        if (move) {
            if (storyHoldButton != null) storyHoldButton.cancelHold();
            if (movieHoldButton != null) movieHoldButton.cancelHold();
        }
        if (move || (platformDisplay.menuVisible() && debugExpanded)) {
            debugExpanded = false;
            debugMenu.refresh();
        }
        syncMovieSkipVisibility();
        if (move) {
            platformDisplay.moveOverlays(this, debugMenu, fpsView, movieHoldButton, storyHoldButton);
            debugMenu.bringToFront();
        }
    }

    private void syncFpsVisibility() {
        final boolean visible = (showFps || showGraph) && librariesLoaded && startupError == null &&
            movieActivityResumed && hasWindowFocus() && !isFinishing();
        if (fpsView != null) fpsView.configure(showFps, showGraph);
        if (visible == fpsSampling) return;
        fpsSampling = visible;
        if (!visible) {
            fpsView.removeCallbacks(sampleFps);
            fpsView.setVisibility(View.GONE);
            positionFps();
            return;
        }
        if (fpsView == null) {
            fpsView = new FrameRateOverlay(this);
            fpsView.addOnLayoutChangeListener((v,l,t,r,b,ol,ot,or,ob) -> positionFps());
            fpsView.configure(showFps, showGraph);
            final FrameLayout.LayoutParams lp =
                new FrameLayout.LayoutParams(-2, -2, Gravity.TOP | Gravity.LEFT);
            lp.setMargins(dp(12), dp(12), 0, 0);
            platformDisplay.addOverlay(this, fpsView, lp);
            if (debugMenu != null) debugMenu.bringToFront();
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                fpsView.setOnApplyWindowInsetsListener((view, insets) -> {
                    final android.view.DisplayCutout cutout = insets.getDisplayCutout();
                    final int left = dp(12) + (cutout == null ? 0 : cutout.getSafeInsetLeft());
                    final int top = dp(12) + (cutout == null ? 0 : cutout.getSafeInsetTop());
                    if (lp.leftMargin != left || lp.topMargin != top) {
                        lp.leftMargin = left;
                        lp.topMargin = top;
                        view.setLayoutParams(lp);
                    }
                    return insets;
                });
                fpsView.requestApplyInsets();
            }
        }
        fpsView.reset(nativePresentedFrameCount(), SystemClock.elapsedRealtime());
        fpsView.setVisibility(View.VISIBLE);
        positionFps();
        fpsView.postDelayed(sampleFps, FrameRateHistory.SAMPLE_MS);
    }

    // Called by the SDL thread only when a movie starts, changes or finishes.
    public void updateMovieSkipButtonFromNative(long movieId) {
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed()) return;
            if (movieId != displayedMovieId && movieHoldButton != null) movieHoldButton.resetForMovie();
            displayedMovieId = movieId;
            if (movieId != 0 && movieHoldButton == null) {
                movieHoldButton = new MovieHoldButton();
                final FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(dp(HOLD_BUTTON_SIZE_DP), dp(HOLD_BUTTON_SIZE_DP),
                    Gravity.TOP | Gravity.RIGHT);
                lp.topMargin = dp(14);
                lp.rightMargin = dp(16);
                platformDisplay.addOverlay(this, movieHoldButton, lp);
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                    movieHoldButton.setOnApplyWindowInsetsListener((view, insets) -> {
                        final android.view.DisplayCutout cutout = insets.getDisplayCutout();
                        lp.topMargin = dp(14) + (cutout == null ? 0 : cutout.getSafeInsetTop());
                        lp.rightMargin = dp(16) + (cutout == null ? 0 : cutout.getSafeInsetRight());
                        view.setLayoutParams(lp);
                        return insets;
                    });
                    movieHoldButton.requestApplyInsets();
                }
            }
            syncMovieSkipVisibility();
        });
    }

    private int dp(float value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    public void setFeedbackVisibleFromNative(boolean visible) {
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed()) return;
            feedbackVisible = visible;
            syncMovieSkipVisibility();
        });
    }

    private void syncMovieSkipVisibility() {
        if (customPad != null) customPad.setActive(movieActivityResumed && hasWindowFocus() &&
            !isFinishing() && !feedbackVisible && !platformDisplay.menuVisible() && displayedMovieId == 0);
        if (debugMenu != null) {
            boolean visible = movieActivityResumed && hasWindowFocus() && !isFinishing() &&
                !feedbackVisible && !platformDisplay.menuVisible() && displayedMovieId == 0;
            if (visible && restoreLock) {
                restoreLock = false;
                debugMenu.lockHealth(true);
            }
            debugMenu.setVisibility(visible && !hideDebugArrow ? View.VISIBLE : View.GONE);
        }
        syncStorySpeedVisibility();
        if (movieHoldButton == null) return;
        final boolean visible = displayedMovieId != 0 && movieActivityResumed && hasWindowFocus() && !feedbackVisible;
        if (!visible) movieHoldButton.cancelHold();
        movieHoldButton.setVisibility(visible ? View.VISIBLE : View.GONE);
    }

    // This full-screen container is not clickable. Only its arrow and panel own touches.
    private final class DebugMenu extends FrameLayout {
        private final SharedPreferences prefs = AndroidGameSettings.displaySettings(VulkanActivity.this);
        private static final String MENU_X = "menu_x", MENU_Y = "menu_y";
        private float xFraction = prefs.getFloat(MENU_X, 0f), yFraction = prefs.getFloat(MENU_Y, .35f);
        private final Arrow arrow = new Arrow();
        private final LinearLayout panel = new LinearLayout(getContext());
        private final LinearLayout stats, extra, combat;
        private final CheckBox number, curve, chase, lethal;
        private final Button lock;

        DebugMenu() {
            super(VulkanActivity.this);
            if (Build.VERSION.SDK_INT >= 28) {
                setOnApplyWindowInsetsListener((view, insets) -> {
                    android.view.DisplayCutout c = insets.getDisplayCutout();
                    if (c == null) setPadding(0, 0, 0, 0);
                    else setPadding(c.getSafeInsetLeft(), c.getSafeInsetTop(),
                        c.getSafeInsetRight(), c.getSafeInsetBottom());
                    return insets;
                });
            }
            panel.setOrientation(LinearLayout.VERTICAL);
            panel.setClickable(true); // consume gaps, too
            panel.setPadding(dp(2), dp(2), dp(2), dp(2));
            panel.setBackground(surface(0xed13232d));
            addView(panel, new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT));
            addView(arrow, new LayoutParams(dp(32), dp(32)));
            LinearLayout shortcuts = row();
            button(shortcuts, "问题反馈").setOnClickListener(v -> {
                debugExpanded = false;
                refresh();
                nativeDebugAction(6);
            });
            button(shortcuts, "返回主界面").setOnClickListener(v -> confirmReturnToTitle());
            // Keep a way back inside the panel even if an edge gesture or
            // a cutout makes the floating handle hard to reach.
            Button collapse = button(shortcuts, "收起");
            LinearLayout.LayoutParams collapseParams = (LinearLayout.LayoutParams) collapse.getLayoutParams();
            collapseParams.width = dp(36);
            collapseParams.weight = 0;
            collapse.setOnClickListener(v -> {
                debugExpanded = false;
                refresh();
            });
            storyOption("自动剧情推进", STORY_AUTO_ADVANCE, VulkanActivity::nativeSetStoryAutoAdvance);
            storyOption("自动10倍速", STORY_AUTO_SPEED, VulkanActivity::nativeSetStoryAutoSpeed)
                .setTooltipText("同时勾选自动剧情推进时生效");
            LinearLayout display = row();
            number = option(display, "显示帧率");
            curve = option(display, "帧率曲线");
            number.setOnCheckedChangeListener((button, value) -> {
                showFps = value;
                prefs.edit().putBoolean(AndroidGameSettings.SHOW_FPS, value).apply();
                syncFpsVisibility();
            });
            curve.setOnCheckedChangeListener((button, value) -> {
                showGraph = value;
                prefs.edit().putBoolean(AndroidGameSettings.SHOW_FPS_GRAPH, value).apply();
                syncFpsVisibility();
            });
            stats = row();
            extra = row();
            String[] labels = {"精", "气", "神"};
            for (int i = 0; i < labels.length; i++) {
                final int action = i + 1;
                Button add = button(stats, labels[i] + " +100");
                add.setContentDescription("全队" + labels[i] + "加100");
                add.setOnClickListener(v -> nativeDebugAction(action));
            }
            button(extra, "加钱 +1000").setOnClickListener(v -> nativeDebugAction(7));
            lock = button(extra, "");
            lock.setOnClickListener(v -> lockHealth(!healthLocked));
            combat = row();
            chase = option(combat, "怪物不再追击");
            lethal = option(combat, "1击毙命");
            chase.setOnCheckedChangeListener((button, value) -> {
                noChase = value;
                nativeDebugAction(value ? 8 : 9);
                refresh();
            });
            lethal.setOnCheckedChangeListener((button, value) -> {
                oneHit = value;
                nativeDebugAction(value ? 10 : 11);
                refresh();
            });
        }

        private void confirmReturnToTitle() {
            // The tools may be hosted by a non-focusable secondary display.
            if (returnToTitleDialog != null || !VulkanActivity.this.hasWindowFocus() || isFinishing() || isDestroyed()) return;
            returnToTitleDialog = new AlertDialog.Builder(VulkanActivity.this)
                .setMessage("返回游戏主界面？未保存的进度将丢失。")
                .setNegativeButton("取消", null)
                .setPositiveButton("返回主界面", (dialog, which) -> {
                    if (!movieActivityResumed || isFinishing() || isDestroyed()) return;
                    debugExpanded = false;
                    refresh();
                    nativeRequestReturnToTitle();
                })
                .setOnDismissListener(dialog -> returnToTitleDialog = null)
                .show();
        }

        private CheckBox storyOption(String label, String key, java.util.function.Consumer<Boolean> apply) {
            CheckBox option = option(row(), label);
            option.setChecked(prefs.getBoolean(key, false));
            option.setOnCheckedChangeListener((button, enabled) -> {
                apply.accept(allowMenu && enabled);
                prefs.edit().putBoolean(key, enabled).apply();
            });
            return option;
        }

        private CheckBox option(LinearLayout parent, String label) {
            CheckBox option = new CheckBox(getContext());
            option.setText(label);
            option.setTextColor(0xffedf8fa);
            option.setButtonTintList(ColorStateList.valueOf(0xff8ce6cc));
            option.setSingleLine();
            option.setHorizontallyScrolling(false);
            option.setAutoSizeTextTypeUniformWithConfiguration(10, 12, 1, TypedValue.COMPLEX_UNIT_DIP);
            option.setPadding(0, 0, 0, 0);
            parent.addView(option, new LinearLayout.LayoutParams(0, LayoutParams.MATCH_PARENT, 1f));
            return option;
        }

        private GradientDrawable surface(int color) {
            GradientDrawable bg = new GradientDrawable();
            bg.setColor(color);
            bg.setCornerRadius(dp(9));
            return bg;
        }

        private LinearLayout row() {
            LinearLayout row = new LinearLayout(getContext());
            panel.addView(row, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f));
            return row;
        }

        private Button button(LinearLayout row, String label) {
            Button b = new Button(getContext());
            b.setBackground(new RippleDrawable(ColorStateList.valueOf(0x668ce6cc), surface(0xff233e49), null));
            b.setPadding(dp(3), 0, dp(3), 0);
            b.setSingleLine();
            b.setHorizontallyScrolling(false);
            b.setAutoSizeTextTypeUniformWithConfiguration(10, 12, 1, TypedValue.COMPLEX_UNIT_DIP);
            b.setTextColor(0xffedf8fa);
            b.setText(label);
            LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(0, LayoutParams.MATCH_PARENT, 1f);
            p.setMargins(dp(2), dp(2), dp(2), dp(2));
            row.addView(b, p);
            return b;
        }

        void setDebugEnabled(boolean enabled) {
            if (!enabled && (healthLocked || restoreLock)) {
                restoreLock = false;
                lockHealth(false);
            }
            stats.setVisibility(enabled ? VISIBLE : GONE);
            extra.setVisibility(enabled ? VISIBLE : GONE);
            combat.setVisibility(enabled ? VISIBLE : GONE);
            number.setChecked(showFps);
            curve.setChecked(showGraph);
            chase.setChecked(enabled && noChase);
            lethal.setChecked(enabled && oneHit);
            if (!enabled) noChase = oneHit = false;
            refresh();
        }

        private void lockHealth(boolean locked) {
            nativeDebugAction(locked ? 4 : 5);
            healthLocked = locked;
            refresh();
        }

        private void refresh() {
            panel.setVisibility(debugExpanded ? VISIBLE : GONE);
            arrow.setContentDescription((debugExpanded ? "收起" : "展开")
                + "反馈、返回主界面、自动剧情推进、自动10倍速" + (stats.getVisibility() == VISIBLE ? "与调试" : "")
                + (healthLocked ? "，已锁血" : "") + "，可拖动");
            arrow.invalidate();
            lock.setText(healthLocked ? "取消锁血" : "锁血 100");
            lock.setTextColor(healthLocked ? 0xffffd584 : 0xffedf8fa);
            requestLayout();
        }

        @Override
        protected void onMeasure(int widthSpec, int heightSpec) {
            int w = MeasureSpec.getSize(widthSpec) - getPaddingLeft() - getPaddingRight();
            int h = MeasureSpec.getSize(heightSpec) - getPaddingTop() - getPaddingBottom();
            boolean debug = stats.getVisibility() == VISIBLE;
            LayoutParams p = (LayoutParams)panel.getLayoutParams();
            // Always fit on the roomier side of the handle, including mid-drag.
            p.width = Math.max(1, Math.min(dp(debug ? 220 : 184), (w - dp(32)) / 2));
            int rows = debug ? 7 : 4;
            p.height = Math.max(1, Math.min(dp(4 + rows * 36), h));
            super.onMeasure(widthSpec, heightSpec);
        }

        private int travelX() { return Math.max(0, getWidth() - getPaddingLeft() - getPaddingRight() - arrow.getWidth()); }
        private int travelY() { return Math.max(0, getHeight() - getPaddingTop() - getPaddingBottom() - arrow.getHeight()); }

        @Override
        protected void onLayout(boolean changed, int left, int top, int right, int bottom) {
            super.onLayout(changed, left, top, right, bottom);
            position();
        }

        private void position() {
            float x = getPaddingLeft() + xFraction * travelX();
            float y = getPaddingTop() + yFraction * travelY();
            // Apply a temporary offset without overwriting the saved drag position.
            if (hudWidth > 0 && x < hudWidth * getWidth() + dp(6)) {
                y = Math.min(getPaddingTop() + travelY(), Math.max(y, hudHeight * getHeight() + dp(6)));
            }
            if (hudWidth > 0 && fpsView != null && fpsView.getVisibility() == VISIBLE &&
                    x + arrow.getWidth() > fpsView.getX() && x < fpsView.getX() + fpsView.getWidth() &&
                    y + arrow.getHeight() > fpsView.getY()) {
                y = Math.min(getPaddingTop() + travelY(), Math.max(y, fpsView.getBottom() + dp(6)));
            }
            arrow.setX(x);
            arrow.setY(y);
            boolean opensRight = xFraction <= .5f;
            // Reverse the glyph, not the View. The handle keeps the same
            // unmirrored bounds for drawing, hit testing and dragging.
            arrow.setPointsRight(opensRight != debugExpanded);
            if (!debugExpanded) return;
            panel.setX(opensRight ? x + arrow.getWidth() : x - panel.getWidth());
            float centered = y + (arrow.getHeight() - panel.getHeight()) / 2f;
            panel.setY(Math.max(getPaddingTop(), Math.min(centered,
                getHeight() - getPaddingBottom() - panel.getHeight())));
        }

        private final class Arrow extends View {
            private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
            private final Path chevron = new Path();
            private final int slop = ViewConfiguration.get(getContext()).getScaledTouchSlop();
            private float startX, startY, originX, originY, displayedY;
            private boolean dragging, canceled, pointsRight = true;

            Arrow() {
                super(VulkanActivity.this);
                setOnClickListener(v -> {
                    debugExpanded = !debugExpanded;
                    refresh();
                });
            }

            void setPointsRight(boolean value) {
                if (pointsRight == value) return;
                pointsRight = value;
                invalidate();
            }

            @Override
            protected void onDraw(Canvas canvas) {
                float x = getWidth() / 2f, y = getHeight() / 2f;
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(healthLocked || oneHit || noChase ? 0xe6985713 : 0xbb142d35);
                canvas.drawCircle(x, y, dp(11), paint);
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(dp(2.5f));
                paint.setStrokeJoin(Paint.Join.ROUND);
                paint.setStrokeCap(Paint.Cap.ROUND);
                paint.setColor(healthLocked || oneHit || noChase ? 0xffffdc80 : 0xffebfffa);
                chevron.rewind();
                float direction = pointsRight ? 1f : -1f;
                chevron.moveTo(x - direction * dp(2), y - dp(5));
                chevron.lineTo(x + direction * dp(3), y);
                chevron.lineTo(x - direction * dp(2), y + dp(5));
                canvas.drawPath(chevron, paint);
            }

            @Override
            public boolean onTouchEvent(MotionEvent event) {
                int action = event.getActionMasked();
                if (action == MotionEvent.ACTION_DOWN) {
                    startX = event.getRawX();
                    startY = event.getRawY();
                    originX = xFraction;
                    originY = yFraction;
                    displayedY = (getY() - DebugMenu.this.getPaddingTop()) / Math.max(1, travelY());
                    dragging = canceled = false;
                } else if (action == MotionEvent.ACTION_CANCEL || action == MotionEvent.ACTION_POINTER_DOWN) {
                    canceled = true;
                    xFraction = originX;
                    yFraction = originY;
                    position();
                } else if (canceled) {
                    return true;
                } else if (action == MotionEvent.ACTION_MOVE || action == MotionEvent.ACTION_UP) {
                    float dx = event.getRawX() - startX, dy = event.getRawY() - startY;
                    if (dx * dx + dy * dy > slop * slop) dragging = true;
                    if (dragging) {
                        xFraction = Math.min(1f, Math.max(0f, originX + dx / Math.max(1, travelX())));
                        yFraction = Math.min(1f, Math.max(0f, displayedY + dy / Math.max(1, travelY())));
                        position();
                        if (action == MotionEvent.ACTION_UP) {
                            prefs.edit().putFloat(MENU_X, xFraction).putFloat(MENU_Y, yFraction).apply();
                        }
                    } else if (action == MotionEvent.ACTION_UP) performClick();
                }
                return true;
            }
        }
    }

    // The SDL game thread publishes an eligibility generation, not a simulated tap.
    public void updateStorySpeedButtonFromNative(long token) {
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed()) return;
            if (token != displayedStorySpeedToken && storyHoldButton != null)
                storyHoldButton.cancelHold();
            displayedStorySpeedToken = token;
            if (token != 0 && storyHoldButton == null) {
                storyHoldButton = new StoryHoldButton();
                final FrameLayout.LayoutParams lp =
                    new FrameLayout.LayoutParams(dp(HOLD_BUTTON_SIZE_DP), dp(HOLD_BUTTON_SIZE_DP), Gravity.TOP | Gravity.RIGHT);
                lp.setMargins(0, dp(12), dp(12), 0);
                platformDisplay.addOverlay(this, storyHoldButton, lp);
                if (debugMenu != null) debugMenu.bringToFront();
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                    storyHoldButton.setOnApplyWindowInsetsListener((view, insets) -> {
                        final android.view.DisplayCutout c = insets.getDisplayCutout();
                        final int top = dp(12) + (c == null ? 0 : c.getSafeInsetTop());
                        final int right = dp(12) + (c == null ? 0 : c.getSafeInsetRight());
                        if (lp.topMargin != top || lp.rightMargin != right) {
                            lp.topMargin = top;
                            lp.rightMargin = right;
                            view.setLayoutParams(lp);
                        }
                        return insets;
                    });
                    storyHoldButton.requestApplyInsets();
                }
            }
            syncStorySpeedVisibility();
        });
    }

    private void syncStorySpeedVisibility() {
        if (storyHoldButton == null) return;
        final boolean visible = displayedStorySpeedToken != 0 && displayedMovieId == 0 && !feedbackVisible &&
            movieActivityResumed && hasWindowFocus() && !isFinishing();
        storyHoldButton.setAvailable(visible);
    }

    private static boolean insideHoldButton(View button, float x, float y) {
        final float dx = x - button.getWidth() * .5f, dy = y - button.getHeight() * .5f;
        final float radius = Math.min(button.getWidth(), button.getHeight()) * .5f;
        return dx * dx + dy * dy <= radius * radius;
    }

    private void drawHoldButton(View button, Canvas canvas, Paint paint, RectF ring,
                                float progress, boolean held, String label, int labelSizeDp) {
        final float x = button.getWidth() * .5f, y = button.getHeight() * .5f;
        final float radius = Math.min(x, y) - dp(3);
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(held ? 0xEB4A341D : platformDisplay.buttonColor());
        canvas.drawCircle(x, y, radius, paint);
        ring.set(x - radius, y - radius, x + radius, y + radius);
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(dp(3));
        paint.setStrokeCap(Paint.Cap.ROUND);
        paint.setColor(platformDisplay.ringColor());
        canvas.drawOval(ring, paint);
        if (progress > 0) {
            paint.setColor(0xFFFFD98D);
            canvas.drawArc(ring, -90, 360f * progress, false, paint);
        }
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(0xFFFFFFFF);
        paint.setTextAlign(Paint.Align.CENTER);
        paint.setTextSize(dp(labelSizeDp));
        paint.setFakeBoldText(true);
        canvas.drawText(label, x, y - (paint.ascent() + paint.descent()) * .5f, paint);
    }

    private final class StoryHoldButton extends View {
        private static final long HOLD_MS = 800;
        private static final long HINT_MS = 1000, FADE_MS = 600;
        private boolean introduced;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF ring = new RectF();
        private int pointer = -1;
        private long token;
        private long beganAt;
        private boolean held;
        private float progress;
        private final Runnable tick = this::advanceHold;

        StoryHoldButton() {
            super(VulkanActivity.this);
            setVisibility(View.GONE);
            setContentDescription("按住以十倍速推进剧情");
            setClickable(true);
            setFocusable(true);
        }

        void setAvailable(boolean available) {
            if (!available) {
                cancelHold();
                animate().cancel();
                setAlpha(0f);
                setVisibility(GONE);
                return;
            }
            setVisibility(VISIBLE);
            // Eligibility may change every few lines. Only introduce the hint
            // once, then let touches bring it back, not focus or token changes.
            if (!introduced) {
                introduced = true;
                showHint();
            }
        }

        private void showHint() {
            animate().cancel();
            setAlpha(1f);
            // Fade the artwork, not visibility: the original 64dp target still
            // accepts a direct hold, including during or after the fade.
            if (pointer < 0) animate().alpha(0f).setStartDelay(HINT_MS).setDuration(FADE_MS).start();
        }

        private void advanceHold() {
            if (pointer < 0 || token != displayedStorySpeedToken || getVisibility() != VISIBLE) {
                cancelHold();
                return;
            }
            progress = Math.min(1f, (SystemClock.uptimeMillis() - beganAt) / (float) HOLD_MS);
            invalidate();
            if (progress < 1f) postOnAnimation(tick);
            else {
                held = true;
                nativeSetStorySpeedHeld(token, true);
            }
        }

        void cancelHold() {
            final boolean pressed = pointer >= 0;
            if (held) nativeSetStorySpeedHeld(token, false);
            held = false;
            pointer = -1;
            token = 0;
            progress = 0;
            removeCallbacks(tick);
            if (pressed) showHint();
            invalidate();
        }

        @Override protected void onDetachedFromWindow() {
            setAvailable(false);
            super.onDetachedFromWindow();
        }

        @Override protected void onDraw(Canvas canvas) {
            super.onDraw(canvas);
            canvas.save();
            canvas.scale(.5f, .5f, getWidth() * .5f, getHeight() * .5f);
            drawHoldButton(this, canvas, paint, ring, progress, held, "10×", 19);
            canvas.restore();
        }

        @Override public boolean performClick() {
            super.performClick();
            return true; // Short taps do not change game speed.
        }

        @Override public boolean onTouchEvent(MotionEvent event) {
            switch (event.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                if (!insideHoldButton(this, event.getX(), event.getY()) || displayedStorySpeedToken == 0) return false;
                cancelHold();
                pointer = event.getPointerId(0);
                showHint();
                token = displayedStorySpeedToken;
                beganAt = SystemClock.uptimeMillis();
                postOnAnimation(tick);
                return true;
            case MotionEvent.ACTION_MOVE:
                if (pointer >= 0) {
                    final int index = event.findPointerIndex(pointer);
                    if (index < 0 || !insideHoldButton(this, event.getX(index), event.getY(index))) cancelHold();
                }
                break;
            case MotionEvent.ACTION_POINTER_UP:
                if (event.getPointerId(event.getActionIndex()) == pointer) cancelHold();
                break;
            case MotionEvent.ACTION_UP:
                if (pointer >= 0 && !held) performClick();
                cancelHold();
                break;
            case MotionEvent.ACTION_CANCEL:
                cancelHold();
                break;
            default:
                break;
            }
            return true;
        }
    }

    private final class MovieHoldButton extends View {
        private static final long HOLD_MS = 800;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF ring = new RectF();
        private int pointerId = -1;
        private long beganAt;
        private long pointerMovieId;
        private boolean submitted;
        private float progress;
        private final Runnable tick = this::advanceHold;

        MovieHoldButton() {
            super(VulkanActivity.this);
            setContentDescription("长按跳过影片");
            setClickable(true);
            setFocusable(true);
            setLongClickable(true);
            setOnLongClickListener(view -> requestSkip(displayedMovieId));
            setVisibility(View.GONE);
        }

        private boolean requestSkip(long movieId) {
            if (submitted || getVisibility() != View.VISIBLE || movieId == 0 ||
                displayedMovieId != movieId) return false;
            submitted = true;
            progress = 1f;
            invalidate();
            nativeRequestMovieSkip(movieId);
            return true;
        }

        private void advanceHold() {
            if (pointerId < 0 || submitted || getVisibility() != View.VISIBLE ||
                displayedMovieId != pointerMovieId) return;
            progress = Math.min(1f, (SystemClock.uptimeMillis() - beganAt) / (float) HOLD_MS);
            invalidate();
            if (progress >= 1f) requestSkip(pointerMovieId);
            else postOnAnimation(tick);
        }

        void cancelHold() {
            pointerId = -1;
            pointerMovieId = 0;
            progress = 0;
            removeCallbacks(tick);
            invalidate();
        }

        void resetForMovie() {
            cancelHold();
            submitted = false;
        }

        @Override
        protected void onDraw(Canvas canvas) {
            super.onDraw(canvas);
            drawHoldButton(this, canvas, paint, ring, progress, submitted, "跳过", 16);
        }

        @Override protected void onDetachedFromWindow() {
            cancelHold();
            super.onDetachedFromWindow();
        }

        @Override
        public boolean performClick() {
            super.performClick();
            return true; // Short presses never submit.
        }

        @Override
        public boolean onTouchEvent(MotionEvent e) {
            switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                if (!insideHoldButton(this, e.getX(), e.getY()) || displayedMovieId == 0)
                    return false;
                cancelHold();
                if (!submitted) {
                    pointerId = e.getPointerId(0);
                    pointerMovieId = displayedMovieId;
                    beganAt = SystemClock.uptimeMillis();
                    postOnAnimation(tick);
                }
                break;
            case MotionEvent.ACTION_MOVE:
                if (pointerId >= 0) {
                    final int index = e.findPointerIndex(pointerId);
                    if (index < 0 || !insideHoldButton(this, e.getX(index), e.getY(index)))
                        cancelHold();
                }
                break;
            case MotionEvent.ACTION_POINTER_UP:
                if (e.getPointerId(e.getActionIndex()) == pointerId) cancelHold();
                break;
            case MotionEvent.ACTION_UP:
                if (pointerId >= 0 && !submitted) performClick();
                cancelHold();
                break;
            case MotionEvent.ACTION_CANCEL:
                cancelHold();
                break;
            default:
                break;
            }
            return true;
        }
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        syncCombatTilt();
        syncMovieSkipVisibility();
        syncFpsVisibility();
        if (hasFocus) scheduleImmersive();
        else getWindow().getDecorView().removeCallbacks(reapplyImmersive);
    }

    @Override
    public void onWindowAttributesChanged(WindowManager.LayoutParams attributes) {
        super.onWindowAttributesChanged(attributes);
        // SDL posts a windowed style at startup and on a native fullscreen
        // exit. Restore the Activity's policy after its command finishes.
        if ((attributes.flags & WindowManager.LayoutParams.FLAG_FORCE_NOT_FULLSCREEN) != 0) {
            scheduleImmersive();
        }
    }

    @Override
    public void onSystemUiVisibilityChange(int visibility) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R &&
            (visibility & LEGACY_IMMERSIVE_FLAGS) != LEGACY_IMMERSIVE_FLAGS) {
            scheduleImmersive();
        }
    }

    private void scheduleImmersive() {
        if (startupError != null) return;
        final View decor = getWindow().getDecorView();
        decor.removeCallbacks(reapplyImmersive);
        decor.post(reapplyImmersive);
    }

    private void applyImmersive() {
        if (!hasWindowFocus() || isFinishing() || isDestroyed()) return;
        final Window window = getWindow();
        window.setFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN,
            WindowManager.LayoutParams.FLAG_FULLSCREEN | WindowManager.LayoutParams.FLAG_FORCE_NOT_FULLSCREEN);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            window.setDecorFitsSystemWindows(false);
            final WindowInsetsController controller = window.getInsetsController();
            if (controller != null) {
                controller.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                controller.hide(WindowInsets.Type.systemBars());
            }
        } else {
            window.getDecorView().setSystemUiVisibility(LEGACY_IMMERSIVE_FLAGS);
        }
    }

    @Override
    protected String[] getLibraries() {
        return new String[] {"SDL2", "SDL2_mixer", "pal4_android"};
    }

    @Override
    public void loadLibraries() {
        if (startupError != null) throw new UnsatisfiedLinkError(startupError);
        super.loadLibraries();
        // Synchronize before SDL starts its game thread, without affecting parity runs.
        SharedPreferences prefs = AndroidGameSettings.displaySettings(this);
        nativeSetMobileUi(allowMenu && prefs.getBoolean(AndroidGameSettings.MOBILE_UI, true));
        nativeSetForceVirtualPad(allowMenu && AndroidGameSettings.forceVirtualPad(this));
        padLayout = allowMenu ? VirtualPadLayout.load(this) : null;
        nativeEnableCustomPad(padLayout != null && padLayout.enabled());
        frameRateLimit = allowMenu ? AndroidGameSettings.fpsLimit(this) : 0;
        nativeSetRenderSettings(frameRateLimit, allowMenu ? AndroidGameSettings.anisotropy(this) : 1,
            allowMenu ? AndroidGameSettings.renderDistance(this) : 1,
            allowMenu ? AndroidGameSettings.renderScalePercent(this) : 100);
        AndroidGameSettings.Tilt tilt = AndroidGameSettings.Tilt.read(prefs);
        if (allowMenu && tilt.enabled) combatTilt = new CombatTiltSensor(this, tilt);
        nativeSetStoryAutoAdvance(allowMenu && prefs.getBoolean(STORY_AUTO_ADVANCE, false));
        nativeSetStoryAutoSpeed(allowMenu && prefs.getBoolean(STORY_AUTO_SPEED, false));
        librariesLoaded = true;
    }

    @Override
    protected String[] getArguments() {
        return nativeArguments;
    }

    private void stageShaders() throws IOException, ErrnoException {
        final File directory = new File(getFilesDir(), "shaders");
        if (!directory.isDirectory() && !directory.mkdirs())
            throw new IOException("Cannot create Vulkan shader directory");
        final byte[] buffer = new byte[8192];
        for (final String name : SHADERS) {
            final File target = new File(directory, name);
            final File temporary = File.createTempFile("shader-", ".tmp", directory);
            try {
                try (InputStream input = getAssets().open("shaders/" + name);
                     FileOutputStream output = new FileOutputStream(temporary)) {
                    for (int count; (count = input.read(buffer)) != -1; )
                        output.write(buffer, 0, count);
                }
                Os.rename(temporary.getAbsolutePath(), target.getAbsolutePath());
            } finally {
                temporary.delete();
            }
        }
    }
}
