package org.pal4.port;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.widget.Button;

/** Vector indicator with the native Button background, state colors and accessibility. */
final class AndroidThemeButton extends Button {
    private static final float ICON_GRID = 24f;
    private final Path glyph = new Path();
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private boolean automatic;

    AndroidThemeButton(Context context) {
        super(context);
        paint.setTextAlign(Paint.Align.CENTER);
        paint.setTextSize(10f);
        setPadding(0, 0, 0, 0);
        setStateListAnimator(null);
    }

    void setMode(int mode, boolean systemLight) {
        mode = LauncherUi.themeMode(mode);
        automatic = mode == 0;
        glyph.rewind();
        float[] points = LauncherUi.themeIcon(automatic ? (systemLight ? 1 : 2) : mode);
        boolean newContour = true;
        for (int i = 0; i < points.length; i += 2) {
            float x = points[i], y = points[i + 1];
            if (x == -1f && y == -1f) {
                glyph.close();
                newContour = true;
            } else if (newContour) {
                glyph.moveTo(x, y);
                newContour = false;
            } else {
                glyph.lineTo(x, y);
            }
        }
        if (!newContour) glyph.close();
        setContentDescription("主题：" + LauncherUi.themeLabel(mode) + "，点击切换");
        invalidate();
    }

    @Override protected void onDraw(Canvas canvas) {
        // Draw in the visible 48dp button, independent of TextView's text
        // alignment, autosizing and horizontal scrolling on vendor ROMs.
        float unit = Math.min(getWidth(), getHeight()) / 48f;
        paint.setColor(getCurrentTextColor());
        int checkpoint = canvas.save();
        canvas.translate(getScrollX() + getWidth() / 2f, getScrollY() + getHeight() / 2f);
        canvas.scale(unit, unit);
        if (automatic) canvas.drawText(LauncherUi.THEME_AUTO, 0, 15f, paint);
        canvas.translate(-ICON_GRID / 2, -ICON_GRID / 2 - (automatic ? 6f : 0f));
        canvas.drawPath(glyph, paint);
        canvas.restoreToCount(checkpoint);
    }
}
