#include "core/characters/controller.h"
#include "core/characters/pal_actor_control_floor_sound.h"
#include "core/characters/actor_control_save_restore.h"
#include "core/characters/pal_actor_control.h"
#include "core/characters/pal_actor_control_actions.h"
#include "core/scene/floor_effect_kind.h"
#include "core/characters/actor_control_movement_mode.h"
#include "core/characters/actor_control_motion.h"
#include <bit>
#include <cmath>
#include <algorithm>
#include <ostream>
#include <stdexcept>

namespace pal4::portable {
std::uint8_t ActorController::RestoreSavedConfig(
    const pal4::BinaryXmlNode& document,
    IActorControlSaveRestoreRuntime& services) {
    if (!Initialized() || !original_ || !state_.actor ||
        !state_.database.actor)
        throw std::logic_error("Actor-Controller save restore requires the initialized selected actor");
    return RestoreActorControlSaveConfig(*original_, document, services);
}

ActorController::ActorController():original_(std::make_unique<pal4::PalActorControlState>()) {}
ActorController::~ActorController()=default;
void ActorController::TickOriginalFloorSound(float elapsed,pal4::IActorControlFloorSoundRuntime& runtime){
    if(!std::isfinite(elapsed)||elapsed<0.f)throw std::invalid_argument("invalid obstacle floor timer");
    (void)pal4::PalActorControlFloorSound::Tick(*original_,elapsed,runtime);
}
const pal4::PalActorControlState& ActorController::OriginalState() const noexcept { return *original_; }
bool ActorController::UpdateLocalFloatDisplayGate(bool entering) noexcept {
    // Display database is embedded in ActorControl at 0x8c.
    original_->words[35+32]=entering?0u:1u;
    return entering && original_->words[35+28]==0u;
}
void ActorController::SetAlwaysJump(bool enabled) noexcept {
    original_->words[0x110u/4u]=enabled;
}
#if defined(__ANDROID__) || defined(PAL4_IOS)
bool ActorController::AlwaysJump() const noexcept {
    return original_->words[0x110u/4u]!=0u;
}
#endif
void ActorController::Shutdown() noexcept {
    floor_callbacks_={};dummy_.reset();state_={};*original_={};
}
void ActorController::SyncOriginalInput() noexcept {
    auto& w=original_->words;
    w[24]=std::bit_cast<std::uint32_t>(state_.input.speed);
    w[25]=std::bit_cast<std::uint32_t>(state_.input.secondary_speed);
    w[26]=std::bit_cast<std::uint32_t>(state_.input.turn_scale);
    w[27]=state_.input.result;w[28]=state_.input.event_mode;
    for(unsigned i=0;i<4;++i)w[29+i]=state_.input.pending[i];
    w[33]=state_.input.mode;w[34]=std::bit_cast<std::uint32_t>(state_.input.multiplier);
}
void ActorController::Initialize(std::int32_t width,std::int32_t height,const Loader& load_dummy) {
    Shutdown();
    if(width<=0 || height<=0)throw std::invalid_argument("controller logical dimensions must be positive");
    ControllerState next;
    next.input.speed=std::bit_cast<float>(0x4329e666u);
    next.input.secondary_speed=std::bit_cast<float>(0x42fdcccdu);
    next.input.turn_scale=static_cast<float>(270.0/width);
    next.vertical_scale=static_cast<float>(40.0/height);
    next.horizontal_scale=static_cast<float>(120.0/width);
    auto dummy=std::make_unique<Actor>(load_dummy());
    if(dummy->frames.empty() || dummy->mesh.vertices.empty())throw std::runtime_error("empty controller JDumy resource");
    std::vector<Vertex> pose;SampleActorVertices(*dummy,-1,0,pose);
    // 原初始化只注册FL/FR地面分类入口；没有选中玩家时不会生成脚底特效。
    std::array<std::function<unsigned(std::string_view)>,2> callbacks;
    for(auto& callback:callbacks)callback=[](std::string_view path){return pal4::FloorEffectKind(path);};
    state_=next;SyncOriginalInput();
    original_->words[35+31]=1u;
    original_->words[35+32]=1u;
    original_->words[35+34]=1u;
    pal4::ActorControlMotionState motion;(void)pal4::ActorControlMotion::Construct(motion);
    const auto motion_words=std::bit_cast<std::array<std::uint32_t,18>>(motion);
    std::copy(motion_words.begin(),motion_words.end(),original_->words.begin()+165);
    floor_callbacks_=std::move(callbacks);dummy_=std::move(dummy);
}
std::uint32_t ActorController::SetMovementMode(std::uint32_t mode) {
    if(!Initialized())throw std::logic_error("movement mode before controller initialization");
    state_.input.mode=mode;
    const auto result=pal4::ApplyActorMovementMode(mode,state_.input.multiplier,state_.input.speed);
    SyncOriginalInput();return result;
}
void ActorController::SetAnalogMovementTuning(std::uint32_t mode,float multiplier) {
    if(mode>2 || !std::isfinite(multiplier) || multiplier<=0 || multiplier>1.5f)
        throw std::invalid_argument("invalid analog movement tuning");
    if(!Initialized())throw std::logic_error("analog movement before controller initialization");
    if(state_.input.mode!=mode)SetMovementMode(mode);
    state_.input.speed=169.89999f*multiplier;
    SyncOriginalInput();
}
void ActorController::SetAnalogMovementResult(bool moved) {
    if(!Initialized())throw std::logic_error("analog result before controller initialization");
    state_.input.result=moved?1u:0u;
    SyncOriginalInput();
}
unsigned ActorController::ClassifyFloor(unsigned foot,std::string_view path) const {
    if(foot>=floor_callbacks_.size() || !floor_callbacks_[foot])throw std::logic_error("controller floor callback is not registered");
    return floor_callbacks_[foot](path);
}
void ActorController::DispatchFootEffect(unsigned foot,std::string_view path,pal4::IActorControlFloorSoundRuntime& runtime){
    const auto mode=ClassifyFloor(foot,path);
    if(mode)pal4::PalActorControlFootEffect::Spawn(*original_,mode,runtime);
}
void ActorController::SetSceneMode(bool enabled){
    if(!Initialized())throw std::logic_error("controller scene mode before initialization");
    state_.input.event_mode=enabled?1u:0u;
    (void)pal4::PalActorControlActions::SetWord28(*original_,state_.input.event_mode);
}
void ActorController::SelectActor(std::uint32_t index,std::uint32_t scene_type) {
    if(!Initialized() || index>=4)throw std::logic_error("controller player scene binding is not ready");
    state_.actor=index;state_.database.actor=index;
    state_.input.result=0;state_.input.pending={};SetSceneMode(scene_type!=1);
    state_.motion.active=false;state_.motion.pending=false;state_.motion.reached=true;state_.motion.mode=0;
    state_.input_vector={};state_.transient={};
    original_->words[1]=index+1;original_->words[19]=index;original_->words[183]=0;
    original_->words[20]=original_->words[21]=original_->words[22]=0;
    std::array<std::uint32_t,18> motion_words;std::copy_n(original_->words.begin()+165,18,motion_words.begin());
    auto motion=std::bit_cast<pal4::ActorControlMotionState>(motion_words);(void)pal4::ActorControlMotion::Reset(motion);
    motion_words=std::bit_cast<std::array<std::uint32_t,18>>(motion);std::copy(motion_words.begin(),motion_words.end(),original_->words.begin()+165);
    SyncOriginalInput();
}
void WriteControllerReport(std::ostream& output,const ActorController& controller) {
    const auto& state=controller.State();const auto* dummy=controller.Dummy();
    output<<"{\"initialized\":"<<(controller.Initialized()?"true":"false")
        <<",\"modern_gamepad\":"<<(PAL4_MODERN_GAMEPAD?"true":"false")
        <<",\"pointer_bits\":"<<sizeof(void*)*8<<",\"dummy_frames\":"<<(dummy?dummy->frames.size():0)
        <<",\"dummy_vertices\":"<<(dummy?dummy->mesh.vertices.size():0)
        <<",\"floor_callbacks_registered\":"<<(controller.FloorCallbacksRegistered()?"true":"false")
        <<",\"floor_effect_rendering_bound\":false,\"gameplay_initialized\":false,\"enabled\":"<<(state.enabled?"true":"false")
        <<",\"reset_count\":"<<state.reset_count<<",\"animation_scale\":"<<state.animation_scale
        <<",\"actor_selected\":"<<(state.actor?"true":"false")<<",\"database_actor_selected\":"<<(state.database.actor?"true":"false")
        <<",\"motion_active\":"<<(state.motion.active?"true":"false")<<",\"motion_pending\":"<<(state.motion.pending?"true":"false")
        <<",\"motion_reached\":"<<(state.motion.reached?"true":"false")<<",\"motion_mode\":"<<state.motion.mode
        <<",\"motion_speed\":"<<state.motion.speed<<",\"input_result\":"<<state.input.result<<",\"input_mode\":"<<state.input.mode
        <<",\"event_mode\":"<<state.input.event_mode<<",\"value_bits\":[";
    bool first=true;
    for(float value:{state.input.speed,state.input.secondary_speed,state.input.turn_scale,state.vertical_scale,state.horizontal_scale,state.input.multiplier,
                      state.interaction_distance,state.collision_radius,state.floor_elapsed}) {
        if(!first)output<<',';
        first=false;output<<std::bit_cast<std::uint32_t>(value);
    }
    output<<"],\"original_status_mode\":";
    if(controller.Initialized())output<<controller.OriginalState().words[202];else output<<"null";
    output<<",\"database_flags\":[";
    for(std::size_t i=0;i<state.database.flags.size();++i){if(i)output<<',';output<<state.database.flags[i];}
    output<<"]}";
    if(!output)throw std::runtime_error("cannot write controller report");
}
} // namespace pal4::portable
