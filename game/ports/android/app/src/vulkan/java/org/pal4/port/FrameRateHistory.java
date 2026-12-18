package org.pal4.port;

// The native presentation counter wraps as an unsigned 32-bit integer.
final class FrameRateHistory {
    static final int SAMPLE_MS = 500, CAPACITY = 60;
    private final float[] samples = new float[CAPACITY];
    private int next, count, frames;
    private long time;

    void reset(int presented, long now) {
        next = count = 0;
        frames = presented;
        time = now;
    }

    float sample(int presented, long now) {
        if (now <= time) return Float.NaN;
        float fps = Math.max(0, presented - frames) * 1000f / (now - time);
        time = now;
        frames = presented;
        samples[next] = fps;
        next = (next + 1) % CAPACITY;
        if (count < CAPACITY) ++count;
        return fps;
    }

    int size() { return count; }
    float get(int i) { return samples[(next + CAPACITY - count + i) % CAPACITY]; }
}
