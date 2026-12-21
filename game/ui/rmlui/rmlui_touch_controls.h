#pragma once

#include "../game/touch_controls_layout.h"

namespace Rml { class Context; class Element; class ElementDocument; }
namespace pal4::sdl_game {

// Game-thread view. Destroy it before its Rml::Context/HostRuntime.
// Sync changes only a pointer-transparent document; the caller renders the
// existing context once, after syncing this view with the input router.
class TouchControlsView final {
public:
    explicit TouchControlsView(Rml::Context& context);
    ~TouchControlsView();
    TouchControlsView(const TouchControlsView&)=delete;
    TouchControlsView& operator=(const TouchControlsView&)=delete;
    void Sync(const TouchControlsLayout& layout,const TouchControlsVisual& visual);
private:
    Rml::Context& context_;
    Rml::ElementDocument* document_{};
    class StickCanvas;
    StickCanvas* stick_{};
    Rml::Element* buttons_[4]{};
    TouchControlsLayout lastLayout_;
    TouchControlsVisual lastVisual_;
    int lastWidth_{}, lastHeight_{};
    bool shown_{};
};
}
