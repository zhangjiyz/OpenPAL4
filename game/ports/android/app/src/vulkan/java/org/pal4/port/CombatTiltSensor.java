package org.pal4.port;

import android.content.Context;
import android.hardware.Sensor;
import android.hardware.SensorEvent;
import android.hardware.SensorEventListener;
import android.hardware.SensorManager;
import android.os.SystemClock;
import android.util.Log;

/** UI-thread owner. One listener only while a foreground battle accepts target changes. */
final class CombatTiltSensor implements SensorEventListener {
    private final SensorManager manager;
    private final CombatTiltGesture gesture = new CombatTiltGesture();
    private Sensor active;
    private long session;
    private long started;

    CombatTiltSensor(Context context) {
        manager = context.getSystemService(SensorManager.class);
    }

    void select(long token) {
        if (session == token) return;
        if (active != null) {
            manager.unregisterListener(this);
            active = null;
        }
        if (session != 0) VulkanActivity.nativeCombatTilt(session, 0);
        session = token;
        gesture.reset();
        if (session == 0 || manager == null) return;
        started = SystemClock.elapsedRealtimeNanos();
        try {
            if (!listen(Sensor.TYPE_GAME_ROTATION_VECTOR)) listen(Sensor.TYPE_GYROSCOPE);
        } catch (RuntimeException unavailable) {
            Log.w("PAL4", "Combat tilt sensor unavailable", unavailable);
        }
    }

    private boolean listen(int type) {
        Sensor sensor = manager.getDefaultSensor(type);
        if (sensor == null || !manager.registerListener(this, sensor, SensorManager.SENSOR_DELAY_GAME))
            return false;
        active = sensor;
        return true;
    }

    @Override public void onSensorChanged(SensorEvent event) {
        if (active == null || active != event.sensor || event.timestamp < started) return;
        float[] a = event.values;
        int direction;
        if (active.getType() == Sensor.TYPE_GAME_ROTATION_VECTOR) {
            if (a.length < 4) return;
            direction = gesture.rotation(event.timestamp, a[0], a[1], a[2], a[3]);
        } else direction = gesture.gyro(event.timestamp, a[2]);
        if (direction != 0) VulkanActivity.nativeCombatTilt(session, direction);
    }

    @Override public void onAccuracyChanged(Sensor sensor, int accuracy) {}
}
