package org.pal4.port;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.view.Gravity;
import android.widget.Button;

/** Compact text or vector indicator; remains a standard Android button for input and accessibility. */
final class AndroidThemeButton extends Button {
    private static final float ICON_GRID = 24f;
    private final Path glyph = new Path();
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final float iconSize;

    AndroidThemeButton(Context context) {
        super(context);
        iconSize = ICON_GRID * getResources().getDisplayMetrics().density;
        setAllCaps(false);
        setGravity(Gravity.CENTER);
        setIncludeFontPadding(false);
        setTextSize(14);
        setPadding(0, 0, 0, 0);
        setStateListAnimator(null);
    }

    void setMode(int mode) {
        glyph.rewind();
        float[] points = LauncherUi.themeIcon(mode);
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
        setText(points.length == 0 ? LauncherUi.THEME_AUTO : "");
        setContentDescription("主题：" + LauncherUi.themeLabel(mode) + "，点击切换");
        invalidate();
    }

    @Override protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        if (glyph.isEmpty()) return;
        paint.setColor(getCurrentTextColor());
        int checkpoint = canvas.save();
        canvas.translate((getWidth() - iconSize) / 2, (getHeight() - iconSize) / 2);
        canvas.scale(iconSize / ICON_GRID, iconSize / ICON_GRID);
        canvas.drawPath(glyph, paint);
        canvas.restoreToCount(checkpoint);
    }
}
