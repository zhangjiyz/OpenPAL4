#pragma once
#include "../apple/combat_tilt.h"
#include <SDL.h>
#include <utility>

namespace pal4::sdl_game {
// SDL owns the controller. Look it up by instance so hotplug never leaves
// a dangling handle, and only disable a sensor that we enabled ourselves.
class ControllerTilt {
    CombatTilt gesture_;
    SDL_JoystickID device_ = -1;
    bool enabled_{}, owned_{};
    int pending_{};
public:
    ~ControllerTilt() { Stop(); }
    void Stop() {
        if (owned_) {
            if (auto* pad = SDL_GameControllerFromInstanceID(device_))
                SDL_GameControllerSetSensorEnabled(pad, SDL_SENSOR_GYRO, SDL_FALSE);
        }
        enabled_ = owned_ = false;
        device_ = -1;
        pending_ = 0;
        gesture_ = {};
    }
    void Handle(const SDL_Event& event) {
        if (event.type == SDL_CONTROLLERDEVICEADDED || event.type == SDL_CONTROLLERDEVICEREMOVED ||
            event.type == SDL_JOYDEVICEADDED || event.type == SDL_JOYDEVICEREMOVED) Stop();
        if (!enabled_ || event.type != SDL_CONTROLLERSENSORUPDATE) return;
        const auto& s = event.csensor;
        if (s.which != device_ || s.sensor != SDL_SENSOR_GYRO) return;
        const double time = s.timestamp_us ? s.timestamp_us * 1e-6 : s.timestamp * .001;
        if (int direction = gesture_.Gyro(time, s.data[2])) pending_ = direction;
    }
    int Poll(SDL_JoystickID id) {
        if (device_ != id) {
            Stop();
            device_ = id;
            auto* pad = id < 0 ? nullptr : SDL_GameControllerFromInstanceID(id);
            if (pad && SDL_GameControllerHasSensor(pad, SDL_SENSOR_GYRO)) {
                if (SDL_GameControllerIsSensorEnabled(pad, SDL_SENSOR_GYRO)) enabled_ = true;
                else enabled_ = owned_ = SDL_GameControllerSetSensorEnabled(pad, SDL_SENSOR_GYRO, SDL_TRUE) == 0;
            }
        }
        return std::exchange(pending_, 0);
    }
};
}
