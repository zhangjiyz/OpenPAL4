#include "core/session/game_session.h"
#include "ui/game/dialog.h"
#include "core/scripting/tutorial.h"
#include "core/session/controller_frame.h"
#include "core/characters/pal_actor_control.h"
#include "core/characters/pal_actor_control_status_lifecycle.h"
#include "core/characters/pal_actor_control_status_mode.h"
#include "core/characters/pal_actor_control_player_status.h"
#include "core/scripting/script_status_mode.h"
#include "core/session/modern_gamepad.h"
#ifdef PAL4_ANDROID_DUAL_SCREEN
#include "ports/android-ds/cpp/secondary_screen.h"
#endif
#include "core/session/status_windows.h"
#include "core/session/damage_feedback.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <stdexcept>
#include <utility>
namespace pal4::portable {
namespace {
void RequireStatusDamage(ChapterHost& host);
void StartStatusDamage(ChapterHost& host,pal4::PalActorControlState& state,float duration,float interval,float value);
void ApplyStatusDamageIfPlayer(ChapterHost& host,pal4::PalActorControlState& state,float value);
class ControllerStatusRuntime final:public pal4::IActorControlStatusLifecycleRuntime {
    ChapterHost& host_;
    void Check(std::uint32_t* handle) const {
        if(handle!=host_.controller.OriginalState().words.data()+203)
            throw std::invalid_argument("foreign controller status effect");
    }
    [[noreturn]] static void Missing(){throw std::logic_error("controller hazard damage or portrait services are not bound");}
public:
    explicit ControllerStatusRuntime(ChapterHost& host):host_(host){}
    void SetModeConditional(pal4::PalActorControlState& state,std::uint32_t mode) override{
        if(&state!=&host_.controller.OriginalState())throw std::invalid_argument("foreign controller status state");
        if(!host_.ready_input)throw std::logic_error("controller status reset services are unavailable");
        host_.controller.SetOriginalModeConditional(mode,*host_.ready_input);
    }
    std::uint32_t UiFrameManager() override{host_.hud_movement->RequireBound();return 1;}
    std::uint32_t FindFrame(std::uint32_t manager,std::string_view name) override{
        if(manager!=1 || name!="portrait")throw std::invalid_argument("foreign controller movement frame lookup");
        host_.hud_movement->RequireBound();return 1;
    }
    void UpdateCharacterMovementState(std::uint32_t frame) override{
        if(frame!=1)throw std::invalid_argument("foreign controller movement frame");
        host_.hud_movement->Update();
    }
    bool HandleNeedsUpdate(std::uint32_t* handle) override {
        Check(handle);if(!handle[1])return false;
        if(!host_.effect_playback)throw std::logic_error("controller status playback owner is unavailable");
        return host_.effect_playback->Contains({handle[0],handle[1]});
    }
    std::uint8_t UpdateHandle(std::uint32_t* handle) override {
        Check(handle);if(!host_.effect_playback)throw std::logic_error("controller status playback owner is unavailable");
        EffectPlayback::Handle effect{handle[0],handle[1]};host_.effect_playback->Stop(effect);
        handle[0]=effect.id;handle[1]=effect.system;return 0;
    }
    void HandleDamageOrStatus(pal4::PalActorControlState& state,float value) override{
        if(&state!=&host_.controller.OriginalState())throw std::invalid_argument("foreign controller status state");
        ApplyChapterStatusDamage(host_,value);
    }
    std::uint8_t UpdateEffectProperties(std::uint32_t* handle,std::uint32_t address,std::uint32_t) override {
        Check(handle);const auto& control=host_.controller.OriginalState();
        if(!control.words[1] || address!=control.words[1]+172 || !host_.controller.State().actor ||
           control.words[1]!=*host_.controller.State().actor+1 || !host_.players.Prepared() || !host_.effect_playback)
            throw std::logic_error("controller status actor or playback owner is unavailable");
        host_.effect_playback->SetPosition({handle[0],handle[1]},host_.players.Slots().at(*host_.controller.State().actor).position);
        // 424750 ignores the lifecycle tick's return value.
        return 0;
    }
};
class ControllerStatusModeRuntime final:public pal4::IActorControlStatusModeRuntime {
    ChapterHost& host_;
    [[noreturn]] static void Missing(){throw std::logic_error("controller status mode service is unavailable");}
    IChapterStatusWindows& Windows(){if(!host_.status_windows)Missing();return *host_.status_windows;}
    std::uint32_t Mode() const{return host_.controller.OriginalState().words[202];}
public:
    explicit ControllerStatusModeRuntime(ChapterHost& host):host_(host){}
    std::uint32_t UiFrameManager() override {
        (void)Windows();return 1;
    }
    std::uint32_t FindFrame(std::uint32_t manager,std::string_view name) override {
        const auto mode=Mode();
        if(manager!=1 || mode<1 || mode>3 || name!=(mode==1?"ClickGameWindow":"RepeatGameWindow"))
            throw std::invalid_argument("foreign controller status window");
        (void)Windows();return mode==1?1:2;
    }
    bool IsFrameVisible(std::uint32_t frame) override{
        if(frame!=(Mode()==1?1u:2u))throw std::invalid_argument("foreign controller status frame");
        return Windows().Visible(Mode());
    }
    std::uint32_t PlayerManager() override{if(!host_.players.Prepared())Missing();return 1;}
    std::uint32_t FindPlayer(std::uint32_t manager,std::uint32_t index) override{
        if(manager!=1)throw std::invalid_argument("foreign status player manager");
        if(index>=0x80000000u)throw std::invalid_argument("negative status player index");
        return index<host_.players.Slots().size()?host_.players.ActorIdentity(index):0;
    }
    bool PositionInRange(std::uint32_t frame) override{
        if(frame!=2)throw std::invalid_argument("foreign repeat status frame");
        return Windows().RepeatPositionInRange();
    }
    void ProcessUiEvent(std::uint32_t queue,std::uint32_t key,const std::array<std::uint32_t,2>& payload) override{
        if(queue!=0x105 || payload!=std::array<std::uint32_t,2>{1,0} ||
           key!=(Mode()==1?0x8b1204u:0x8b1320u))throw std::invalid_argument("foreign status UI event");
        Windows().Open(Mode());
    }
    void StartPlayerStatus(pal4::PalActorControlState& state,float duration,float interval,float value) override{
        StartStatusDamage(host_,state,duration,interval,value);
    }
    void SetAnimationFlag(std::uint32_t actor,std::uint32_t value) override{
        if(!host_.controller.State().actor || actor!=host_.controller.OriginalState().words[1]+0x170 || !host_.player_actions)
            throw std::logic_error("status animation owner unavailable");
        host_.player_actions->SetTaskSpeed(*host_.controller.State().actor,std::bit_cast<float>(value));
    }
    std::uint32_t MonsterManager() override{if(!host_.arena)Missing();return 1;}
    void ClearMonsterFlags(std::uint32_t manager) override{if(manager!=1)throw std::invalid_argument("foreign monster owner");SetChapterMonsterPursuitStopped(host_,false);}
    std::uint32_t ProcessMonsters(std::uint32_t manager,long double) override{
        if(manager!=1)throw std::invalid_argument("foreign monster owner");
        SetChapterMonsterPursuitStopped(host_,true);return 0;
    }
    bool DialogNeedsUpdate(std::uint32_t* handle) override{
        if(handle!=host_.controller.OriginalState().words.data()+203)throw std::invalid_argument("foreign status effect");
        if(!handle[1])return false;
        if(!host_.effect_playback)Missing();
        return host_.effect_playback->Contains({handle[0],handle[1]});
    }
    void UpdateDialog(std::uint32_t* handle) override{
        if(!DialogNeedsUpdate(handle))throw std::logic_error("status effect is not active");
        EffectPlayback::Handle effect{handle[0],handle[1]};host_.effect_playback->Stop(effect);handle[0]=effect.id;handle[1]=effect.system;
    }
    void ClearStatusHandles(pal4::PalActorControlState& state) override{
        if(&state!=&host_.controller.OriginalState())throw std::invalid_argument("foreign controller status state");
        ControllerStatusRuntime runtime(host_);host_.controller.ClearOriginalStatus(runtime);
    }
    void BeginMovementStatus(pal4::PalActorControlState& state,float duration) override{
        if(&state!=&host_.controller.OriginalState())throw std::invalid_argument("foreign controller status state");
        ControllerStatusRuntime runtime(host_);host_.controller.BeginOriginalMovementStatus(duration,runtime);
    }
    void ApplyStatusIfPlayerExists(pal4::PalActorControlState& state,float value) override{ApplyStatusDamageIfPlayer(host_,state,value);}
    pal4::ActorControlEffectCreation CreateEffect(std::string_view name,std::uint32_t address,std::uint32_t repeats,std::uint32_t flag) override{
        if(!host_.effect_playback || !host_.players.Prepared() || !host_.controller.State().actor || flag ||
           address!=host_.controller.OriginalState().words[1]+0xac)Missing();
        const auto h=host_.effect_playback->CreateWaiting(name,std::bit_cast<std::int32_t>(repeats),false);
        if(host_.effect_playback->Contains(h))host_.effect_playback->SetPosition(h,host_.players.Slots().at(*host_.controller.State().actor).position);
        return {{h.id,h.system},0};
    }
    void ResetTemporary(pal4::ActorControlEffectHandle& handle) override{handle={0xffffffffu,0};}
    std::uint32_t AudioManager() override{if(!host_.sound_services)Missing();return 1;}
    std::uint32_t PlayAudio(std::uint32_t manager,const std::uint32_t*,std::string_view path,std::uint32_t repeats) override{
        if(manager!=1 || !path.starts_with("gamedata\\PALSound\\") || !path.ends_with(".wav"))throw std::invalid_argument("foreign status audio");
        return host_.sound_services->PlayUiSound(path.substr(18,path.size()-22),repeats);
    }
    void PlayAudioScratch(std::uint32_t manager,std::string_view path,std::uint32_t repeats) override{(void)PlayAudio(manager,nullptr,path,repeats);}
};
class ControllerDamageRuntime final:public pal4::IActorControlDamageFeedbackRuntime {
    ChapterHost& host_;pal4::IActorControlDamageFeedbackRuntime* display_{};std::uint32_t index_;float height_{};
    pal4::IActorControlDamageFeedbackRuntime& Display(){if(!display_)throw std::logic_error("damage feedback is unavailable");return *display_;}
    void Check(std::uint32_t address,std::uint32_t offset) const {
        if(address!=host_.players.ActorIdentity(index_)+offset)throw std::invalid_argument("foreign damage player address");
    }
public:
    explicit ControllerDamageRuntime(ChapterHost& host):host_(host),index_(host.controller.OriginalState().words[19]) {
        if(!host.players.Prepared() || index_>=host.players.Slots().size() || !host.controller.State().actor ||
           *host.controller.State().actor!=index_ || host.controller.OriginalState().words[1]!=index_+1)
            throw std::logic_error("damage player owner unavailable");
        const auto& player=host.players.Slots()[index_];
        if(player.progress.hp>1){
            if(!host.damage_feedback || !host.damage_projection || !player.actor)throw std::logic_error("damage display or player owner unavailable");
            host.damage_feedback->RequireReady();host.damage_projection->RequireReady();
            const auto bounds=ActorBindBox(*player.actor);if(!bounds)throw std::logic_error("damage player bounds unavailable");
            height_=bounds->maximum[1];display_=&host.damage_feedback->Runtime();
        }
    }
    std::uint32_t PlayerManager() override{return 1;}
    std::uint32_t FindPlayer(std::uint32_t manager,std::uint32_t index) override{
        if(manager!=1 || index!=index_)throw std::invalid_argument("foreign damage player");
        return host_.players.ActorIdentity(index);
    }
    std::int32_t ReadAttribute(std::uint32_t address,std::uint32_t slot,std::uint32_t property) override{
        Check(address,0x654);const auto& p=host_.players.Slots()[index_].progress;
        if(slot==0x34 && property==7)return p.hp;
        if(slot==0x30 && property==0)return std::bit_cast<std::int32_t>(p.effective.core[0]);
        throw std::invalid_argument("unsupported damage attribute");
    }
    void ChangeAttribute(std::uint32_t address,std::uint32_t property,std::int32_t value) override{
        Check(address,0x654);if(property!=7)throw std::invalid_argument("unsupported damage property");
        (void)host_.players.AdjustHealth(index_,value);
    }
    pal4::DamageWorldPoint PlayerPosition(std::uint32_t address) override{Check(address,0xac);return host_.players.Slots()[index_].position;}
    float PlayerHeight(std::uint32_t address) override{Check(address,0xf4);return height_;}
    std::uint32_t CameraSubsystem() override{return Display().CameraSubsystem();}
    std::uint32_t ActiveCamera(std::uint32_t system) override{return Display().ActiveCamera(system);}
    pal4::DamageScreenPoint Project(std::uint32_t camera,const pal4::DamageWorldPoint& point) override{return Display().Project(camera,point);}
    std::uint32_t UiFrameManager() override{return Display().UiFrameManager();}
    pal4::DamageScreenPoint ConvertCoordinates(std::uint32_t manager,const pal4::DamageScreenPoint& point) override{return Display().ConvertCoordinates(manager,point);}
    std::uint32_t Allocate(std::uint32_t bytes) override{return Display().Allocate(bytes);}
    void InitializeFeedback(std::uint32_t object) override{Display().InitializeFeedback(object);}
    void WriteWord(std::uint32_t address,std::uint32_t value) override{Display().WriteWord(address,value);}
    std::string FormatDamage(std::int32_t value) override{return Display().FormatDamage(value);}
    void InitializeFont(std::uint32_t object,std::string_view text,std::string_view font,float scale) override{Display().InitializeFont(object,text,font,scale);}
    void SetPosition(std::uint32_t object,const pal4::DamageScreenPoint& point) override{Display().SetPosition(object,point);}
    void SetFontProperties(std::uint32_t object,float a,float b) override{Display().SetFontProperties(object,a,b);}
    void AddFeedback(std::uint32_t queue,std::uint8_t owned,std::uint32_t object) override{Display().AddFeedback(queue,owned,object);}
    std::uint32_t CleanupText(std::string& text) override{return Display().CleanupText(text);}
};
void RequireStatusDamage(ChapterHost& host){ControllerDamageRuntime runtime(host);(void)runtime;}
class PlayerStatusRuntime final:public pal4::IActorControlPlayerStatusRuntime {
    ChapterHost& host_;
public:
    explicit PlayerStatusRuntime(ChapterHost& host):host_(host){}
    std::uint32_t PlayerManager() override{if(!host_.players.Prepared())throw std::logic_error("status player owner unavailable");return 1;}
    std::uint32_t FindPlayer(std::uint32_t manager,std::uint32_t index) override{
        if(manager!=1)throw std::invalid_argument("foreign status player manager");
        return index<host_.players.Slots().size()?host_.players.ActorIdentity(index):0;
    }
    std::uint32_t HandleDamageOrStatus(pal4::PalActorControlState& state,float value) override{
        if(&state!=&host_.controller.OriginalState())throw std::invalid_argument("foreign controller status state");
        ApplyChapterStatusDamage(host_,value);return 0;
    }
};
void StartStatusDamage(ChapterHost& host,pal4::PalActorControlState& state,float duration,float interval,float value){
    PlayerStatusRuntime runtime(host);(void)pal4::PalActorControlPlayerStatus::Start(state,std::bit_cast<std::uint32_t>(duration),std::bit_cast<std::uint32_t>(interval),value,runtime);
}
void ApplyStatusDamageIfPlayer(ChapterHost& host,pal4::PalActorControlState& state,float value){
    PlayerStatusRuntime runtime(host);(void)pal4::PalActorControlPlayerStatus::ApplyIfPlayerExists(state,value,runtime);
}
}
void ApplyChapterStatusDamage(ChapterHost& host,float percentage){
    if(!host.controller.Initialized())throw std::logic_error("damage controller unavailable");
    const auto& state=host.controller.OriginalState();if(state.words[19]>=4)return;
    ControllerDamageRuntime runtime(host);(void)pal4::PalActorControlDamageFeedback::Apply(state,percentage,runtime);
}
void StartChapterStatusDamage(ChapterHost& host,float duration,float interval,float percentage){
    if(!host.controller.Initialized())throw std::logic_error("status damage controller unavailable");
    PlayerStatusRuntime runtime(host);
    host.controller.StartOriginalTimedDamage(duration,interval,percentage,runtime);
}
bool PollChapterStatusMode(ChapterHost& host){
    ControllerStatusModeRuntime runtime(host);return host.controller.PollOriginalStatusMode(runtime);
}
void EnableChapterStatus(ChapterHost& host,std::int32_t mode){
    class ScriptRuntime final:public pal4::IScriptStatusModeRuntime {
        ChapterHost& host_;
    public:
        explicit ScriptRuntime(ChapterHost& host):host_(host){}
        std::uint32_t ActorControl() override{return 1;}
        std::uint32_t ActivateStatusMode(std::uint32_t control,std::int32_t mode) override{
            if(control!=1 || !host_.controller.Initialized())throw std::logic_error("status controller unavailable");
            if(!host_.controller.State().actor)return 0;
            if(mode==1){if(!host_.effect_playback)throw std::logic_error("status effect owner unavailable");RequireStatusDamage(host_);}
            if(!host_.status_windows || !host_.player_actions || !host_.arena || !host_.sound_services)
                throw std::logic_error("status scene owners unavailable");
            if(!host_.monster_scene_runtime && !host_.arena->monsters_verified_empty)
                throw std::logic_error("status monster scene owner unavailable");
            ControllerStatusModeRuntime runtime(host_);
            return host_.controller.ActivateOriginalStatusMode(static_cast<std::uint32_t>(mode),runtime);
        }
    } runtime(host);
    (void)pal4::ScriptStatusMode::Enable(mode,runtime);
}
void SampleChapterDirectionInput(ChapterHost& s,float elapsed) {
    s.direction_input.SampleFrame(s.input_x,s.input_y,elapsed);
}
bool ChapterInvincibilityEffectActive(ChapterHost& s,std::uint32_t* handle) {
    if(!s.controller_invincibility) {
        if(handle[1])throw std::logic_error("controller invincibility owner is unavailable");
        return false;
    }
    return s.controller_invincibility->NeedsUpdate(handle);
}
void StopChapterInvincibilityEffect(ChapterHost& s,std::uint32_t* handle) {
    if(!s.controller_invincibility)throw std::logic_error("controller invincibility owner is unavailable");
    s.controller_invincibility->Update(handle);
}
void RefreshChapterInvincibility(ChapterHost& s,float seconds) {
    if(!s.effect_playback || !s.players.Prepared() || !s.controller.State().actor)
        throw std::logic_error("controller invincibility scene owner is unavailable");
    if(!s.controller_invincibility)
        s.controller_invincibility=std::make_unique<ControllerInvincibility>(s.controller,*s.effect_playback);
    s.controller_invincibility->Enable(seconds,s.players.Slots().at(*s.controller.State().actor).position);
}
void ClearChapterInvincibility(ChapterHost& s) {
    if(s.controller_invincibility) {
        s.controller_invincibility->Clear();
        s.controller_invincibility.reset();
    }
}
bool AdvanceChapterControllerInput(ChapterHost& s,const std::uint32_t* component,std::uint32_t actor,float elapsed) {
    if(!s.controller.Initialized() || component!=s.controller.OriginalState().words.data()+23)
        throw std::invalid_argument("foreign controller input component");
    if(!s.controller.State().actor || actor!=s.controller.OriginalState().words[1] || actor!=*s.controller.State().actor+1)
        throw std::invalid_argument("foreign controller input actor");
    if(!s.game_camera || !s.free_movement || !s.players.Prepared())
        throw std::logic_error("controller input owners are unavailable");
    const auto index=*s.controller.State().actor;
    const auto buttons=s.direction_input.Buttons();
    FreeControlInput input;input.right=buttons.right;input.left=buttons.left;
    input.forward=buttons.forward;input.backward=buttons.backward;
    if(s.controller.State().input.event_mode){
        const bool moving=input.forward || input.backward || s.controller.State().input.pending[3]!=0;
        return s.controller.UpdateEventInput(input,elapsed,
            [&](std::uint32_t command,float delta){(void)s.free_movement->AdvanceDiscrete(command,delta,moving);});
    }
    const auto pose=s.game_camera->Pose();
    return s.controller.UpdateFreeInput(input,{pose.right,pose.forward},s.players.Slots().at(index).position,elapsed,
        [&](Point3 direction,float delta){(void)s.free_movement->Advance(direction,delta);});
}
bool HandleChapterControllerInteraction(ChapterHost& s,const pal4::PalActorControlState& state,std::uint32_t actor,bool pressed) {
    if(!s.controller.Initialized() || &state!=&s.controller.OriginalState())throw std::invalid_argument("foreign controller interaction state");
    if(!s.controller.State().actor || actor!=state.words[1] || actor!=*s.controller.State().actor+1)
        throw std::invalid_argument("foreign controller interaction actor");
    if(!s.scene_interaction || !s.players.Prepared())throw std::logic_error("controller interaction owners are unavailable");
    const auto index=*s.controller.State().actor;const auto& player=s.players.Slots().at(index);
    if(!player.actor)throw std::logic_error("interaction actor resource is unavailable");
    const auto sphere=ActorBindSphere(*player.actor);
    if(!sphere)throw std::logic_error("interaction actor bounds are missing");
    return s.scene_interaction->Advance(pressed,s.confirm_suppressed,player.position,(*sphere)[3],(*sphere)[3],index,s.players.ActorIdentity(index));
}
void AdvanceChapterControllerStatus(ChapterHost& s,float elapsed) {
    if(!s.controller.Initialized() || !s.controller.State().enabled || !s.controller.State().actor ||
       !s.arena_ready || !s.arena_ready->Ready() || !s.game_camera || s.console.Active())return;
    if(s.controller.OriginalState().words[184]) {
        if(!s.controller_invincibility || !s.players.Prepared())
            throw std::logic_error("controller invincibility frame owner is not bound");
        const auto index=*s.controller.State().actor;
        s.controller_invincibility->Advance(elapsed,s.controller.OriginalState().words[1],
            s.players.Slots().at(index).position);
    }
    ControllerStatusRuntime runtime(s);s.controller.AdvanceOriginalStatus(elapsed,runtime);
}
void AdvanceChapterFreeControl(ChapterHost& s,float elapsed) {
    const auto distanceSteps=std::exchange(s.camera_distance_steps,0);
    const bool confirm=s.input_confirm || s.confirm_pending;s.confirm_pending=false;
    bool status_mode_active=false,hud_input_active=false;
    if(s.game && s.game->State()!=ScriptState::failed && s.error.empty()) {
        AdvanceChapterControllerStatus(s,elapsed);
        if(!s.console.Active() && s.controller.Initialized() && s.controller.State().enabled && s.controller.State().actor &&
           s.arena_ready && s.arena_ready->Ready() && s.game_camera) {
            status_mode_active=PollChapterStatusMode(s);
            if(!status_mode_active)hud_input_active=s.hud_movement->PointerInputFlag()!=0;
        }
    }
    // WorldState::Update does not advance world/controller collision until
    // ArenaReady; still run blocked-path input neutralization during loading.
    const bool blocked=!ChapterWorldReady(s) || !s.game || s.game->State()==ScriptState::failed || !s.error.empty() || s.console.Active() ||
        status_mode_active || hud_input_active ||
        !s.free_movement || !s.game_camera || !s.controller.State().enabled ||
        !s.controller.State().actor ||
        (s.dialog && s.dialog->View().visible) || (s.tutorial && s.tutorial->View().visible) ||
        (s.game_media && s.game_media->Waiting()) || (s.game_arena && s.game_arena->Waiting()) ||
        (s.game_effect && s.game_effect->State().active) ||
        (s.camera_tracks && (s.camera_tracks->Playing() || s.camera_tracks->Waiting())) ||
        (s.player_walks && s.player_walks->Active());
    const auto restore_modern=[&]{
#if PAL4_MODERN_GAMEPAD
        if(s.modern_movement_active && s.controller.Initialized() && s.controller.State().actor){
            s.controller.SetMovementMode(s.controller.State().input.mode);
            s.controller.SetAnalogMovementResult(false);
            if(s.player_actions)s.player_actions->SetTaskSpeed(*s.controller.State().actor,1);
        }
        s.modern_movement_active=false;
#endif
    };
    const auto suppress_jump=[&]{
        s.jump_key_suppressed=s.jump_key_held;s.jump_key_released=false;
        if(s.chapter_jump)s.chapter_jump->CancelCharge();
    };
    if(blocked){suppress_jump();restore_modern();s.camera_yaw_input=s.camera_pitch_input=0;if(s.scene_interaction)s.scene_interaction->Reset(confirm);s.free_control_active=false;s.free_idle={};return;}
    const auto index=*s.controller.State().actor;
    if(s.chapter_jump && s.chapter_jump->InFlight()){
        (void)s.chapter_jump->Advance(elapsed);
        s.free_control_active=false;s.free_idle={};return;
    }
    if(s.controller.OriginalState().words[183])throw std::logic_error("active controller dispatch requires the original frame owner");
    if(HandleChapterControllerInteraction(s,s.controller.OriginalState(),s.controller.OriginalState().words[1],confirm)){
        suppress_jump();restore_modern();s.camera_yaw_input=s.camera_pitch_input=0;s.free_control_active=false;s.free_idle={};return;
    }
    if((s.jump_key_held && !s.jump_key_suppressed) || s.jump_key_released){
        if(!s.chapter_jump)s.chapter_jump=std::make_unique<ChapterJump>(s);
        if(s.chapter_jump->Advance(elapsed)){
            s.free_control_active=false;s.free_idle={};return;
        }
    }
    if(s.camera_yaw_input || s.camera_pitch_input || distanceSteps)
        s.game_camera->Orbit(s.camera_yaw_input,s.camera_pitch_input,distanceSteps);
    s.camera_yaw_input=s.camera_pitch_input=0;
    if(s.camera_relative_keyboard){
        restore_modern();
        const auto pose=s.game_camera->Pose();
        const float x=pose.forward[0]*s.input_y-pose.right[0]*s.input_x;
        const float z=pose.forward[2]*s.input_y-pose.right[2]*s.input_x;
        const float length=std::hypot(x,z);
        s.free_control_active=length>.0001f;
        if(s.free_control_active)
            (void)s.free_movement->AdvanceKeyboard({x/length,0.f,z/length},elapsed);
        else
            s.controller.SetAnalogMovementResult(false);
    }else{
#if PAL4_MODERN_GAMEPAD
        const auto pose=s.game_camera->Pose();
        auto plan=PlanModernGamepad(s.input_x,s.input_y,{pose.right,pose.forward},s.players.Slots()[index].rotation[1],elapsed);
        if(plan.active){
#ifdef PAL4_ANDROID_DUAL_SCREEN
            sdl_game::LimitSecondaryMovement(plan);
#endif
            s.controller.SetAnalogMovementTuning(plan.mode,plan.speed_multiplier);
            s.player_actions->SetTaskSpeed(index,plan.animation_multiplier);
            (void)s.free_movement->AdvanceModern(plan.direction,elapsed);
            s.free_control_active=true;s.modern_movement_active=true;
        }else{restore_modern();s.free_control_active=false;}
#else
        s.free_control_active=AdvanceChapterControllerInput(s,s.controller.OriginalState().words.data()+23,
            s.controller.OriginalState().words[1],elapsed);
#endif
    }
    struct IdleServices {
        ChapterHost& host;std::uint32_t index;
        void ReleaseDialog(){} // 当前无自由交互对话owner；模态对白在上层门控。
        bool Completed(){const auto* playback=host.player_actions->Playback(index);return playback && playback->Completed();}
        std::string_view AnimationName(){return host.players.Slots()[index].animation;}
        std::uint32_t SetAnimation(std::string_view name){
            const bool selected=host.player_actions->SelectTaskAction(index,name);
            if(selected)SelectGameAnimation(host,index,name);
            return selected;
        }
        void SetRestart(){host.player_actions->SetTaskRestart(index,true);}
    } idle{s,index};
    pal4::UpdateActorControlIdle(s.free_idle,elapsed,s.free_control_active,idle);
}
}
