#pragma once

#include <cmath>
#include <numbers>

namespace pal4::sdl_game {
// Same signed screen-normal twist and thresholds as Android CombatTiltGesture.
// Times are monotonic seconds from the sensor, never wall-clock time.
class CombatTilt {
    double last_{}, next_{}, roll_{};
    double x0_{}, y0_{}, z0_{}, w0_{};
    bool latched_{};

    int Step(double time, double radians) {
        constexpr double degree = std::numbers::pi / 180;
        if (std::abs(radians) <= 5 * degree) latched_ = false;
        if (latched_ || time < next_ || std::abs(radians) < 12 * degree) return 0;
        latched_ = true;
        next_ = time + .220;
        return radians > 0 ? -1 : 1;
    }
public:
    int Rotation(double time, double x, double y, double z, double w) {
        const double norm = x*x + y*y + z*z + w*w;
        if (!(norm > .9 && norm < 1.1) || !(time > last_)) return 0;
        if (!last_ || time - last_ > .250) {
            *this = {};
            x0_ = x; y0_ = y; z0_ = z; w0_ = w;
            last_ = time;
            return 0;
        }
        last_ = time;
        // Z and W of inverse(reference) * sample. q and -q give the same roll.
        const double twist = w0_*z - z0_*w - x0_*y + y0_*x;
        const double scalar = w0_*w + x0_*x + y0_*y + z0_*z;
        return std::abs(scalar) < .5 ? 0 : Step(time, 2 * std::atan(twist / scalar));
    }
    int Gyro(double time, double rate) {
        if (!std::isfinite(rate) || !(time > last_)) return 0;
        if (!last_ || time - last_ > .250) {
            *this = {};
            last_ = time;
            return 0;
        }
        if (std::abs(rate) > .025) roll_ += rate * (time - last_);
        last_ = time;
        return Step(time, roll_);
    }
};
}
