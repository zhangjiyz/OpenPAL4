#pragma once

#include "core/combat/combat_start_input_callback_provider.h"
#include "core/combat/combat_camera_provider.h"
#include "combat_pointer_geometry.h"
#include "../sdl/pointer_viewport.h"

#include <SDL.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <utility>

namespace pal4::sdl_game {

// SDL event-loop adapter for desktop mouse hover. ObserveEvent never consumes
// the SDL event; the Combat frame owner drains the latest pointer while its
// CombatCamera is active and supplies the corresponding camera ray.
class SdlCombatPointerCommandDispatchHook final :
    public portable::ICombatPointerCommandDispatchHook, public CombatPointerGeometry {
public:
    explicit SdlCombatPointerCommandDispatchHook(SDL_Window* window, bool widescreen = false) noexcept
        : window_(window), window_id_(window ? SDL_GetWindowID(window) : 0u), widescreen_(widescreen) {}

    [[nodiscard]] bool Available() const noexcept override {
#ifdef __SWITCH__
        // Switch Vulkan has a native VI surface and no SDL video window.
        // The callback still participates in the real input lifecycle; with no
        // mouse source it simply has no pending pointer samples.
        if (!window_) return true;
#endif
        return window_ && window_id_ && (SDL_WasInit(SDL_INIT_VIDEO) & SDL_INIT_VIDEO) != 0;
    }

    void Install(Callback callback) override {
        if (!Available() || !callback || Installed())
            throw std::logic_error("SDL Combat pointer hook is unavailable or already installed");
        callback_ = std::move(callback);
        pending_ = false;
    }

    [[nodiscard]] bool Installed() const noexcept override {
        return static_cast<bool>(callback_);
    }

    void Uninstall() override {
        if (dispatching_)
            throw std::logic_error("SDL Combat pointer hook cannot uninstall during dispatch");
        callback_ = {};
        pending_ = false;
    }

    // Called from SDL_PollEvent's loop. Mouse motion remains available to any
    // existing scene/UI path; this hook only keeps the latest Combat sample.
    void ObserveEvent(const SDL_Event& event) noexcept {
        if (!Installed() || !window_) return;
        if (event.type == SDL_MOUSEMOTION) {
            if (event.motion.windowID != 0 && event.motion.windowID != window_id_)
                return;
            pointer_x_ = event.motion.x;
            pointer_y_ = event.motion.y;
            pending_ = true;
        } else if (event.type == SDL_WINDOWEVENT &&
                   event.window.windowID == window_id_ &&
                   (event.window.event == SDL_WINDOWEVENT_LEAVE ||
                    event.window.event == SDL_WINDOWEVENT_FOCUS_LOST)) {
            pending_ = false;
        }
    }

    // Returns nullopt when there is no pending sample, the camera is inactive,
    // or the pointer is in the 4:3 letterbox. A returned value may be zero:
    // that is the shared hover iterator-release result, not a hit indicator.
    [[nodiscard]] std::optional<std::uint32_t> DispatchPending(
        const portable::CombatCameraProvider& camera,
        int canvas_width = 800, int canvas_height = 600) {
        if (!Installed() || !pending_) return std::nullopt;
        if (!camera.Active()) return std::nullopt;

        int window_width{}, window_height{};
        pal4::sdl_game::PointerSize(window_, &window_width, &window_height);
        const auto normalized = widescreen_
            ? (pointer_x_ >= 0 && pointer_y_ >= 0 && pointer_x_ < window_width && pointer_y_ < window_height && window_width > 0 && window_height > 0
                ? std::optional<std::array<float,2>>{{float(pointer_x_)/window_width,float(pointer_y_)/window_height}} : std::nullopt)
            : MapPointerToCanvas(pointer_x_, pointer_y_, window_width, window_height, canvas_width, canvas_height);
        pending_ = false;
        if (!normalized) return std::nullopt;

        const auto render_camera = camera.RenderPose(
            widescreen_ ? static_cast<float>(window_width) / window_height : static_cast<float>(canvas_width) / canvas_height);
        const auto input = MakeRay(render_camera, *normalized);
        if (dispatching_)
            throw std::logic_error("SDL Combat pointer dispatch reentered");
        dispatching_ = true;
        try {
            const auto result = callback_(input);
            dispatching_ = false;
            return result;
        } catch (...) {
            dispatching_ = false;
            throw;
        }
    }

private:
    SDL_Window* window_{};
    std::uint32_t window_id_{};
    Callback callback_;
    int pointer_x_{}, pointer_y_{};
    bool pending_{}, dispatching_{}, widescreen_{};
};

}  // namespace pal4::sdl_game
