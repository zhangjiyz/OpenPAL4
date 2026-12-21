package org.pal4.port;

/** Signed twist about the display normal. No portrait/landscape remapping is needed. */
final class CombatTiltGesture {
    private static final double TRIGGER = Math.toRadians(12);
    private static final double CENTER = Math.toRadians(5);
    private static final long MAX_GAP = 250_000_000L;
    private static final long DEBOUNCE = 220_000_000L;
    private long last, nextStep;
    private boolean latched;
    private double x0, y0, z0, w0, roll;

    void reset() {
        last = nextStep = 0;
        roll = 0;
        latched = false;
    }

    // Rotation vector q and -q describe the same orientation. Extract only
    // the Z twist of inverse(q0) * q, not the device's heading or pitch.
    int rotation(long time, float x, float y, float z, float w) {
        double norm = x*x + y*y + z*z + w*w;
        if (!(norm > .9 && norm < 1.1)) return 0;
        if (last == 0 || time - last > MAX_GAP) {
            reset();
            x0 = x; y0 = y; z0 = z; w0 = w;
            last = time;
            return 0;
        }
        if (time <= last) return 0;
        last = time;
        double twist = w0*z - z0*w - x0*y + y0*x;
        double scalar = w0*w + x0*x + y0*y + z0*z;
        if (Math.abs(scalar) < .5) return 0;
        return step(time, 2 * Math.atan(twist / scalar));
    }

    // Devices without a fused rotation sensor can still provide a calibrated
    // angular rate in rad/s. Never integrate over a pause or stale event.
    int gyro(long time, float rate) {
        if (!Float.isFinite(rate) || time <= last) return 0;
        if (last == 0 || time - last > MAX_GAP) {
            reset();
            last = time;
            return 0;
        }
        if (Math.abs(rate) > .025) roll += rate * (time - last) * 1e-9;
        last = time;
        return step(time, roll);
    }

    private int step(long time, double radians) {
        if (Math.abs(radians) <= CENTER) latched = false;
        if (latched || time < nextStep || Math.abs(radians) < TRIGGER) return 0;
        latched = true;
        nextStep = time + DEBOUNCE;
        // Positive Z turns the handset counterclockwise: left edge down.
        return radians > 0 ? -1 : 1;
    }
}
