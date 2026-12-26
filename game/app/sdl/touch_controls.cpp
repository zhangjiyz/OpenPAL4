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

#ifdef PAL4_IOS
void TouchControls::Configure(int width, int height, TouchControlMode mode, bool fieldJumpAvailable, TouchInsets insets) {
#else
void TouchControls::Configure(int width, int height, TouchControlMode mode, bool fieldJumpAvailable) {
#endif
    if (width <= 0 || height <= 0) mode = TouchControlMode::pointer;
    fieldJumpAvailable_=mode==TouchControlMode::field && fieldJumpAvailable;
#ifdef PAL4_IOS
    if (layout_.width == width && layout_.height == height && mode_ == mode && insets_ == insets) return;
    insets_ = insets;
#else
    if (layout_.width == width && layout_.height == height && mode_ == mode) return;
#endif
    Cancel();
    mode_ = mode;
    const float scale = static_cast<float>(std::min(width, height));
    const float buttonX = width - .245f * scale;
    const float buttonY = height - .250f * scale;
    const float pitch = (largerButtons_ ? .125f : .105f) * scale;
    layout_ = {width, height, .095f * scale, (largerButtons_ ? .055f : .045f) * scale,
               {{{buttonX, buttonY + pitch}, {buttonX + pitch, buttonY},
                 {buttonX - pitch, buttonY}, {buttonX, buttonY - pitch}}}};
    if(mode==TouchControlMode::field){
        layout_.buttonRadius=(largerButtons_ ? .06f : .052f)*scale;
        layout_.buttonCenters[0]={width-.16f*scale,height-.20f*scale};
        layout_.buttonCenters[3]={width-.30f*scale,height-.20f*scale};
    }
#ifdef PAL4_IOS
    // Keep the full SDL coordinate space for pointers and the floating stick.
    for (auto& center : layout_.buttonCenters) {
        center.x -= insets.right;
        center.y -= insets.bottom;
    }
#endif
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
    assistedButton_.reset();
    stick_.reset();
    look_.reset();
    center_ = {};
    pinchSpan_ = 0;
    distanceSteps_ = 0;
    buttons_ = {};
    presses_ = {};
    movement_ = camera_ = {};
}

void TouchControls::MoveStick(TouchControlPoint point) {
    const float x = point.x - stick_->start.x, y = point.y - stick_->start.y;
    const float distance = std::hypot(x, y);
    const float radius = layout_.stickRadius;
    const float travel = .72f * radius;
    const float visualScale = distance > travel ? travel / distance : 1.f;
    knob_ = {stick_->start.x + x * visualScale, stick_->start.y + y * visualScale};
    const float strength = std::clamp(distance / travel, 0.f, 1.f);
    // The gameplay analog path already has a radial dead zone.
    movement_ = distance > 0.f ? TouchControlPoint{x / distance * strength, -y / distance * strength}
                               : TouchControlPoint{};
}

bool TouchControls::Handle(const SDL_Event& event, bool preferHudPointer,
                           std::optional<TouchControlPoint> assistedButton) {
    const bool down = event.type == SDL_FINGERDOWN;
    const bool up = event.type == SDL_FINGERUP;
    if (!down && !up && event.type != SDL_FINGERMOTION) return false;
    if (layout_.width <= 0 || layout_.height <= 0) return true;
    const auto& touch = event.tfinger;
    if (!std::isfinite(touch.x) || !std::isfinite(touch.y)) return true;
    const TouchControlPoint point{
        std::clamp(touch.x * layout_.width, 0.f, static_cast<float>(layout_.width - 1)),
        std::clamp(touch.y * layout_.height, 0.f, static_cast<float>(layout_.height - 1))};

    if (stick_ && stick_->finger.Matches(touch)) {
        auto& gesture = *stick_;
        if (Distance(point, gesture.start) > .08f * layout_.stickRadius) gesture.moved = true;
        if (up) {
            // A left-side enemy or command can still be tapped. Once dragged,
            // even returning to the origin must never confirm a combat target.
            if (mode_ == TouchControlMode::combat && !gesture.moved && !pointer_) {
                Pointer(SDL_MOUSEBUTTONDOWN, gesture.start);
                Pointer(SDL_MOUSEBUTTONUP, point);
            }
            stick_.reset();
            movement_ = {};
        } else if (!down && gesture.moved) MoveStick(point);
        return true;
    }
    for (auto& button : buttons_) {
        if (button && button->Matches(touch)) {
            if (up) button.reset();
            return true;
        }
    }
    for (auto& contact : center_) {
        if (!contact || !contact->finger.Matches(touch)) continue;
        if (down) return true;
        contact->last = point;
        if (Distance(point, contact->start) > .08f * layout_.stickRadius) contact->moved = true;
        if (up) {
            SamplePinch();
            if (!contact->moved && !pointer_) {
                Pointer(SDL_MOUSEBUTTONDOWN, point);
                Pointer(SDL_MOUSEBUTTONUP, point);
            }
            contact.reset();
        }
        return true;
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
        // A slight finger tremor should not cancel a near miss, but a real
        // drag must be free to leave the button. Never retarget on release.
        if (assistedButton_ && Distance(point,pointerStart_)>.16f*layout_.stickRadius)
            assistedButton_.reset();
        const auto routed=assistedButton_.value_or(point);
        if (up) { Pointer(SDL_MOUSEBUTTONUP, routed); pointer_.reset(); assistedButton_.reset(); }
        else if (!down) Pointer(SDL_MOUSEMOTION, routed);
        return true;
    }
    if (!down) return true;

    const Finger finger{touch.touchId, touch.fingerId};
    if(mode_==TouchControlMode::field && preferHudPointer){
        if(!pointer_){
            pointer_=finger;
            // HUD contacts bypass MobileButtonTarget. Give them the same
            // small tremor tolerance without turning a real drag into a tap.
            if(largerButtons_){pointerStart_=point;assistedButton_=point;}
            Pointer(SDL_MOUSEBUTTONDOWN,point);
        }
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
    }
    // Overlay buttons are in front of the document, but a document button
    // (including its touch margin) takes precedence over movement gestures.
    if(assistedButton){
        if(!pointer_){
            pointer_=finger;
            pointerStart_=point;
            assistedButton_=assistedButton;
            Pointer(SDL_MOUSEBUTTONDOWN,*assistedButton);
        }
        return true;
    }
    if (mode_ != TouchControlMode::pointer) {
        const bool field = mode_ == TouchControlMode::field;
        const float scale = std::min(layout_.width, layout_.height);
        // Assign only on contact down. Crossing a zone never changes ownership.
        const float third = layout_.width / 3.f;
        if (point.x < (field ? third : .5f * layout_.width)) {
            if (stick_) return true;
            stick_ = Gesture{finger, point, point};
            knob_ = point;
            movement_ = {};
            return true;
        }
        if (field && point.x < 2.f * third) {
            auto& first = center_[0];
            auto& second = center_[1];
            if (!first && !second) {
                first = Gesture{finger, point, point};
            } else if (!first || !second) {
                auto& held = first ? first : second;
                if (held->finger.device != finger.device) return true;
                // Neither release is a tap, even if the span never changes.
                held->moved = true;
                pinchSpan_ = Distance(held->last, point);
                (first ? second : first) = Gesture{finger, point, point, true};
            }
            return true;
        }
        // Keep the upper-right HUD buttons on the normal pointer path.
        if (field && !(point.x > layout_.width - .26f * scale && point.y < .30f * scale)) {
            if (!look_) look_ = Gesture{finger, point, point};
            return true;
        }
    }
    if (!pointer_) { pointer_ = finger; Pointer(SDL_MOUSEBUTTONDOWN, point); }
    return true;
}

TouchControlsVisual TouchControls::Visual() const {
    const auto center = stick_ ? stick_->start : TouchControlPoint{};
    TouchControlsVisual result{mode_ != TouchControlMode::pointer, stick_.has_value(), center,
                               stick_ ? knob_ : center, {}, mode_ == TouchControlMode::combat,
                               mode_==TouchControlMode::field && (fieldJumpAvailable_ || buttons_[3].has_value())};
    for (std::size_t index = 0; index < buttons_.size(); ++index) result.buttons[index] = buttons_[index].has_value();
    return result;
}

TouchControlPoint TouchControls::TakeCamera() { return std::exchange(camera_, {}); }
void TouchControls::SamplePinch() {
    if (!center_[0] || !center_[1]) return;
    // Sample both endpoints together, not between the two SDL motion events
    // of a translation. Preserve sub-step travel until the next camera tick.
    const float span = Distance(center_[0]->last, center_[1]->last);
    const float stride = .10f * std::min(layout_.width, layout_.height);
    const int steps = static_cast<int>((pinchSpan_ - span) / stride);
    pinchSpan_ -= steps * stride;
    distanceSteps_ = std::clamp(distanceSteps_ + steps, -4, 4);
}
int TouchControls::TakeDistanceSteps() {
    SamplePinch();
    return std::exchange(distanceSteps_, 0);
}
bool TouchControls::Held(TouchButton button) const { return buttons_[static_cast<std::size_t>(button)].has_value(); }
bool TouchControls::TakePress(TouchButton button) { return std::exchange(presses_[static_cast<std::size_t>(button)], false); }
} // namespace pal4::sdl_game
