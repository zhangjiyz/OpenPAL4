package org.pal4.port;

public final class FrameRateHistoryContract {
    private static void check(boolean ok) {
        if (!ok) throw new AssertionError("presented-frame history");
    }

    public static void main(String[] args) {
        FrameRateHistory h = new FrameRateHistory();
        h.reset(Integer.MAX_VALUE - 4, 0);
        check(h.sample(Integer.MIN_VALUE + 25, 500) == 60f);
        check(h.sample(Integer.MIN_VALUE + 25, 1000) == 0f);
        check(Float.isNaN(h.sample(0, 1000)) && h.size() == 2);
        h.reset(0, 10000);
        check(h.size() == 0);
        for (int i = 1; i <= 65; ++i)
            check(h.sample(i * (i + 1) / 2, 10000L + i * 1000L) == i);
        check(h.size() == 60 && h.get(0) == 6f && h.get(59) == 65f);
        System.out.println("FPS sampling, wrap, stall, resume and rolling window passed");
    }
}
