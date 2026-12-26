package org.pal4.port;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.view.View;

/** Run on an Android UI thread. Exercises the real button, including repeated mode changes. */
public final class ThemeButtonContract {
    private static Bitmap render(AndroidThemeButton button, int mode, boolean light) {
        button.setMode(mode, light);
        int size = View.MeasureSpec.makeMeasureSpec(144, View.MeasureSpec.EXACTLY);
        button.measure(size, size);
        button.layout(0, 0, 144, 144);
        Bitmap image = Bitmap.createBitmap(144, 144, Bitmap.Config.ARGB_8888);
        button.draw(new Canvas(image));
        int pixels = 0;
        // The upper half cannot be satisfied by just the Auto label.
        for (int y = 0; y < 72; ++y)
            for (int x = 0; x < 144; ++x)
                if (Color.alpha(image.getPixel(x, y)) > 128) ++pixels;
        if (pixels < 200) throw new AssertionError("missing theme icon: " + mode);
        return image;
    }

    public static void check(Context context) {
        AndroidThemeButton button = new AndroidThemeButton(context);
        button.setBackground(null);
        button.setTextColor(Color.WHITE);
        Bitmap sun = render(button, 1, false);
        Bitmap moon = render(button, 2, true);
        Bitmap day = render(button, 0, true);
        Bitmap night = render(button, 0, false);
        if (sun.sameAs(moon) || day.sameAs(night) || day.sameAs(sun) || night.sameAs(moon) ||
            !sun.sameAs(render(button, 1, true)) || !moon.sameAs(render(button, 2, false)))
            throw new AssertionError("wrong theme icon after switching");
    }
}
