#include "rmlui_scene_minimap.h"

#include "core/scene/minimap_scene_ui_actions.h"
#include "core/scene/minimap_icon_object.h"
#include "core/session/game_session.h"
#include "core/base/frame_profile.h"
#include "ui/game/minimap.h"
#include "ui/rmlui/views/session.h"
#include "ui/rmlui/views/viewport.h"
#include <RmlUi/Core.h>
#include <RmlUi/Core/ElementInstancer.h>
#include <RmlUi/Core/MeshUtilities.h>
#include <algorithm>
#include <bit>
#include <cmath>
#include <map>
#include <numbers>
#include <stdexcept>
#include <utility>
#include <vector>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace pal4::sdl_game {
namespace {

constexpr std::string_view page="minimap";
constexpr std::uint32_t owner=1, image=2, manager=3;

void PreparePixels(std::vector<std::uint8_t>& pixels, bool alpha) {
    if (!alpha) {
        for (std::size_t i=3; i<pixels.size(); i+=4) pixels[i]=255;
        return;
    }

    std::size_t i=0;
#if defined(__ARM_NEON)
    // Rounded division by 255 for every byte-channel product, including
    // the original exploration mask's partially revealed pixels.
    const auto half=vdupq_n_u16(128);
    const auto premultiply=[half](uint8x8_t channel,uint8x8_t opacity) {
        const auto scaled=vaddq_u16(vmull_u8(channel,opacity),half);
        return vaddhn_u16(scaled,vshrq_n_u16(scaled,8));
    };
    for (; i+64<=pixels.size(); i+=64) {
        auto lanes=vld4q_u8(pixels.data()+i);
        const auto opacity=lanes.val[3];
        for (unsigned channel=0; channel<3; ++channel) {
            const auto component=lanes.val[channel];
            lanes.val[channel]=vcombine_u8(
                premultiply(vget_low_u8(component),vget_low_u8(opacity)),
                premultiply(vget_high_u8(component),vget_high_u8(opacity)));
        }
        vst4q_u8(pixels.data()+i,lanes);
    }
#endif
    for (; i<pixels.size(); i+=4) {
        const auto opacity=pixels[i+3];
        if (opacity==255) continue;
        for (unsigned channel=0; channel<3; ++channel)
            pixels[i+channel]=static_cast<std::uint8_t>((pixels[i+channel]*opacity+127)/255);
    }
}

Rml::CallbackTexture MakeTexture(Rml::RenderManager& render, const portable::Texture& source, bool alpha) {
    auto pixels=[&] {
        portable::profile::Scope prepare("hud.minimap.prepare_pixels");
        auto prepared=source.rgba;
        PreparePixels(prepared,alpha);
        return prepared;
    }();
    const Rml::Vector2i size{int(source.width),int(source.height)};
    return render.MakeCallbackTexture([pixels=std::move(pixels),size](const Rml::CallbackTextureInterface& target) {
        portable::profile::Scope generate("hud.minimap.texture_generate");
        return target.GenerateTexture(pixels,size);
    });
}

class MinimapCanvas final : public Rml::Element {
public:
    explicit MinimapCanvas(const Rml::String& tag):Rml::Element(tag) {}

    void Bind(portable::SceneMinimap* source) {
        if (source==source_) return;
        source_=source;
        background_={};
        marker_={};
        icons_.clear();
        revision_=0;
    }

