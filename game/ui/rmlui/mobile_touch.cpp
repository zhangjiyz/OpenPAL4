#include "mobile_touch.h"
#include "mobile_ui.h"
#include "views/viewport.h"
#include <RmlUi/Core.h>
#include <algorithm>
#include <cmath>
#include <limits>

namespace pal4::rmlui {
namespace {
bool Button(const Rml::Element& e){
    return e.GetTagName()=="button" || e.IsClassSet("button") ||
           e.IsClassSet("select") || e.GetAttribute<Rml::String>("type","")=="checkbox";
}
bool OwnedBy(Rml::Element* hit,Rml::Element* button){
    for(;hit;hit=hit->GetParentNode())if(hit==button)return true;
    return false;
}
bool ManualControl(const Rml::Element& e){
    // The custom list views remove the stock .list class, and manual sliders
    // replace the input tag. Their source widget type survives both changes.
    const auto type=e.GetAttribute<Rml::String>("data-type","");
    return type.ends_with("MultiColumnList") || type.ends_with("Editbox") ||
           type.ends_with("Scrollbar") || type.ends_with("Slider");
}
float Inside(float v,float start,float span,float inset){
    inset=std::min(span*.5f,inset);
    return std::clamp(v,start+inset,start+span-inset);
}
}

std::optional<sdl_game::TouchControlPoint> MobileButtonTarget(
    Rml::Context& context,const sdl_game::TouchControlsLayout& layout,sdl_game::TouchControlPoint finger){
    if(!MobileUiEnabled() || layout.width<=0 || layout.height<=0 ||
       !std::isfinite(finger.x) || !std::isfinite(finger.y))return {};
    const auto size=context.GetDimensions();
    if(size.x<=0 || size.y<=0)return {};
    const float sx=float(size.x)/layout.width, sy=float(size.y)/layout.height;
    const float scale=UiViewport(size.x,size.y).Scale();
    const Rml::Vector2f pos{finger.x*sx,finger.y*sy};
    auto* hit=context.GetElementAtPoint(pos);
    // An exact contact (including a disabled button, list row or slider)
    // belongs to that control. Never redirect through it into another page.
    for(auto* e=hit;e;e=e->GetParentNode()){
        if(Button(*e)){
            // SDL dispatches integer touch coordinates, then Rml's mouse
            // handler truncates the scaled coordinates again. A press just
            // inside a fractional edge can otherwise miss the same button.
            const auto landing=[&](sdl_game::TouchControlPoint point){
                return Rml::Vector2f{std::floor(std::floor(point.x)*sx),std::floor(std::floor(point.y)*sy)};
            };
            if(OwnedBy(context.GetElementAtPoint(landing(finger)),e))return finger;
            const auto p=e->GetAbsoluteOffset(Rml::BoxArea::Border);
            const auto extent=e->GetBox().GetSize(Rml::BoxArea::Border);
            const sdl_game::TouchControlPoint corrected{
                Inside(pos.x,p.x,extent.x,1.f+sx)/sx,
                Inside(pos.y,p.y,extent.y,1.f+sy)/sy};
            if(OwnedBy(context.GetElementAtPoint(landing(corrected)),e))return corrected;
            return finger;
        }
        if(e->IsClassSet("list") || e->IsClassSet("slider") || e->HasAttribute("data-row") ||
           e->GetTagName()=="input" || e->GetTagName()=="textarea" || ManualControl(*e))return {};
    }
    Rml::ElementList buttons;
    const auto* owner=hit?hit->GetOwnerDocument():nullptr;
    float best=std::numeric_limits<float>::infinity();
    bool ambiguous=false;
    Rml::Vector2f target{};
    for(int i=context.GetNumDocuments()-1;i>=0;--i){
        auto* doc=context.GetDocument(i);
        if(!doc || !doc->IsVisible() || (owner && doc!=owner))continue;
        buttons.clear();
        doc->QuerySelectorAll(buttons,"button, .button, .select, input[type=checkbox]");
        for(auto* e:buttons){
            if(!e->IsVisible(true) || e->IsPseudoClassSet("disabled") || e->HasAttribute("disabled") ||
               e->IsClassSet("row") || e->HasAttribute("data-row"))continue;
            const auto p=e->GetAbsoluteOffset(Rml::BoxArea::Border);
            const auto extent=e->GetBox().GetSize(Rml::BoxArea::Border);
            if(extent.x<1 || extent.y<1)continue;
            // Grow only small dimensions towards 64 design units. A large
            // background or full-width list never acquires a huge hit halo.
            const float dx=std::max({p.x-pos.x,0.f,pos.x-p.x-extent.x});
            const float dy=std::max({p.y-pos.y,0.f,pos.y-p.y-extent.y});
            if(dx>std::clamp((64*scale-extent.x)*.5f,0.f,20*scale) ||
               dy>std::clamp((64*scale-extent.y)*.5f,0.f,20*scale))continue;
            const float distance=std::hypot(dx,dy);
            if(distance>20*scale || distance>best+.5f*scale)continue;
            const Rml::Vector2f point{Inside(pos.x,p.x,extent.x,5*scale),Inside(pos.y,p.y,extent.y,5*scale)};
            // Check actual stacking, clipping and pointer-events at the landing
            // point. Do not click a covered or transparent widget by its box.
            if(!OwnedBy(context.GetElementAtPoint(point),e))continue;
            if(std::abs(best-distance)<=.5f*scale){ambiguous=true;continue;}
            best=distance;
            target=point;
            ambiguous=false;
        }
        if(doc->IsModal())break;
    }
    if(ambiguous || !std::isfinite(best))return {};
    return sdl_game::TouchControlPoint{target.x/sx,target.y/sy};
}
}
