package org.pal4.port;

import android.content.Context;
import android.content.SharedPreferences;

/** Android game settings shared by the launcher and the in-game controls. */
final class AndroidGameSettings {
    static final String SHOW_FPS = "show_fps";
    static final String MOBILE_UI = "mobile_ui";
    static final String COMBAT_TILT = "combat_tilt";
    static final String SHOW_FPS_GRAPH = "show_fps_graph";
    static final String DEBUG_MENU = "debug_menu";
    static final String SCENE_SAMPLES = "scene_samples";
    static final String SAMPLE_MASK = "scene_sample_mask";
    static final String FPS_LIMIT = "fps_limit";
    static final String ANISOTROPY = "anisotropy";

    private AndroidGameSettings() {}

    static SharedPreferences displaySettings(Context context) {
        return context.getSharedPreferences("pal4_display_settings", Context.MODE_PRIVATE);
    }

    static boolean showFps(Context context) {
        return displaySettings(context).getBoolean(SHOW_FPS, false);
    }

    static boolean debugMenuEnabled(Context context) {
        return displaySettings(context).getBoolean(DEBUG_MENU, false);
    }

    static int sceneSamples(Context context) {
        SharedPreferences prefs = displaySettings(context);
        return SceneSamples.selected(prefs.getInt(SAMPLE_MASK, SceneSamples.UNKNOWN),
            prefs.getInt(SCENE_SAMPLES, 0));
    }

    static int fpsLimit(Context context) {
        return RenderSettings.fpsLimit(displaySettings(context).getInt(FPS_LIMIT, 0));
    }

    static int anisotropy(Context context) {
        return RenderSettings.anisotropy(displaySettings(context).getInt(ANISOTROPY, 1));
    }

    static void reportSceneSampleMask(Context context, int mask) {
        displaySettings(context).edit().putInt(SAMPLE_MASK, mask & SceneSamples.MASK).apply();
    }
}