    void OnRender() override {
        if (!source_ || !active) return;
        portable::profile::Scope stage("hud.minimap.render");
        auto* render=GetRenderManager();
        const auto area=GetBox().GetSize(Rml::BoxArea::Content);
        if (!render || area.x<1 || area.y<1) return;
        const auto offset=GetAbsoluteOffset(Rml::BoxArea::Content);
        const Rml::Vector2i first{int(std::nearbyint(offset.x)),int(std::nearbyint(offset.y))};
        const Rml::Vector2i last{int(std::nearbyint(offset.x+area.x)),int(std::nearbyint(offset.y+area.y))};
        if (last.x<=first.x || last.y<=first.y) return;
        const Rml::Vector2f size{float(last.x-first.x),float(last.y-first.y)};
        source_->ConfigureViewport(unsigned(last.x-first.x),unsigned(last.y-first.y));
        const auto* viewport=source_->ViewportImage();
        if (!viewport) return;
        const auto revision=source_->ViewportRevision();
        if (!background_ || revision_!=revision) {
            portable::profile::Scope update("hud.minimap.texture_update");
            background_=MakeTexture(*render,*viewport,source_->ViewportHasAlpha());
            revision_=revision;
        }
        if (!map_quad_ || map_size_!=size) {
            Rml::Mesh mesh;
            Rml::MeshUtilities::GenerateQuad(mesh,{},size,{255,255,255,255},{0,0},{1,1});
            map_quad_=render->MakeGeometry(std::move(mesh));
            map_size_=size;
        }
        const Rml::Vector2f origin{float(first.x),float(first.y)};
        map_quad_.Render(origin,background_);
        const auto& player=source_->Player();
        const auto* sprite=source_->PlayerImage();
        if (!player.valid || !sprite) return;
        if (!marker_) marker_=MakeTexture(*render,*sprite,true);
        const auto region=source_->ViewportRegion();
        const Rml::Vector2f marker_size{float(sprite->width),float(sprite->height)};
        const Rml::Vector2f center{float(player.left-region[0])+marker_size.x*.5f,
                                  float(player.top-region[1])+marker_size.y*.5f};
        if (!marker_quad_ || marker_size_!=marker_size || angles_!=player.direction_bits) {
            Rml::Mesh mesh;
            Rml::MeshUtilities::GenerateQuad(mesh,marker_size*-.5f,marker_size,{255,255,255,255},{0,0},{1,1});
            const auto rotation=[&](unsigned i) {
                const float angle=std::bit_cast<float>(player.direction_bits[i])*std::numbers::pi_v<float>/180.f;
                return std::array{std::cos(angle),std::sin(angle)};
            };
            const auto [cx,sx]=rotation(0);
            const auto [cy,sy]=rotation(1);
            const auto [cz,sz]=rotation(2);
            // Original marker rotates around its center in world X/Z.
            for (auto& vertex:mesh.vertices) {
                const float x=vertex.position.x,z=vertex.position.y;
                const float rotated_x=x*cy+z*cx*sy;
                vertex.position={rotated_x*cz+z*sx*sz,-x*sy+z*cx*cy};
            }
            marker_quad_=render->MakeGeometry(std::move(mesh));
            marker_size_=marker_size;
            angles_=player.direction_bits;
        }
        const auto previous=render->GetScissorRegion();
        auto clip=Rml::Rectanglei::FromCorners(first,last);
        if (previous.Valid()) clip=clip.Intersect(previous);
        struct RestoreClip {
            Rml::RenderManager& render;
            Rml::Rectanglei clip;
            ~RestoreClip() { render.SetScissorRegion(clip); }
        } restore{*render,previous};
        render->SetScissorRegion(clip);
        // Ordinary object markers (including shops) and discovered treasure
        // use the same grid coordinates, clipping and fade. Draw player last.
        if(!source_->Icons().empty()){
            struct Converter final:pal4::IMinimapIconFloatConverter{
                std::int32_t FloatToInt(double value)override{return static_cast<std::int32_t>(std::nearbyint(value));}
            } converter;
            for(const auto& item:source_->Icons()){
                const auto* icon=source_->IconImage(item.image);
                if(!icon)continue;
                pal4::MinimapIconState state;state.WriteDword(0u,255u);state.WriteDword(0x20u,1u);
                state.WriteDword(0x2cu,icon->width);state.WriteDword(0x30u,icon->height);
                (void)pal4::MinimapIconObject::SetCenteredCoordinates(state,item.x,item.y);
                if(!pal4::MinimapIconObject::FitsWithin(state,region))continue;
                const auto alpha=std::clamp(pal4::MinimapIconObject::CalculateClipAlpha(state,region,converter),0,255);
                if(!alpha)continue;
                const auto x=std::bit_cast<std::int32_t>(state.ReadDword(0x24u))-region[0];
                const auto y=std::bit_cast<std::int32_t>(state.ReadDword(0x28u))-region[1];
                auto& cached=icons_[item.image];
                if(!cached.texture)cached.texture=MakeTexture(*render,*icon,true);
                const auto opacity=static_cast<std::uint8_t>(alpha);
                if(!cached.quad || cached.opacity!=opacity){
                    Rml::Mesh mesh;
                    Rml::MeshUtilities::GenerateQuad(mesh,{},Rml::Vector2f{float(icon->width),float(icon->height)},
                        {opacity,opacity,opacity,opacity},{0,0},{1,1});
                    cached.quad=render->MakeGeometry(std::move(mesh));
                    cached.opacity=opacity;
                }
                cached.quad.Render(origin+Rml::Vector2f{float(x),float(y)},cached.texture);
            }
        }
        marker_quad_.Render(origin+center,marker_);
    }

    bool active{};

private:
    portable::SceneMinimap* source_{};
    std::uint64_t revision_{};
    struct Icon { Rml::CallbackTexture texture; Rml::Geometry quad; std::uint8_t opacity{}; };
    std::map<std::string,Icon> icons_;
    Rml::CallbackTexture background_,marker_;
    Rml::Geometry map_quad_,marker_quad_;
    Rml::Vector2f map_size_,marker_size_;
    std::array<std::uint32_t,3> angles_{};
};

}

