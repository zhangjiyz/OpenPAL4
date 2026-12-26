package org.pal4.port;

public final class RenderSettingsContract {
    public static void main(String[] args) {
        int[] fps = {0, 30, 60, 90, 120};
        int[] anisotropy = {1, 2, 4, 8, 16};
        for (int i = 0; i < fps.length; ++i) {
            if (RenderSettings.fpsIndex(fps[i]) != i || RenderSettings.fpsAt(i) != fps[i] ||
                RenderSettings.anisotropyIndex(anisotropy[i]) != i || RenderSettings.anisotropyAt(i) != anisotropy[i])
                throw new AssertionError("selection " + i);
        }
        for (int value = 1; value <= 8; ++value) {
            if (RenderSettings.distanceIndex(value) != value - 1 || RenderSettings.distanceAt(value - 1) != value ||
                RenderSettings.renderDistance(value) != value) throw new AssertionError("distance " + value);
        }
        if (RenderSettings.renderDistance(0) != 1 || RenderSettings.renderDistance(9) != 1 ||
            RenderSettings.distanceAt(-1) != 1 || RenderSettings.distanceAt(8) != 1 ||
            RenderSettings.fpsLimit(-1) != 0 || RenderSettings.fpsLimit(75) != 0 ||
            RenderSettings.anisotropy(0) != 1 || RenderSettings.anisotropy(32) != 1 ||
            RenderSettings.fpsAt(-1) != 0 || RenderSettings.anisotropyAt(5) != 1)
            throw new AssertionError("invalid values");
    }
}
