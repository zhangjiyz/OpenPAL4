#pragma once
#include "ui/game/hud_layout.h"

#include "ui/game/dialog_assets.h"
#include <memory>

namespace Rml { class Context; }
namespace pal4::portable { struct ChapterHost; class ControlPageView; }

namespace pal4::sdl_game {

// The marker page shares minimap.xml but presents only the two skill controls.
HudCorner LayoutSceneSkillPane(portable::ControlPageView&,HudLayoutMode,int width,int height);
void BindSceneSkillButton(portable::ControlPageView&,portable::DialogAssets&,std::uint32_t role);

class RmlSceneHudMovement final {
public:
    RmlSceneHudMovement(portable::ChapterHost&, Rml::Context&, const std::string&, portable::UiReader);
    ~RmlSceneHudMovement();
    HudCorner SyncLayout(HudLayoutMode);
    void Sync();
    void Draw(float elapsed);
    void Hide();
    void HideMinimapIfBlocked();
    bool ToggleMinimap();
    bool MinimapVisible() const;
    std::array<float,2> MinimapButtonCenter() const;
    bool PlaceMarker();
    bool UseSkill();
    void PointerMove(float x, float y
#if defined(__ANDROID__) || defined(PAL4_IOS)
        , bool androidTouch=false
#endif
    );
#if defined(__ANDROID__) || defined(PAL4_IOS)
    bool PrefersTouchPointer(float x,float y);
#endif
    bool PointerDown();
    bool PointerUp();
    void PointerCancel();
    bool TakeSystemRequest();
    bool TakeHelpRequest();
    void SetHelpAvailable(bool);
    bool SystemButtonInteractive() const;
    std::array<float,2> SystemButtonCenter() const;
    std::array<float,2> HelpButtonCenter() const;
    std::array<float,2> MarkerButtonCenter() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