struct RmlSceneMinimap::Impl final : IMinimapSceneUiToggleRuntime {
    portable::ChapterHost& host;
    Rml::Context& context;
    std::string assets;
    rmlui::Session session;
    MinimapSceneUiState state;
    MinimapCanvas* canvas{};
    Rml::Element* rim{};
    std::string title;
    bool shown{};
    HudLayoutMode layout{HudLayoutMode::Classic};

    // Override only this live document, including on already installed UI packs.
    // Removing the overrides restores the authored PC styles and the bottom anchor.
    void ApplyLayout() {
        const auto style=[&](Rml::Element& element,const char* property,const char* value){
            if(layout==HudLayoutMode::VirtualPad)element.SetProperty(property,value);
            else element.RemoveProperty(property);
        };
        auto& root=session.Element(page,"Root");
        style(root,"top","0dp");
        style(root,"bottom","auto");
        style(session.Element(page,"zhuoxia1"),"top","0dp");
        // Mirror the ornamental plate only. The compass face, north glyph,
        // scene text, map canvas and input rectangles remain upright.
        auto& plate=session.Element(page,"zuoxia1");
        if(auto* sprite=plate.QuerySelector(".sprite.normal")){
            style(*sprite,"transform","scaleY(-1)");
            // The source plate contains part of the legacy north glyph in its
            // first rows. Do not show it upside down below the live compass.
            style(*sprite,"height","50dp");
            if(layout==HudLayoutMode::VirtualPad)sprite->SetAttribute("rect",Rml::String("0 9 229 50"));
            else sprite->RemoveAttribute("rect");
            // Retain the curved, unlettered left end of those nine rows.
            if(!rim && layout==HudLayoutMode::VirtualPad){
                auto end=session.Document(page).CreateElement("img");
                end->SetAttribute("src",sprite->GetAttribute<Rml::String>("src",""));
                end->SetAttribute("rect",Rml::String("0 0 32 9"));
                end->SetProperty("position","absolute");
                end->SetProperty("left","0dp");
                end->SetProperty("top","50dp");
                end->SetProperty("width","32dp");
                end->SetProperty("height","9dp");
                end->SetProperty("transform","scaleY(-1)");
                end->SetProperty("pointer-events","none");
                rim=plate.InsertBefore(std::move(end),sprite);
            }
            if(rim)rim->SetProperty("display",layout==HudLayoutMode::VirtualPad?"block":"none");
        }
        // Mirror the original 37+16 title and 176dp map within their 59/203dp parents.
        style(session.Element(page,"StaticScene"),"top","6dp");
        style(session.Element(page,"ImgMinimap"),"top","27dp");
        // In the original layout the compass hides the bottom strip. Align
        // stretched frame sprites to their boxes rather than the text baseline.
        Rml::ElementList strips;
        session.Element(page,"ImgMinimap").QuerySelectorAll(strips,".frame-image");
        for(auto* strip:strips)style(*strip,"vertical-align","top");
    }

    std::array<float,4> Bounds(const char* control) {
        const auto dimensions=context.GetDimensions();
        auto& element=session.Element(page,control);
        const auto offset=element.GetAbsoluteOffset(Rml::BoxArea::Border);
        const auto size=element.GetBox().GetSize(Rml::BoxArea::Border);
        return rmlui::UiViewport(dimensions.x,dimensions.y).ToSourceRectangle(offset.x,offset.y,size.x,size.y);
    }
    void UpdateHitBoxes() {
        const auto dimensions=context.GetDimensions();
        session.Resize(dimensions.x,dimensions.y);
        context.Update();
    }

    Impl(portable::ChapterHost& chapter, Rml::Context& shared, std::string path)
        :host(chapter),context(shared),assets(std::move(path)),session(context) {
        state.WriteWord(0x54u,image);
        state.WriteByte(0xf5u,1u);
    }

    void Open() {
        if (canvas) return;
        const auto dimensions=context.GetDimensions();
        session.Resize(dimensions.x,dimensions.y);
        session.Open(std::string(page),assets+"/layouts/minimap.rml");
        try {
            auto& frame=session.Element(page,"ImgMinimap");
            static Rml::ElementInstancerGeneric<MinimapCanvas> instancer;
            auto child=instancer.InstanceElement(&frame,"minimap-canvas",{});
            child->SetInstancer(&instancer);
            child->SetProperty("position","absolute");
            child->SetProperty("left","2dp");child->SetProperty("top","2dp");
            child->SetProperty("right","1dp");child->SetProperty("bottom","1dp");
            child->SetProperty("background-color","black");
            child->SetProperty("overflow","hidden");
            child->SetProperty("pointer-events","none");
            auto* inserted=static_cast<MinimapCanvas*>(frame.InsertBefore(std::move(child),frame.GetChild(0)));
            session.Document(page).SetProperty("pointer-events","none");
            session.SetVisible(page,"dituanniudi1",false);
            if(layout==HudLayoutMode::VirtualPad)ApplyLayout();
            canvas=inserted;
        } catch (...) {
            session.Close(page);
            throw;
        }
    }

