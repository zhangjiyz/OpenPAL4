#include "ui/rmlui/rmlui_touch_controls.h"
#include <RmlUi/Core.h>
#include <RmlUi/Core/ElementInstancer.h>
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <iterator>
#include <numbers>
#include <stdexcept>
#include <string>
#include <utility>

namespace pal4::sdl_game {
namespace {
constexpr const char* markup=R"RML(<rml><head><style>
body { margin:0; width:100%; height:100%; pointer-events:none; }
.touch-circle { position:absolute; box-sizing:border-box; pointer-events:none; }
stick-canvas { position:absolute; left:0; top:0; width:100%; height:100%; pointer-events:none; }
.touch-button { background-color:#263b435c; border:2px #d8eee2a8; }
.touch-button.pressed { background-color:#b9ded5b8; border-color:#f5fff2eb; }
.touch-label { position:absolute; left:0; top:0; width:100%; height:100%;
    font-family:pal4-system; color:#f2fff2e8; text-align:center; pointer-events:none; }
.touch-button.pressed .touch-label { color:#244c45ff; }
</style></head><body>
<div id="touch-a" class="touch-circle touch-button"><span class="touch-label">A</span></div>
<div id="touch-b" class="touch-circle touch-button"><span class="touch-label">B</span></div>
<div id="touch-x" class="touch-circle touch-button"><span class="touch-label">X</span></div>
<div id="touch-y" class="touch-circle touch-button"><span class="touch-label">Y</span></div>
</body></rml>)RML";
std::string Px(float value){return std::to_string(value)+"px";}
void Circle(Rml::Element& element,float x,float y,float radius){
    element.SetProperty("left",Px(x-radius));element.SetProperty("top",Px(y-radius));
    element.SetProperty("width",Px(radius*2));element.SetProperty("height",Px(radius*2));
    element.SetProperty("border-radius",Px(radius));
}
bool Valid(TouchControlPoint p){return std::isfinite(p.x)&&std::isfinite(p.y);}

// Interpolate premultiplied colours across narrow concentric bands. Even on
// a single-sample UI target both sides of each outline have a soft edge.
struct Band { float radius; Rml::Colourb color; };
Rml::Mesh Disc(std::initializer_list<Band> bands){
    constexpr int segments=96;
    Rml::Mesh mesh;
    mesh.vertices.reserve(1+segments*bands.size());
    mesh.indices.reserve(6*segments*bands.size());
    mesh.vertices.push_back({{0,0},bands.begin()->color.ToPremultiplied(),{}});
    for(int i=0;i<segments;++i){
        const float angle=i*(2.f*std::numbers::pi_v<float>/segments);
        const Rml::Vector2f direction{std::cos(angle),std::sin(angle)};
        for(const auto& band:bands)
            mesh.vertices.push_back({direction*band.radius,band.color.ToPremultiplied(),{}});
    }
    const int stride=static_cast<int>(bands.size());
    for(int i=0;i<segments;++i){
        const int a=1+i*stride,b=1+((i+1)%segments)*stride;
        mesh.indices.insert(mesh.indices.end(),{0,a,b});
        for(int j=1;j<stride;++j)
            mesh.indices.insert(mesh.indices.end(),{a+j-1,a+j,b+j,b+j,b+j-1,a+j-1});
    }
    return mesh;
}
}

class TouchControlsView::StickCanvas final:public Rml::Element {
public:
    explicit StickCanvas(const Rml::String& tag):Rml::Element(tag){}
    void Sync(const TouchControlsVisual& visual,float sx,float sy,float radius){
        active_=visual.stickActive;
        if(!active_)return;
        center_={visual.stickCenter.x*sx,visual.stickCenter.y*sy};
        knob_={visual.stickKnob.x*sx,visual.stickKnob.y*sy};
        radius_=radius;
    }
    void OnRender() override {
        if(!active_)return;
        auto* render=GetRenderManager();
        if(!render)return;
        // Dragging only changes the two draw translations, not DOM layout
        // or geometry. Keep the meshes across releases and mode changes.
        if(!base_ || !cap_ || cachedRadius_!=radius_){
            const float r=radius_,inner=.72f*r,cap=.38f*r;
            const float aa=std::min(.75f,.035f*r);
            const float stroke=std::max(2*aa,.025f*r);
            const Rml::Colourb fill{33,57,68,85},line{114,148,145,137},rim{194,231,227,155};
            const Rml::Colourb button{225,244,231,160},edge{245,255,241,210},clear{0,0,0,0};
            base_=render->MakeGeometry(Disc({
                {inner-stroke*.5f-aa,fill},{inner-stroke*.5f+aa,line},
                {inner+stroke*.5f-aa,line},{inner+stroke*.5f+aa,fill},
                {r-stroke-aa,fill},{r-stroke+aa,rim},{r-aa,rim},{r+aa,clear}}));
            cap_=render->MakeGeometry(Disc({
                {cap-stroke-aa,button},{cap-stroke+aa,edge},{cap-aa,edge},{cap+aa,clear}}));
            cachedRadius_=r;
        }
        base_.Render(center_);
        cap_.Render(knob_);
    }
private:
    Rml::Geometry base_,cap_;
    Rml::Vector2f center_{},knob_{};
    float radius_{},cachedRadius_{};
    bool active_{};
};

TouchControlsView::TouchControlsView(Rml::Context& context):context_(context){
    document_=context_.LoadDocumentFromMemory(markup);
    if(!document_)throw std::runtime_error("cannot create touch control document");
    try{
        static Rml::ElementInstancerGeneric<StickCanvas> instancer;
        auto canvas=instancer.InstanceElement(document_,"stick-canvas",{});
        canvas->SetInstancer(&instancer);
        stick_=static_cast<StickCanvas*>(document_->InsertBefore(std::move(canvas),document_->GetChild(0)));
        const char* ids[]{"touch-a","touch-b","touch-x","touch-y"};
        for(unsigned i=0;i<4;++i)buttons_[i]=document_->GetElementById(ids[i]);
        if(!stick_||std::any_of(std::begin(buttons_),std::end(buttons_),[](auto* e){return !e;}))
            throw std::runtime_error("incomplete touch control document");
        document_->SetProperty("pointer-events","none");document_->Hide();
    }catch(...){document_->Close();document_=nullptr;throw;}
}
TouchControlsView::~TouchControlsView(){if(document_)document_->Close();}
void TouchControlsView::Sync(const TouchControlsLayout& layout,const TouchControlsVisual& visual){
    if(!visual.visible){if(shown_){document_->Hide();shown_=false;}return;}
    const auto viewport=context_.GetDimensions();
    if(layout.width<=0||layout.height<=0||viewport.x<=0||viewport.y<=0||
       !std::isfinite(layout.stickRadius)||!std::isfinite(layout.buttonRadius)||
       layout.stickRadius<=0||layout.buttonRadius<=0||
       (visual.stickActive&&(!Valid(visual.stickCenter)||!Valid(visual.stickKnob)))||
       !std::all_of(layout.buttonCenters.begin(),layout.buttonCenters.end(),Valid)){
        if(shown_){document_->Hide();shown_=false;}return;
    }
    const float sx=float(viewport.x)/layout.width,sy=float(viewport.y)/layout.height;
    const float scale=std::min(sx,sy);
    stick_->Sync(visual,sx,sy,layout.stickRadius*scale);
    if(shown_ && viewport.x==lastWidth_ && viewport.y==lastHeight_ && layout==lastLayout_ &&
       visual.buttons==lastVisual_.buttons && visual.combat==lastVisual_.combat &&
       visual.fieldJumpVisible==lastVisual_.fieldJumpVisible){
        document_->PullToFront();
        return;
    }
    const bool changedMode=!shown_ || lastVisual_.combat!=visual.combat;
    lastLayout_=layout;lastVisual_=visual;lastWidth_=viewport.x;lastHeight_=viewport.y;
    for(unsigned i=0;i<4;++i){
        const auto& p=layout.buttonCenters[i];const float radius=layout.buttonRadius*scale;
        Circle(*buttons_[i],p.x*sx,p.y*sy,radius);buttons_[i]->SetClass("pressed",visual.buttons[i]);
        if(auto* label=buttons_[i]->QuerySelector(".touch-label")){
            if(changedMode && i==0)label->SetInnerRML(visual.combat?"A":"&#x4EA4;&#x4E92;");
            if(changedMode && i==3)label->SetInnerRML("&#x8DF3;&#x8DC3;");
            label->SetProperty("font-size",Px(radius*.82f));label->SetProperty("line-height",Px(radius*2));
        }
    }
    buttons_[1]->SetProperty("display",visual.combat?"block":"none");
    buttons_[2]->SetProperty("display",visual.combat?"block":"none");
    buttons_[3]->SetProperty("display",visual.fieldJumpVisible?"block":"none");
    if(!shown_){document_->Show(Rml::ModalFlag::None,Rml::FocusFlag::None);shown_=true;}
    // Other game HUD documents can be brought forward between frames.
    document_->PullToFront();
}
}
