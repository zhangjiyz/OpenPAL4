#include "touch_controls.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <utility>

namespace pal4::sdl_game {
namespace {
float Distance(TouchControlPoint a, TouchControlPoint b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}
}

void TouchControls::Configure(int width, int height, TouchControlMode mode, bool fieldJumpAvailable, TouchInsets insets) {
    if (width <= 0 || height <= 0) mode = TouchControlMode::pointer;
    fieldJumpAvailable_=mode==TouchControlMode::field && fieldJumpAvailable;
    if (layout_.width == width && layout_.height == height && mode_ == mode && insets_ == insets) return;
    Cancel();
    insets_ = insets;
    mode_ = mode;
    const float scale = static_cast<float>(std::min(width, height));
    const float right = width - insets.right, bottom = height - insets.bottom;
    const float buttonX = right - .245f * scale;
    const float buttonY = bottom - .250f * scale;
    const float pitch = .105f * scale;
    const float stickX = mode == TouchControlMode::combat ? .23f : .445f;
    layout_ = {width, height, .095f * scale, .045f * scale,
               {insets.left + stickX * scale, bottom - .225f * scale},
               {{{buttonX, buttonY + pitch}, {buttonX + pitch, buttonY},
                 {buttonX - pitch, buttonY}, {buttonX, buttonY - pitch}}}};
    if(mode==TouchControlMode::field){
        layout_.buttonRadius=.052f*scale;
        layout_.buttonCenters[0]={right-.16f*scale,bottom-.20f*scale};
        layout_.buttonCenters[3]={right-.30f*scale,bottom-.20f*scale};
    }
}

bool TouchControls::Finger::Matches(const SDL_TouchFingerEvent& event) const {
    return device == event.touchId && id == event.fingerId;
}

void TouchControls::Pointer(Uint32 type, TouchControlPoint point) {
    assert(queued_ < pending_.size());
    auto& event = pending_[queued_++];
    event = {};
    event.type = type;
    const auto x = static_cast<Sint32>(point.x);
    const auto y = static_cast<Sint32>(point.y);
    if (type == SDL_MOUSEMOTION) {
        event.motion.which = SDL_TOUCH_MOUSEID;
        event.motion.state = SDL_BUTTON_LMASK;
        event.motion.x = x;
        event.motion.y = y;
    } else {
        event.button.which = SDL_TOUCH_MOUSEID;
        event.button.button = SDL_BUTTON_LEFT;
        event.button.state = type == SDL_MOUSEBUTTONDOWN ? SDL_PRESSED : SDL_RELEASED;
        event.button.clicks = 1;
        event.button.x = x;
        event.button.y = y;
    }
}

bool TouchControls::PopPointer(SDL_Event& event) {
    if (next_ == queued_) return false;
    event = pending_[next_++];
    if (next_ == queued_) next_ = queued_ = 0;
    return true;
}

void TouchControls::Cancel() {
    if (pointer_) {
        Pointer(SDL_MOUSEMOTION, {-1.f, -1.f});
        Pointer(SDL_MOUSEBUTTONUP, {-1.f, -1.f});
    }
    pointer_.reset();
    stick_.reset();
    look_.reset();
    buttons_ = {};
    presses_ = {};
    movement_ = camera_ = {};
}

void TouchControls::MoveStick(TouchControlPoint point) {
    const float x = point.x - stickOrigin_.x, y = point.y - stickOrigin_.y;
    const float distance = std::hypot(x, y);
    const float radius = layout_.stickRadius;
    const float travel = .72f * radius;
    const float visualScale = distance > travel ? travel / distance : 1.f;
    knob_ = {stickCenter_.x + x * visualScale, stickCenter_.y + y * visualScale};
    const float strength = std::clamp(distance / travel, 0.f, 1.f);
    // The gameplay analog path already has a radial dead zone.
    movement_ = distance > 0.f ? TouchControlPoint{x / distance * strength, -y / distance * strength}
                               : TouchControlPoint{};
}

bool TouchControls::Handle(const SDL_Event& event, bool preferHudPointer) {
    const bool down = event.type == SDL_FINGERDOWN;
    const bool up = event.type == SDL_FINGERUP;
    if (!down && !up && event.type != SDL_FINGERMOTION) return false;
    if (layout_.width <= 0 || layout_.height <= 0) return true;
    const auto& touch = event.tfinger;
    if (!std::isfinite(touch.x) || !std::isfinite(touch.y)) return true;
    const TouchControlPoint point{
        std::clamp(touch.x * layout_.width, 0.f, static_cast<float>(layout_.width - 1)),
        std::clamp(touch.y * layout_.height, 0.f, static_cast<float>(layout_.height - 1))};

    if (stick_ && stick_->Matches(touch)) {
        if (up) { stick_.reset(); movement_ = {}; }
        else if (!down) MoveStick(point);
        return true;
    }
    for (auto& button : buttons_) {
        if (button && button->Matches(touch)) {
            if (up) button.reset();
            return true;
        }
    }
    if (look_ && look_->finger.Matches(touch)) {
        if (!down) {
            auto& gesture = *look_;
            if (!gesture.moved && Distance(point, gesture.start) > .08f * layout_.stickRadius)
                gesture.moved = true;
            if (gesture.moved) {
                camera_.x += point.x - gesture.last.x;
                camera_.y += point.y - gesture.last.y;
                gesture.last = point;
            } else if (up && !pointer_) {
                Pointer(SDL_MOUSEBUTTONDOWN, point);
                Pointer(SDL_MOUSEBUTTONUP, point);
            }
            if (up) look_.reset();
        }
        return true;
    }
    if (pointer_ && pointer_->Matches(touch)) {
        if (up) { Pointer(SDL_MOUSEBUTTONUP, point); pointer_.reset(); }
        else if (!down) Pointer(SDL_MOUSEMOTION, point);
        return true;
    }
    if (!down) return true;

    const Finger finger{touch.touchId, touch.fingerId};
    if(mode_==TouchControlMode::field && preferHudPointer){
        if(!pointer_){pointer_=finger;Pointer(SDL_MOUSEBUTTONDOWN,point);}
        return true;
    }
    if (mode_ != TouchControlMode::pointer) {
        const bool field = mode_ == TouchControlMode::field;
        for (std::size_t index = 0; index < buttons_.size(); ++index) {
            if(field ? (index!=0 && (index!=3 || !fieldJumpAvailable_)) : index==3)continue;
            if (Distance(point, layout_.buttonCenters[index]) <= 1.15f * layout_.buttonRadius) {
                if (!buttons_[index]) { buttons_[index] = finger; presses_[index] = true; }
                return true;
            }
        }
        const float scale = std::min(layout_.width, layout_.height);
        const auto origin = layout_.stickCenter;
        // Field input clears the minimap; combat input clears the party UI.
        const float safeX = point.x - insets_.left;
        const float bottom = layout_.height - insets_.bottom;
        if (safeX >= (field ? .32f : .08f) * scale && safeX <= (field ? .80f : .44f) * scale &&
            point.x < .45f * layout_.width && point.y >= bottom - .43f * scale &&
            point.y <= bottom - .08f * scale) {
            if (!stick_) {
                stick_ = finger;
                stickOrigin_ = point;
                stickCenter_ = {std::clamp(point.x, origin.x - .03f * scale, origin.x + .14f * scale),
                                std::clamp(point.y, origin.y - .13f * scale, origin.y + .07f * scale)};
                knob_ = stickCenter_;
            }
            return true;
        }
        // Keep the upper-right HUD buttons on the normal pointer path.
        if (field && point.x >= .5f * layout_.width &&
            !(point.x > layout_.width - .26f * scale && point.y < .30f * scale)) {
            if (!look_) look_ = Gesture{finger, point, point};
            return true;
        }
    }
    if (!pointer_) { pointer_ = finger; Pointer(SDL_MOUSEBUTTONDOWN, point); }
    return true;
}

TouchControlsVisual TouchControls::Visual() const {
    const auto center = stick_ ? stickCenter_ : layout_.stickCenter;
    TouchControlsVisual result{mode_ != TouchControlMode::pointer, stick_.has_value(), center,
                               stick_ ? knob_ : center, {}, mode_ == TouchControlMode::combat,
                               mode_==TouchControlMode::field && (fieldJumpAvailable_ || buttons_[3].has_value())};
    for (std::size_t index = 0; index < buttons_.size(); ++index) result.buttons[index] = buttons_[index].has_value();
    return result;
}

TouchControlPoint TouchControls::TakeCamera() { return std::exchange(camera_, {}); }
bool TouchControls::Held(TouchButton button) const { return buttons_[static_cast<std::size_t>(button)].has_value(); }
bool TouchControls::TakePress(TouchButton button) { return std::exchange(presses_[static_cast<std::size_t>(button)], false); }
} // namespace pal4::sdl_game
