package org.libsdl.app;

import android.view.InputDevice;
import android.view.MotionEvent;
import java.util.List;

/** Keep SDL's enumeration, ordering and bindings, but verify the generic a2/a3 mapping. */
public final class Pal4JoystickHandler extends SDLJoystickHandler_API19 {
    private static final int RIGHT_STICK = 0x000c;

    public static void install() {
        if (!(SDLControllerManager.mJoystickHandler instanceof Pal4JoystickHandler)) {
            SDLControllerManager.mJoystickHandler = new Pal4JoystickHandler();
        }
    }

    @Override public int getAxisMask(List<InputDevice.MotionRange> axes) {
        int mask = super.getAxisMask(axes);
        if (axes.size() < 4) return mask;
        // SDL 2.32 assumes any four axes are two sticks. On a single-stick
        // handheld the last two can be unipolar brakes/triggers (rest = -1).
        InputDevice.MotionRange x = axes.get(2), y = axes.get(3);
        boolean stick = (x.getAxis() == MotionEvent.AXIS_Z && y.getAxis() == MotionEvent.AXIS_RZ)
            || (x.getAxis() == MotionEvent.AXIS_RX && y.getAxis() == MotionEvent.AXIS_RY);
        return stick && x.getMin() < 0 && x.getMax() > 0 && y.getMin() < 0 && y.getMax() > 0
            ? mask : mask & ~RIGHT_STICK;
    }
}
