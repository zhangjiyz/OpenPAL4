#pragma once

#include "ui/game/control_page_view.h"
#include <array>
#include <functional>
#include <memory>

namespace Rml { class Context; }
namespace pal4::portable { class CombatCommandSelection; class CombatActorRegistry; }
namespace pal4::sdl_game {

// Rendering and input transport for original Combat layouts. The caller owns
// actual battle commands and must bind each visible page before accepting input.
class RmlCombatPages final {
public:
    enum class Page : unsigned { main, action, role, ending };
    using Input = std::function<void(const portable::ControlPointerEvent&)>;
    RmlCombatPages(Rml::Context&,const std::string& assets,portable::UiReader);
    ~RmlCombatPages();
    void Bind(Page,Input);
    void BindFeedback(std::function<void(SoundEvent)>);
    // Dispatches the original Attack command through the live actor registry;
    // all other Action controls remain the caller's responsibility.
    void BindAction(portable::CombatCommandSelection&,portable::CombatActorRegistry&,
                    std::function<std::optional<std::uint32_t>()> actor,Input other);
    portable::ControlPageView& View(Page);
    std::shared_ptr<portable::ControlPageView> RetainView(Page);
#ifdef PAL4_ANDROID_DUAL_SCREEN
    std::shared_ptr<portable::ControlPageView> SecondaryModal() const { return modal_; }
    void SecondaryAction(const portable::ControlPointerEvent& event);
#endif
    void SetVisible(Page,bool);
    // Read-only target hint; zero clears selection. Does not acquire input or a modal.
    void ShowMonsterInfo(const portable::CombatActorRegistry&,std::uint32_t target);
    void SetModal(std::shared_ptr<portable::ControlPageView>);
    void Draw(float elapsed);
    void PointerMove(float x,float y);
    bool PointerDown();
    bool PointerUp();
    void PointerCancel();
    bool ScrollModal(float steps);
private:
    static std::size_t Index(Page);
    std::array<std::shared_ptr<portable::ControlPageView>,4> pages_;
    std::array<Input,4> inputs_;
    std::function<void(SoundEvent)> feedback_;
    std::shared_ptr<portable::ControlPageView> modal_;
    std::optional<std::size_t> hovered_,captured_;
    std::optional<std::int32_t> monsterInfoRecord_;
    bool modalCaptured_{};
};
}
