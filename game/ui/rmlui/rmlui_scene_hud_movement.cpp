#include "ui/game/dialog.h"
#include "core/scripting/tutorial.h"
#include "rmlui_scene_hud_movement.h"
#include "rmlui_scene_minimap.h"
#if defined(__ANDROID__) || defined(PAL4_IOS)
#include "ports/android/scene_skill_touch.h"
#endif

#include "core/scene/minimap_scene_ui_actions.h"
#include "core/scene/minimap_scene_ui_movement_display.h"
#include "core/scene/minimap_scene_ui_skill_action.h"
#include "core/session/game_session.h"
#include "core/session/game_system_data.h"
#include "core/base/frame_profile.h"
#include "ui/rmlui/views/control_page_view.h"
#include "ui/rmlui/views/jump_progress_view.h"
#include "ui/game/ui_icon_catalog.h"
#include <RmlUi/Core/Context.h>
#include <array>
#include <bit>
#include <map>
#include <stdexcept>
#include <utility>

namespace pal4::sdl_game {
namespace {
constexpr std::string_view run_button = "BtnRun";
constexpr std::string_view system_button = "BtnSystem";
constexpr std::string_view help_button = "BtnHelp";
constexpr std::uint32_t movement_button_slot = 0xb8;
constexpr std::uint32_t pointer_flag_slot = 0xf6;
#if defined(__ANDROID__) || defined(PAL4_IOS)
constexpr std::array<const char*,2> scene_skill_controls{"BtnMarker","BtnSkill"};
#endif
}

HudCorner LayoutSceneSkillPane(portable::ControlPageView& page,HudLayoutMode mode,int width,int height) {
    const bool top=mode==HudLayoutMode::VirtualPad;
    if(!top)
        page.SetPosition("Root",{800.f-page.Rectangle("Root")[2],0.f});
    rmlui::SetControlPageRootTopDocked(page,top);
    // Mirror the plate and its 23dp marker socket inside the authored 40dp
    // frame. Both button images stay upright. BtnSkill fills the full height.
    page.SetPosition("zhuoxia1",{0.f,top?0.f:144.f});
    page.SetPosition("dituanniudi1",{177.f,top?0.f:19.f});
    rmlui::SetControlPageSpriteFlippedY(page,"dituanniudi1",top);
    page.SetPosition("BtnMarker",{68.f,top?2.f:15.f});
    if(!top)return {};
    const auto plate=page.PhysicalRectangle("dituanniudi1");
    return {(plate[0]+plate[2])/width,(plate[1]+plate[3])/height};
}

void BindSceneSkillButton(portable::ControlPageView& page,portable::DialogAssets& assets,std::uint32_t role){
    // Original MinimapSceneUiPlayerDisplay order differs from the atlas order.
    constexpr std::array names{"dituanniuxiangzi1","dituanniuxiangzi2","dituanniuxiangzi4","dituanniuxiangzi3"};
    const auto index=role-1001u;
    page.SetVisible("BtnSkill",index<names.size());
    if(index>=names.size())return;
    const std::string base=names[index];
    const auto normal=assets.Image("imagesets/zhujiemian_0.imageset",base);
    const auto over=assets.Image("imagesets/zhujiemian_0.imageset",base+"_2");
    page.SetButtonImages("BtnSkill",{normal,over,normal,normal});
    // ArenaSkillState only implements actions 0 and 1. Keep the other
    // portraits identifiable, but do not let taps spend rage or throw.
    page.SetEnabled("BtnSkill",index<2u);
}

struct RmlSceneHudMovement::Impl final : IMinimapSceneUiRunModeRuntime,
                                         IMinimapSceneUiMovementDisplayRuntime,
                                         IMinimapSceneUiPointerRuntime,
                                         IUiIconImagesRuntime {
    portable::ChapterHost& host;
    Rml::Context& context;
    RmlSceneMinimap minimap;
    std::shared_ptr<portable::ControlPageView> page;
    std::shared_ptr<portable::ControlPageView> marker_page;
    std::function<std::shared_ptr<portable::ControlPageView>()> create_progress;
    std::unique_ptr<rmlui::JumpProgressView> progress;
    portable::DialogAssets assets;
    MinimapSceneUiState state;
    std::map<std::string,std::uint32_t,std::less<>> image_ids;
    std::vector<portable::UiImage> images;
    std::optional<std::uint32_t> displayed_mode;
    std::optional<bool> displayed_jump_hint;
    std::optional<std::string> displayed_timer;
    std::optional<Rml::Vector2i> jump_hint_viewport;
    std::optional<std::array<float,2>> displayed_jump_hint_position;
    std::array<float,2> jump_hint_root{};
    std::optional<std::pair<std::uint32_t,bool>> displayed_portrait;
    std::optional<std::uint32_t> displayed_skill_role;
    HudLayoutMode hud_layout{HudLayoutMode::Classic};
    std::optional<std::pair<HudLayoutMode,Rml::Vector2i>> marker_layout;
    HudCorner marker_corner;
    std::array<float,2> cursor{};
    bool consume_release{};
    bool minimap_capture{};
    bool marker_capture{};
#if defined(__ANDROID__) || defined(PAL4_IOS)
    bool android_touch{};
    std::optional<unsigned> touch_marker_capture;
#endif
    bool system_requested{},help_requested{},help_available{};

    Impl(portable::ChapterHost& host, Rml::Context& context, const std::string& root, portable::UiReader reader)
        : host(host), context(context), minimap(host,context,root),
          page(rmlui::CreateControlPageView(context,root,reader,"portrait",{},rmlui::RootSizing::source_maximum)),
          marker_page(rmlui::CreateControlPageView(context,root,reader,"minimap",{},rmlui::RootSizing::source_maximum)),
          create_progress([&context,root,reader]{
              return rmlui::CreateControlPageView(context,root,reader,"JumpHintWindow",{},rmlui::RootSizing::source_maximum);
          }),
          assets(std::move(reader)) {
        state.WriteWord(movement_button_slot,1);
        marker_page->SetPresented(false);
        marker_page->BindGestureInput([this](const portable::ControlGestureEvent& event){
            if(event.control!="BtnMarker"&&event.control!="BtnSkill")return;
            if(event.phase==portable::ControlGestureEvent::Phase::press)(void)MinimapSceneUiActions::SetFlagTrue(state,0);
            else ReleaseInput();
        });
        marker_page->BindInput([this](const portable::ControlPointerEvent& event){
            if(event.kind==portable::ControlPointerEvent::Kind::activate && event.control=="BtnMarker") (void)PlaceMarker();
            if(event.kind==portable::ControlPointerEvent::Kind::activate && event.control=="BtnSkill") (void)UseSkill();
        });
        page->BindGestureInput([this](const portable::ControlGestureEvent& event) {
            if (event.control != run_button && event.control != system_button && event.control != help_button) return;
            if (event.phase == portable::ControlGestureEvent::Phase::press) {
                (void)MinimapSceneUiActions::SetFlagTrue(state,0);
            } else {
                ReleaseInput();
            }
        });
        page->BindInput([this](const portable::ControlPointerEvent& event) {
            if (event.kind != portable::ControlPointerEvent::Kind::activate || !Interactive()) return;
            if (event.control == run_button) MinimapSceneUiActions::AdvanceRunMode(1,0,*this);
            if (event.control == system_button) system_requested=true;
            if (event.control == help_button && help_available) help_requested=true;
        });
        host.hud_movement->Bind(this,[this] { UpdateCharacterMovementState(1); },
                                [this] { return state.ReadByte(pointer_flag_slot); });
    }

    ~Impl() {
        host.hud_movement->Unbind(this);
        try { Hide(); } catch (...) { ReleaseInput(); }
    }

    bool Interactive() const {
        return (!host.application_states || host.application_states->CurrentStateId()!=3u) &&
               host.scene_ui.hud_visible && host.players.Prepared() && bool(host.arena) &&
               host.controller.Initialized() && host.controller.State().enabled && !host.console.Active() &&
               !(host.dialog && host.dialog->Visible()) && !(host.tutorial && host.tutorial->Visible());
    }

    bool MinimapSceneActive() const {
        return host.application_states && host.application_states->CurrentStateId()==1u &&
               !host.world_map.View().visible && !host.story_choice.View().visible && !host.save_point_active;
    }
    bool ArenaSkillButtonsEnabled() const {
        return host.game_entries.Get(GameSystemData::kMinimapSkillPermissionEntry)
            .value_or(GameSystemData::kInitialMinimapSkillPermission)!=0;
    }
    bool PlaceMarker(){
        if(!ArenaSkillButtonsEnabled()||!Interactive()||!MinimapSceneActive()||!minimap.Presented()||!marker_page->Presented()||
           !marker_page->IsVisible("BtnMarker",true)||!marker_page->IsEnabled("BtnMarker")||!host.arena_skill_state||!host.arena_signpost_backend||!host.scene_renderer||!host.effect_playback)return false;
        const auto role=host.players.Slots()[host.players.Leader()].role.Number("ROLE_ID");
        if(role<1001u||role>1004u)throw std::logic_error("marker player role is unavailable");
        return host.arena_skill_state->PlaceSignpost(role-1001u)!=0;
    }
    bool UseSkill(){
        if(!ArenaSkillButtonsEnabled()||!Interactive()||!MinimapSceneActive()||!minimap.Presented()||!marker_page->Presented()||
           !marker_page->IsVisible("BtnSkill",true)||!marker_page->IsEnabled("BtnSkill")||!host.arena_skill_state||!host.scene_renderer||!host.interaction_hints)return false;
        const auto leader=host.players.Leader();const auto role=host.players.Slots()[leader].role.Number("ROLE_ID");
        if(role!=1001u&&role!=1002u)return false;
        struct SkillRuntime final:IMinimapSceneUiSkillRuntime {
            portable::ChapterHost& host;std::uint32_t leader,action;std::string text;
            SkillRuntime(portable::ChapterHost& h,std::uint32_t i,std::uint32_t a):host(h),leader(i),action(a){}
            std::uint32_t PlayerManager()override{return 0x10000u;}
            std::uint32_t ReadWord(std::uint32_t a)override{
                if(a==0x10000u+0x2c50u)return leader;
                if(a==0x10000u+2836u*leader+0xa48u)return action;
                throw std::invalid_argument("scene skill player field");
            }
            std::int32_t PlayerStat(std::uint32_t state,std::uint32_t index)override{
                if(state!=0x10000u+2836u*leader+0x654u||index!=8u)throw std::invalid_argument("scene skill stat read");return host.players.Slots()[leader].progress.rage;
            }
            void AddPlayerStat(std::uint32_t state,std::uint32_t index,std::int32_t delta)override{
                if(state!=0x10000u+2836u*leader+0x654u||index!=8u)throw std::invalid_argument("scene skill stat write");(void)host.players.AdjustRage(leader,delta);
            }
            std::uint32_t Arena()override{return 1u;}
            void PlayerAction(std::uint32_t arena,std::uint32_t action)override{
                if(arena!=1u||action!=this->action||!host.arena_skill_state)throw std::invalid_argument("scene skill action owner");(void)host.arena_skill_state->UsePlayerSkill(action);
            }
            void PlayerActionSecondary(std::uint32_t,std::uint32_t)override{throw std::logic_error("secondary skill uses marker owner");}
            std::uint32_t TriggerItemText(std::uint32_t id)override{
                if(id!=0x6cu)throw std::invalid_argument("scene skill hint id");const auto it=host.interaction_text.find(id);
                if(it==host.interaction_text.end())return 0u;text=it->second;return 1u;
            }
            std::uint32_t EmptyString()override{text.clear();return 1u;}
            std::uint32_t ConvertToUtf8(std::uint32_t token)override{if(token!=1u)throw std::invalid_argument("scene skill hint text");return token;}
            void ShowHint(std::uint32_t token,std::uint32_t x,std::uint32_t y,std::uint32_t duration,std::uint32_t flag,std::uint32_t enabled)override{
                if(token!=1u||flag||enabled!=1u||!host.interaction_hints)throw std::invalid_argument("scene skill hint owner");
                host.interaction_hints->ShowMessage(text,std::bit_cast<float>(x),std::bit_cast<float>(y),std::bit_cast<float>(duration));
            }
        } runtime(host,leader,role-1001u);
        return MinimapSceneUiSkillAction::Activate(0u,runtime)!=0;
    }

    void SyncMarkerLayout() {
        if(!marker_page->Presented())return;
        const auto dimensions=context.GetDimensions();
        if(dimensions.x<=0 || dimensions.y<=0)return;
        const auto current=std::pair{hud_layout,dimensions};
        if(marker_layout==current)return;
        marker_layout=current;
        marker_corner=LayoutSceneSkillPane(*marker_page,hud_layout,dimensions.x,dimensions.y);
    }

    void Sync() {
        portable::profile::Scope stage("hud.scene.sync");
        if (!Interactive()) { Hide(); return; }
        minimap.Sync(MinimapSceneActive());
        const bool marker_ready=ArenaSkillButtonsEnabled()&&minimap.Presented()&&host.arena_skill_state&&host.arena_signpost_backend&&host.scene_renderer&&host.effect_playback;
        if(marker_ready && !marker_page->Presented()){
            marker_page->SetPresented(true);marker_page->SetClipped("Root",false);
            marker_page->SetVisible("ImgMinimap",false);marker_page->SetVisible("zuoxia1",false);
            marker_page->SetVisible("BtnMarker",true);
            marker_layout.reset();
            displayed_skill_role.reset();
        }else if(!marker_ready&&marker_page->Presented())marker_page->SetPresented(false);
        if(marker_page->Presented()){
            SyncMarkerLayout();
            const auto role=host.players.Slots()[host.players.Leader()].role.Number("ROLE_ID");
            if(displayed_skill_role!=role){
                BindSceneSkillButton(*marker_page,assets,role);
                displayed_skill_role=role;
            }
        }
        if (!page->Presented()) {
            page->SetPresented(true);
            page->SetClipped("Root",false);
            page->SetPosition("Root",{800.f - page->Rectangle("Root")[2],0});
            page->SetVisible(help_button,help_available);
            for (const char* control : {"StaticTimer","ImgHpMask","ImgRageMask"})
                page->SetVisible(control,false);
            displayed_timer.reset();
            displayed_mode.reset();
        }
        const std::string_view timer=host.ui_countdown?host.ui_countdown->Text():std::string_view{};
        if(!displayed_timer || *displayed_timer!=timer){
            page->SetText("StaticTimer",timer);
            page->SetVisible("StaticTimer",!timer.empty());
            displayed_timer=std::string(timer);
        }
        if (displayed_jump_hint != host.scene_ui.jump_hint_visible) {
            page->SetVisible("ImgJumpHint",host.scene_ui.jump_hint_visible);
            displayed_jump_hint = host.scene_ui.jump_hint_visible;
        }
        if(host.scene_ui.jump_hint_visible){
            const auto viewport=context.GetDimensions();
            if (jump_hint_viewport!=viewport) {
                const auto root=page->Rectangle("Root");
                jump_hint_root={root[0],root[1]};
                jump_hint_viewport=viewport;
            }
            const auto position=host.scene_ui.jump_hint_position;
            const std::array local{position[0]-jump_hint_root[0],position[1]-jump_hint_root[1]};
            if (displayed_jump_hint_position!=local) {
                page->SetPosition("ImgJumpHint",local);
                displayed_jump_hint_position=local;
            }
        }
        UpdateCharacterMovementState(1);
        UpdatePortrait();
        if(host.scene_ui.progress_visible && !progress)
            progress=std::make_unique<rmlui::JumpProgressView>(create_progress());
        if(progress)progress->SetCharge(host.scene_ui.progress_visible,host.scene_ui.jump_progress);
    }

    void ReleaseInput() {
        if (state.ReadByte(pointer_flag_slot))
            (void)MinimapSceneUiActions::SetFlagFalseAndResetInput(state,0,*this);
    }

    void Cancel() {
        if (page->Presented()) page->PointerCancel();
        if (marker_page->Presented()) marker_page->PointerCancel();
        minimap_capture=false;
        marker_capture=false;
#if defined(__ANDROID__) || defined(PAL4_IOS)
        touch_marker_capture.reset();
#endif
        ReleaseInput();
    }

    void Hide() {
        minimap.Sync(false);
        Cancel();
        if(progress)progress->SetCharge(false,0.f);
        if (page->Presented()) page->SetPresented(false);
        if (marker_page->Presented()) marker_page->SetPresented(false);
        displayed_mode.reset();
        displayed_jump_hint.reset();
        displayed_jump_hint_position.reset();
        jump_hint_viewport.reset();
        displayed_portrait.reset();
        displayed_skill_role.reset();
        system_requested=false;help_requested=false;
    }

    bool Hit(float x,float y) {
        if (!page->Presented() || !Interactive()) return false;
        for (const auto button : {run_button,system_button,help_button}) {
            if (!page->IsVisible(button,true) || !page->IsEnabled(button)) continue;
            const auto r = page->Rectangle(button);
            if (x >= r[0] && x < r[0]+r[2] && y >= r[1] && y < r[1]+r[3])
                return true;
        }
        return false;
    }

    void UpdatePortrait() {
        const auto leader=host.players.Leader();
        const bool player102=host.players.Slots()[0].role.Text("RA_MODEL")=="102";
        const auto portrait=std::pair{leader,player102};
        if (displayed_portrait==portrait) return;
        constexpr std::array states{MinimapButtonImageState::Normal,
                                    MinimapButtonImageState::Highlight,
                                    MinimapButtonImageState::Pushed};
        for (unsigned i=0;i<states.size();++i) {
            const auto image=UiIconCatalog::GetIconImageForPlayerState(leader,3+i,player102,*this);
            page->SetButtonImage(system_button,static_cast<unsigned>(states[i]),images.at(image-1));
        }
        displayed_portrait=portrait;
    }

#if defined(__ANDROID__) || defined(PAL4_IOS)
    std::optional<unsigned> TouchMarkerHit(float x,float y) {
        if(!marker_page->Presented() || !Interactive() || !MinimapSceneActive())return {};
        std::array<pal4::android::HudTouchRect,2> buttons{};
        for(unsigned i=0;i<buttons.size();++i){
            const auto control=scene_skill_controls[i];
            if(marker_page->IsVisible(control,true) && marker_page->IsEnabled(control))
                buttons[i]=marker_page->Rectangle(control);
        }
        const std::array reserved{minimap.ToggleButtonRectangle(),minimap.TouchMapRectangle()};
        return pal4::android::PickSceneSkillTouch(buttons,reserved,x,y);
    }
    void MoveTouchMarker(unsigned button) {
        const auto r=marker_page->Rectangle(scene_skill_controls[button]);
        marker_page->PointerMove(r[0]+.5f*r[2],r[1]+.5f*r[3]);
    }
#endif
    bool PointerDown() {
        if (state.ReadByte(pointer_flag_slot)) return true;
        consume_release = false;
#if defined(__ANDROID__) || defined(PAL4_IOS)
        if(android_touch){
            if(const auto hit=TouchMarkerHit(cursor[0],cursor[1])){
                MoveTouchMarker(*hit);
                marker_page->PointerDown();
                marker_capture=state.ReadByte(pointer_flag_slot)!=0;
                if(marker_capture)touch_marker_capture=hit;
                else marker_page->PointerCancel();
                return consume_release=marker_capture;
            }
        }
#endif
        if(marker_page->Presented()&&Interactive()&&MinimapSceneActive())for(const auto control:{"BtnMarker","BtnSkill"}){
            if(!marker_page->IsVisible(control,true)||!marker_page->IsEnabled(control))continue;
            const auto r=marker_page->Rectangle(control);
            if(cursor[0]>=r[0]&&cursor[0]<r[0]+r[2]&&cursor[1]>=r[1]&&cursor[1]<r[1]+r[3]){
                marker_page->PointerMove(cursor[0],cursor[1]);marker_page->PointerDown();
                marker_capture=state.ReadByte(pointer_flag_slot)!=0;consume_release=marker_capture;return consume_release;
            }
        }
        if (MinimapButtonHit()) {
            (void)MinimapSceneUiActions::SetFlagTrue(state,0);
            minimap_capture=consume_release=true;
            return true;
        }
        if (!Hit(cursor[0],cursor[1])) return false;
        page->PointerMove(cursor[0],cursor[1]);
        page->PointerDown();
        consume_release = state.ReadByte(pointer_flag_slot) != 0;
        if (!consume_release) page->PointerCancel();
        return consume_release;
    }

    bool PointerUp() {
        if (!std::exchange(consume_release,false)) return false;
        if(minimap_capture){if(MinimapButtonHit())(void)minimap.Toggle();}
        else if(marker_capture){if(marker_page->Presented()&&Interactive()&&MinimapSceneActive())marker_page->PointerUp();}
        else if (page->Presented() && Interactive()) page->PointerUp();
        Cancel();
        return true;
    }

    bool MinimapButtonHit() {
        if (!minimap.Presented() || !Interactive() || !MinimapSceneActive()) return false;
        const auto r=minimap.ToggleButtonRectangle();
        return cursor[0]>=r[0] && cursor[0]<r[0]+r[2] && cursor[1]>=r[1] && cursor[1]<r[1]+r[3];
    }

    std::uint32_t ActorControl() override { return 1; }
    std::int32_t ActorControlMode(std::uint32_t) override { return static_cast<std::int32_t>(host.controller.State().input.mode); }
    void SetActorControlMode(std::uint32_t,std::uint32_t,std::int32_t mode) override {
        host.controller.SetMovementMode(static_cast<std::uint32_t>(mode));
    }
    void UpdateCharacterMovementState(std::uint32_t) override {
        if (!page->Presented()) return;
        const auto mode=host.controller.State().input.mode;
        if (displayed_mode==mode) return;
        MinimapSceneUiMovementDisplay::Update(state,*this);
        displayed_mode = mode;
    }
    std::uint32_t GetImage(std::string_view imageset,std::string_view name) override {
        return GetImage(GetImageset(imageset),name);
    }
    std::uint32_t GetImageset(std::string_view imageset) override {
        if(imageset!="zhujiemian0")throw std::invalid_argument("unexpected scene portrait imageset");
        return 1;
    }
    std::uint32_t GetImage(std::uint32_t imageset,std::string_view name) override {
        if(imageset!=1)throw std::invalid_argument("unexpected scene portrait imageset identity");
        if (const auto it = image_ids.find(name); it != image_ids.end()) return it->second;
        images.push_back(assets.Image("imagesets/zhujiemian_0.imageset",std::string(name)));
        const auto id = static_cast<std::uint32_t>(images.size());
        image_ids.emplace(name,id);
        return id;
    }
    void SetButtonImage(std::uint32_t,std::string_view,MinimapButtonImageState image_state,std::uint32_t image) override {
        page->SetButtonImage(run_button,static_cast<unsigned>(image_state),images.at(image-1));
    }
    void RequestRedraw(std::uint32_t) override {}
    std::uint32_t InputManager() override { return 1; }
    void ResetInputState(std::uint32_t) override { host.direction_input.Reset(); }
};

RmlSceneHudMovement::RmlSceneHudMovement(portable::ChapterHost& host, Rml::Context& context,
                                       const std::string& root, portable::UiReader reader)
    : impl_(std::make_unique<Impl>(host,context,root,std::move(reader))) {}
RmlSceneHudMovement::~RmlSceneHudMovement() = default;
HudCorner RmlSceneHudMovement::SyncLayout(HudLayoutMode mode) {
    impl_->hud_layout=mode;
    impl_->SyncMarkerLayout();
    auto corner=impl_->minimap.SyncLayout(mode);
    if(mode==HudLayoutMode::VirtualPad && corner.width>0.f && impl_->marker_page->Presented()){
        corner.width=std::max(corner.width,impl_->marker_corner.width);
        corner.height=std::max(corner.height,impl_->marker_corner.height);
    }
    return corner;
}
void RmlSceneHudMovement::Sync() { impl_->Sync(); }
void RmlSceneHudMovement::Draw(float elapsed) {
    portable::profile::Scope stage("hud.scene.draw");
    // ControlPage Draw renders the shared context, including the HUD.
    if(impl_->progress && impl_->progress->Presented())impl_->progress->Draw(elapsed);
    else if(impl_->page->Presented()) {
        { portable::profile::Scope update("hud.scene.rml_update");impl_->page->Update(elapsed); }
        { portable::profile::Scope render("hud.scene.rml_render");impl_->context.Render(); }
    }
}
void RmlSceneHudMovement::Hide() { impl_->Hide(); }
void RmlSceneHudMovement::HideMinimapIfBlocked() {
    if (impl_->minimap.Presented() && (!impl_->Interactive() || !impl_->MinimapSceneActive()))
        impl_->minimap.Sync(false);
}
bool RmlSceneHudMovement::ToggleMinimap() {
    if (!impl_->Interactive() || !impl_->MinimapSceneActive()) return false;
    impl_->minimap.Sync(true);
    return impl_->minimap.Toggle();
}
bool RmlSceneHudMovement::PlaceMarker(){return impl_->PlaceMarker();}
bool RmlSceneHudMovement::MinimapVisible() const {return impl_->minimap.MapVisible();}
std::array<float,2> RmlSceneHudMovement::MinimapButtonCenter() const {
    const auto r=impl_->minimap.ToggleButtonRectangle();
    return {r[0]+r[2]*.5f,r[1]+r[3]*.5f};
}
bool RmlSceneHudMovement::UseSkill(){return impl_->UseSkill();}
void RmlSceneHudMovement::PointerMove(float x,float y
#if defined(__ANDROID__) || defined(PAL4_IOS)
    ,bool androidTouch
#endif
) {
    impl_->cursor = {x,y};
    if (impl_->page->Presented() && impl_->Interactive()) impl_->page->PointerMove(x,y);
#if defined(__ANDROID__) || defined(PAL4_IOS)
    impl_->android_touch=androidTouch;
    if(impl_->touch_marker_capture && impl_->marker_page->Presented()){
        const auto hit=impl_->TouchMarkerHit(x,y);
        if(hit==impl_->touch_marker_capture)impl_->MoveTouchMarker(*hit);
        else impl_->marker_page->PointerMove(-100000.f,-100000.f);
        return;
    }
#endif
    if (impl_->marker_page->Presented() && impl_->Interactive()) impl_->marker_page->PointerMove(x,y);
}
#if defined(__ANDROID__) || defined(PAL4_IOS)
bool RmlSceneHudMovement::PrefersTouchPointer(float x,float y) {
    return impl_->Hit(x,y) || impl_->minimap.ContainsPoint(x,y) || impl_->TouchMarkerHit(x,y).has_value();
}
#endif
bool RmlSceneHudMovement::PointerDown() { return impl_->PointerDown(); }
bool RmlSceneHudMovement::PointerUp() { return impl_->PointerUp(); }
void RmlSceneHudMovement::PointerCancel() { impl_->Cancel(); }
bool RmlSceneHudMovement::TakeSystemRequest() { return std::exchange(impl_->system_requested,false); }
bool RmlSceneHudMovement::TakeHelpRequest() { return std::exchange(impl_->help_requested,false); }
void RmlSceneHudMovement::SetHelpAvailable(bool available) {
    impl_->help_available=available;
    if(!available){impl_->help_requested=false;impl_->Cancel();}
    if(impl_->page->Presented())impl_->page->SetVisible(help_button,available);
}
std::array<float,2> RmlSceneHudMovement::HelpButtonCenter() const {
    if(!impl_->help_available || !impl_->page->Presented() || !impl_->Interactive())throw std::logic_error("Help HUD button is not interactive");
    const auto r=impl_->page->Rectangle(help_button);return {r[0]+r[2]*.5f,r[1]+r[3]*.5f};
}
std::array<float,2> RmlSceneHudMovement::MarkerButtonCenter() const {
    if(!impl_->marker_page->Presented()||!impl_->Interactive()||!impl_->MinimapSceneActive()||!impl_->marker_page->IsVisible("BtnMarker",true))throw std::logic_error("Marker HUD button is not interactive");
    const auto r=impl_->marker_page->Rectangle("BtnMarker");return {r[0]+r[2]*.5f,r[1]+r[3]*.5f};
}
bool RmlSceneHudMovement::SystemButtonInteractive() const { return impl_->page->Presented() && impl_->Interactive(); }
std::array<float,2> RmlSceneHudMovement::SystemButtonCenter() const {
    if(!SystemButtonInteractive())throw std::logic_error("System HUD button is not interactive");
    const auto r=impl_->page->Rectangle(system_button);return {r[0]+r[2]*.5f,r[1]+r[3]*.5f};
}

}
