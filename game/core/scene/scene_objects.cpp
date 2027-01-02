#include "core/base/frame_profile.h"
#include "core/scene/scene_objects.h"
#include "core/scripting/script_object_action.h"
#include "core/scripting/script_object_blend.h"
#include "core/scripting/script_object_timed_move.h"
#include "core/scripting/script_object_timed_scale.h"
#include "core/math/float_interpolator.h"
#include "core/scripting/script_stack.h"
#include "ui/game/minimap.h"
#include "core/scene/scene_events.h"
#include "core/scene/scene_climb.h"
#include "core/scene/gob_normal.h"
#include "core/scripting/script_object_research.h"
#include "core/scripting/script_object_touch.h"
#include "core/characters/player.h"
#include "core/characters/pal_actor_control_dialog.h"
#include "core/objects/pal_game_object_manager_visit.h"
#include "core/math/game_vector_math.h"
#include "core/math/frame_rotation.h"
#include <numeric>
#include "core/characters/animation_table.h"
#include "core/characters/actor_dff_source.h"
#include "core/characters/original_animation.h"
#include "core/scripting/script_object_visibility.h"
#include "core/scene/game_arena_script_clump_callbacks.h"
#include "core/scene/gob_object_base.h"
#include "core/scene/gob_action.h"
#include "core/scene/gob_effect.h"
#include "core/scene/gob_get_item.h"
#include "core/scene/game_world_fade_queue.h"
#include "core/base/game_text_format.h"
#include "core/inventory/inventory.h"
#include "core/inventory/equipment_inventory.h"
#include "core/scene/gob_machine.h"
#include "core/scene/gob_obstacle.h"
#include "core/scene/gob_obstacle_combat_callback.h"
#include "core/scene/gob_obstacle_physics.h"
#include "core/scene/scene_obstacle_config.h"
#include "core/scene/gob_sound.h"
#include "core/scene/gob_sound_config.h"
#include "core/scene/gob_sound_tick.h"
#include "media/audio/sound_3d.h"
#include "core/session/gameplay_crt_random.h"
#include "core/scene/gob_effect_instance.h"
#include "core/scene/scene_machine.h"
#include "core/base/local_float_frame.h"
#include "core/base/local_float_player_carrier.h"
#include "core/characters/movement_secondary_helpers.h"
#include "core/objects/object_memory.h"
#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <limits>
#include <map>
#include <set>
#include <ostream>
#include <stdexcept>
#include <utility>
#include <exception>
namespace pal4::portable {
namespace {
void Require(bool valid,const char* message){if(!valid)throw std::logic_error(message);}
const pal4::BinaryXmlAttribute* Attribute(const pal4::BinaryXmlNode& node,std::string_view key) {
    if(const auto* value=node.FindAttribute(key))return value;
    for(const auto& child:node.children)if(const auto* value=Attribute(child,key))return value;
    return nullptr;
}
const pal4::BinaryXmlNode* SoundNode(const pal4::BinaryXmlNode& root) {
    if(root.name=="PAL4-GameObject-Parameters")
        for(const auto& child:root.children)if(child.name=="PAL4-GameObject-sound")return &child;
    for(const auto& parent:root.children)if(parent.name=="PAL4-GameObject-Parameters")
        for(const auto& child:parent.children)if(child.name=="PAL4-GameObject-sound")return &child;
    return nullptr;
}
std::int32_t Integer(float value) {
    if(!std::isfinite(value) || value<-2147483648.f || value>=2147483648.f)return std::numeric_limits<std::int32_t>::min();
    return static_cast<std::int32_t>(value);
}
}
struct SceneObjects::Impl final:pal4::IScriptObjectVisibilityRuntime,pal4::IGameArenaScriptClumpRuntime,
    pal4::IGobObjectParameterValueRuntime,pal4::IGobObjectVisibilityRuntime,pal4::IGobActionVisibilityRuntime,pal4::IGobActionConfigValueRuntime,pal4::IGobActionUpdateRuntime,pal4::IGobClumpAdapterRuntime,pal4::IGobInteractionBoundsRuntime,pal4::IGobResearchUseRuntime {
    struct Obstacle {
        static constexpr std::uint32_t first_word=0x2d8;
        SceneObstacleConfig config;
        std::array<std::uint32_t,(GobObstacle::kSize-first_word)/4> words{};
        float radius{};
        std::uint32_t immediate_status_calls{};
        std::uint32_t timed_status_starts{};
        std::uint32_t& Word(std::uint32_t offset){return words.at((offset-first_word)/4);}
        void Float(std::uint32_t offset,float value){Word(offset)=std::bit_cast<std::uint32_t>(value);}
        [[nodiscard]] EffectPlayback::Handle Handle(){
            return {Word(GobObstacle::kEffectHandleOffset),Word(GobObstacle::kEffectHandleOffset+4)};
        }
    };
    struct Object {std::map<std::uint32_t,std::uint32_t> words;std::shared_ptr<SceneObjectResource> resource;std::optional<ActorRuntimeState> graphics_state;std::unique_ptr<ActorPlayback> playback;std::unique_ptr<GobEffectInstance> effect;std::vector<std::pair<std::string,std::string>> animation_table;std::string missing_animation;bool animation_hierarchy_missing{},initial_effect_pending{};
        // Destroy task/animation-image borrowers before the actual playback.
        std::unique_ptr<SceneMachine> machine;
        std::unique_ptr<LocalFloatFrame> local_float;
        std::optional<Obstacle> obstacle;
        std::vector<EffectPlayback::Handle> attached_machine_effects;
        std::vector<std::uint32_t> collision_shapes;Matrix collision_model{};float collision_time{-1};std::string collision_action,initial_effect_issue,sound_name;bool sound_config{},attachment_borrowed{},helper_registered{};
        std::unique_ptr<std::vector<Matrix>> fixed_collision_frames;
    };
    const ArenaResources& arena;SceneMinimap& minimap;GobMemberReader read;
    EffectPlayback* effects{};MovementSecondaryHelpers* secondary_helpers{};SceneCollision* movement_collision{};ISceneClimbMotion* climb_motion{};CollisionEligibility collision_eligibility;
    std::optional<SceneSoundBindings> sound_bindings;
    std::optional<SceneMachineBindings> pickup_bindings;
    std::vector<std::uint32_t> disappearance_queue,appearance_queue;
    struct ScriptActionWait {
        pal4::ObjectActionWaitState state{};
        ScriptToken token;
        bool blocking{}, registered{}, completed{};
    };
    std::vector<ScriptActionWait> script_actions;
    std::vector<ScriptToken> replaced_script_actions;
    struct ScriptMoveWait { pal4::TimedObjectMoveWaitState state{}; ScriptToken token; bool blocking{},registered{},completed{}; };
    std::vector<ScriptMoveWait> script_moves;
    std::vector<ScriptMoveWait> script_scales;
    std::vector<ScriptToken> replaced_script_moves;
    struct ScriptBlendWait {
        pal4::ObjectBlendWaitState state{};
        ScriptToken token;
        bool blocking{}, registered{}, completed{};
    };
    std::vector<ScriptBlendWait> script_blends;
    struct ObjectBlendRuntime final : pal4::IScriptObjectBlendRuntime {
        Impl& owner;
        ScriptBlendWait& entry;
        ObjectBlendRuntime(Impl& scene, ScriptBlendWait& wait) : owner(scene), entry(wait) {}
        std::uint32_t ObjectManager() override { return owner.ObjectManager(); }
        std::uint32_t FindByName(std::uint32_t manager_handle, std::string_view name) override {
            return owner.FindByName(manager_handle, name);
        }
        pal4::ObjectBlendWaitState* AllocateWait(std::uint32_t size) override {
            Require(size == sizeof(entry.state), "invalid GOB blend wait size");
            return &entry.state;
        }
        std::uint32_t ScriptExecutor() override { return 0; }
        void ConstructWait(pal4::ObjectBlendWaitState&, std::uint8_t mode, std::uint32_t) override {
            entry.blocking = mode != 0;
        }
        void FlushWait(pal4::ObjectBlendWaitState&) override {}
        std::uint32_t AddHandler(std::uint32_t, pal4::ObjectBlendWaitState*) override {
            entry.registered = true;
            return 1;
        }
        void SetMaterialFlags(std::uint32_t object, std::uint32_t rgba) override {
            // The native operation touches the object's clump, not any
            // particles owned separately by a type-8 effect dummy.
            if (const auto& resource = owner.objects[owner.Index(object)].resource)
                resource->SetMaterialColor(rgba);
        }
        bool HasAnimatedObject(std::uint32_t object) override { return owner.ReadWord(object + 0x184u) != 0; }
        void RemoveAnimatedObject(std::uint32_t object) override { owner.RemoveAnimatedObject(world, object); }
        void SetVisible(std::uint32_t object, bool visible) override { owner.SetObjectState(object, visible); }
        void AddAnimatedObject(std::uint32_t object) override { owner.AddAnimatedObject(world, object); }
        std::uint8_t InterpolateAlpha(float start, float end, float ratio) override {
            const float left = (1.f - ratio) * start;
            const float right = end * ratio;
            return static_cast<std::uint8_t>(left + right);
        }
        void CloseWait(pal4::ObjectBlendWaitState&) override { entry.completed = true; }
        void Finish() {
            if (entry.completed) return;
            if (entry.state.vtable_address == pal4::ScriptObjectBlend::kOutVtable)
                pal4::ScriptObjectBlend(*this).FinishOut(entry.state);
            else {
                SetMaterialFlags(entry.state.object, 0xffffffffu);
                CloseWait(entry.state);
            }
        }
    };
    struct ObjectMoveRuntime final:pal4::IScriptObjectTimedMoveRuntime {
        Impl& owner; ScriptMoveWait& entry;
        ObjectMoveRuntime(Impl& o,ScriptMoveWait& e):owner(o),entry(e){}
        std::uint32_t ObjectManager()override{return owner.ObjectManager();}
        std::uint32_t FindByName(std::uint32_t m,std::string_view n)override{return owner.FindByName(m,n);}
        bool HasAnimatedObject(std::uint32_t o)override{return owner.ReadWord(o+0x184u)!=0;}
        pal4::TimedMovePosition ReadPosition(std::uint32_t o)override{return owner.states[owner.Index(o)].position;}
        pal4::TimedObjectMoveWaitState* AllocateWait(std::uint32_t n)override{Require(n==sizeof(entry.state),"invalid GOB move wait size");return &entry.state;}
        std::uint32_t ScriptExecutor()override{return 0;}
        void ConstructWait(pal4::TimedObjectMoveWaitState&,std::uint8_t m,std::uint32_t)override{entry.blocking=m!=0;}
        void AssignName(pal4::TimedObjectMoveWaitState&,std::string_view)override{}
        void FlushWait(pal4::TimedObjectMoveWaitState&)override{}
        void AddHandler(std::uint32_t,pal4::TimedObjectMoveWaitState*)override{entry.registered=true;}
        std::uint32_t CleanupName()override{return 0;}
        float Interpolate(float a,float b,float r)override{return a+(b-a)*r;}
        void SetPosition(std::uint32_t o,const pal4::TimedMovePosition& p,std::uint32_t mode)override{
            Require(mode==0,"invalid GOB move mode");
            owner.SetObjectPosition(owner.Index(o),p);
        }
        void CloseWait(pal4::TimedObjectMoveWaitState&)override{entry.completed=true;}
    };
    struct ObjectScaleRuntime final:pal4::IScriptObjectTimedScaleRuntime {
        Impl& owner;ScriptMoveWait& entry;
        ObjectScaleRuntime(Impl& scene,ScriptMoveWait& scale):owner(scene),entry(scale){}
        std::uint32_t ObjectManager() override{return owner.ObjectManager();}
        std::uint32_t FindByName(std::uint32_t object_manager,std::string_view name) override{return owner.FindByName(object_manager,name);}
        // The RW adapter checks object+184 (visibility), not animation/TAB
        // presence. The original liquid surface is static geometry.
        bool HasAnimatedObject(std::uint32_t object) override{return owner.ReadWord(object+0x184u)!=0;}
        pal4::TimedMovePosition ReadScale(std::uint32_t object) override{
            const auto scale=owner.states[owner.Index(object)].scale;
            return {scale,scale,scale};
        }
        pal4::TimedObjectScaleWaitState* AllocateWait(std::uint32_t bytes) override{
            Require(bytes==sizeof(entry.state),"invalid GOB scale wait size");return &entry.state;
        }
        std::uint32_t ScriptExecutor() override{return 0;}
        void ConstructWait(pal4::TimedObjectScaleWaitState&,std::uint8_t,std::uint32_t) override{}
        void FlushWait(pal4::TimedObjectScaleWaitState&) override{}
        std::uint32_t AddHandler(std::uint32_t,pal4::TimedObjectScaleWaitState*) override{entry.registered=true;return 1;}
        float Interpolate(float start,float target,float fraction) override{
            struct Linear final:pal4::IFloatInterpolationRuntime{
                double CosineApproximation(float) override{throw std::logic_error("unexpected GOB scale cosine");}
            } math;
            return static_cast<float>(pal4::FloatInterpolator::Interpolate(start,target,fraction,0,math));
        }
        void SetScale(std::uint32_t object,const pal4::TimedMovePosition& scale,std::uint32_t mode) override{
            Require(mode==0 && scale[0]==scale[1] && scale[0]==scale[2],"invalid uniform GOB scale");
            const auto i=owner.Index(object);
            owner.WriteWord(object+0x1acu,std::bit_cast<std::uint32_t>(scale[0]));
            owner.ApplyScale(object,scale[0],mode);
            owner.SyncMovement(i);
        }
        void CloseWait(pal4::TimedObjectScaleWaitState&) override{entry.completed=true;}
    };


    struct ObjectActionRuntime final : pal4::IScriptObjectActionRuntime {
        Impl& owner;
        ScriptActionWait& entry;
        ObjectActionRuntime(Impl& scene, ScriptActionWait& action) : owner(scene), entry(action) {}
        ActorPlayback& Playback(std::uint32_t object) {
            auto& playback = owner.objects[owner.Index(object)].playback;
            Require(bool(playback), "GOB script action is missing original playback");
            return *playback;
        }
        std::uint32_t ObjectManager() override { return owner.ObjectManager(); }
        std::uint32_t FindByName(std::uint32_t manager_handle, std::string_view name) override {
            return owner.FindByName(manager_handle, name);
        }
        std::uint32_t ObjectType(std::uint32_t object) override { return owner.states[owner.Index(object)].type; }
        std::string_view AnimationName(std::uint32_t object) override { return Playback(object).Action(); }
        void SelectAnimation(std::uint32_t object, std::string_view name) override {
            (void)Playback(object).SelectCaseInsensitive(name);
        }
        void SetAnimationTime(std::uint32_t object, float time) override { Playback(object).Seek(time); }
        void ClearAnimationFlag(std::uint32_t object, std::uint32_t flag) override { Playback(object).SetPause(flag != 0); }
        void SetAnimationFlag(std::uint32_t object, std::uint32_t flag) override { Playback(object).SetRestart(flag != 0); }
        bool AnimationFlag(std::uint32_t object) override { return Playback(object).Completed(); }
        float AnimationLength(std::uint32_t object) override { return Playback(object).Duration(); }
        pal4::ObjectActionWaitState* AllocateWait(std::uint32_t bytes) override {
            Require(bytes == sizeof(entry.state), "Unexpected GOB action wait size");
            return &entry.state;
        }
        std::uint32_t ScriptExecutor() override { return 0; }
        void ConstructWait(pal4::ObjectActionWaitState&, std::uint8_t mode, std::uint32_t) override {
            entry.blocking = mode != 0;
        }
        // The portable queue names this handler by its unique scene object.
        void AssignName(pal4::ObjectActionWaitState&, std::string_view) override {}
        void FlushWait(pal4::ObjectActionWaitState&) override {}
        void AddHandler(std::uint32_t, pal4::ObjectActionWaitState*) override { entry.registered = true; }
        std::uint32_t CleanupName() override { return 0; }
        void CloseWait(pal4::ObjectActionWaitState&) override { entry.completed = true; }
    };
    std::function<void(float)> obstacle_damage;
    void ApplyObstacleDamage(std::size_t index,float damage) {
        obstacle_damage(damage);
        ++objects[index].obstacle->immediate_status_calls;
    }
    void StartObstacleStatus(std::size_t index,float duration,float interval,float damage) {
        Require(pickup_bindings && pickup_bindings->obstacle_timed_status,"Obstacle timed status owner is not bound");
        pickup_bindings->obstacle_timed_status(duration,interval,damage);
        ++objects[index].obstacle->timed_status_starts;
    }
    // Unique logical identities across the scene, with per-Machine allocator
    // ownership. Retired after all actual typed image borrowers.
    ObjectMemory machine_memory;
    std::vector<SceneObjectState> states;std::vector<Object> objects;
    std::vector<std::size_t> interaction_order;
    std::vector<std::size_t> machine_order;
    std::size_t loading{};
    std::uint32_t calls{},matched{},logs{},updates{};std::string last_name;bool last_visible{};
    bool graphics_suspended{},graphics_transition{};unsigned operations{};
    std::weak_ptr<SceneObjectGraphicsResume::Data> pending_resume;
    bool machine_binding_failed{};
    void RequireRunning()const{Require(!graphics_suspended&&!graphics_transition&&!machine_binding_failed,"scene object gameplay is frozen or machine binding failed");}
    struct Operation {
        Impl& owner;
        explicit Operation(Impl& s):owner(s){s.RequireRunning();++s.operations;}
        ~Operation(){--owner.operations;}
    };
    struct GraphicsTransition {
        Impl& owner;bool active{true};
        explicit GraphicsTransition(Impl& s):owner(s){Require(!s.operations&&!s.graphics_transition,"graphics transition during scene object operation");s.graphics_transition=true;}
        ~GraphicsTransition(){if(active)owner.graphics_transition=false;}
    };
    static constexpr std::uint32_t world=0x2000,manager=0x3000,map=0x4000;
    Impl(const ArenaResources& a,SceneMinimap& m,GobMemberReader r,EffectPlayback* e):arena(a),minimap(m),read(std::move(r)),effects(e){}
    ~Impl(){
        // Also runs after an interrupted constructor: detach actual entries
        // before retiring their animation borrowers and resource owners.
        for(std::size_t i=0;i<objects.size();++i){
            ReleaseObstacleEffect(i);
            if(objects[i].resource&&states[i].world_attached){
                objects[i].resource->LeaveWorld();states[i].world_attached=false;
            }
        }
    }
    struct SoundRuntime final:pal4::IGobSoundTickRuntime,pal4::IGobSoundConfigValueRuntime {
        Impl& owner;std::size_t index;const pal4::BinaryXmlNode* node;
        SoundRuntime(Impl& o,std::size_t i,const pal4::BinaryXmlNode* n):owner(o),index(i),node(n){}
        std::uint32_t Base()const{return Handle(index);}
        SceneSoundBindings& Services(){Require(owner.sound_bindings.has_value(),"GOB sound services are not bound");auto& s=*owner.sound_bindings;s.require_backend();return s;}
        std::uint32_t ReadWord(std::uint32_t address) override {
            if(address==Base()+0x1e8)return owner.objects[index].sound_name.empty()?0:1;
            if(address==Base()+0x1e0 || address==Base()+0x1dc || (address>=Base()+0x1f4 && address<=Base()+0x204))return owner.objects[index].words[address-Base()];
            return owner.ReadWord(address);
        }
        void WriteWord(std::uint32_t address,std::uint32_t value) override{Require(address>=Base() && address<Base()+0x1000,"foreign GOB sound word");owner.objects[index].words[address-Base()]=value;}
        float ReadFloat(std::uint32_t address) override{return std::bit_cast<float>(ReadWord(address));}
        void WriteFloat(std::uint32_t address,float value) override{WriteWord(address,std::bit_cast<std::uint32_t>(value));}
        std::uint32_t GetSoundConfigNode(std::uint32_t object) override{Require(object==Base(),"foreign GOB sound");return node?1:0;}
        std::string_view ReadCString(std::uint32_t token) override{Require(token<=1,"foreign GOB sound name");return token?std::string_view(owner.objects[index].sound_name):std::string_view{};}
        bool IsAudioPlaying(std::uint32_t handle) override{Require(handle==Base()+0x1e0,"foreign GOB audio handle");const auto id=ReadWord(handle);return id && Services().sounds.IsPlaying(id);}
        std::uint8_t StopAudio(std::uint32_t handle) override{const auto id=ReadWord(handle);return id && Services().sounds.Suspend(id);}
        std::uint8_t PauseAudio(std::uint32_t handle) override{const auto id=ReadWord(handle);return id && Services().sounds.Resume(id);}
        std::uint8_t CheckAudioActive(std::uint32_t handle) override{const auto id=ReadWord(handle);return id && Services().sounds.Exists(id);}
        std::uint32_t PlayAudioHandle(std::uint32_t handle) override{const auto id=ReadWord(handle);const auto result=id && Services().sounds.Stop(id);WriteWord(handle,0);return result;}
        std::string ReadConfigString(std::uint32_t token,std::string_view key,std::string_view fallback) override{Require(token==1 && node,"foreign GOB sound config");const auto* a=node->FindAttribute(key);const auto* value=a?std::get_if<std::string>(&a->value):nullptr;return value?*value:std::string(fallback);}
        float ReadConfigFloat(std::uint32_t token,std::string_view key,float fallback) override{Require(token==1 && node,"foreign GOB sound config");const auto* a=node->FindAttribute(key);return a?a->ToFloat(fallback):fallback;}
        void AssignNameRecord(std::uint32_t record,std::string_view name) override{Require(record==Base()+pal4::GobSound::kNameRecordOffset,"foreign GOB sound name record");owner.objects[index].sound_name=name;}
        pal4::GobSoundVector ActiveCameraPosition() override{const auto p=Services().camera_position();return {p[0],p[1],p[2]};}
        float CalculateVectorMagnitude(const pal4::GobSoundVector& v) override{return Services().magnitude({v.x,v.y,v.z});}
        float AudibleRadius(std::uint32_t object) override{Require(object==Base(),"foreign GOB sound radius");return std::bit_cast<float>(owner.ReadWord(object+0x19c));}
        std::uint32_t TimeMilliseconds() override{return Services().milliseconds();}
        float RandomDelay(float a,float b,float seed) override{
            auto& random=Services().random;
            if(seed>0.f){
                Require(std::isfinite(seed) && seed<=4294967296.f,"invalid GOB sound random seed");
                random.Seed(static_cast<std::uint32_t>(static_cast<std::uint64_t>(seed)),CrtRandomSite::game);
            }
            const auto value=random.Next15(CrtRandomSite::game);
            return static_cast<float>(static_cast<double>(value)*0.00003051850947599719*static_cast<double>(b-a)+a);
        }
        std::string BuildSoundPath(std::string_view name) override{return "gamedata\\PALSound\\"+std::string(name)+".wav";}
        std::uint32_t Play3DSound(const pal4::GobSoundVector&,std::string_view path,const pal4::GobSoundVector& p,std::uint32_t loops,float max,float min) override{return Services().sounds.Play(path,{p.x,p.y,p.z},loops,max,min);}
        void ApplyMovement(std::uint32_t object,const pal4::GobSoundVector& p,std::uint32_t flag) override{Require(object==Base(),"foreign GOB sound movement");Services().apply_movement(index,{p.x,p.y,p.z},flag);}
        std::uint32_t UpdateClumpIfVisible(std::uint32_t object,float elapsed) override{Require(object==Base(),"foreign GOB sound clump");return Services().update_clump(index,elapsed);}
    };
    static std::uint32_t Handle(std::size_t i){return 0x100000+static_cast<std::uint32_t>(i)*0x1000;}
    std::size_t Index(std::uint32_t handle) const {
        Require(handle>=0x100000,"invalid scene object handle");const auto i=(handle-0x100000)/0x1000;
        Require(i<states.size(),"scene object handle outside collection");return i;
    }
    std::size_t ClumpIndex(std::uint32_t clump) const {
        Require(clump>=0x10000 && clump-0x10000<states.size(),"invalid scene object clump");return clump-0x10000;
    }
    ActorPlayback* Animation(std::uint32_t state){const auto i=Index(state);Require(state==Handle(i)+pal4::GobAction::kAnimationOffset,"invalid GOBAction animation state");return objects[i].playback.get();}
    void PublishMachine(std::size_t i) {
        if(const auto& machine=objects[i].machine){
            auto& s=states[i];s.visible=machine->Read(0x184);s.active=machine->Read(0x170);
            s.uses=machine->Read(0x198);s.marker=machine->Read(0x1b0);s.scale=std::bit_cast<float>(machine->Read(0x1ac));
            for(unsigned k=0;k<3;++k){s.position[k]=std::bit_cast<float>(machine->Read(0xac+k*4));s.rotation[k]=std::bit_cast<float>(machine->Read(0xa0+k*4));}
        }
    }
    std::uint32_t ReadWord(std::uint32_t address) override {
        if(address==world+48)return 1;
        if(address==world+8)return 1;
        if(address==world+0xe0)return 2;
        const auto i=Index(address);const auto offset=address-Handle(i);const auto& s=states[i];
        if(objects[i].machine)return objects[i].machine->Read(offset);
        if(offset>=0xac && offset<=0xb4 && offset%4==0)return std::bit_cast<std::uint32_t>(s.position[(offset-0xac)/4]);
        switch(offset){case 0x14:return (s.actor || s.type==8)?0x10000+static_cast<std::uint32_t>(i):0;case 0x18:return 0;case 0x170:return s.active;case 0x184:return s.visible;case 0x198:return s.uses;case 0x1b0:return s.marker;default:return objects[i].words.at(offset);}
    }
    void WriteWord(std::uint32_t address,std::uint32_t value) override {
        const auto i=Index(address);const auto offset=address-Handle(i);auto& s=states[i];
        if(objects[i].machine){objects[i].machine->Write(offset,value);PublishMachine(i);return;}
        if(offset==0x184)s.visible=value;
        else if(offset==0x198)s.uses=value;
        else if(offset==0x1b0)s.marker=value;
        else objects[i].words[offset]=value;
    }
    float InteractionThreshold(std::uint32_t object) override{return std::bit_cast<float>(ReadWord(object+0x19c));}
    double PlanarMagnitude(float x,float z) override {
        static const auto tables=[]{pal4::GameMathTables value;(void)value.CalculateSquareRootTable();return value;}();
        return pal4::GameVectorMath::ApproximateMagnitude({x,0,z},tables);
    }
    void AddActiveSceneObject(std::uint32_t object,float seconds) override {
        Require(seconds==1,"unexpected GOB disappearance context");auto& state=states[Index(object)];
        if(!state.visible || state.disappearance_requested)return;
        disappearance_queue.insert(disappearance_queue.end(),{object,std::bit_cast<std::uint32_t>(seconds),0u});
        state.disappearance_requested=true;
    }
    void Reveal(std::uint32_t object,float seconds){
        // 0x51ceb0 uses a separate fade-in list, keyed by case-insensitive GOB name.
        const auto index=Index(object);
        const auto& name=states[index].name;
        for(std::size_t i=0;i<appearance_queue.size();i+=3){
            const auto& other=states[Index(appearance_queue[i])].name;
            if(std::equal(name.begin(),name.end(),other.begin(),other.end(),
                [](unsigned char a,unsigned char b){return std::tolower(a)==std::tolower(b);}))return;
        }
        SetObjectState(object,1);
        if(objects[index].resource)objects[index].resource->SetMaterialColor(0u);
        AddAnimatedObject(world,object);
        appearance_queue.insert(appearance_queue.end(),{object,std::bit_cast<std::uint32_t>(seconds),0u});
    }
    void AdvanceFades(float elapsed){
        if(disappearance_queue.empty() && appearance_queue.empty())return;
        struct Runtime final:pal4::IGameWorldFadeRuntime {
            static constexpr std::uint32_t Records(){return 0x70000000u;}
            Impl& owner;std::vector<std::uint32_t>& queue;std::uint32_t begin;
            Runtime(Impl& value,std::vector<std::uint32_t>& records,std::uint32_t offset)
                :owner(value),queue(records),begin(world+offset){}
            std::uint32_t ReadWord(std::uint32_t address)override{
                if(address==begin)return Records();
                if(address==begin+4u)return Records()+static_cast<std::uint32_t>(queue.size()*4u);
                if(address>=Records() && address<Records()+queue.size()*4u && (address-Records())%4u==0)
                    return queue[(address-Records())/4u];
                return owner.ReadWord(address);
            }
            void WriteWord(std::uint32_t address,std::uint32_t value)override{
                if(address==begin+4u){Require(value>=Records() && (value-Records())%4u==0,"invalid GOB fade end");queue.resize((value-Records())/4u);return;}
                Require(address>=Records() && address<Records()+queue.size()*4u && (address-Records())%4u==0,"invalid GOB fade record");
                queue[(address-Records())/4u]=value;
            }
            std::uint32_t SetMaterialFlags(std::uint32_t clump,std::uint32_t rgba)override{
                const auto index=owner.ClumpIndex(clump);if(owner.objects[index].resource)owner.objects[index].resource->SetMaterialColor(rgba);return clump;
            }
            void ScriptOnRemove(std::uint32_t arena,std::uint32_t object,pal4::GameWorldFadeRemoval kind)override{
                Require(arena==world && kind==pal4::GameWorldFadeRemoval::ScriptOnRemove3,"invalid GOB fade removal");
                owner.RemoveAnimatedObject(world,object);owner.states[owner.Index(object)].disappearance_requested=false;
            }
        };
        Runtime out(*this,disappearance_queue,620u),in(*this,appearance_queue,636u);
        (void)pal4::GameWorldFadeQueue::Advance(world,elapsed,out);
        (void)pal4::GameWorldFadeQueue::AdvanceIn(world,elapsed,in);
        // The shared queue also removes entries hidden by a separate script.
        for(std::size_t i=0;i<states.size();++i)if(states[i].disappearance_requested){
            const auto object=Handle(i);bool queued=false;
            for(std::size_t j=0;j<disappearance_queue.size();j+=3)if(disappearance_queue[j]==object){queued=true;break;}
            if(!queued)states[i].disappearance_requested=false;
        }
    }
    std::uint32_t ProcessMarker() override{Refresh();return 1;}
    bool save_point_requested{};
    bool Enabled(std::size_t i) const{
        if(const auto& machine=objects.at(i).machine)return machine->Read(0x184)!=0&&machine->Read(0x198)!=0&&machine->Read(0x18c)!=0;
        return states.at(i).visible!=0 && states[i].uses!=0 && objects[i].words.at(0x18c)!=0;
    }
    bool Within(std::size_t i,Point3 position,float radius,float* distance=nullptr) {
        return pal4::GobObjectBase::IsWithinInteractionBounds(Handle(i),{position[0],position[1],position[2]},radius,distance,*this);
    }
    unsigned SelectableAtomics(std::size_t i) const {
        if(!states[i].actor)return 0;
        const auto& bindings=arena.actors[*states[i].actor].actor.render_bindings;
        Require(bindings.has_value(),"GOB interaction needs original Atomic mapping");unsigned count{};
        for(std::size_t a=0;a<bindings->atomics.size();++a)
            if(!collision_eligibility || collision_eligibility(i,a))++count;
        return count;
    }
    Matrix Model(std::size_t i) const {
        if(objects[i].resource)return objects[i].resource->Model();
        const auto& state=states[i];auto matrix=InstanceMatrix(state.position,state.rotation);
        for(unsigned c=0;c<3;++c)for(unsigned r=0;r<3;++r)matrix[c*4+r]*=state.scale;
        return matrix;
    }
    void SampleFrames(std::size_t index,std::vector<Matrix>& frames){
        const auto& state=states.at(index);Require(state.actor.has_value(),"scene object has no mesh");
        if(auto* playback=objects[index].playback.get())playback->SampleFrames(frames);
        else SampleActorClipFrames(arena.actors[*state.actor].actor,nullptr,0,AnimationTimeMode::loop,frames);
    }
    // Keep the original full vertex validation when first binding a clump.
    std::vector<Matrix> InitialCollisionFrames(std::size_t i){
        std::vector<Vertex> ignored;std::vector<Matrix> frames;const auto& state=states[i];Require(state.actor.has_value(),"GOB collision model is unavailable");
        if(objects[i].fixed_collision_frames)return *objects[i].fixed_collision_frames;
        if(objects[i].playback)objects[i].playback->Sample(ignored,&frames);
        else SampleActorVertices(arena.actors[*state.actor].actor,-1,0,ignored,AnimationTimeMode::loop,&frames);
        return frames;
    }
    void ClearMovement(std::size_t i){
        auto& object=objects[i];if(movement_collision)for(auto handle:object.collision_shapes)if(handle)movement_collision->Remove(handle);
        object.collision_shapes.clear();object.collision_time=-1;object.collision_action.clear();states[i].movement_shapes=0;
    }
    std::uint32_t MovementAdapter() override{return 0x6000;}
    std::uint32_t RenderProperty(std::uint32_t object) override {
        const auto index=Index(object);
        const auto type=states[index].type;
        if(type==10)return GobObstacle::GetObstacleRuntimeHelper(object);
        Require(type==0 || type==2 || type==3 || type==4 || type==5 || type==6 || type==7 || type==8 || type==9,"unknown GOB movement callback class");
        return pal4::GobSound::ReturnZero();
    }
    std::uint32_t SetClumpProperties(std::uint32_t adapter,std::uint32_t clump,std::uint32_t mode,std::uint32_t hard,std::uint32_t proximity,std::uint32_t callback) override {
        Require(movement_collision && adapter==0x6000 && hard==1 && proximity==0,"invalid original GOB collision registration");
        const auto i=ClumpIndex(clump);auto& object=objects[i];const auto& state=states[i];Require(state.actor.has_value(),"GOB collision actor is missing");
        Require(callback==(state.type==10?GobObstacle::GetObstacleRuntimeHelper(Handle(i)):0u),
            "foreign GOB collision callback identity");
        const auto& geometry=arena.actors[*state.actor].collision;Require(geometry.has_value(),"GOB collision cache is missing; rebuild arena cache v3");
        const auto frames=InitialCollisionFrames(i);const auto model=Model(i);object.collision_shapes.assign(geometry->atomics.size(),0);
        try{for(std::size_t a=0;a<geometry->atomics.size();++a){
            if(geometry->atomics[a].triangles.empty())continue;
            CollisionObjectProperties properties;properties.owner=Handle(i);properties.mode=mode;properties.hard_block=hard!=0;properties.proximity=proximity!=0;properties.callback=callback;
            auto triangles=TransformObjectCollision(geometry->atomics[a],frames,model);
            object.collision_shapes[a]=movement_collision->Add(CollisionGroup::object,triangles,properties,[this,i,a]{return collision_eligibility(i,a);});
        }}catch(...){ClearMovement(i);throw;}
        object.collision_model=model;object.collision_time=object.playback?object.playback->Time():0;
        object.collision_action=object.playback?std::string(object.playback->Action()):std::string{};
        states[i].movement_shapes=std::count_if(object.collision_shapes.begin(),object.collision_shapes.end(),[](auto handle){return handle!=0;});return clump;
    }
    void RegisterLocalFloatHelper(std::size_t i){
        auto& object=objects[i];if(!secondary_helpers || states[i].type!=2 || !object.local_float || object.helper_registered)return;
        Require(secondary_helpers->Add({Handle(i),0x10000u+static_cast<std::uint32_t>(i),object.resource.get(),[]{return 15.0;},
            [this,i]{auto& m=*objects[i].machine;if(m.Read(0x2d0))return;m.Write(0x2d0,1);if(!m.Read(0x2d8)){if(!m.Read(0x27c))(void)TriggerMachine(i);else if(m.Read(0x278))m.Write(0x278,0);}},
            [this,i]{objects[i].machine->Write(0x2d0,0);}}),"duplicate LocalFloat helper");
        object.helper_registered=true;
    }
    void UnregisterLocalFloatHelper(std::size_t i){
        auto& object=objects[i];if(!object.helper_registered)return;
        Require(secondary_helpers && secondary_helpers->Remove(Handle(i)),"LocalFloat helper retirement failed");
        object.helper_registered=false;
    }
    void RegisterMovement(std::size_t i){
        // 无模型的特效 GOB 只有变换根，没有可注册的碰撞几何。
        if(movement_collision && states[i].type!=8 && objects[i].collision_shapes.empty())
            (void)pal4::GobSound::ApplyClumpAdapterProperties(Handle(i),*this);
        states[i].movement_registered=true;RegisterLocalFloatHelper(i);
    }
    struct MovementScratch {
        std::vector<Matrix> frames;
        std::vector<CollisionTriangle> triangles;
    };
    void SyncMovement(std::size_t i){
        MovementScratch scratch;
        SyncMovement(i,scratch);
    }
    void SyncMovement(std::size_t i,MovementScratch& scratch){
        auto& object=objects[i];if(!movement_collision || object.collision_shapes.empty())return;
        const auto model=Model(i);
        if(object.fixed_collision_frames && model==object.collision_model)return;
        const auto time=object.playback?object.playback->Time():0;
        const auto action=object.playback?std::string(object.playback->Action()):std::string{};
        if(model==object.collision_model && time==object.collision_time && action==object.collision_action)return;
        // Collision uses the published hierarchy, not skinned render vertices.
        // ActorPlayback::Sample will still skin this pose on a later draw.
        if(!object.fixed_collision_frames)SampleFrames(i,scratch.frames);
        const auto& frames=object.fixed_collision_frames?*object.fixed_collision_frames:scratch.frames;
        const auto& geometry=*arena.actors[*states[i].actor].collision;
        for(std::size_t a=0;a<object.collision_shapes.size();++a)if(object.collision_shapes[a]){
            TransformObjectCollisionInto(geometry.atomics[a],frames,model,scratch.triangles);
            movement_collision->Replace(object.collision_shapes[a],scratch.triangles);
            scratch.triangles.clear(); // Release source owners before the next Atomic.
        }
        object.collision_model=model;object.collision_time=time;object.collision_action=action;
    }
    void DetachMovement(){
        if(!movement_collision)return;
        for(std::size_t i=0;i<objects.size();++i){ClearMovement(i);states[i].movement_backend_bound=false;}
        movement_collision=nullptr;collision_eligibility={};
    }
    float ReadFloat(std::string_view key,float fallback) override {
        const auto* attr=Attribute(arena.catalog.gobs[loading].config.Root(),key);return attr?attr->ToFloat(fallback):fallback;
    }
    std::int32_t ReadInt(std::string_view key,std::int32_t fallback) override {
        const auto* attr=Attribute(arena.catalog.gobs[loading].config.Root(),key);return attr?std::bit_cast<std::int32_t>(attr->ToInt(static_cast<std::uint32_t>(fallback))):fallback;
    }
    std::int32_t FloatToInteger(float value) override{return Integer(value);}
    void ApplyScale(std::uint32_t object,float scale,std::uint32_t mode) override {
        Require(mode==0 && std::isfinite(scale),"invalid GOB scale");const auto i=Index(object);states[i].scale=scale;
        if(objects[i].resource)objects[i].resource->SetRoot(states[i].position,states[i].rotation,scale,false);
        if(objects[i].effect)objects[i].effect->SetParentTransform(ObjectModel(i));
    }
    void SetObjectPosition(std::size_t index,Point3 position){
        auto& state=states[index];
        auto& object=objects[index];
        if(object.machine){
            for(unsigned axis=0;axis<3;++axis)
                object.machine->Write(0xacu+axis*4,std::bit_cast<std::uint32_t>(position[axis]));
            PublishMachine(index);
        }else state.position=position;
        if(object.resource)object.resource->SetRoot(state.position,state.rotation,state.scale,false);
        if(object.effect)object.effect->SetParentTransform(ObjectModel(index));
        SyncMovement(index);
        Refresh();
    }
    Matrix ObjectModel(std::size_t index) const{
        if(const auto& resource=objects[index].resource)return resource->Model();
        const auto& state=states[index];
        auto model=InstanceMatrix(state.position,state.rotation);
        for(unsigned column=0;column<3;++column)
            for(unsigned row=0;row<3;++row)model[column*4+row]*=state.scale;
        return model;
    }
    void RefreshMachineEffects(std::size_t index){
        if(!effects)return;
        auto& object=objects[index];
        std::erase_if(object.attached_machine_effects,[this](auto handle){return !effects->Contains(handle);});
        for(const auto handle:object.attached_machine_effects)effects->Attach(handle,ObjectModel(index));
        if(object.obstacle && effects->Contains(object.obstacle->Handle()))
            effects->Attach(object.obstacle->Handle(),ObjectModel(index));
    }
    bool DialogNeedsUpdate(std::uint32_t handle) override{Require(handle==Handle(Index(handle))+0x1cc,"invalid GOB dialog handle");return false;}
    void UpdateDialogContent(std::uint32_t) override{throw std::logic_error("active GOB dialog effect is not bound");}
    bool EffectReadyToShow(std::uint32_t handle) override{Require(handle==Handle(Index(handle))+0x1d4,"invalid GOB effect handle");return false;}
    std::uint32_t RemoveEffect(std::uint32_t) override{throw std::logic_error("active GOB effect is not bound");}
    void SetBaseVisible(std::uint32_t object,std::uint32_t visible) override{(void)pal4::GobObjectBase::SetVisible(object,visible,*this);}
    std::uint32_t ClearAnimationFlag(std::uint32_t state,std::uint32_t flag) override{if(auto* animation=Animation(state))animation->SetPause(flag!=0);else objects[Index(state)].words[0x228]=flag;return flag;}
    void SetAnimationFlag(std::uint32_t state,std::uint32_t flag){if(auto* animation=Animation(state))animation->SetRestart(flag!=0);else objects[Index(state)].words[0x220]=flag;}
    float AnimationLength(std::uint32_t state) override{if(auto* animation=Animation(state))return animation->Duration();return 0.f;}
    void SetAnimationTime(std::uint32_t state,float time) override{if(auto* animation=Animation(state))animation->Seek(time);}
    void SetObjectState(std::uint32_t object,std::uint32_t value) override {
        const auto index=Index(object);Require(!objects[index].attachment_borrowed,"attached GOB cannot change scene state");const auto type=states[index].type;
        if(type==6)pal4::GobAction::SetVisibleAndAnimationState(object,value,*this);
        else if(type==2 || type==5 || type==10){
            objects[index].machine->SetVisible(value,[this,object](auto v){SetBaseVisible(object,v);});PublishMachine(index);
            if(type==2 && value && objects[index].machine->Read(0x2d4)) (void)TriggerMachine(index);
        }
        else if(type==8){
            Require(effects!=nullptr,"GOB effect playback owner is not bound");auto& target=objects[index];
            if(!target.effect){
                const auto config=ReadGobEffectParameters(arena.catalog.gobs[index].config);
                Require(config.has_value(),"GOB effect configuration is missing");
                target.effect=std::make_unique<GobEffectInstance>(*config,ObjectModel(index),*effects);
            }
            target.effect->SetVisible(value!=0);states[index].visible=value;target.initial_effect_pending=false;
        }else SetBaseVisible(object,value);
    }
    void Refresh() {
        for(std::size_t i=0;i<states.size();++i)PublishMachine(i);
        std::vector<MinimapObject> snapshot;snapshot.reserve(states.size());
        for(const auto& s:states)snapshot.push_back({s.name,s.position,s.marker,s.visible,s.uses});
        minimap.RefreshObjects(snapshot);
    }
    std::uint32_t TouchItem(std::size_t index){
        Require(pickup_bindings.has_value(),"GOB item pickup services are not bound");
        struct Runtime final:pal4::IGobGetItemGrantRuntime {
            Impl& owner;std::size_t index;SceneMachineBindings& bindings;
            Runtime(Impl& owner,std::size_t index,SceneMachineBindings& bindings):owner(owner),index(index),bindings(bindings){}
            const BinaryXmlNode* Parameters() const {
                const auto& root=owner.arena.catalog.gobs.at(index).config.Root();
                if(root.name=="PAL4-GameObject-Parameters")return &root;
                for(const auto& child:root.children)if(child.name=="PAL4-GameObject-Parameters")return &child;
                return nullptr;
            }
            const BinaryXmlNode* Item()const {const auto* p=Parameters();if(!p)return nullptr;for(const auto& child:p->children)if(child.name=="PAL4_GameObject-getItem")return &child;return nullptr;}
            std::uint32_t ReadWord(std::uint32_t address)override{if(address==Impl::Handle(index)+0x1c0u)return 1;return owner.ReadWord(address);}
            std::uint32_t FindXmlChild(std::uint32_t parent,std::string_view name)override{
                if(parent==1 && name=="PAL4-GameObject-Parameters")return Parameters()?2u:0u;
                if(parent==2 && name=="PAL4_GameObject-getItem")return Item()?3u:0u;
                throw std::logic_error("invalid GOB item config traversal");
            }
            std::uint32_t CreateHintWindow()override{return bindings.rewards.create_hint();}
            std::int32_t ReadXmlInt(std::uint32_t node,std::string_view key,std::int32_t fallback)override{
                Require(node==3 && Item(),"invalid GOB item config node");const auto* attr=Item()->FindAttribute(key);return attr?attr->ToInt(fallback):fallback;
            }
            bool PropertyExists(std::int32_t id)override{return bindings.rewards.has_item(static_cast<std::uint32_t>(id));}
            bool EquipmentExists(std::int32_t id)override{return bindings.rewards.has_equipment(static_cast<std::uint32_t>(id));}
            void GrantProperty(std::int32_t id,std::int32_t count)override{bindings.inventory.Add(static_cast<std::uint32_t>(id),count);}
            void GrantEquipment(std::int32_t id)override{(void)bindings.equipment.Acquire(static_cast<std::uint32_t>(id));}
            std::string PropertyName(std::int32_t id)override{return std::string(bindings.rewards.item_name(static_cast<std::uint32_t>(id)));}
            std::string EquipmentName(std::int32_t id)override{return std::string(bindings.rewards.equipment_name(static_cast<std::uint32_t>(id)));}
            std::string GameString(std::uint32_t id)override{return std::string(bindings.rewards.game_string(id));}
            std::string FormatHint(std::string_view format,std::string_view name,std::int32_t count)override{return pal4::FormatGameTextQuantity(format,name,count);}
            void ShowHint(std::uint32_t window,std::string_view text,float x,float y,float scale,std::uint32_t mode,std::uint32_t visible)override{bindings.rewards.show_hint(window,text,x,y,scale,mode!=0,visible!=0);}
            void PlayHintSound(std::string_view path,std::uint32_t mode)override{Require(mode==1,"invalid item pickup sound mode");bindings.rewards.play_sound(path);}
            void ShowIdError(std::string_view message,std::string_view)override{throw std::runtime_error(std::string(message));}
            std::uint32_t ConsumeResearchUse(std::uint32_t object)override{return pal4::GobObjectBase::ConsumeResearchUse(object,owner);}
        } runtime(*this,index,*pickup_bindings);
        return pal4::GobGetItem::TriggerGrantAndShowHint(Handle(index),0,runtime);
    }
    bool TriggerMachine(std::size_t index){
        auto& machine=*objects[index].machine;
        try{(void)machine.Trigger();}catch(...){PublishMachine(index);throw;}
        PublishMachine(index);SyncMovement(index);
        return machine.Read(0x27c)!=0;
    }
    std::uint32_t TouchObstacle(std::size_t i){
        const auto object=Handle(i);
        Require(objects[i].obstacle.has_value(),"Obstacle configuration is missing");
        if(!ReadWord(object+0x198))return 0u;
        const auto& entry=arena.catalog.gobs[i].script;
        if(!entry.empty()){
            Require(pickup_bindings && pickup_bindings->script.contains && pickup_bindings->script.push,
                "Obstacle script owner is not bound");
            auto& script=pickup_bindings->script;
            if(!script.contains(entry))(void)script.push(entry);
        }
        if(objects[i].machine->Read(0x27c)==0u)(void)TriggerMachine(i);
        const auto pending=ReadWord(object+0x260);
        return std::bit_cast<std::int32_t>(pending)>0 ? pending : GobObjectBase::ConsumeResearchUse(object,*this);
    }
    const BinaryXmlNode& MachineConfig(std::size_t i)const{
        const auto& root=arena.catalog.gobs[i].config.Root();const BinaryXmlNode* parameters=nullptr;
        for(const auto& child:root.children)if(child.name=="PAL4-GameObject-Parameters"){parameters=&child;break;}
        const auto section=states[i].type==10?kObstacleConfigSection:states[i].type==2?"PAL4_GAMEOBJECT_float":"PAL4_GameObject-machine";
        if(parameters)for(const auto& child:parameters->children)if(child.name==section)return child;
        throw std::logic_error("original Machine config section is missing");
    }
    void ReleaseObstacleEffect(std::size_t index){
        auto& obstacle=objects[index].obstacle;
        if(!obstacle || !effects)return;
        auto handle=obstacle->Handle();
        if(effects->Contains(handle))effects->Release(handle);
        obstacle->Word(GobObstacle::kEffectHandleOffset)=0;
        obstacle->Word(GobObstacle::kEffectHandleOffset+4)=0;
    }
    void ReloadObstacle(std::size_t index){
        const auto previous=loading;
        struct RestoreLoading {
            std::size_t& target;
            std::size_t old;
            ~RestoreLoading(){target=old;}
        } restore{loading,previous};
        loading=index;
        GobObjectBase::ApplyParameters(Handle(index),*this);
        ApplyObstacleConfig(index);
    }
    void ApplyObstacleConfig(std::size_t i){
        const auto& source=arena.catalog.gobs.at(i);
        auto& object=objects.at(i);
        Require(object.machine && pickup_bindings && pickup_bindings->random_wait && obstacle_damage,
                "Obstacle requires immediate damage/random owners");
        Require(source.script.empty() || (pickup_bindings->script.contains && pickup_bindings->script.push),
                "Obstacle script owner is not bound");
        auto config=ReadSceneObstacleConfig(MachineConfig(i));
        Require(!config.timed_status || bool(pickup_bindings->obstacle_timed_status),
                "Obstacle timed status owner is not bound");
        Require((config.suction<=0.f && config.thrust<=0.f) ||
                (pickup_bindings->obstacle_actor && pickup_bindings->obstacle_force),
                "Obstacle force owner is not bound");
        Require(config.launch_name.empty() || (pickup_bindings->obstacle_actor &&
                (config.launch_effect.empty() || effects)), "Obstacle launch owner is not bound");
        object.machine->ApplyConfiguration(source.config.Root(),kObstacleConfigSection);
        ReleaseObstacleEffect(i);
        const auto radius=object.obstacle?object.obstacle->radius:0.f;
        auto& obstacle=object.obstacle.emplace();
        obstacle.config=config;
        obstacle.radius=radius;
        obstacle.Float(0x2d8,config.suction);
        obstacle.Float(0x2dc,config.thrust);
        obstacle.Float(0x2ec,config.thrust);
        obstacle.Word(0x2f4)=config.apply_forward;
        obstacle.Word(0x2f8)=config.timed_status?2u:config.immediate_damage!=0.f?1u:0u;
        obstacle.Float(0x2fc,config.status_duration);
        obstacle.Float(0x300,config.status_interval);
        obstacle.Float(0x304,config.timed_status?config.status_damage:config.immediate_damage);
        obstacle.Word(0x308)=1u; // Local string token consumed by ObstacleRuntime.
        obstacle.Word(0x30c)=static_cast<std::uint32_t>(config.launch_name.size());
        obstacle.Float(0x314,config.launch_min);
        obstacle.Float(0x318,config.launch_max);
        // The original consumes a draw even for equal endpoints or no named launch.
        obstacle.Float(0x31c,pickup_bindings->random_wait(config.launch_min,config.launch_max));
        obstacle.Word(0x320)=2u;
        obstacle.Word(0x324)=static_cast<std::uint32_t>(config.launch_effect.size());
        object.machine->Write(0x170,config.self_visible);
        PublishMachine(i);
    }
    struct ObstacleRuntime final:IGobObstaclePhysicsRuntime {
        static constexpr std::uint32_t control=0x6200, player=0x6300, frame=0x6400;
        Impl& scene;
        std::size_t index;
        float delta;
        std::optional<SceneObstacleActor> actor;
        ObstacleRuntime(Impl& owner,std::size_t object,float elapsed)
            :scene(owner),index(object),delta(elapsed){}
        auto Base() const{return Handle(index);}
        auto& Data(){return scene.objects[index].obstacle.value();}
        std::uint32_t ReadWord(std::uint32_t address) override{
            if(address==control)return actor.has_value();
            if(address==control+4)return actor?player:0u;
            if(address==frame+4 || address==Base()+0x14)return frame;
            const auto offset=address-Base();
            if(offset>=Obstacle::first_word)return Data().Word(offset);
            return scene.ReadWord(address);
        }
        void WriteWord(std::uint32_t address,std::uint32_t value) override{
            if(address>=Base()+Obstacle::first_word && address<Base()+GobObstacle::kSize){
                Data().Word(address-Base())=value;
                return;
            }
            scene.WriteWord(address,value);
        }
        float ReadFloat(std::uint32_t address) override{
            if(address>=player+0xac && address<=player+0xb4)
                return actor.value().position.at((address-player-0xac)/4);
            if(address==player+0xec)return actor.value().radius;
            if(address==Base()+0xec)return Data().radius;
            return std::bit_cast<float>(ReadWord(address));
        }
        void WriteFloat(std::uint32_t address,float value) override{WriteWord(address,std::bit_cast<std::uint32_t>(value));}
        std::string_view ReadCString(std::uint32_t token) override{
            if(token==1)return Data().config.launch_name;
            Require(token==2,"invalid Obstacle string token");
            return Data().config.launch_effect;
        }
        void UpdateMachine(std::uint32_t,float elapsed) override{
            scene.objects[index].machine->Advance(elapsed);
            scene.PublishMachine(index);
            if(const auto& sample=scene.pickup_bindings->obstacle_actor;sample)actor=sample();
        }
        std::uint32_t ActorControl() override{return control;}
        double ActorHeight(std::uint32_t) override{return actor.value().height;}
        float HorizontalMagnitude(const GobObstacleVector& displacement) override{
            return static_cast<float>(scene.PlanarMagnitude(displacement.x,displacement.z));
        }
        void ClampVectorToRange(float,GobObstacleVector& displacement) override{
            static const auto table=[]{GameMathTables value;(void)value.CalculateSquareRootTable();return value;}();
            GameVector3 vector{displacement.x,displacement.y,displacement.z};
            GameVectorMath::NormalizeAndClamp(vector,table);
            displacement={vector[0],vector[1],vector[2]};
        }
        void ApplyActorWorldForce(const GobObstacleVector& force) override{
            scene.pickup_bindings->obstacle_force({force.x,force.y,force.z},delta);
        }
        void TickFloorSound(float) override{} // The movement service advances its floor state once per force.
        GobObstacleVector ObjectForward(std::uint32_t) override{
            const auto matrix=scene.ObjectModel(index);
            return {matrix[8],matrix[9],matrix[10]};
        }
        void ApplyPlayerStatus(float damage) override{scene.ApplyObstacleDamage(index,damage);}
        void StartPlayerStatus(std::uint32_t time,std::uint32_t interval,float damage) override{
            scene.StartObstacleStatus(index,std::bit_cast<float>(time),std::bit_cast<float>(interval),damage);
        }
        void BeginMovementStatus(std::uint32_t) override{throw std::logic_error("Obstacle movement status is not supported");}
        bool DialogNeedsUpdate(std::uint32_t) override{return scene.effects && scene.effects->Contains(Data().Handle());}
        void UpdateDialogContent(std::uint32_t) override{scene.ReleaseObstacleEffect(index);}
        std::uint32_t FindObjectByName(std::string_view name) override{return scene.FindByName(manager,name);}
        void RemoveAnimatedObject(std::uint32_t object) override{scene.RemoveAnimatedObject(world,object);}
        void ResetAnimatedObject(std::uint32_t object) override{scene.ReloadObstacle(scene.Index(object));}
        void PositionAnimatedObject(std::uint32_t object,std::uint32_t position) override{
            Require(position==Base()+0xac,"invalid Obstacle launch position");
            scene.SetObjectPosition(scene.Index(object),scene.states[index].position);
        }
        void SetAnimatedObjectVisibility(std::uint32_t object,std::uint32_t visible) override{scene.SetObjectState(object,visible);}
        void OrientAnimatedObject(std::uint32_t object,std::uint32_t) override{(void)scene.TouchObstacle(scene.Index(object));}
        void SetAllAtomicMaterialFlags(std::uint32_t object,std::uint32_t color) override{
            if(auto& model=scene.objects[scene.Index(object)].resource)model->SetMaterialColor(color);
        }
        void AddAnimatedObject(std::uint32_t object) override{scene.AddAnimatedObject(world,object);}
        std::uint32_t TimeMilliseconds() override{return 0u;} // random_wait owns the original clock and reseed.
        float RandomDelay(float minimum,float maximum,float) override{return scene.pickup_bindings->random_wait(minimum,maximum);}
        GobObstacleEffectHandle CreateEffect(std::string_view name) override{
            const auto handle=scene.effects->CreateWaiting(name,1,false);
            return {handle.id,handle.system};
        }
        void ResetTemporaryEffect() override{} // The portable handle is a value, not a native borrow.
        std::uint32_t UpdateEffectProperties(std::uint32_t,std::uint32_t) override{
            const auto handle=Data().Handle();
            if(scene.effects->Contains(handle))scene.effects->Attach(handle,scene.ObjectModel(index));
            return 0u;
        }
    };
    void BindMachine(std::size_t i,const SceneMachineBindings& bindings){
        MachineTriggerServices trigger{arena.description.world,arena.runtime_scene.empty()?arena.description.scene:arena.runtime_scene,bindings.game_event,
                [this,i](Point3 position){
                    if(auto& resource=objects[i].resource){auto rotation=states[i].rotation;
                        for(unsigned k=0;k<3;++k)rotation[k]=std::bit_cast<float>(objects[i].machine->Read(0xa0+k*4));
                        resource->SetRoot(position,rotation,states[i].scale,false);}
                },
                [this,i](Point3 rotation){
                    if(auto& resource=objects[i].resource){auto position=states[i].position;
                        for(unsigned k=0;k<3;++k)position[k]=std::bit_cast<float>(objects[i].machine->Read(0xac+k*4));
                        resource->SetRoot(position,rotation,states[i].scale,false);}
                }};
        trigger.effects=effects;
        trigger.random_wait=bindings.random_wait;
        trigger.control=bindings.control;trigger.camera=bindings.camera;trigger.quake=bindings.quake;trigger.script=bindings.script;trigger.move_audio=bindings.move_audio;
        trigger.active_find=[this](std::string_view name){return FindByName(manager,name);};
        trigger.active_remove=[this](std::uint32_t object){RemoveAnimatedObject(world,object);};
        trigger.active_control=[this](std::uint32_t object,std::uint32_t value){SetObjectState(object,value);};
        trigger.active_add=[this](std::uint32_t object){AddAnimatedObject(world,object);};
        trigger.find_touch_target=[this](std::string_view name){return FindByName(manager,name);};
        trigger.touch_target=[this,i](std::uint32_t target,Point3){
            const auto index=Index(target);
            if(index==i && objects[i].machine->Read(0x27c)!=0u)return;
            if(objects[index].obstacle){(void)TouchObstacle(index);return;}
            if(objects[index].machine){(void)TriggerMachine(index);return;}
            throw std::logic_error("TouchOther target is not a supported Machine-derived object");
        };
        trigger.touch_target_done=[this](std::uint32_t target){
            const auto& machine=objects[Index(target)].machine;
            Require(bool(machine),"TouchOther wait target is not Machine-derived");
            return (machine->Read(0x264)&0xffu)!=0 && (machine->Read(0x274)&0xffu)!=0;
        };
        trigger.touch_target_visible=[this](std::uint32_t target){
            return ReadWord(target+0x184u)!=0;
        };
        trigger.effect_position=[this,i]{
            const auto* machine=objects[i].machine.get();
            Require(machine!=nullptr,"retired Machine cannot supply an effect position");
            return Point3{std::bit_cast<float>(machine->Read(0xacu)),
                          std::bit_cast<float>(machine->Read(0xb0u)),
                          std::bit_cast<float>(machine->Read(0xb4u))};
        };
        trigger.frame_forward=[this,i]{
            Require(bool(objects[i].resource),"Machine direct movement requires its original modelling frame");
            const auto matrix=ObjectModel(i);
            return Point3{matrix[8],matrix[9],matrix[10]};
        };
        trigger.compose_frame_rotation=[this,i](Point3 delta){
            Require(bool(objects[i].resource),"Machine rotation requires its original modelling frame");
            return RotateLibrwFrame(ObjectModel(i),delta);
        };
        trigger.effect_parent_to_frame=[this,i](MoveTaskEffectHandle handle){
            const EffectPlayback::Handle effect{handle.first,handle.second};
            if(!effects || !effects->Contains(effect))return;
            Require(bool(objects[i].resource),"Machine effect requires its original modelling frame");
            effects->Attach(effect,ObjectModel(i));
            objects[i].attached_machine_effects.push_back(effect);
        };
        objects[i].machine->BindTasks(MachineConfig(i),bindings.inventory,bindings.equipment,bindings.conditions,
            bindings.rewards,std::move(trigger),
            {
                // The scene's existing world-frame pass owns clump root updates.
                [](float){},{},{},
                [this,i]{AddActiveSceneObject(Handle(i),1.f);},
                [this]{Refresh();return 0u;}
            });
    }
    std::uint32_t ObjectManager() override{return manager;}
    std::uint32_t FindByName(std::uint32_t owner,std::string_view name) override {
        Require(owner==manager,"invalid scene object manager");
        for(std::size_t i=0;i<states.size();++i)if(states[i].name==name)return Handle(i);
        return 0;
    }
    std::uint32_t ArenaManager() override{return world;}
    std::uint32_t MinimapManager() override{return map;}
    void RefreshDialog(std::uint32_t owner) override{Require(owner==map,"invalid scene minimap");Refresh();}
    void RemoveAnimatedObject(std::uint32_t owner,std::uint32_t object) override{Require(owner==world,"invalid GOB removal arena");(void)pal4::GameArenaScriptClumpCallbacks::RemoveAnimatedObject(owner,object,*this);}
    void AddAnimatedObject(std::uint32_t owner,std::uint32_t object) override{Require(owner==world,"invalid GOB addition arena");(void)pal4::GameArenaScriptClumpCallbacks::AddAnimatedObject(owner,object,*this);}
    std::uint32_t LogVisibility(std::uint32_t line,std::string_view name,std::uint32_t w,std::uint32_t s,std::uint8_t visible) override {
        Require(line==0x356 && w==1 && s==2,"invalid GOB visibility log");last_name=name;last_visible=visible!=0;++logs;return 0;
    }
    std::uint32_t Call(pal4::GameArenaScriptClumpCall operation,std::initializer_list<std::uint32_t> args) override {
        using Op=pal4::GameArenaScriptClumpCall;const auto first=args.size()?*args.begin():0;
        const auto second=args.size()>1?*(args.begin()+1):0;
        switch(operation){
        case Op::GetCameraSubsystem:return 0x5000;
        case Op::CleanupObject:if(states[Index(first)].marker)Refresh();return 0;
        case Op::Virtual156:SetObjectState(first,second);return 0;
        case Op::Virtual72:RegisterMovement(Index(first));return 0;
        case Op::Virtual76:UnregisterLocalFloatHelper(Index(first));ClearMovement(Index(first));states[Index(first)].movement_registered=false;return 0;
        case Op::Virtual140:return ReadWord(first+0x194);
        case Op::AddClump:{Require(first==world,"invalid GOB world attach");const auto i=ClumpIndex(second);
            if(objects[i].resource)objects[i].resource->EnterWorld();
            states[i].world_attached=true;return second;}
        case Op::RemoveClump:{Require(first==world,"invalid GOB world detach");const auto i=ClumpIndex(second);
            if(objects[i].resource)objects[i].resource->LeaveWorld();
            states[i].world_attached=false;return second;}
        case Op::ProcessClumpAtomics:Require(second==world+300,"invalid GOB geometry context");states[ClumpIndex(first)].geometry_bound=true;return first;
        case Op::ProcessAtomics:states[ClumpIndex(first)].material_bound=true;return first;
        case Op::ProcessAtomicsFinal:{const auto i=ClumpIndex(first);if(objects[i].resource)objects[i].resource->SetFrustumCallbacks(true);states[i].render_bound=true;return first;}
        case Op::ResetAtomicCallbacks:{const auto i=ClumpIndex(first);if(objects[i].resource)objects[i].resource->SetFrustumCallbacks(false);states[i].render_bound=false;return first;}
        case Op::ResetMaterialCallbacks:states[ClumpIndex(first)].material_bound=false;return first;
        case Op::ProcessClumpAtomicsWrapper:states[ClumpIndex(first)].geometry_bound=false;return first;
        case Op::AddCameraClump:Require(first==0x5000,"invalid GOB camera registration");states[ClumpIndex(second)].camera_registered=true;return second;
        case Op::RemoveCameraClump:Require(first==0x5000,"invalid GOB camera removal");states[ClumpIndex(second)].camera_registered=false;return second;
        default:throw std::logic_error("scene object callback is not bound");
        }
    }
    void UpdateBase(std::uint32_t object,float) override{Require(states[Index(object)].type==6,"invalid GOBAction update");}
    void UpdateInterpolator(std::uint32_t state,float seconds) override{if(auto* animation=Animation(state))animation->Advance(seconds);}
    std::uint32_t AnimationFlag(std::uint32_t state) override{if(auto* animation=Animation(state))return animation->Completed();return 0;}
};
struct SceneObjectGraphicsResume::Data {
    struct Prepared {std::shared_ptr<RestoredSceneObjectResource> resource;ActorPoseConsumer animation;};
    SceneObjects::Impl* owner{};std::vector<Prepared> next;bool validated{},committed{};
    void Abort()noexcept{
        if(!owner)return;
        next.clear();owner->pending_resume.reset();owner->graphics_transition=false;owner=nullptr;validated=false;
    }
    ~Data(){Abort();}
    void ValidateResource(std::size_t i,const std::shared_ptr<RestoredSceneObjectResource>& resource)const{
        const auto& s=*owner;const auto& original=s.objects[i];
        Require(resource&&resource->PreparedForResume(),"scene object factory returned no prepared resource");
        Require(resource->CaptureGraphicsState()==*original.graphics_state,"scene object native checkpoint differs");
        Require(std::bit_cast<std::array<std::uint32_t,16>>(resource->Model())==std::bit_cast<std::array<std::uint32_t,16>>(original.resource->Model()),"scene object cached model differs");
        Require(bool(resource->WorldHandle().value)==s.states[i].world_attached,"scene object world membership differs");
        Require(!original.playback||original.playback->CanRebindPoseConsumer(),"scene object producer cannot rebind");
    }
    void Validate(){
        validated=false;
        Require(owner&&!committed&&owner->graphics_suspended&&owner->graphics_transition&&owner->pending_resume.lock().get()==this,"scene object plan is cancelled, committed or has a different source phase");
        const auto& s=*owner;Require(next.size()==s.objects.size(),"scene object prepared collection size differs");
        std::set<const void*> identities;std::set<std::uint64_t> entries;
        for(std::size_t i=0;i<next.size();++i){const auto& original=s.objects[i];const auto& target=next[i];
            Require(bool(original.resource)==bool(target.resource),"scene object prepared collection shape differs");
            if(target.resource){
                Require(original.resource->GraphicsRetired()&&original.graphics_state.has_value(),"scene object source is not completely retired");
                ValidateResource(i,target.resource);
                Require(identities.insert(target.resource.get()).second,"scene object candidate identity is shared");
                const auto handle=target.resource->WorldHandle();Require(!handle.value||entries.insert(handle.value).second,"scene object candidate world entry is shared");
                Require(!original.playback||bool(target.animation),"scene object candidate animation consumer missing");
            }
        }
        validated=true;
    }
};
SceneObjectGraphicsResume::SceneObjectGraphicsResume(std::shared_ptr<Data> data)noexcept:data_(std::move(data)){}
SceneObjectGraphicsResume::~SceneObjectGraphicsResume()=default;
void SceneObjectGraphicsResume::Validate(){data_->Validate();}
bool SceneObjectGraphicsResume::Committed()const noexcept{return data_->committed;}
void SceneObjectGraphicsResume::Commit(){Validate();CommitValidated();}
void SceneObjectGraphicsResume::CommitValidated()noexcept{
    auto& d=*data_;if(!d.owner||!d.validated||d.committed)std::terminate();auto& s=*d.owner;
    if(!s.graphics_suspended||!s.graphics_transition||s.pending_resume.lock().get()!=&d)std::terminate();
    for(std::size_t i=0;i<d.next.size();++i)if(const auto& p=d.next[i];p.resource)
        if(!p.resource->PreparedForResume()||(s.objects[i].playback&&(!p.animation||!s.objects[i].playback->CanRebindPoseConsumer())))std::terminate();
    for(std::size_t i=0;i<d.next.size();++i)if(auto& p=d.next[i];p.resource){
        if(s.objects[i].playback)s.objects[i].playback->RebindPoseConsumer(std::move(p.animation));
        p.resource->CommitResume();s.objects[i].resource=std::move(p.resource);s.objects[i].graphics_state.reset();
    }
    s.graphics_suspended=false;s.pending_resume.reset();s.graphics_transition=false;
    d.owner=nullptr;d.committed=true;d.validated=false;
}
SceneObjects::SceneObjects(const ArenaResources& arena,SceneMinimap& minimap,GobMemberReader read,EffectPlayback* effects,SceneObjectResourceFactory resources,std::optional<SceneMachineBindings> machines):impl_(std::make_unique<Impl>(arena,minimap,std::move(read),effects)) {
    auto& s=*impl_;Require(arena.catalog.gobs.size()<=65535 && bool(s.read),"invalid scene object resources");
    if(machines){s.obstacle_damage=machines->obstacle_damage;s.pickup_bindings.emplace(*machines);}
    s.states.resize(arena.catalog.gobs.size());s.objects.resize(s.states.size());
    for(std::size_t i=0;i<s.states.size();++i){
        const auto& source=arena.catalog.gobs[i];auto& state=s.states[i];auto& object=s.objects[i];s.loading=i;
        state.name=source.name;state.type=source.type;state.visible=source.flags[0];state.active=(source.type==3 || source.type==9)?0:1;
        object.initial_effect_pending=state.type==8 && state.visible!=0;
        state.position=source.position;state.rotation=source.rotation;
        if(state.type==2 || state.type==5 || state.type==10){
            object.machine=std::make_unique<SceneMachine>(s.machine_memory,source.name);
            object.machine->Write(0x14,0x10000+static_cast<std::uint32_t>(i));
            object.machine->Write(0x170,state.active);object.machine->Write(0x184,state.visible);
            for(unsigned k=0;k<3;++k){object.machine->Write(0xac+k*4,std::bit_cast<std::uint32_t>(source.position[k]));object.machine->Write(0xa0+k*4,std::bit_cast<std::uint32_t>(source.rotation[k]));}
        }
        s.WriteWord(Impl::Handle(i)+0x188,source.flags[1]);s.WriteWord(Impl::Handle(i)+0x18c,source.flags[2]);s.WriteWord(Impl::Handle(i)+0x19c,source.flags[3]);
        pal4::GobObjectBase::ApplyParameters(Impl::Handle(i),s);
        if(state.type==10){
            s.ApplyObstacleConfig(i);
            object.machine->Write(0x174,1u); // Original Obstacle collision-only scene entry.
        }else if(object.machine)object.machine->ApplyConfiguration(source.config.Root(),
            state.type==2?"PAL4_GAMEOBJECT_float":"PAL4_GameObject-machine");
        if(state.type==2){
            const auto* touch=Attribute(source.config.Root(),"PAL4_GAMEOBJECT_float_touch_type");
            const auto* automatic=Attribute(source.config.Root(),"PAL4_GAMEOBJECT_float_auto_touch");
            object.machine->Write(0x2d8,touch?touch->ToInt(1):1u);
            object.machine->Write(0x2d4,automatic?automatic->ToInt(0):0u);
            if(object.machine->Read(0x2d8)==1u)object.machine->Write(0x198,0xffffffffu);
        }
        if(state.type==3){
            const auto* node=SoundNode(source.config.Root());object.sound_config=node!=nullptr;
            Impl::SoundRuntime runtime(s,i,node);
            (void)pal4::GobSound::ApplyConfigValues(Impl::Handle(i),node?1:0,runtime);
        }
        for(std::size_t a=0;a<arena.actors.size();++a)if(arena.actors[a].gob_type && arena.actors[a].name==source.name){state.actor=a;break;}
        if(resources&&state.actor&&state.type!=8){
            object.resource=resources(i,state);Require(bool(object.resource),"scene object resource factory returned no actual resource");
        }
        if(object.machine||state.type==6){
            Require(state.actor.has_value(),"animated GOB model is missing");
            const auto bytes=s.read(source.resource_directory,source.model+".tab");
            // Animation_LoadData (0x6691c0) returns zero when the table is absent;
            // soGOBAction_InitializeSceneScriptsAndAnimation (0x59ac00) keeps
            // the loaded model and its empty animation state in that case.
            if(bytes){
                object.animation_table=ReadAnimationTable(*bytes);
                Require(!object.animation_table.empty(),"original animated GOB tab is empty");
                const auto& actor=arena.actors[*state.actor].actor;
                const auto& directory=source.resource_directory;
                for(const auto& entry:object.animation_table){
                    const auto& resource=entry.second;
                    Require(resource.ends_with(".anm") && resource.find_first_of("/\\") ==std::string::npos,"unsupported GOBAction animation resource");
                    const auto clip=std::string_view(resource).substr(0,resource.size()-4);
                    if(std::ranges::any_of(actor.clips,[&](const auto& available){return available.name==clip;}))continue;
                    // A missing same-directory member is the original 66948A
                    // partial load: retain TAB metadata but no current clip.
                    if(const auto animation=s.read(directory,resource)){
                        if(!actor.dff_source || !actor.dff_source->hierarchy.empty())
                            throw std::runtime_error("GOB animation not in loaded catalog: "+source.name+" "+directory+resource);
                        // The original loader can read the clip but cannot
                        // publish a current record without a clump hierarchy.
                        try{ValidateOriginalAnimation(*animation,clip);}
                        catch(const std::exception& error){throw std::runtime_error(source.name+" "+directory+resource+": "+error.what());}
                        object.animation_hierarchy_missing=true;
                    }else if(object.missing_animation.empty())object.missing_animation=resource;
                }
                if(object.missing_animation.empty() && !object.animation_hierarchy_missing){
                    const auto& resource=object.animation_table.front().second;
                    const auto clip=resource.substr(0,resource.size()-4),model=source.model;
                    object.playback=std::make_unique<ActorPlayback>(actor,model,[&s,directory,model](std::string_view member){
                        const auto prefix=model+"\\";Require(member.starts_with(prefix),"GOBAction message prefix mismatch");return s.read(directory,member.substr(prefix.size()));
                    },ActorMessageCallback{},false,ActorClipLoader{},object.resource?object.resource->AnimationConsumer():ActorPoseConsumer{});
                    Require(object.playback->Select(clip),"original animated GOB default animation is missing");
                    // M20/1: this lid opens into the sword wall, pinning the
                    // player between two contact normals. Keep the closed
                    // footprint even when binding an already-open save. The
                    // visible animation and the machine's tasks still run.
                    if(source.type==5 && source.model=="OM10" && source.name=="item101" &&
                       arena.description.world=="M20" && arena.description.scene=="1")
                        object.fixed_collision_frames=std::make_unique<std::vector<Matrix>>(s.InitialCollisionFrames(i));
                }
            }
            if(object.machine){
                if(object.playback)object.machine->BindPlayback(*object.playback,0x10000+static_cast<std::uint32_t>(i));
                object.machine->FinalizeAnimation();
            }
            else{
                s.SetAnimationFlag(Impl::Handle(i)+pal4::GobAction::kAnimationOffset,1u);
                (void)s.ClearAnimationFlag(Impl::Handle(i)+pal4::GobAction::kAnimationOffset,1u);
                pal4::GobAction::ApplyConfigValues(Impl::Handle(i),s);
            }
        }
        if(object.resource)object.resource->SetRoot(state.position,state.rotation,state.scale,true);
        if(object.obstacle && state.actor &&
           (object.obstacle->config.suction>0.f || object.obstacle->config.thrust>0.f)){
            if(const auto sphere=ActorBindSphere(arena.actors[*state.actor].actor))
                object.obstacle->radius=(*sphere)[3]*state.scale;
        }
        if(object.machine){
            if(machines)s.BindMachine(i,*machines);
            // 59A5C0: configuration/pose precede virtual+156. 5A2850 may
            // immediately trigger through the normal condition/use-count gate.
            Require(object.machine->Read(0x284)==0 || state.visible==0 || object.machine->TasksBound(),
                "initial visible auto-touch Machine requires construction-time services");
        }
        if(object.machine || state.type==6)s.SetObjectState(Impl::Handle(i),state.visible);
        if(object.machine)s.machine_order.push_back(i);
    }
    // Object identities are fixed for this scene. Share the original name traversal
    // (including equal-distance tie breaks) without re-sorting for every HUD probe.
    s.interaction_order.resize(s.states.size());
    std::iota(s.interaction_order.begin(),s.interaction_order.end(),0);
    std::sort(s.interaction_order.begin(),s.interaction_order.end(),[&](auto a,auto b){
        return s.states[a].name<s.states[b].name;
    });
    // Original 5A7350 visits the name tree; a TouchOther target later in
    // the same traversal may start advancing immediately.
    std::sort(s.machine_order.begin(),s.machine_order.end(),[&](auto a,auto b){
        return s.states[a].name<s.states[b].name;
    });
    // 所有对象先形成统一集合，再运行原增删回调，供marker遍历读取。
    for(std::size_t i=0;i<s.states.size();++i)if(s.states[i].actor && s.states[i].type!=8){
        s.AddAnimatedObject(Impl::world,Impl::Handle(i));
        // The initial arena entry differs from script re-add: an Obstacle
        // whose selfvisible is zero still attaches its primary clump callback.
        if(s.objects[i].obstacle && !s.states[i].active)s.RegisterMovement(i);
    }
    s.Refresh();
}
SceneObjects::~SceneObjects(){if(auto pending=impl_->pending_resume.lock())pending->Abort();if(impl_->secondary_helpers)UnbindLocalFloats();if(impl_->sound_bindings)UnbindSceneSounds();impl_->DetachMovement();}
void SceneObjects::BindMovement(SceneCollision& collision,CollisionEligibility eligibility){
    auto& s=*impl_;Require(!s.movement_collision && bool(eligibility),"GOB movement owner is already bound or eligibility is missing");
    for(const auto& state:s.states)if(state.actor && state.type!=8){const auto& actor=s.arena.actors[*state.actor];Require(actor.collision.has_value(),"GOB collision cache is missing; rebuild arena cache v3");ValidateObjectCollision(*actor.collision,actor.actor);}
    s.movement_collision=&collision;s.collision_eligibility=std::move(eligibility);
    try{for(std::size_t i=0;i<s.states.size();++i)if(s.states[i].actor && s.states[i].type!=8){s.states[i].movement_backend_bound=true;if(s.states[i].movement_registered)s.RegisterMovement(i);}}
    catch(...){s.DetachMovement();throw;}
}
void SceneObjects::BindLocalFloats(MovementSecondaryHelpers& helpers,LocalFloatPlayerCarrier& carrier){
    auto& s=*impl_;Require(!s.secondary_helpers,"LocalFloat helpers already bound");
    s.secondary_helpers=&helpers;
    try{for(std::size_t i=0;i<s.objects.size();++i){
        if(s.states[i].type!=2)continue;
        auto& object=s.objects[i];Require(object.machine && object.resource && s.states[i].actor,"LocalFloat requires its actual model and machine");
        object.local_float=std::make_unique<LocalFloatFrame>(s.machine_memory,object.machine->LogicalAddress(),carrier.Bind([&s,i](float dt){s.objects[i].machine->Advance(dt);}));
        if(s.states[i].movement_registered)s.RegisterLocalFloatHelper(i);
    }}catch(...){UnbindLocalFloats();throw;}
}
void SceneObjects::UnbindLocalFloats(){
    auto& s=*impl_;if(!s.secondary_helpers)return;
    s.secondary_helpers->ClearActive();
    for(std::size_t i=0;i<s.objects.size();++i)if(s.objects[i].local_float){s.UnregisterLocalFloatHelper(i);s.objects[i].local_float.reset();}
    s.secondary_helpers=nullptr;
}
const ObjectCollisionGeometry* SceneObjects::LocalFloatGeometry(std::uint32_t clump)const{
    const auto i=impl_->ClumpIndex(clump);const auto& state=impl_->states[i];
    if(state.type!=2 || !state.actor)return nullptr;
    const auto& geometry=impl_->arena.actors[*state.actor].collision;return geometry?&*geometry:nullptr;
}
std::optional<std::pair<bool,bool>> SceneObjects::LocalFloatStatus(std::string_view name)const{
    const auto handle=impl_->FindByName(Impl::manager,name);if(!handle)return {};
    const auto index=impl_->Index(handle);const auto& object=impl_->objects[index];
    if(impl_->states[index].type!=2 || !object.machine)return {};
    return std::pair{object.machine->Read(0x2d0)!=0,object.machine->Read(0x27c)!=0};
}
bool SceneObjects::ProbeCameraObstacles(const std::array<float,6>& segment,float& limit,
                                        std::array<float,3>& point) const {
    // 0x5ec270 -> 0x5ebc80: only registered clumps compete with the
    // previous probe's limit. Use current resource transforms, not movement walls.
    bool found=false;
    for(std::size_t i=0;i<impl_->states.size();++i){
        if(!impl_->states[i].camera_registered)continue;
        const auto& resource=impl_->objects[i].resource;
        if(!resource)continue;
        const auto hit=resource->IntersectLine({segment[0],segment[1],segment[2]},
                                               {segment[3],segment[4],segment[5]});
        if(hit && hit->fraction<limit){
            limit=hit->fraction;
            point=hit->point;
            found=true;
        }
    }
    return found;
}
void SceneObjects::UnbindMovement(){impl_->DetachMovement();}
bool SceneObjects::DispatchObstacleCollision(std::uint32_t callback,bool entering){
    auto& s=*impl_;
    constexpr auto offset=GobObstacle::kHelperOffset;
    if(callback<Impl::Handle(0)+offset)return false;
    const auto distance=callback-Impl::Handle(0);
    const auto index=distance/0x1000u;
    if(distance%0x1000u!=offset || index>=s.objects.size() || !s.objects[index].obstacle)return false;
    Impl::Operation operation(s);
    Require(s.movement_collision && s.states[index].movement_registered &&
            s.states[index].movement_shapes && s.obstacle_damage,"retired Obstacle collision callback");
    class Runtime final:public IGobObstacleCombatCallbackRuntime {
        Impl& owner;
        std::size_t index;
        static constexpr std::uint32_t AdapterRoot(){return 0x6200;}
        static constexpr std::uint32_t PrimaryMovement(){return 0x6300;}
    public:
        Runtime(Impl& scene,std::size_t object):owner(scene),index(object){}
        std::uint32_t ReadWord(std::uint32_t address) override{
            if(address==AdapterRoot())return PrimaryMovement();
            const auto object=Impl::Handle(index);
            Require(address==object+GobObstacle::kHelperOffset+8,"foreign Obstacle helper word");
            return object;
        }
        void WriteWord(std::uint32_t address,std::uint32_t value) override{
            Require(address==PrimaryMovement()+88 && value==1,"foreign Obstacle movement interrupt");
            owner.movement_collision->InterruptEventTraversal();
        }
        std::uint32_t MovementAdapter() override{return AdapterRoot();}
        void InvokeObjectSlot80(std::uint32_t object,const std::array<std::uint32_t,3>& event) override{
            Require(object==Impl::Handle(index) && event==std::array<std::uint32_t,3>{},"foreign Obstacle touch");
            (void)owner.TouchObstacle(index);
        }
        void ApplyEffectTypeToActor(std::uint32_t object,std::uint32_t context) override{
            Require(object==Impl::Handle(index) && context==0,"foreign Obstacle status event");
            const auto& config=owner.objects[index].obstacle->config;
            if(config.timed_status){
                owner.StartObstacleStatus(index,config.status_duration,config.status_interval,config.status_damage);
            }else if(config.immediate_damage!=0.f)owner.ApplyObstacleDamage(index,config.immediate_damage);
        }
    } runtime(s,index);
    (void)GobObstacleCombatCallback::Process(callback,0,entering?0:1,runtime);
    return true;
}
void SceneObjects::BindMachines(SceneMachineBindings bindings){
    auto& s=*impl_;s.RequireRunning();Require(!s.operations,"Machine services cannot bind during scene callbacks");
    std::vector<std::size_t> plan;
    for(std::size_t i=0;i<s.objects.size();++i)if(s.objects[i].machine){
        Require(!s.objects[i].machine->TasksBound(),"Machine services already bound");
        (void)s.MachineConfig(i);plan.push_back(i);
    }
    Impl::Operation operation(s);
    try{for(const auto i:plan)s.BindMachine(i,bindings);s.pickup_bindings.emplace(bindings);}
    catch(...){s.machine_binding_failed=true;throw;}
}
void SceneObjects::BindSceneSounds(SceneSoundBindings bindings){
    auto& s=*impl_;
    Require(!s.sound_bindings && bindings.require_backend && bindings.camera_position && bindings.milliseconds &&
            bindings.magnitude && bindings.apply_movement && bindings.update_clump,"invalid GOB sound bindings");
    bindings.require_backend();s.sound_bindings.emplace(std::move(bindings));
}
void SceneObjects::SetSceneSoundActivity(bool active){
    Impl::Operation operation(*impl_);
    auto& s=*impl_;
    for(std::size_t i=0;i<s.states.size();++i)if(s.states[i].type==3){
        Impl::SoundRuntime runtime(s,i,SoundNode(s.arena.catalog.gobs[i].config.Root()));
        (void)runtime.Services();
        if(active)(void)pal4::GobSound::ResumePlaybackAndUnsuppress(Impl::Handle(i),runtime);
        else (void)pal4::GobSound::StopPlaybackAndSuppress(Impl::Handle(i),runtime);
    }
}
void SceneObjects::UnbindSceneSounds(){
    auto& s=*impl_;Require(s.sound_bindings.has_value(),"GOB sound services are not bound");
    for(std::size_t i=0;i<s.states.size();++i)if(s.states[i].type==3){
        auto& words=s.objects[i].words;
        const auto handle=words.find(pal4::GobSound::kAudioHandleOffset);
        if(handle!=words.end() && handle->second){
            (void)s.sound_bindings->sounds.Stop(handle->second);
            handle->second=0;
        }
    }
    s.sound_bindings.reset();
}
void SceneObjects::ActivateInitialEffects(){
    Impl::Operation operation(*impl_);
    auto& s=*impl_;Require(s.effects!=nullptr,"initial effects need a playback owner");
    for(std::size_t i=0;i<s.states.size();++i){
        auto& object=s.objects[i];if(!object.initial_effect_pending)continue;
        const auto config=ReadGobEffectParameters(s.arena.catalog.gobs[i].config);
        Require(config.has_value(),"initial GOB effect configuration is missing");
        object.initial_effect_issue=s.effects->SupportIssue(config->name);
        if(!object.initial_effect_issue.empty())continue;
        s.SetObjectState(Impl::Handle(i),s.states[i].visible);
    }
}
bool SceneObjects::SetVisible(std::string_view name,bool visible) {
    Impl::Operation operation(*impl_);
    Require(name.find('\0')==std::string_view::npos,"embedded NUL in GOB name");++impl_->calls;
    const auto target=impl_->FindByName(Impl::manager,name);if(!target)return false;
    if(const auto& machine=impl_->objects[impl_->Index(target)].machine)machine->RequireMutationBoundary();
    const std::string text(name);(void)pal4::ScriptObjectVisibility::SetVisible(text.c_str(),visible,*impl_);++impl_->matched;return true;
}
std::uint32_t SceneObjects::FindAttachmentGob(std::string_view name) const{return impl_->FindByName(Impl::manager,name);}
void SceneObjects::RemoveAttachmentGob(std::uint32_t gob){
    Impl::Operation operation(*impl_);auto& object=impl_->objects.at(impl_->Index(gob));
    Require(!object.attachment_borrowed,"GOB already borrowed by a hand");
    impl_->RemoveAnimatedObject(Impl::world,gob);object.attachment_borrowed=true;
}
void SceneObjects::ReleaseAttachmentGob(std::uint32_t gob){
    Impl::Operation operation(*impl_);auto& object=impl_->objects.at(impl_->Index(gob));
    Require(object.attachment_borrowed,"GOB is not borrowed by a hand");object.attachment_borrowed=false;
}
void SceneObjects::SetAttachmentWorld(std::uint32_t gob,bool attached){
    Impl::Operation operation(*impl_);const auto index=impl_->Index(gob);auto& state=impl_->states[index];
    Require(bool(impl_->objects[index].resource),"GOB attachment resource unavailable");
    Require(state.world_attached!=attached,"GOB attachment world membership mismatch");
    if(attached)impl_->objects[index].resource->EnterWorld();else impl_->objects[index].resource->LeaveWorld();
    state.world_attached=attached;
}
std::shared_ptr<SceneObjectResource> SceneObjects::AttachmentResource(std::uint32_t gob) const{return impl_->objects.at(impl_->Index(gob)).resource;}
std::size_t SceneObjects::AttachmentActor(std::uint32_t gob) const{
    const auto& state=impl_->states.at(impl_->Index(gob));Require(state.actor.has_value(),"GOB attachment has no actor");return *state.actor;
}
float SceneObjects::AttachmentScale(std::uint32_t gob) const{return impl_->states.at(impl_->Index(gob)).scale;}
bool SceneObjects::AttachmentBorrowed(std::size_t index)const{return impl_->objects.at(index).attachment_borrowed;}
bool SceneObjects::IsVisible(std::string_view name) const {
    Require(name.find('\0')==std::string_view::npos,"embedded NUL in GOB name");
    const auto object=impl_->FindByName(Impl::manager,name);
    return object!=0 && impl_->ReadWord(object+0x184u)!=0;
}
bool SceneObjects::ApplySavedState(std::string_view name,std::uint32_t type,
                                   const pal4::BinaryXmlConfig& document) {
    auto& s=*impl_;Impl::Operation operation(s);
    Require(name.find('\0')==std::string_view::npos,"embedded NUL in saved GOB name");
    const auto object=s.FindByName(Impl::manager,name);
    if(!object)return false;
    const auto index=s.Index(object);
    const auto& state=s.states[index];
    const auto root_name=type==0?"soGOBNormal":type==2?"soGOBLocalFloat":
        type==3?"soGOBSound":type==5?"soGOBMachine":type==6?"soGOBAction":
        type==7?"soGOBGetItem":type==8?"soGOBEffect":type==9?"soGOBMarker":
        type==10?"soGOBObstacle":nullptr;
    Require(root_name && state.type==type,"saved GOB type is not supported by this scene object");
    Require(document.Root().name==root_name,"saved GOB document root/type mismatch");
    const auto* saved_name=document.Root().FindAttribute("valName");
    Require(saved_name && std::holds_alternative<std::string>(saved_name->value) &&
            std::get<std::string>(saved_name->value)==state.name,
            "saved GOB document name mismatch");
    auto integer=[&](std::string_view key,std::int32_t fallback){
        const auto* attr=document.Root().FindAttribute(key);
        return attr?std::bit_cast<std::int32_t>(attr->ToInt(std::bit_cast<std::uint32_t>(fallback))):fallback;
    };
    if(!s.ReadWord(object+0x1a4))return true;
    const auto visible=static_cast<std::uint32_t>(integer("valVisible",0));
    if(type==3 || type==9 || type==10) return true; // Original snapshots for these classes retain only the validated name.
    if(type==5){
        Require(s.objects[index].machine!=nullptr,"saved Machine has no live owner");
        s.objects[index].machine->RestoreSavedState(document.Root(),[&](auto visible){s.SetBaseVisible(object,visible);});
        s.PublishMachine(index);
        if(s.objects[index].resource)s.objects[index].resource->SetRoot(s.states[index].position,s.states[index].rotation,s.states[index].scale,false);
        // The cold scene was constructed from the original hidden GOB. Its
        // saved show has run virtual +156 already; insert without firing twice.
        if(state.visible && state.actor && !state.world_attached)s.AddAnimatedObject(Impl::world,object);
        s.SyncMovement(index);s.Refresh();return true;
    }
    // A saved show can be the first world insertion (M14 moving platforms,
    // M17 sockets). Only run the show hook on insertion: for LocalFloat it
    // starts automatic travel and must not restart an already running trip.
    const auto restoreMembership=[&]{
        if(!visible && state.world_attached){
            s.RemoveAnimatedObject(Impl::world,object);
        }else if(visible && state.actor && !state.world_attached){
            s.SetObjectState(object,visible);
            s.AddAnimatedObject(Impl::world,object);
        }else{
            s.SetBaseVisible(object,visible);
        }
    };
    if(type==2){
        auto& machine=s.objects[index].machine;
        Require(bool(machine),"saved LocalFloat has no live owner");
        constexpr std::array names{"valPosX","valPosY","valPosZ","valRotX","valRotY","valRotZ"};
        for(unsigned axis=0;axis<3;++axis){
            const auto read_float=[&](const char* name){const auto* attr=document.Root().FindAttribute(name);const float value=attr?attr->ToFloat(0):0;Require(std::isfinite(value),"non-finite LocalFloat save transform");return value;};
            machine->Write(0xac+axis*4,std::bit_cast<std::uint32_t>(read_float(names[axis])));
            machine->Write(0xa0+axis*4,std::bit_cast<std::uint32_t>(read_float(names[axis+3])));
        }
        machine->Write(0x198,static_cast<std::uint32_t>(integer("researchNum",0)));
        s.PublishMachine(index);
        restoreMembership();
        if(s.objects[index].resource)s.objects[index].resource->SetRoot(s.states[index].position,s.states[index].rotation,s.states[index].scale,false);
        s.SyncMovement(index);s.Refresh();return true;
    }
    if(type==0 || type==7){
        if(type==7)s.states[index].uses=static_cast<std::uint32_t>(integer("researchNum",1));
        restoreMembership();
        s.Refresh();return true;
    }
    if(type==6){
        s.SetObjectState(object,visible);
        const auto plays=static_cast<std::uint32_t>(integer("playTimes",0));
        s.objects[index].words[0x25c]=plays;
        const auto animation=object+pal4::GobAction::kAnimationOffset;
        if(plays!=0){
            const auto pause=s.objects[index].words[0x258]==0?1u:0u;
            (void)s.ClearAnimationFlag(animation,pause);
        }else{
            (void)s.ClearAnimationFlag(animation,1u);
            s.SetAnimationTime(animation,s.objects[index].words[0x260]!=0?s.AnimationLength(animation):0.0f);
        }
        s.Refresh();return true;
    }
    Require(type==8,"saved GOB type has no portable state application");
    // Cold restore runs before ActivateInitialEffects. Retain the saved
    // visibility in the real GOB and let that same production activation pass
    // create supported playback. Unsupported assets stay explicitly pending,
    // with initial_effect_issue in the report, just as on normal scene entry.
    // 59CC30 virtual+156 resolves to59CA40; it is NOT a base-only callback.
    Require(!s.objects[index].effect,"effect snapshot requires cold scene construction");
    s.states[index].visible=visible;s.objects[index].initial_effect_pending=visible!=0;
    s.Refresh();return true;
}
std::vector<NativeArenaCacheChild> SceneObjects::CaptureSaveChildren() const {
    auto& s=*impl_;
    Impl::Operation operation(s);
    std::vector<std::size_t> order(s.states.size());
    std::iota(order.begin(),order.end(),0);
    std::sort(order.begin(),order.end(),[&](auto a,auto b){return s.states[a].name<s.states[b].name;});
    std::vector<NativeArenaCacheChild> children;
    for(const auto index:order) {
        const auto object=Impl::Handle(index);
        if(!s.ReadWord(object+0x1a4))continue;
        const auto& state=s.states[index];
        static constexpr const char* documents[]={"soGOBNormal",nullptr,"soGOBLocalFloat","soGOBSound",nullptr,
            "soGOBMachine","soGOBAction","soGOBGetItem","soGOBEffect","soGOBMarker","soGOBObstacle"};
        if(state.type>=std::size(documents) || !documents[state.type])
            throw std::logic_error("unsupported save snapshot for GOB "+state.name+" type "+std::to_string(state.type));
        BinaryXmlNode root;
        root.name=documents[state.type];
        root.attributes.push_back({"valName",3u,state.name});
        const auto integer=[&](const char* key,std::uint32_t word){
            root.attributes.push_back({key,1u,std::bit_cast<std::int32_t>(word)});
        };
        switch(state.type) {
        case 0: case 6: case 7: case 8:
            {
                auto visible=s.ReadWord(object+0x184);
                if(state.type==7 && !s.ReadWord(object+0x198) && s.ReadWord(object+0x190))visible=0;
                integer("valVisible",visible);
            }
            if(state.type==6)integer("playTimes",s.ReadWord(object+0x25c));
            if(state.type==7)integer("researchNum",s.ReadWord(object+0x198));
            break;
        case 2: {
            const auto& machine=s.objects[index].machine;
            Require(bool(machine),"saved LocalFloat has no live owner");
            integer("valVisible",machine->Read(0x184));integer("researchNum",machine->Read(0x198));
            constexpr std::array names{"valPosX","valPosY","valPosZ","valRotX","valRotY","valRotZ"};
            for(unsigned axis=0;axis<3;++axis){
                root.attributes.push_back({names[axis],2u,std::bit_cast<float>(machine->Read(0xac+axis*4))});
                root.attributes.push_back({names[axis+3],2u,std::bit_cast<float>(machine->Read(0xa0+axis*4))});
            }
            break;
        }
        case 5:
            Require(s.objects[index].machine!=nullptr,"saved Machine has no live owner");
            s.objects[index].machine->CaptureSavedFields(root);
            break;
        }
        const auto bytes=BinaryXmlConfig::Serialize(root);
        if(!bytes)throw std::runtime_error("cannot encode live GOB snapshot");
        BinaryXmlConfig document;
        if(!document.Parse(*bytes))throw std::runtime_error("cannot validate live GOB snapshot");
        children.push_back({state.type,std::move(document)});
    }
    return children;
}
bool SceneObjects::ResetConfiguration(std::string_view name) {
    Impl::Operation operation(*impl_);
    auto& s=*impl_;Require(name.find('\0')==std::string_view::npos,"embedded NUL in GOB name");
    const auto object=s.FindByName(Impl::manager,name);
    if(!object)return false;
    const auto index=s.Index(object);
    const auto type=s.states[index].type;
    // GetItem's original reset slot (+0x74) is GobObjectBase::ApplyParameters.
    if(type!=0u && type!=3u && type!=7u && type!=10u)
        throw std::logic_error("GOB configuration reset type is not implemented: "+std::to_string(type));
    if(type==10u)s.objects[index].machine->RequireMutationBoundary();
    const auto previous=s.loading;
    s.loading=index;
    try {
        pal4::GobObjectBase::ApplyParameters(object,s);
        if(type==10u){
            s.ApplyObstacleConfig(index);
            // The reset is not a visibility command. Keep the existing clump
            // and callback registrations; refresh their geometry if the
            // configured scale changed. The script can separately show it.
            s.SyncMovement(index);
            s.Refresh();
        }
    } catch (...) {
        s.loading=previous;
        throw;
    }
    s.loading=previous;
    return true;
}
bool SceneObjects::SetResearch(std::string_view name,bool enabled) {
    Impl::Operation operation(*impl_);
    auto& s=*impl_;Require(name.find('\0')==std::string_view::npos,"invalid GOB research name");
    struct Runtime final:pal4::IScriptObjectResearchRuntime {
        Impl& owner;std::string_view name;
        Runtime(Impl& o,std::string_view n):owner(o),name(n){}
        std::uint32_t ReadWord(std::uint32_t address) override{Require(address==0x7004,"GOB research text handle mismatch");return 0x7100;}
        std::uint32_t EmptyStringAddress() override{return 0x7100;}
        std::uint32_t ObjectManager() override{return Impl::manager;}
        std::uint32_t FindByName(std::uint32_t manager,std::uint32_t text) override{Require(text==0x7100,"GOB research name mismatch");return owner.FindByName(manager,name);}
        void WriteWord(std::uint32_t address,std::uint32_t value) override{Require(address-Impl::Handle(owner.Index(address))==0x18c,"GOB research write offset mismatch");owner.WriteWord(address,value);}
    } runtime(s,name);
    return pal4::ScriptObjectResearch::Set(0x7000,enabled,runtime)!=0;
}
void SceneObjects::RevealHidden(const PalActorControlState& control,Point3 position,float radius){
    Impl::Operation operation(*impl_);
    struct Discovery final:pal4::IActorControlDialogRuntime,pal4::IGobObjectReadRuntime {
        Impl& scene;Point3 position;float radius;std::uint32_t actor;
        Discovery(Impl& s,Point3 p,float r,std::uint32_t a):scene(s),position(p),radius(r),actor(a){}
        std::uint32_t IterateAndProcess(std::uint32_t player)override{
            for(const auto i:scene.interaction_order)
                (void)pal4::PalActorControlDialog::Visit(Impl::Handle(i),player,*this);
            return 0;
        }
        std::uint32_t ReadWord(std::uint32_t address)override{return scene.ReadWord(address);}
        float ReadFloat(std::uint32_t address)override{
            if(address==actor+236u)return radius;
            if(address>=actor+172u && address<=actor+180u)return position[(address-actor-172u)/4u];
            return std::bit_cast<float>(scene.ReadWord(address));
        }
        bool DialogEnabled(std::uint32_t object)override{
            return pal4::GobObjectBase::IsResearchVisibleCandidate(object,*this);
        }
        bool RestrictHeight(std::uint32_t object)override{return scene.ReadWord(object+0x1a0u)!=0;}
        double ActorProperty(std::uint32_t)override{return radius*2.;}
        void AddActiveItem(std::uint32_t object,float seconds)override{scene.Reveal(object,seconds);}
    } runtime(*impl_,position,radius,control.words[1]);
    (void)pal4::PalActorControlDialog::Release(control,runtime);
}
std::optional<std::size_t> SceneObjects::FindInteraction(Point3 position,float radius) {
    return QueryInteraction(position,radius,false);
}
InteractionHint SceneObjects::PreviewInteraction(Point3 position,float radius,std::uint32_t actor_index) const {
    const auto i=QueryInteraction(position,radius,true);
    if(!i)return InteractionHint::generic;
    // A leader hint consumes the press before any object action can run.
    const auto required=InteractionEvent(*i);
    if((required==1 || required==3) && static_cast<unsigned>(required)!=actor_index)return InteractionHint::generic;
    switch(impl_->states[*i].type){
    case 7:return InteractionHint::gather;
    case 4:return InteractionHint::climb;
    case 5:return InteractionHint::operate; // Machines include both chests and switches.
    case 8:{
        const auto config=ReadGobEffectParameters(impl_->arena.catalog.gobs[*i].config);
        if(config && config->saver)return InteractionHint::save;
        break;
    }
    }
    return InteractionHint::generic;
}
std::optional<std::size_t> SceneObjects::QueryInteraction(Point3 position,float radius,bool preview) const {
    Impl::Operation operation(*impl_);
    auto& s=*impl_;for(auto value:position)Require(std::isfinite(value),"invalid GOB interaction position");Require(std::isfinite(radius) && radius>=0,"invalid GOB interaction height");
    struct Query final:pal4::IPalGameObjectManagerVisitRuntime {
        Impl& owner;Point3 position;float radius;bool preview;
        const std::vector<std::size_t>& order;
        Query(Impl& o,Point3 p,float r,bool probe):owner(o),position(p),radius(r),preview(probe),order(o.interaction_order){}
        std::uint32_t FirstNode(std::uint32_t) override{return 0;}
        std::uint32_t EndNode(std::uint32_t) override{return static_cast<std::uint32_t>(order.size());}
        std::uint32_t NextNode(std::uint32_t n) override{return n+1;}
        std::uint32_t NodeObject(std::uint32_t n) override{return Impl::Handle(order.at(n));}
        std::uint32_t ReadWord(std::uint32_t a) override{return owner.ReadWord(a);}
        void WriteWord(std::uint32_t a,std::uint32_t value) override{
            // The original visitor clears the hover mark even for a non-marking search.
            if(!preview)owner.WriteWord(a,value);
        }
        std::uint32_t ClearObjectTree(std::uint32_t) override{throw std::logic_error("GOB selection cannot clear objects");}
        void ReleaseObjectResources(std::uint32_t) override{throw std::logic_error("GOB selection cannot release objects");}
        void DestroyObject(std::uint32_t,std::uint32_t) override{throw std::logic_error("GOB selection cannot destroy objects");}
        void DeactivateObject(std::uint32_t) override{throw std::logic_error("GOB selection cannot deactivate objects");}
        void ActivateObject(std::uint32_t) override{throw std::logic_error("GOB selection cannot activate objects");}
        void UpdateObject(std::uint32_t,std::uint32_t) override{throw std::logic_error("GOB selection cannot update objects");}
        void UpdateObjectSecond(std::uint32_t,std::uint32_t) override{throw std::logic_error("GOB selection cannot update objects");}
        std::string_view ObjectName(std::uint32_t o) override{return owner.states[owner.Index(o)].name;}
        bool IsSelectable(std::uint32_t o) override{return owner.Enabled(owner.Index(o));}
        bool TryPointDistance(std::uint32_t,const pal4::GameObjectPoint&,float&) override{throw std::logic_error("unexpected GOB point query");}
        std::uint32_t MaterialCount(std::uint32_t clump) override{return clump?owner.SelectableAtomics(owner.ClumpIndex(clump)):0;}
        std::int32_t ObjectType(std::uint32_t o) override{return static_cast<std::int32_t>(owner.states[owner.Index(o)].type);}
        bool TryRayDistance(std::uint32_t object,std::uint32_t first,std::uint32_t second,float& distance) override {
            Require(first==1 && std::bit_cast<float>(second)==radius,"GOB coordinate query mismatch");return owner.Within(owner.Index(object),position,radius,&distance);
        }
    } query(s,position,radius,preview);
    const auto selected=pal4::PalGameObjectManagerVisit::FindClosestRay(Impl::manager,1,std::bit_cast<std::uint32_t>(radius),false,-1,query);
    return selected?std::optional(s.Index(selected)):std::nullopt;
}
bool SceneObjects::InteractionEnabled(std::size_t i) const{return impl_->Enabled(i);}
bool SceneObjects::TakeSavePointRequest() noexcept{return std::exchange(impl_->save_point_requested,false);}
void SceneObjects::BindClimbMotion(ISceneClimbMotion& motion){Require(!impl_->climb_motion || impl_->climb_motion==&motion,"climb motion owner already bound");impl_->climb_motion=&motion;}
void SceneObjects::UnbindClimbMotion(){impl_->climb_motion=nullptr;}
bool SceneObjects::InteractionInRange(std::size_t i,Point3 position,float radius) const{return impl_->Enabled(i) && impl_->Within(i,position,radius);}
std::int32_t SceneObjects::InteractionEvent(std::size_t i) const{return std::bit_cast<std::int32_t>(impl_->ReadWord(Impl::Handle(i)+0x1b4));}
bool SceneObjects::InteractAt(std::size_t index,ISceneEventScripts& scripts,Point3 actor_position) {
    Impl::Operation operation(*impl_);
    auto& s=*impl_;if(!s.Enabled(index))return false;
    if(s.states.at(index).type!=4)return Interact(index,scripts);
    Require(s.climb_motion!=nullptr,"climb motion owner is unavailable");
    return BeginSceneClimb(s.arena.catalog.gobs.at(index).config,s.states[index].rotation,actor_position,*s.climb_motion);
}
bool SceneObjects::Interact(std::size_t index,ISceneEventScripts& scripts) {
    Impl::Operation operation(*impl_);
    auto& s=*impl_;if(!s.Enabled(index))return false;
    if(s.states[index].type==2){const auto& m=*s.objects[index].machine;return (m.Read(0x2d8)||m.Read(0x198)) && s.TriggerMachine(index);}
    if(s.states[index].type==5)return s.TriggerMachine(index);
    if(s.states[index].type==7){(void)s.TouchItem(index);return true;}
    if(s.states[index].type==10)return s.TouchObstacle(index)!=0;
    if(s.states[index].type==8){
        const auto config=ReadGobEffectParameters(s.arena.catalog.gobs[index].config);
        struct Saver final:pal4::IGobEffectSaverRuntime {
            std::uint32_t object,saver;
            bool& requested;
            Saver(std::uint32_t object,std::uint32_t saver,bool& requested)
                :object(object),saver(saver),requested(requested){}
            std::uint32_t ReadWord(std::uint32_t address) override {
                Require(address==object+0x1f4u,"invalid GOB saver field");
                return saver;
            }
            std::uint32_t InitializeGameState(std::uint32_t state,std::uint32_t argument) override {
                Require(state==9u && argument==0u,"invalid GOB save transition");
                requested=true;
                return 1u;
            }
        } runtime(Impl::Handle(index),config?config->saver:0u,s.save_point_requested);
        return pal4::GobEffect::TriggerSaverStateIfEnabled(Impl::Handle(index),runtime)!=0u;
    }
    Require(s.states[index].type==0,"interaction for this GOB class is not bound");
    struct Runtime final:pal4::IGobNormalScriptRuntime {
        Impl& owner;ISceneEventScripts& scripts;std::size_t index;std::string declaration;
        Runtime(Impl& o,ISceneEventScripts& h,std::size_t i):owner(o),scripts(h),index(i){}
        std::uint32_t ReadWord(std::uint32_t address) override {
            if(address==Impl::Handle(index)+0x17c)return static_cast<std::uint32_t>(Entry().size());
            if(address==Impl::Handle(index)+0x178)return 1;
            return owner.ReadWord(address);
        }
        std::string_view Entry() const{return owner.arena.catalog.gobs.at(index).script;}
        std::string_view ReadCString(std::uint32_t text) override{Require(text==1,"GOB script text handle mismatch");return Entry();}
        void CleanupScriptPackages() override{}
        void InitializeScript() override{}
        std::string CurrentSceneScriptPath() override{return owner.arena.description.world;}
        bool ScriptCacheContains(std::string_view key) override {
            const auto entry=Entry();Require(!entry.empty() && entry.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_")==std::string_view::npos,"invalid GOB script entry");
            Require(key==CurrentSceneScriptPath()+"["+std::string(entry)+"]","GOB script cache key mismatch");declaration="void "+std::string(entry)+"()";return scripts.Contains(CurrentSceneScriptPath(),declaration);
        }
        std::uint32_t CreateScriptInterpreter(std::string_view path,std::string_view,std::string_view entry) override{Require(path==CurrentSceneScriptPath() && entry==Entry(),"GOB script request mismatch");return 1;}
        bool AddScriptModule(std::uint32_t interpreter) override{Require(interpreter==1,"GOB interpreter mismatch");scripts.LoadWorld(CurrentSceneScriptPath());return true;}
        void PushStackModule(std::uint32_t interpreter) override{Require(interpreter==1,"GOB stack interpreter mismatch");(void)scripts.Push(CurrentSceneScriptPath(),declaration);}
        void ReleaseInterpreter(std::uint32_t) override{}
        void ShowScriptNotFound() override{throw std::runtime_error("GOB original script interpreter is missing");}
        std::uint32_t CleanupScriptPath() override{return 0;}
        std::uint32_t ConsumeResearchUse(std::uint32_t object) override{return pal4::GobObjectBase::ConsumeResearchUse(object,owner);}
    } runtime(s,scripts,index);
    (void)pal4::GobNormal::RunScriptAndConsumeUse(Impl::Handle(index),runtime);return true;
}
void SceneObjects::TouchFromScript(std::string_view name,std::uint32_t player_slot,ISceneEventScripts& scripts){
    Impl::Operation operation(*impl_);
    if(name.find('\0')!=name.npos)throw std::invalid_argument("embedded NUL in GOB touch name");
    struct Runtime final:pal4::IScriptObjectTouchRuntime {
        Impl& owner;
        ISceneEventScripts& scripts;
        const std::uint32_t slot;
        Runtime(Impl& scene,ISceneEventScripts& script_owner,std::uint32_t player)
            :owner(scene),scripts(script_owner),slot(player){(void)PlayerRoster::ActorIdentityValue(slot);}
        std::uint32_t PlayerManager()override{return PlayerRoster::ActorIdentityValue(0u);}
        std::uint32_t ReadWord(std::uint32_t address)override{
            Require(address==PlayerManager()+0x2c50u,"invalid GOB touch player index");
            return slot;
        }
        std::uint32_t ObjectManager()override{return owner.ObjectManager();}
        std::uint32_t FindByName(std::uint32_t manager,std::string_view name)override{return owner.FindByName(manager,name);}
        std::uint32_t Touch(std::uint32_t object,std::uint32_t direction)override{
            Require(direction==PlayerRoster::ActorIdentityValue(slot)+0xacu,"foreign GOB touch player position");
            const auto index=owner.Index(object);
            const auto& state=owner.states[index];
            if(state.type==2u){const auto& m=*owner.objects[index].machine;if(m.Read(0x2d8)||m.Read(0x198))(void)owner.TriggerMachine(index);return 0u;}
            if(state.type==5u){(void)owner.TriggerMachine(index);return 0u;}
            if(state.type==10u)return owner.TouchObstacle(index);
            if(state.type==6u){
                const auto animation=object+pal4::GobAction::kAnimationOffset;
                owner.SetAnimationTime(animation,0.f);
                return owner.ClearAnimationFlag(animation,0u);
            }
            if(state.type==7u)return owner.TouchItem(index);
            if(state.type==8u)throw std::logic_error("direct GOB save touch requires its original scene services");
            if(state.type!=0u || state.uses==0u)return 0u;
            const auto& entry=owner.arena.catalog.gobs[index].script;
            if(!entry.empty()){
                const auto& world=owner.arena.description.world;
                const auto declaration="void "+entry+"()";
                if(!scripts.Contains(world,declaration)){
                    scripts.LoadWorld(world);
                    (void)scripts.Push(world,declaration);
                }
            }
            return pal4::GobObjectBase::ConsumeResearchUse(object,owner);
        }
    } runtime(*impl_,scripts,player_slot);
    const std::string terminated(name);
    (void)pal4::ScriptObjectTouch::Run(terminated.c_str(),runtime);
}
bool SceneObjects::StartScriptObjectAction(ScriptToken token, std::string_view name,
                                           std::string_view clip, std::int32_t loops, bool wait) {
    auto& scene = *impl_;
    Impl::Operation operation(scene);
    Impl::ScriptActionWait entry{};
    entry.token = token;
    Impl::ObjectActionRuntime runtime(scene, entry);
    (void)pal4::ScriptObjectAction(runtime).Create(name, clip, loops, wait ? 1u : 0u);
    if (!entry.registered) return false;

    const auto active = std::find_if(scene.script_actions.begin(), scene.script_actions.end(),
        [&](const auto& action) { return action.state.object == entry.state.object; });
    if (active == scene.script_actions.end()) {
        scene.script_actions.push_back(entry);
    } else {
        if (active->blocking) scene.replaced_script_actions.push_back(active->token);
        *active = entry;
    }
    return entry.blocking;
}

bool SceneObjects::StartScriptObjectMovement(ScriptToken token,std::string_view name,float duration,Point3 target,bool wait){
    auto& scene=*impl_;Impl::Operation operation(scene);Require(std::isfinite(duration),"invalid GOB move duration");
    for(float v:target)Require(std::isfinite(v),"invalid GOB move target");
    Impl::ScriptMoveWait entry{};entry.token=token;Impl::ObjectMoveRuntime runtime(scene,entry);
    (void)pal4::ScriptObjectTimedMove(runtime).Create(name,duration,target,wait?1u:0u);
    if(!entry.registered)return false;
    const auto active=std::find_if(scene.script_moves.begin(),scene.script_moves.end(),[&](const auto& m){return m.state.object==entry.state.object;});
    if(active==scene.script_moves.end())scene.script_moves.push_back(entry);
    else {if(active->blocking)scene.replaced_script_moves.push_back(active->token);*active=entry;}
    return entry.blocking;
}
bool SceneObjects::CancelScriptObjectMovement(ScriptToken token){
    const auto retired=std::erase_if(impl_->script_moves,[&](const auto& m){return m.blocking && m.token==token;});
    return std::erase(impl_->replaced_script_moves,token)!=0 || retired!=0;
}
bool SceneObjects::SetScriptObjectPosition(std::string_view name,Point3 position){
    auto& scene=*impl_;Impl::Operation operation(scene);
    Require(name.find('\0')==name.npos,"invalid GOB position name");
    const auto object=scene.FindByName(Impl::manager,name);
    if(!object)return false; // Original 176 has no visibility or playback gate.
    for(float value:position)Require(std::isfinite(value),"invalid GOB position");
    const auto index=scene.Index(object);
    if(auto& machine=scene.objects[index].machine)machine->RequireMutationBoundary();
    scene.SetObjectPosition(index,position);
    return true;
}
bool SceneObjects::StartScriptObjectScale(ScriptToken token,std::string_view name,float target,float duration,bool wait){
    auto& scene=*impl_;Impl::Operation operation(scene);
    Require(std::isfinite(target) && std::isfinite(duration),"invalid GOB timed scale");
    Impl::ScriptMoveWait entry{};entry.token=token;
    Impl::ObjectScaleRuntime runtime(scene,entry);
    (void)pal4::ScriptObjectTimedScale(runtime).Create(name,target,duration,wait?1u:0u);
    // The original only Flushes a wait (sets the execution flag) for a
    // positive duration. A zero/negative request changes neither pose nor VM.
    if(!entry.registered || duration<=0)return false;
    entry.blocking=wait;
    scene.script_scales.push_back(entry);
    return wait;
}
bool SceneObjects::CancelScriptObjectScale(ScriptToken token){
    return std::erase_if(impl_->script_scales,[&](const auto& scale){return scale.blocking && scale.token==token;})!=0;
}

bool SceneObjects::StartScriptObjectBlend(ScriptToken token, std::string_view name,
                                          float duration, bool wait, bool fade_in) {
    auto& scene = *impl_;
    Impl::Operation operation(scene);
    Require(std::isfinite(duration), "invalid GOB blend duration");
    Impl::ScriptBlendWait entry{};
    entry.token = token;
    Impl::ObjectBlendRuntime runtime(scene, entry);
    pal4::ScriptObjectBlend blend(runtime);
    if (fade_in) (void)blend.BlendIn(name, duration, wait ? 1u : 0u);
    else (void)blend.BlendOut(name, duration, wait ? 1u : 0u);
    if (!entry.registered) return false;
    scene.script_blends.push_back(entry);
    return entry.blocking;
}

bool SceneObjects::CancelScriptObjectBlend(ScriptToken token) {
    auto& scene = *impl_;
    Impl::Operation operation(scene);
    const auto retired = std::erase_if(scene.script_blends, [&](auto& blend) {
        if (!blend.blocking || blend.token != token) return false;
        Impl::ObjectBlendRuntime(scene, blend).Finish();
        return true;
    });
    return retired != 0;
}

void SceneObjects::FinishScriptObjectBlends(ScriptStack& stack) {
    auto& scene = *impl_;
    Impl::Operation operation(scene);
    for (auto& blend : scene.script_blends) {
        Impl::ObjectBlendRuntime(scene, blend).Finish();
        if (blend.blocking && !stack.Complete(blend.token))
            throw std::logic_error("retired GOB blend lost script wait");
    }
    scene.script_blends.clear();
}

void SceneObjects::AdvanceScriptObjectActions(ScriptStack& stack, std::ostream& trace) {
    auto& scene = *impl_;
    Impl::Operation operation(scene);
    for(const auto& move:scene.script_moves)if(move.completed && move.blocking){
        if(!stack.Complete(move.token))throw std::logic_error("GOB movement lost script wait");
        trace<<"GOB movement completed context="<<move.token.context<<" sequence="<<move.token.sequence<<std::endl;
    }
    std::erase_if(scene.script_moves,[](const auto& m){return m.completed;});
    for(const auto token:scene.replaced_script_moves)if(!stack.Complete(token))throw std::logic_error("replaced GOB movement lost script wait");
    scene.replaced_script_moves.clear();
    for(const auto& scale:scene.script_scales)if(scale.completed && scale.blocking){
        if(!stack.Complete(scale.token))throw std::logic_error("GOB scale lost script wait");
        trace<<"GOB scale completed context="<<scale.token.context<<" sequence="<<scale.token.sequence<<std::endl;
    }
    std::erase_if(scene.script_scales,[](const auto& scale){return scale.completed;});
    for (const auto& blend : scene.script_blends) if (blend.completed && blend.blocking) {
        if (!stack.Complete(blend.token)) throw std::logic_error("GOB blend lost script wait");
        trace << "GOB blend completed context=" << blend.token.context
              << " sequence=" << blend.token.sequence << std::endl;
    }
    std::erase_if(scene.script_blends, [](const auto& blend) { return blend.completed; });
    for (auto& action : scene.script_actions) {
        Impl::ObjectActionRuntime runtime(scene, action);
        pal4::ScriptObjectAction(runtime).Update(action.state);
        if (!action.completed || !action.blocking) continue;
        if (!stack.Complete(action.token))
            throw std::logic_error("GOB action completed without its script wait");
        trace << "GOB action completed context=" << action.token.context
            << " sequence=" << action.token.sequence << std::endl;
    }
    std::erase_if(scene.script_actions, [](const auto& action) { return action.completed; });
    for (const auto token : scene.replaced_script_actions)
        if (!stack.Complete(token)) throw std::logic_error("Replaced GOB action lost its script wait");
    scene.replaced_script_actions.clear();
}

bool SceneObjects::CancelScriptObjectAction(ScriptToken token) {
    const auto retired = std::erase_if(impl_->script_actions, [&](const auto& action) {
        return action.blocking && action.token == token;
    });
    return std::erase(impl_->replaced_script_actions, token) != 0 || retired != 0;
}

void SceneObjects::Advance(float seconds) {profile::Scope timing("objects.advance");
    Impl::Operation operation(*impl_);
    Require(std::isfinite(seconds) && seconds>=0,"invalid scene object elapsed");
    impl_->AdvanceFades(seconds);
    for (auto& entry : impl_->script_blends) if (!entry.completed) {
        Impl::ObjectBlendRuntime runtime(*impl_, entry);
        pal4::ScriptObjectBlend blend(runtime);
        if (entry.state.vtable_address == pal4::ScriptObjectBlend::kInVtable)
            blend.UpdateIn(entry.state, seconds);
        else blend.UpdateOut(entry.state, seconds);
    }
    for(auto& move:impl_->script_moves)if(!move.completed){Impl::ObjectMoveRuntime runtime(*impl_,move);pal4::ScriptObjectTimedMove(runtime).Update(move.state,seconds);}
    for(auto& scale:impl_->script_scales)if(!scale.completed){
        Impl::ObjectScaleRuntime runtime(*impl_,scale);
        pal4::ScriptObjectTimedScale(runtime).Update(scale.state,seconds);
    }
    for(const auto& object:impl_->objects)if(object.machine)object.machine->RequireMutationBoundary();
    for(std::size_t i=0;i<impl_->states.size();++i)if(impl_->sound_bindings && impl_->states[i].type==3 && impl_->objects[i].sound_config){
        Impl::SoundRuntime runtime(*impl_,i,SoundNode(impl_->arena.catalog.gobs[i].config.Root()));
        (void)runtime.Services();(void)pal4::GobSound::TickAndMaybePlay3D(Impl::Handle(i),seconds,runtime);
    }
    for(std::size_t i=0;i<impl_->states.size();++i)if(!impl_->objects[i].attachment_borrowed && impl_->states[i].type==6 && impl_->states[i].active)UpdateAction(i,seconds);
    for(const auto i:impl_->machine_order)if(!impl_->objects[i].attachment_borrowed && (impl_->states[i].type==10?impl_->states[i].visible:impl_->states[i].active)){
        const auto position=impl_->states[i].position,rotation=impl_->states[i].rotation;
        const auto scale=impl_->states[i].scale;
        try{
            if(impl_->states[i].type==2){
                Require(bool(impl_->objects[i].local_float),"LocalFloat frame owner is not bound");
                impl_->objects[i].local_float->Advance(seconds);
            }else if(const auto& obstacle=impl_->objects[i].obstacle;obstacle &&
                    (!obstacle->config.launch_name.empty() || obstacle->config.suction>0.f || obstacle->config.thrust>0.f)){
                Impl::ObstacleRuntime runtime(*impl_,i,seconds);
                (void)GobObstacle::UpdateMachineAndApplyActorForce(Impl::Handle(i),seconds,runtime);
            }else impl_->objects[i].machine->Advance(seconds);
        }catch(...){impl_->PublishMachine(i);throw;}
        impl_->PublishMachine(i);
        const auto& state=impl_->states[i];
        if(impl_->objects[i].resource && (state.position!=position || state.rotation!=rotation || state.scale!=scale))
            impl_->objects[i].resource->SetRoot(state.position,state.rotation,state.scale,false);
        impl_->RefreshMachineEffects(i);
    }
    // Share capacity within this traversal only. Nested operations, exceptions
    // and unusually large clumps cannot leave a live buffer on the scene.
    Impl::MovementScratch scratch;
    for(std::size_t i=0;i<impl_->states.size();++i)impl_->SyncMovement(i,scratch);
    ++impl_->updates;
}
void SceneObjects::UpdateAction(std::size_t index,float seconds){
    Impl::Operation operation(*impl_);
    Require(index<impl_->states.size()&&impl_->states[index].type==6&&std::isfinite(seconds)&&seconds>=0,"invalid GOBAction update endpoint");
    if(impl_->states[index].active)(void)pal4::GobAction::Update(Impl::Handle(index),seconds,static_cast<pal4::IGobActionUpdateRuntime&>(*impl_));
}
bool SceneObjects::CanSuspendGraphics()const noexcept{
    const auto& s=*impl_;if(s.operations||s.graphics_transition)return false;
    try{
        for(const auto& object:s.objects)if(object.resource&&!object.resource->GraphicsRetired()){
            if(object.attachment_borrowed)return false;
            if(object.playback&&!object.playback->PoseConsumerDetached()&&!object.playback->CanDetachPoseConsumer())return false;
            if(!object.resource->CanRetireGraphics(object.playback&&!object.playback->PoseConsumerDetached()?1u:0u))return false;
        }
        return true;
    }catch(...){return false;}
}
void SceneObjects::SuspendGraphics(){
    auto& s=*impl_;Impl::GraphicsTransition transition(s);bool remaining{};
    std::vector<std::optional<ActorRuntimeState>> saved(s.objects.size());
    for(std::size_t i=0;i<s.objects.size();++i)if(const auto& object=s.objects[i];object.resource&&!object.resource->GraphicsRetired()){
        Require(!object.attachment_borrowed,"attached GOB prevents graphics retirement");
        remaining=true;
        Require(!object.playback||object.playback->PoseConsumerDetached()||object.playback->CanDetachPoseConsumer(),"scene object animation cannot detach at this boundary");
        const auto borrowers=object.playback&&!object.playback->PoseConsumerDetached()?1u:0u;
        Require(object.resource->CanRetireGraphics(borrowers),"scene object has unsupported or external graphics borrowers");
        (void)object.resource->Model();
        if(!object.graphics_state)saved[i]=object.resource->CaptureGraphicsState();
    }
    Require(remaining,"scene objects have no live graphics bindings to suspend");
    for(std::size_t i=0;i<saved.size();++i)if(saved[i])s.objects[i].graphics_state=std::move(saved[i]);
    s.graphics_suspended=true;
    for(auto& object:s.objects)if(object.resource&&!object.resource->GraphicsRetired()){
        if(object.playback&&!object.playback->PoseConsumerDetached())object.playback->DetachPoseConsumer();
        object.resource->RetireGraphics();
    }
}
void SceneObjects::ResumeGraphics(const SceneObjectResourceRestoreFactory& factory){
    auto plan=PrepareGraphics(factory);plan->CommitValidated();
}
std::unique_ptr<SceneObjectGraphicsResume> SceneObjects::PrepareGraphics(const SceneObjectResourceRestoreFactory& factory){
    auto& s=*impl_;Impl::GraphicsTransition transition(s);
    Require(s.graphics_suspended&&bool(factory),"scene objects are not suspended or have no restore factory");
    for(const auto& object:s.objects)if(object.resource){
        Require(object.resource->GraphicsRetired()&&object.graphics_state.has_value(),"old scene object graphics have not fully retired");
        Require(!object.playback||object.playback->CanRebindPoseConsumer(),"scene object playback is not ready for rebind");
    }
    auto data=std::make_shared<SceneObjectGraphicsResume::Data>();data->next.resize(s.objects.size());data->owner=&s;s.pending_resume=data;
    for(std::size_t i=0;i<s.objects.size();++i)if(const auto& original=s.objects[i];original.resource){
        auto resource=factory(i,s.states[i],original.resource->Model());data->ValidateResource(i,resource);
        auto& target=data->next[i];target.resource=std::move(resource);
        if(original.playback){target.animation=target.resource->AnimationConsumer();Require(bool(target.animation),"scene object candidate has no animation consumer");}
    }
    data->Validate();auto plan=std::unique_ptr<SceneObjectGraphicsResume>(new SceneObjectGraphicsResume(std::move(data)));
    transition.active=false;return plan;
}
bool SceneObjects::GraphicsSuspended()const noexcept{return impl_->graphics_suspended;}
std::size_t SceneObjects::GraphicsBindingCount()const noexcept{
    return std::count_if(impl_->objects.begin(),impl_->objects.end(),[](const auto& object){return bool(object.resource);});
}
void SceneObjects::AbandonGraphics(){
    auto& s=*impl_;Impl::GraphicsTransition transition(s);
    for(const auto& object:s.objects)if(object.resource&&!object.resource->GraphicsRetired()){
        Require(!object.playback||object.playback->PoseConsumerDetached()||object.playback->CanDetachPoseConsumer(),"abandoned animation still has an active operation");
        Require(object.resource->CanAbandonGraphics(object.playback&&!object.playback->PoseConsumerDetached()?1u:0u),"object cannot abandon this device or has external borrowers");
    }
    s.graphics_suspended=true;
    for(auto& object:s.objects)if(object.resource&&!object.resource->GraphicsRetired()){
        if(object.playback&&!object.playback->PoseConsumerDetached())object.playback->DetachPoseConsumer();
        object.resource->AbandonGraphics();object.graphics_state.reset();
    }
}
const ActorRuntimeState& SceneObjects::GraphicsState(std::size_t index)const{
    Require(impl_->graphics_suspended&&impl_->objects.at(index).graphics_state.has_value(),"scene object has no suspended graphics checkpoint");
    return *impl_->objects[index].graphics_state;
}
std::span<const SceneObjectState> SceneObjects::States() const{for(std::size_t i=0;i<impl_->states.size();++i)impl_->PublishMachine(i);return impl_->states;}
std::vector<MinimapObject> SceneObjects::DiscoveryObjects()const{
    auto& s=*impl_;std::vector<MinimapObject> result;result.reserve(s.states.size());
    for(std::size_t i=0;i<s.states.size();++i){
        s.PublishMachine(i);const auto address=Impl::Handle(i);const auto& state=s.states[i];
        result.push_back({state.name,state.position,s.ReadWord(address+0x1b0u),s.ReadWord(address+0x184u),
            s.ReadWord(address+0x198u),s.ReadWord(address+0x18cu),s.ReadWord(address+0x1b8u)});
    }
    return result;
}
const ActorPlayback* SceneObjects::Playback(std::size_t index) const{return impl_->objects.at(index).playback.get();}
bool SceneObjects::Drawable(std::size_t index) const {
    const auto& state=impl_->states.at(index);
    return state.actor && (state.type==0 || state.type==2 || state.type==4 || state.type==5 || state.type==6 || state.type==7 || state.type==10) && state.visible && state.active && state.world_attached && state.geometry_bound && state.render_bound;
}
Matrix SceneObjects::Model(std::size_t index) const{Require(index<impl_->states.size(),"scene object model index outside collection");return impl_->Model(index);}
void SceneObjects::SampleFrames(std::size_t index,std::vector<Matrix>& frames) {
    impl_->SampleFrames(index,frames);
}
void SceneObjects::Sample(std::size_t index,std::vector<Vertex>& vertices,std::vector<Matrix>* frames) {
    const auto& state=impl_->states.at(index);Require(state.actor.has_value(),"scene object has no mesh");
    if(auto* playback=impl_->objects[index].playback.get())playback->Sample(vertices,frames);
    else SampleActorVertices(impl_->arena.actors[*state.actor].actor,-1,0,vertices,AnimationTimeMode::loop,frames);
}
void SceneObjects::WriteObstacleSample(std::ostream& out,std::string_view name) const {
    const auto& s=*impl_;
    for(std::size_t i=0;i<s.states.size();++i){
        const auto& state=s.states[i];
        const auto& object=s.objects[i];
        if(state.name!=name || !object.obstacle)continue;
        const auto& obstacle=*object.obstacle;
        out<<"{\"name\":"<<std::quoted(state.name)
            <<",\"movement_shapes\":"<<state.movement_shapes
            <<",\"collision_position\":";
        if(state.movement_shapes && state.movement_backend_bound){
            const auto& model=object.collision_model;
            out<<'['<<model[12]<<','<<model[13]<<','<<model[14]<<']';
        }else out<<"null";
        out<<",\"immediate_status_calls\":"<<obstacle.immediate_status_calls
            <<",\"timed_status_starts\":"<<obstacle.timed_status_starts<<'}';
        return;
    }
    out<<"null";
}
void SceneObjects::WriteReport(std::ostream& out) const {
    (void)States();
    const auto& s=*impl_;out<<"{\"calls\":"<<s.calls<<",\"matched\":"<<s.matched<<",\"logs\":"<<s.logs<<",\"updates\":"<<s.updates<<",\"last_name\":"<<std::quoted(s.last_name)<<",\"last_visible\":"<<(s.last_visible?"true":"false")<<",\"objects\":[";
    for(std::size_t i=0;i<s.states.size();++i){if(i)out<<',';const auto& state=s.states[i];
        const auto& table=s.objects[i].animation_table;
        out<<"{\"name\":"<<std::quoted(state.name)<<",\"type\":"<<state.type<<",\"visible\":"<<state.visible<<",\"active\":"<<state.active<<",\"marker\":"<<state.marker<<",\"uses\":"<<state.uses
            <<",\"interaction_enabled\":"<<(InteractionEnabled(i)?"true":"false")
            <<",\"disappearance_requested\":"<<(state.disappearance_requested?"true":"false")<<",\"initial_effect_pending\":"<<(s.objects[i].initial_effect_pending?"true":"false")<<",\"effect_runtime_bound\":"<<(s.objects[i].effect?"true":"false")<<",\"world\":"<<(state.world_attached?"true":"false")<<",\"movement\":"<<(state.movement_registered?"true":"false")<<",\"movement_backend_bound\":"<<(state.movement_backend_bound?"true":"false")<<",\"movement_shapes\":"<<state.movement_shapes<<",\"camera\":"<<(state.camera_registered?"true":"false")<<",\"drawable\":"<<(Drawable(i)?"true":"false")<<",\"initial_alias\":"<<std::quoted(table.empty()?std::string{}:table.front().first)<<",\"initial_resource\":"<<std::quoted(table.empty()?std::string{}:table.front().second)<<",\"playback\":";
        if(s.objects[i].playback)s.objects[i].playback->WriteReport(out,false);else out<<"null";
        out<<",\"animation_records\":"<<table.size()<<",\"missing_animation\":"<<std::quoted(s.objects[i].missing_animation)
            <<",\"animation_hierarchy_missing\":"<<(s.objects[i].animation_hierarchy_missing?"true":"false");
        out<<",\"local_float_latched\":"<<(s.states[i].type==2 && s.objects[i].machine && s.objects[i].machine->Read(0x2d0)?"true":"false");
        if(s.states[i].type==2){
            const auto& p=s.states[i].position;
            out<<",\"local_float_position\":["<<p[0]<<','<<p[1]<<','<<p[2]<<']';
        }
        out<<",\"machine\":";if(s.objects[i].machine)s.objects[i].machine->WriteReport(out);else out<<"null";
        if(const auto& obstacle=s.objects[i].obstacle)
            out<<",\"immediate_status_calls\":"<<obstacle->immediate_status_calls
                <<",\"timed_status_starts\":"<<obstacle->timed_status_starts;
        out<<",\"initial_effect_issue\":"<<std::quoted(s.objects[i].initial_effect_issue)<<'}';
    }out<<"],\"minimap\":";s.minimap.WriteReport(out);out<<'}';
}
}