    void Sync(bool visible) {
        const bool available=visible && host.minimap && host.minimap->LayerCount()!=0;
        if (available) {
            Open();
            if (!shown) session.Document(page).Show(Rml::ModalFlag::None,Rml::FocusFlag::None);
            if (title!=host.arena->description.title) {
                title=host.arena->description.title;
                session.SetText(page,"StaticScene",title);
            }
        } else if (shown) {
            session.SetPageVisible(page,false);
        }
        if (shown!=available) {
            shown=available;
            (void)MinimapSceneUiActions::UpdateVisibilityAndMinimapState(state,owner,*this);
        }
        if (canvas) canvas->Bind(available ? host.minimap.get() : nullptr);
    }

    void SetWindowVisible(std::uint32_t window,bool visible) override {
        if (window!=image) throw std::logic_error("invalid minimap frame");
        if (canvas) session.SetVisible(page,"ImgMinimap",visible);
    }
    bool DialogIsVisible(std::uint32_t value) override { return value==owner && shown; }
    std::uint32_t MinimapManager() override { return manager; }
    void WriteByte(std::uint32_t address,std::uint8_t value) override {
        if (address!=manager+0x54u) throw std::logic_error("invalid minimap visibility field");
        if (canvas) canvas->active=value!=0;
    }
    void PlayMusic(std::string_view file,std::uint32_t mode) override {
        if (file!="WA22.wav" || mode!=1) throw std::logic_error("invalid minimap toggle sound");
        if (host.sound_services) (void)host.sound_services->PlayUiSound("WA22",1);
    }
};

RmlSceneMinimap::RmlSceneMinimap(portable::ChapterHost& host,Rml::Context& context,std::string assets)
    :impl_(std::make_unique<Impl>(host,context,std::move(assets))) {}
RmlSceneMinimap::~RmlSceneMinimap()=default;
void RmlSceneMinimap::Sync(bool scene_hud_visible) { impl_->Sync(scene_hud_visible); }
bool RmlSceneMinimap::Presented() const noexcept { return impl_->shown; }
bool RmlSceneMinimap::MapVisible() const noexcept {
    return impl_->shown && impl_->canvas && impl_->canvas->active;
}
HudCorner RmlSceneMinimap::SyncLayout(HudLayoutMode mode) {
    auto& p=*impl_;
    if(p.layout!=mode) {
        p.layout=mode;
        if(p.canvas)p.ApplyLayout();
        if(p.shown && mode==HudLayoutMode::VirtualPad)p.UpdateHitBoxes();
    }
    if(mode!=HudLayoutMode::VirtualPad || !p.shown)return {};
    // Reuse the last composed boxes; input queries below force fresh bounds.
    const auto dimensions=p.context.GetDimensions();
    if(dimensions.x<=0 || dimensions.y<=0)return {};
    auto& header=p.session.Element(page,"zuoxia1");
    auto& bottom=MapVisible()?p.session.Element(page,"ImgMinimap"):header;
    const float right=header.GetAbsoluteOffset().x+header.GetBox().GetSize().x;
    const float lower=bottom.GetAbsoluteOffset().y+bottom.GetBox().GetSize().y;
    return {right/dimensions.x,lower/dimensions.y};
}
std::array<float,4> RmlSceneMinimap::ToggleButtonRectangle() {
    if(!Presented())return {};
    impl_->UpdateHitBoxes();
    return impl_->Bounds("BtnMinimap");
}
std::array<float,4> RmlSceneMinimap::TouchMapRectangle() {
    if(!MapVisible())return {};
    impl_->UpdateHitBoxes();
    return impl_->Bounds("ImgMinimap");
}
bool RmlSceneMinimap::ContainsPoint(float x,float y) {
    if(!Presented())return false;
    impl_->UpdateHitBoxes();
    const auto contains=[&](const char* control){
        const auto r=impl_->Bounds(control);
        return x>=r[0] && x<r[0]+r[2] && y>=r[1] && y<r[1]+r[3];
    };
    return contains("zuoxia1") || (MapVisible() && contains("ImgMinimap"));
}
bool RmlSceneMinimap::Toggle() {
    auto& p=*impl_;
    if (!p.shown) return false;
    return MinimapSceneUiActions::ToggleState(p.state,owner,0,p)!=0;
}

}
