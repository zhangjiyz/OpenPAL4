#include "../combat_tilt.h"
#include <cassert>
#include <initializer_list>
#include <limits>

// Mirror Android's CombatTiltGestureContract for both Core Motion attitude
// samples and the angular-rate path used by SDL controllers.
int main() {
    using pal4::sdl_game::CombatTilt;
    for (double neutral : {0., 90., -90., 173.}) {
        CombatTilt tilt;
        double time = 1;
        auto sample = [&](double offset, int sign = 1) {
            const double half = (neutral + offset) * std::numbers::pi / 360;
            return tilt.Rotation(time += .02, 0, 0, sign * std::sin(half), sign * std::cos(half));
        };
        assert(sample(0) == 0 && sample(10) == 0);
        assert(sample(14, -1) == -1);
        for (int i = 0; i < 60; ++i) assert(sample(16) == 0);
        assert(sample(6) == 0 && sample(13) == 0);
        assert(sample(3) == 0 && sample(-15) == 1);
        assert(sample(0) == 0 && sample(-15) == 0);
        time += .5;
        assert(sample(22) == 0 && sample(22) == 0);
    }
    CombatTilt tilt;
    assert(tilt.Rotation(1, 0, 0, 0, 1) == 0);
    assert(tilt.Rotation(1.02, .5, 0, 0, .866) == 0);
    assert(tilt.Rotation(1.04, 0, .5, 0, .866) == 0);
    assert(tilt.Rotation(1.06, 0, 0, std::numeric_limits<double>::quiet_NaN(), 0) == 0);
    assert(tilt.Rotation(1.02, 0, 0, .5, .866) == 0);
    tilt = {};
    for (int i = 1; i <= 100; ++i) assert(tilt.Gyro(i * .02, .02) == 0);
    assert(tilt.Gyro(2.1, 2.5) == -1);
    for (int i = 1; i <= 30; ++i) assert(tilt.Gyro(2.1 + i * .02, 0) == 0);
    assert(tilt.Gyro(2.8, -2.5) == 0 && tilt.Gyro(2.9, -2.5) == 1);
    assert(tilt.Gyro(3.4, 5) == 0);
}
