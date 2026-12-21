#pragma once
#include "ui/game/system_menu_view.h"
#include "ui/game/dialog_assets.h"
#include "ui/rmlui/views/session.h"
#include "mobile_scroll_controls.h"
namespace pal4::rmlui {
inline constexpr std::array<const char*,10> SystemOptionNames{"BtnSeq1","BtnSeq2","BtnSeq3","BtnClip1","BtnClip2","BtnAuto1","BtnAuto2","BtnAuto3","BtnIntro1","BtnIntro2"};
inline constexpr std::array<const char*,2> SystemSliderNames{"ScroolAudio1","ScroolAudio2"};
class SystemOptionsPanel {
    Rml::Context& context_;Session& session_;portable::DialogAssets& assets_;portable::SystemMenuSnapshot& state_;
    struct Skin{portable::UiImage container,normal,highlight;};std::array<Skin,2> skins_;
    std::function<void(unsigned,float,bool)> changed_;float x_{},y_{},drag_offset_{};int drag_{-1},hot_{-1};bool dirty_{true};
    std::array<float,4> Box(unsigned);
    detail::AudioSliderGeometry Geometry(unsigned);
    void Change(unsigned,float);
public:
    SystemOptionsPanel(Rml::Context&,Session&,portable::DialogAssets&,portable::SystemMenuSnapshot&);
    void Bind(std::function<void(unsigned,float,bool)>);
    void Open();
    void Build();
    void Dirty(){dirty_=true;}
    void Move(float,float);
    bool Down();bool Up();void Cancel();
    std::array<float,4> DesignBox(unsigned);
    std::array<float,4> Thumb(unsigned);
};
}
