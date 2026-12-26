package org.pal4.port;

/** Values persisted by the launcher and forwarded to the shared renderer. */
final class RenderSettings {
    private static final int[] FPS = {0, 30, 60, 90, 120};
    private static final int[] ANISOTROPY = {1, 2, 4, 8, 16};
    private static final int[] DISTANCE = {1, 2, 3, 4, 5, 6, 7, 8};

    private RenderSettings() {}

    private static int index(int[] values, int value) {
        for (int i = 0; i < values.length; ++i) if (values[i] == value) return i;
        return 0;
    }

    private static int at(int[] values, int index) {
        return index >= 0 && index < values.length ? values[index] : values[0];
    }

    static int fpsIndex(int value) { return index(FPS, value); }
    static int anisotropyIndex(int value) { return index(ANISOTROPY, value); }
    static int fpsAt(int index) { return at(FPS, index); }
    static int anisotropyAt(int index) { return at(ANISOTROPY, index); }
    static int fpsLimit(int value) { return fpsAt(fpsIndex(value)); }
    static int anisotropy(int value) { return anisotropyAt(anisotropyIndex(value)); }
    static int distanceIndex(int value) { return index(DISTANCE, value); }
    static int distanceAt(int index) { return at(DISTANCE, index); }
    static int renderDistance(int value) { return distanceAt(distanceIndex(value)); }

}
