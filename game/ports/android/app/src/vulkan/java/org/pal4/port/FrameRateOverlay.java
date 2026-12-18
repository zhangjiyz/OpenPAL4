package org.pal4.port;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;
import java.util.Locale;

final class FrameRateOverlay extends LinearLayout {
    private final FrameRateHistory history = new FrameRateHistory();
    private final TextView label;
    private final Graph graph;

    FrameRateOverlay(Context context) {
        super(context);
        setOrientation(VERTICAL);
        setBackgroundColor(0x99000000);
        setPadding(dp(7), dp(3), dp(7), dp(3));
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS);
        label = new TextView(context);
        label.setTextColor(0xffffffff);
        label.setTextSize(14f);
        addView(label, new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT));
        graph = new Graph(context);
        addView(graph, new LayoutParams(dp(128), dp(39)));
    }

    private int dp(float value) { return Math.round(value * getResources().getDisplayMetrics().density); }

    void configure(boolean number, boolean curve) {
        label.setVisibility(number ? VISIBLE : GONE);
        graph.setVisibility(curve ? VISIBLE : GONE);
    }

    void reset(int frames, long time) {
        history.reset(frames, time);
        label.setText("— FPS");
        graph.invalidate();
    }

    void sample(int frames, long time) {
        float fps = history.sample(frames, time);
        if (Float.isNaN(fps)) return;
        if (label.getVisibility() == VISIBLE) label.setText(String.format(Locale.ROOT, "%.1f FPS", fps));
        if (graph.getVisibility() == VISIBLE) graph.invalidate();
    }

    private final class Graph extends View {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path line = new Path();

        Graph(Context context) { super(context); }

        @Override protected void onDraw(Canvas canvas) {
            final int n = history.size();
            int ceiling = 60;
            for (int i = 0; i < n; ++i)
                ceiling = Math.max(ceiling, (int)Math.ceil(history.get(i) / 30f) * 30);
            final float left = dp(21), width = getWidth() - left - dp(2);
            final float top = dp(5), height = getHeight() - top - dp(3);
            paint.setStyle(Paint.Style.FILL);
            paint.setTextSize(dp(9));
            paint.setStrokeWidth(1f);
            for (int tick = 0; tick <= 2; ++tick) {
                float y = top + height * tick / 2;
                paint.setColor(0xbbe4f1fa);
                canvas.drawText(Integer.toString(ceiling * (2 - tick) / 2), 0, y + dp(3), paint);
                paint.setColor(0x55e4f1fa);
                canvas.drawLine(left, y, left + width, y, paint);
            }
            line.rewind();
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(dp(1.5f));
            paint.setColor(0xff8ce6cc);
            for (int i = 0; i < n; ++i) {
                float x = left + width * (FrameRateHistory.CAPACITY - n + i) / (FrameRateHistory.CAPACITY - 1);
                float y = top + height * (1 - history.get(i) / ceiling);
                if (i == 0) line.moveTo(x, y); else line.lineTo(x, y);
                if (i == n - 1) canvas.drawCircle(x, y, dp(1), paint);
            }
            canvas.drawPath(line, paint);
        }
    }
}
