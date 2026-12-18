#include "core/combat/combat_attack_actions.h"
#include "core/combat/combat_actor_registry.h"
#include "core/combat/combat_actor_action_events.h"
#include "core/combat/combat_system_manager_events.h"
#include "core/combat/system_owner.h"
#include "core/combat/combat_task_queue.h"
#include "core/combat/combat_skill_system_owner.h"
#include "core/combat/combat_player_model.h"
#include "core/combat/combat_player_model_cache.h"
#include "core/combat/combat_monster_model.h"
#include "core/combat/combat_normal_attack_processor.h"
#include "core/combat/combat_skill_execution.h"
#include "core/combat/combat_property_chain.h"
#include "core/characters/actor_playback.h"
#include "core/combat/combat_stage_entry.h"
#include "core/combat/combat_formula_catalog.h"
#include "core/combat/combat_message_action_owner.h"
#include "core/combat/portable_combat_actor_state_queries.h"
#include "core/compat/rw_math_compat.h"
#include "core/scripting/native_script_event_router.h"
#include "core/combat/native_combat_task_domain.h"
#include "core/combat/combat_action_dispatcher.h"
#include "core/combat/combat_action_factory.h"
#include "core/combat/check_protect_task.h"
#include "core/combat/check_protect_children.h"
#include "core/combat/cast_magic_sequence_task.h"
#include "core/combat/combat_stunt_sequence_task.h"
#include "core/combat/combat_use_property_sequence_task.h"
#include "core/combat/start_attack_task.h"
#include "core/combat/physical_attack_task.h"
#include "core/combat/physical_attack_child_task.h"
#include "core/characters/actor_direction_tasks.h"
#include "core/characters/actor_manager_scale_metrics.h"
#include "core/characters/actor_manager_player_capture_chance.h"
#include "core/tasks/run_task.h"
#include "core/combat/native_combat_fixed_position.h"
#include "core/combat/combat_action_task_names.h"
#include "core/math/game_vector_math.h"
#include "core/tasks/gom_task_base.h"
#include "core/tasks/gom_task_container.h"
#include "core/characters/actor_facet_event_record.h"
#include "core/scripting/script_actor_event_processor.h"
#include "core/combat/combat_process_message_task.h"
#include "core/combat/combat_script_task_operations.h"
#include "core/combat/end_attack_task.h"
#include "core/combat/end_attack_child_task.h"
#include "core/tasks/joint_attack_task.h"
#include "core/combat/quick_attack_task.h"
#include "core/combat/combat_end_action_task.h"
#include "core/combat/combat_defend_sequence_task.h"
#include "core/combat/combat_defend_status_child_task.h"
#include "core/combat/combat_status_tasks.h"
#include "core/combat/combat_flee_sequence_task.h"
#include "core/combat/combat_miss_sequence_task.h"
#include "core/combat/combat_result_child_tasks.h"
#include "core/combat/combat_action_task_operations.h"
#include "core/combat/combat_probability_calculator.h"
#include "core/effects/effect_handle.h"
#include <array>
#include <algorithm>
#include <bit>
#include <cmath>
#include <cctype>
#include <cstddef>
#include <map>
#include <limits>
#include <stdexcept>
#include <vector>
#include <set>
#include <type_traits>
#include <cstdlib>
#include <iostream>

namespace pal4::portable {
namespace { bool TraceNormalAttack(){static const bool enabled=std::getenv("PAL4_TRACE_NORMAL_ATTACK")!=nullptr;return enabled;} }
struct CombatAttackActions::Impl final : INativeCombatTaskDomain,ICombatActionFactoryRuntime,
    IStartAttackTaskRuntime,IStartAttackExecutionRuntime,IPhysicalAttackTaskRuntime,IPhysicalAttackStartRuntime,
    IPhysicalAttackChildRuntime,ICheckProtectStartRuntime,ICheckProtectTaskRuntime,IActorManagerPlayerCaptureRuntime,
    IActorManagerScaleMetricsRuntime,
    IGomTaskBaseRuntime,IGomTaskContainerRuntime,ICombatActionDispatchRuntime,
    ICombatMessageActionServices,INormalAttackCommandRuntime,
    IPhysicalAttackTransitionRuntime,IEndAttackStartRuntime,IEndAttackTransitionRuntime,IEndAttackChildRuntime,IJointAttackRuntime,
    IQuickAttackStartRuntime,INormalAttackCreationRuntime,ICombatEndActionRuntime {
    struct Image {std::uint32_t vtable{};GomTaskContainerState container{};std::array<std::byte,40> tail{};};
    static_assert(sizeof(Image)==60 && std::is_trivially_copyable_v<Image>);
    struct Parent {Image image;CombatActorRegistry::Lease source,target;std::vector<std::uint32_t> unlinked;bool prepared{},waiting{},transferred{},ai_flee{};};
    struct ChildImage {GomTaskBaseState base;std::array<std::byte,156> prefix{};GomTaskBaseState embedded;std::array<std::byte,16> tail{};};
    static_assert(sizeof(ChildImage)==292 && offsetof(ChildImage,embedded)==216 && std::is_trivially_copyable_v<ChildImage>);
    CombatActorRegistry& actors;CombatSkillSystemOwner& skills;CombatActorActionEvents& events;CombatSystemManagerEvents& manager;
    ChapterCombatSystemOwner& system;NativeScriptEventRouter& router;std::uint32_t owner;
    ObjectMemory& memory;std::map<std::uint32_t,std::unique_ptr<Parent>> parents;
    std::map<std::uint32_t,std::unique_ptr<ChildImage>> children;
    GomTaskBase base{*this};GomTaskContainer gom{*this,base};std::unique_ptr<CombatTaskQueue> owned_queue;CombatTaskQueue* queue{};
    std::uint32_t current_actor{},preparing{},resolving{};
    CombatPhysicalActionServices physical;
    std::function<std::uint32_t(std::uint32_t,std::uint32_t)> quick_death;
    std::function<void(std::uint32_t,std::uint32_t,INativeCombatTaskDomain&)> attach_quick_death;
    std::function<void(std::uint32_t)> cancel_quick_death;
    std::function<bool(std::uint32_t)> magic_exists,magic_owns;
    std::function<std::uint32_t(std::uint32_t,std::uint32_t,std::uint32_t)> magic_create;
    std::function<void(std::uint32_t)> magic_discard;
    std::function<void(std::uint32_t)> player_fled;
    struct ResourceAction {std::function<bool(std::uint32_t)> exists,owns;
        std::function<std::uint32_t(std::uint32_t,std::uint32_t,std::uint32_t)> create;
        std::function<void(std::uint32_t)> discard;};
    std::array<ResourceAction,2> resources;
    std::function<bool(std::uint32_t,std::uint32_t)> can_repeat_stunt,can_repeat_property;
    ResourceAction& Resource(CombatActionKind kind){
        if(kind!=CombatActionKind::Stunt && kind!=CombatActionKind::Property)throw std::invalid_argument("unsupported resource action kind");
        return resources[static_cast<unsigned>(kind)-1u];
    }
    std::unique_ptr<CombatMessageActionOwner> messages;
    std::set<std::uint32_t> physical_bindings;
    std::set<std::uint32_t> protection_payloads;
    struct JointCursor {std::vector<std::uint32_t> actors;std::size_t pos{};};
    std::map<std::uint32_t,JointCursor> joint_cursors;std::uint32_t next_cursor{1};
    struct FaceRuntime;struct RunRuntime;struct DefendRuntime;struct FleeRuntime;
    void PrepareDefend(std::uint32_t);
    void RunDefend(std::uint32_t);
    void PrepareFlee(std::uint32_t);
    void RunFlee(std::uint32_t,bool);
    bool FleeAnimationComplete(std::uint32_t);
    static constexpr std::uint32_t actor_base=0x80000000u,actor_stride=0x1000u;
    std::uint32_t Address(std::uint32_t id)const{
        if(!id || id>(0xfffff000u-actor_base)/actor_stride || !actors.Contains(id))throw std::invalid_argument("Combat attack actor identity");
        return actor_base+id*actor_stride;
    }
    std::uint32_t ActorId(std::uint32_t address)const{
        if(address<=actor_base || (address-actor_base)%actor_stride)throw std::invalid_argument("Combat attack actor address");
        const auto id=(address-actor_base)/actor_stride;if(!actors.Contains(id))throw std::invalid_argument("retired Combat attack actor");return id;
    }
    Impl(CombatActorRegistry& a,CombatSkillSystemOwner& s,CombatActorActionEvents& e,
         CombatSystemManagerEvents& m,ChapterCombatSystemOwner& y,NativeScriptEventRouter& r,std::uint32_t o,CombatTaskQueue* external=nullptr)
        :actors(a),skills(s),events(e),manager(m),system(y),router(r),owner(o),memory(y.Memory()){
        if(!owner)throw std::invalid_argument("Combat action owner");
        messages=std::make_unique<CombatMessageActionOwner>(memory,actors,router);
        if(external){
            if(!external->Uses(actors,skills))throw std::invalid_argument("Combat action queue uses foreign owners");
            external->BindDomain(*this);queue=external;
        }else{owned_queue=std::make_unique<CombatTaskQueue>(actors,s,*this);queue=owned_queue.get();}
    }
    ~Impl(){if(owned_queue)owned_queue.reset();else if(queue)queue->UnbindDomain(*this);while(!parents.empty())Cancel(parents.begin()->first);}
    Parent& ParentAt(std::uint32_t a)const {const auto i=parents.find(a);if(i==parents.end())throw std::out_of_range("foreign Combat attack parent");return *i->second;}
    bool Owns(std::uint32_t a)const noexcept override{return parents.contains(a);}
    bool Ready(std::uint32_t a)const override{return ParentAt(a).image.container.ready!=0;}
    bool Enabled(std::uint32_t a)const override{(void)ParentAt(a);return memory.ReadByte(a+40u)!=0;}
    void SetEnabled(std::uint32_t a,bool b)override{(void)ParentAt(a);memory.WriteByte(a+40u,b?1:0);}
    std::uint32_t Identity(std::uint32_t a)const override{(void)ParentAt(a);return ActorId(memory.ReadDword(a+44u));}
    bool Processed(std::uint32_t a)const override{(void)ParentAt(a);return true;}
    void Prepare(std::uint32_t a)override{
        auto& p=ParentAt(a);if(p.prepared)throw std::logic_error("Combat attack parent already prepared");
        if(TraceNormalAttack())std::clog<<"normal-attack prepare task="<<a<<" kind="<<p.image.vtable<<" source="<<memory.ReadDword(a+44u)<<" target="<<memory.ReadDword(a+48u)<<'\n';
        preparing=a;struct Restore{Impl& p;~Restore(){p.preparing=0;}} restore{*this};
        if(p.image.vtable==CheckProtectTask::kVtable)
            (void)CheckProtectTask::Start(a,*this,static_cast<IScriptActorEventRuntime&>(*this));
        else if(p.image.vtable==StartAttackTask::kVtable)(void)StartAttackTask::Start(a,*this);
        else if(p.image.vtable==PhysicalAttackTask::kVtable)(void)PhysicalAttackTask::Start(a,*this);
        else if(p.image.vtable==EndAttackTask::kVtable)(void)EndAttackTask::Start(a,*this);
        else if(p.image.vtable==DefendSequenceTask::kVtable)PrepareDefend(a);
        else if(p.image.vtable==FleeSequenceTask::kVtable || p.image.vtable==QuickFleeSequenceTask::kVtable)PrepareFlee(a);
        else if(p.image.vtable==QuickAttackTask::kVtable){
            const auto previous=Identity(a);
            (void)QuickAttackTask::Start(a,*this);
            const auto source=ActorId(memory.ReadDword(a+44u));
            if(source!=previous)p.source=actors.Retain(source);
        }else if(p.image.vtable==QuickAttackEndTask::kVtable)events.EndAction(Identity(a),physical.refresh_motion);
        else if(p.image.vtable==CombatEndActionTask::kVtable)(void)CombatEndActionTask::Start(a,*this);
        else throw std::logic_error("Combat attack parent kind not bound");
        p.prepared=true;
    }
    void BeginWaiting(std::uint32_t a)override{auto& p=ParentAt(a);if(!p.prepared || p.waiting)throw std::logic_error("Combat attack waiting state");(void)gom.BeginWaiting(p.image.container);p.waiting=true;}
    void Update(std::uint32_t a,float d)override{auto& p=ParentAt(a);if(!p.waiting)throw std::logic_error("Combat attack not waiting");(void)gom.Update(p.image.container,d);}
    void Stop(std::uint32_t a)override{
        auto& p=ParentAt(a);
        const bool flee=p.image.vtable==FleeSequenceTask::kVtable || p.image.vtable==QuickFleeSequenceTask::kVtable;
        if(!flee && p.image.vtable!=DefendSequenceTask::kVtable)return;
        const auto id=Identity(a);
        if(flee && actors.Kind(id)==CombatActorKind::monster && physical.stage &&
           std::find(physical.stage->Stage().begin(),physical.stage->Stage().end(),id)==physical.stage->Stage().end())return;
        events.EndAction(id,physical.refresh_motion);
    }
    std::uint32_t ResultEvent(std::uint32_t a)override{
        auto& p=ParentAt(a);if(!p.waiting || !p.image.container.ready || p.transferred)throw std::logic_error("Combat attack result unavailable");
        resolving=a;struct Restore{Impl& p;~Restore(){p.resolving=0;}} restore{*this};
        std::uint32_t n{};
        if(p.image.vtable==CheckProtectTask::kVtable)n=StartAttackTask::Create(a,*this);
        else if(p.image.vtable==StartAttackTask::kVtable)n=PhysicalAttackTask::Create(a,*this);
        else if(p.image.vtable==PhysicalAttackTask::kVtable)n=PhysicalAttackTask::CreateNext(a,*this);
        else if(p.image.vtable==EndAttackTask::kVtable)n=EndAttackTask::CreateNext(a,*this);
        else if(p.image.vtable==QuickAttackTask::kVtable){
            QuickTransition runtime(*this);
            n=QuickAttackTask::CreateNext(a,runtime);
            runtime.Transfer(n);
        }else if(p.image.vtable!=QuickAttackEndTask::kVtable && p.image.vtable!=CombatEndActionTask::kVtable && p.image.vtable!=DefendSequenceTask::kVtable && p.image.vtable!=FleeSequenceTask::kVtable && p.image.vtable!=QuickFleeSequenceTask::kVtable)
            throw std::logic_error("Combat continuation kind");
        if(TraceNormalAttack())std::clog<<"normal-attack next task="<<a<<" kind="<<p.image.vtable<<" next="<<n<<'\n';
        if(n && Owns(n)){try{RetainOperands(n);}catch(...){Cancel(n);throw;}}
        p.transferred=true;
        return n;
    }
    void RetainOperands(std::uint32_t task){
        auto& parent=ParentAt(task);
        parent.source=actors.Retain(ActorId(memory.ReadDword(task+44u)));
        if(parent.image.vtable!=CombatEndActionTask::kVtable && parent.image.vtable!=DefendSequenceTask::kVtable && parent.image.vtable!=FleeSequenceTask::kVtable && parent.image.vtable!=QuickFleeSequenceTask::kVtable)
            parent.target=actors.Retain(ActorId(memory.ReadDword(task+48u)));
    }
    class QuickTransition final:public IQuickAttackTransitionRuntime {
        Impl& owner;std::uint32_t dead{},end{};
    public:
        explicit QuickTransition(Impl& value):owner(value){}
        ~QuickTransition(){if(dead)owner.cancel_quick_death(dead);if(end)owner.Cancel(end);}
        void Transfer(std::uint32_t task){if(task==dead)dead=0u;}
        std::uint32_t ReadWord(std::uint32_t a)override{return owner.ReadWord(a);}
        std::uint8_t ReadByte(std::uint32_t a)override{return owner.ReadByte(a);}
        void WriteWord(std::uint32_t a,std::uint32_t v)override{
            if(dead && a==dead+36u){
                owner.attach_quick_death(dead,v,owner);end=0u;
            }else owner.WriteWord(a,v);
        }
        void WriteByte(std::uint32_t a,std::uint8_t v)override{owner.WriteByte(a,v);}
        bool CombatActive()override{const auto phase=owner.system.Frame().phase;return phase>=2u && phase<=5u;}
        bool SourceStateThree(std::uint32_t a)override{return owner.SourceStateThree(a);}
        std::uint32_t ProcessDead(std::uint32_t a,std::uint32_t b)override{
            dead=owner.ProcessDead(a,b);if(!dead)throw std::bad_alloc();return dead;
        }
        std::uint32_t EndAction(std::uint32_t a)override{
            end=CombatEndActionFactory::Create(a,owner);if(!end)throw std::bad_alloc();
            owner.RetainOperands(end);return end;
        }
        std::int32_t ActorCounter(std::uint32_t a,std::uint32_t i)override{
            const auto actor=owner.ActorId(a);
            return owner.actors.Kind(actor)==CombatActorKind::player?owner.actors.Player(actor).CurrentStat(i):owner.actors.Monster(actor).CurrentStat(i);
        }
        void SetActorCounter(std::uint32_t a,std::uint32_t i,std::int32_t v)override{
            const auto actor=owner.ActorId(a);
            if(owner.actors.Kind(actor)==CombatActorKind::player)(void)owner.actors.Player(actor).SetCurrentStat(i,v);
            else (void)owner.actors.Monster(actor).SetCurrentStat(i,v);
        }
        std::uint32_t Allocate(std::uint32_t n)override{return owner.Allocate(n);}
        void Free(std::uint32_t a)override{owner.Free(a);}
        void InitializeContainer(std::uint32_t a)override{owner.InitializeContainer(a);}
        void DestroyContainer(std::uint32_t a)override{owner.DestroyContainer(a);}
        void SetNameErrorFlag(std::uint32_t a,std::uint8_t f)override{owner.SetNameErrorFlag(a,f);}
        bool AllocateNameBuffer(std::uint32_t a,std::uint32_t n,std::uint8_t f)override{return owner.AllocateNameBuffer(a,n,f);}
        void CopyName(std::uint32_t a,std::string_view n)override{owner.CopyName(a,n);}
        void CleanupName(std::uint32_t a)override{owner.CleanupName(a);}
    };
    void Cancel(std::uint32_t a)override{auto& p=ParentAt(a);if(TraceNormalAttack())std::clog<<"normal-attack retire task="<<a<<" kind="<<p.image.vtable<<" source="<<memory.ReadDword(a+44u)<<" target="<<memory.ReadDword(a+48u)<<" prepared="<<p.prepared<<" waiting="<<p.waiting<<" ready="<<p.image.container.ready<<" transferred="<<p.transferred<<'\n';for(const auto c:p.unlinked)DeleteTask(c,1);p.unlinked.clear();(void)gom.Destroy(p.image.container);CleanupName(a+20u);memory.UnmapBorrowed(a);parents.erase(a);}
    bool CombatInactive()override{return system.ReadByte(system.Token()+516u)!=0;}
    std::uint32_t Allocate(std::uint32_t bytes)override{
        if(bytes==PhysicalAttackChildTask::kSize || bytes==EndAttackBaseChildTask::kSize || bytes==NormalAttackTask::kSize)return AllocateChild(bytes);
        if(bytes!=CheckProtectTask::kSize && bytes!=StartAttackTask::kSize && bytes!=PhysicalAttackTask::kSize &&
           bytes!=QuickAttackTask::kSize && bytes!=CombatEndActionTask::kSize && bytes!=DefendSequenceTask::kSize)throw std::logic_error("unsupported Combat task allocation");
        auto p=std::make_unique<Parent>();const auto id=memory.MapBorrowedBytes(std::as_writable_bytes(std::span(&p->image,1)));
        try{parents.emplace(id,std::move(p));}catch(...){memory.UnmapBorrowed(id);throw;}return id;
    }
    void Free(std::uint32_t a)override{if(children.contains(a)){FreeChild(a);return;}(void)ParentAt(a);memory.UnmapBorrowed(a);parents.erase(a);}
    void InitializeContainer(std::uint32_t c)override{(void)gom.Initialize(ParentAt(c-4u).image.container,0);}
    void DestroyContainer(std::uint32_t c)override{(void)gom.Destroy(ParentAt(c-4u).image.container);}
    std::uint32_t ReadWord(std::uint32_t a)override{
        if(a==0x8f9680u)return a;
        if(a==0x8f9694u)return 0u;
        if(a==0x8b8b58u)return router.Key("select_join_atk");
        if(a>actor_base && (a-actor_base)%actor_stride==804u){const auto id=ActorId(a-804u);return actors.Kind(id)==CombatActorKind::player?1u:2u;}
        if(a>actor_base && (a-actor_base)%actor_stride==808u){const auto id=ActorId(a-808u);return HasModel(id)?a-808u+0x800u:0u;}
        return memory.ReadDword(a);
    }
    std::uint8_t ReadByte(std::uint32_t a)override{return memory.ReadByte(a);}
    void WriteWord(std::uint32_t a,std::uint32_t v)override{memory.WriteDword(a,v);}
    void WriteByte(std::uint32_t a,std::uint8_t v)override{memory.WriteByte(a,v);}
    void WriteFloat(std::uint32_t a,float v)override{memory.WriteDword(a,std::bit_cast<std::uint32_t>(v));}
    float ReadFloat(std::uint32_t a)override{
        if(a>actor_base && (a-actor_base)%actor_stride==0x800u+620u){const auto id=ActorId(a-(0x800u+620u));const auto sphere=ActorBindSphere(SceneModel(id).View().actor);if(!sphere)throw std::logic_error("Combat actor initial sphere unavailable");return (*sphere)[3];}
        return std::bit_cast<float>(memory.ReadDword(a));
    }
    void SetNameErrorFlag(std::uint32_t,std::uint8_t flag)override{if(flag)throw std::logic_error("unsupported Combat name mode");}
    bool AllocateName(std::uint32_t h,std::uint32_t n,std::uint8_t)override{const auto a=memory.Allocate(n+1);memory.WriteDword(h+4,a);memory.WriteDword(h+8,n);memory.WriteDword(h+12,n);return true;}
    bool AllocateNameBuffer(std::uint32_t h,std::uint32_t n,std::uint8_t f)override{return AllocateName(h,n,f);}
    void CopyName(std::uint32_t h,std::string_view n)override{const auto a=memory.ReadDword(h+4);for(std::size_t i=0;i<n.size();++i)memory.WriteByte(a+static_cast<std::uint32_t>(i),static_cast<std::uint8_t>(n[i]));memory.WriteByte(a+static_cast<std::uint32_t>(n.size()),0);}
    void CleanupName(std::uint32_t h)override{const auto a=memory.ReadDword(h+4);if(a)(void)memory.Free(a);memory.WriteDword(h+4,0);}
    void AssignName(std::uint32_t h,std::string_view n)override{(void)AllocateName(h,static_cast<std::uint32_t>(n.size()),1);CopyName(h,n);}
    std::uint32_t AllocateMemory(std::uint32_t n)override{return memory.Allocate(n);}
    std::uint32_t FreeMemory(std::uint32_t a)override{return memory.Free(a);}
    void CopyCString(std::uint32_t a,const char* text,std::uint32_t n)override{for(std::uint32_t i=0;i<n;++i)memory.WriteByte(a+i,static_cast<std::uint8_t>(text[i]));}
    void DeleteTask(std::uint32_t,std::uint32_t)override;
    GomTaskBaseState& TaskAt(std::uint32_t)override;
    bool IsWaitComplete(std::uint32_t a)override{return base.IsWaitComplete(TaskAt(a));}
    void BeginRun(std::uint32_t)override;
    void Tick(std::uint32_t,float)override;
    bool IsDurationComplete(std::uint32_t a)override{if(TaskAt(a).vtable==PhysicalAttackChildTask::kVtable)return messages->Complete(a);if(TaskAt(a).vtable==MissMessageChildTask::kVtable)return FleeAnimationComplete(a);return GomTaskBase::IsDurationComplete(TaskAt(a));}
    void Finish(std::uint32_t a)override{if(TaskAt(a).vtable==PhysicalAttackChildTask::kVtable)(void)NormalAttackTask::SetTarget(a,*this);else if(TaskAt(a).vtable==FleeFinishChildTask::kVtable)RunFlee(a,true);}
    ActorPlayback& Playback(std::uint32_t actor)override{return physical.playback(actor);}
    void BeginEffects(std::uint32_t task)override{physical.begin_effects(task);}
    void ReleaseEffects(std::uint32_t task)override{physical.release_effects(task);}
    bool OwnsEffectEvent(std::uint32_t token)const override{return physical.owns_effect_event(token);}
    std::uint8_t PlayAction(std::uint32_t task,std::uint32_t actor,std::string_view action)override;
    bool AnimationComplete(std::uint32_t task,std::uint32_t actor,std::string_view action)override;
    void HandleEffectEvent(std::uint32_t,std::uint32_t,bool)override{throw std::logic_error("Combat physical stop effect event not bound");}
    bool EffectSlotActive(std::uint32_t slot)override{return physical.slot_active(slot);}
    std::uint32_t ProcessCommand(std::uint32_t task,std::string_view name)override{return NormalAttackTask::ProcessCommand(task,name,*this);}
    std::uint32_t ProcessEffectMessage(std::uint32_t,std::uint32_t first,std::uint32_t second,std::uint32_t)override{EffectSystemHandleWords temporary{first,second};EffectHandle::ResetThunk(temporary);return 0;}
    void ProcessAttack(std::uint32_t task)override{if(TraceNormalAttack())std::clog<<"normal-attack animation-command task="<<task<<'\n';(void)physical.normal_attack->Process(task);}
    void ProcessAnimationCommand(std::uint32_t task,std::string_view name)override{physical.command(task,name);}
    std::uint32_t CleanupCommand(std::string_view)override{return 0;}
    void NotifyTargetState(std::uint32_t actor,std::uint32_t event,std::uint32_t payload)override{if(event!=14 || actor!=payload)throw std::logic_error("Combat physical finish event");const auto id=ActorId(actor);physical.skill_execution->ProcessActorSkillBatch(id,14,id);}
    bool ActorStateThree(std::uint32_t a)override{return physical.secondary_state(ActorId(a))==3u;}
    void NotifyStateThree(std::uint32_t a)override{events.EndAction(ActorId(a),physical.refresh_motion);}
    std::uint32_t ProcessWounded(std::uint32_t a,std::uint32_t b)override{if(!physical.wounded)throw std::logic_error("Combat Wounded continuation is not bound");return physical.wounded(ActorId(a),ActorId(b));}
    std::int32_t ActorCounter(std::uint32_t a,std::uint32_t i)override{const auto id=ActorId(a);return actors.Kind(id)==CombatActorKind::player?actors.Player(id).CurrentStat(i):actors.Monster(id).CurrentStat(i);}
    void SetActorCounter(std::uint32_t a,std::uint32_t i,std::int32_t v)override{const auto id=ActorId(a);if(actors.Kind(id)==CombatActorKind::player)(void)actors.Player(id).SetCurrentStat(i,v);else (void)actors.Monster(id).SetCurrentStat(i,v);}
    std::uint32_t CreateChildTask(std::uint32_t factory)override;
    bool AllCombatObjectsReady(std::uint32_t a)override{if(a!=system.Token())throw std::invalid_argument("Combat EndAttack system");return physical.all_ready();}
    void DispatchEvent(std::uint32_t key,std::uint32_t first,std::uint32_t second,std::uint32_t mode)override{if(key!=router.Key("select_join_atk") || first || second || mode!=1)throw std::invalid_argument("Combat EndAttack event");const auto p=memory.Allocate(8);struct Guard{ObjectMemory& m;std::uint32_t p;~Guard(){(void)m.Free(p);}} guard{memory,p};memory.WriteDword(p,0);memory.WriteDword(p+4,0);(void)router.Dispatch(key,p);}
    bool IsActorReady(std::uint32_t a)override{if(!physical.actor_ready)throw std::logic_error("Combat actor readiness is not bound");return physical.actor_ready(ActorId(a));}
    float ActorChance(std::uint32_t a,std::uint32_t i)override{if(!physical.attack_factor)throw std::logic_error("Combat counterattack factor is not bound");return physical.attack_factor(ActorId(a),i);}
    std::uint32_t RandomNumber()override{return physical.random();}
    std::uint32_t SourceStatus(std::uint32_t a)override{return physical.combat_mode(ActorId(a));}
    std::uint32_t TargetStatus(std::uint32_t a)override{return physical.primary_state(ActorId(a));}
    void TargetSetSource(std::uint32_t a,std::uint32_t s)override{if(!physical.react_attack)throw std::logic_error("Combat counterattack reaction is not bound");physical.react_attack(ActorId(a),ActorId(s));}
    bool StateThree(std::uint32_t a)override{return ActorStateThree(a);}
    bool NotStateThree(std::uint32_t a)override{return !ActorStateThree(a);}
    std::int32_t Value7(std::uint32_t a)override{return ActorCounter(a,7);}
    float GameDBFloat(std::uint32_t i)override{return physical.formulas->FloatAt(static_cast<std::int32_t>(i));}
    std::uint32_t CreateIterator(std::uint32_t a)override{if(actors.Kind(ActorId(a))!=CombatActorKind::player)throw std::invalid_argument("JointAttack player stage");const auto token=next_cursor++;joint_cursors.emplace(token,JointCursor{physical.stage->PlayerStage(),0});return token;}
    void ReleaseIterator(std::uint32_t i)override{if(joint_cursors.erase(i)!=1)throw std::invalid_argument("JointAttack iterator");}
    std::uint32_t ActorMode(std::uint32_t a)override{return physical.primary_state(ActorId(a));}
    float ActorProperty(std::uint32_t facet)override{return manager.Progress(ActorId(facet-716u));}
    void EmitRespond(std::string_view name,std::uint32_t a,std::uint32_t t,std::uint32_t mode)override{if(name!="joint_attack_respond" || mode!=1)throw std::invalid_argument("JointAttack response");if(!physical.joint_respond)throw std::logic_error("JointAttack response owner is not bound");physical.joint_respond(ActorId(a),ActorId(t));}
    void NotifySource(std::uint32_t a)override{
        if((resolving && ParentAt(resolving).image.vtable==EndAttackTask::kVtable) ||
           (preparing && ParentAt(preparing).image.vtable==CombatEndActionTask::kVtable))
            events.EndAction(ActorId(a),physical.refresh_motion);
        else events.StartAction(ActorId(a));
    }
    bool SourceStateThree(std::uint32_t a)override{return ActorStateThree(a);}
    std::uint32_t ProcessDead(std::uint32_t a,std::uint32_t b)override{
        if(!quick_death)throw std::logic_error("QuickAttack death service is unbound");
        return quick_death(ActorId(a),ActorId(b));
    }
    std::uint8_t RegisterActorEvent(std::uint32_t task)override{
        if(!task)return 0u;
        try{return static_cast<std::uint8_t>(queue->Register(task));}
        catch(...){if(!queue->Contains(task))cancel_quick_death(task);throw;}
    }
    void SetSelectedTarget(std::uint32_t actor,std::uint32_t source,std::uint32_t target)override{
        const std::array words{ActorId(source)+716u,ActorId(target),ActorId(actor)};
        auto payload=words;const auto token=memory.MapBorrowedBytes(std::as_writable_bytes(std::span(payload)));
        struct Reset{Impl& owner;std::uint32_t token;~Reset(){owner.protection_payloads.erase(token);owner.memory.UnmapBorrowed(token);}} reset{*this,token};
        if(!protection_payloads.insert(token).second)throw std::logic_error("Combat protection payload already active");
        (void)router.Dispatch("ae_protect_action",token);
    }
    std::int32_t ActorState(std::uint32_t a)override{return actors.Kind(ActorId(a))==CombatActorKind::player?1:2;}
    std::uint32_t OpenTargetIterator(std::uint32_t a)override{if(actors.Kind(ActorId(a))!=CombatActorKind::player)throw std::invalid_argument("Combat protection target must be Player");return OpenIterator(a,464u);}
    bool IteratorAtEnd(std::uint32_t i)override{const auto& c=joint_cursors.at(i);return c.pos>=c.actors.size();}
    std::uint32_t IteratorCurrent(std::uint32_t i)override{const auto& c=joint_cursors.at(i);return Address(c.actors.at(c.pos));}
    void IteratorNext(std::uint32_t i)override{auto& c=joint_cursors.at(i);if(c.pos>=c.actors.size())throw std::out_of_range("JointAttack iterator");++c.pos;}
    bool CandidateStateNotThree(std::uint32_t a)override{if(!physical.secondary_state)throw std::logic_error("Combat protection state is not bound");return physical.secondary_state(ActorId(a))!=3u;}
    bool CandidateCanAffect(std::uint32_t a,std::uint32_t target)override{if(actors.Kind(ActorId(a))!=CombatActorKind::player)throw std::invalid_argument("Combat protection candidate must be Player");(void)ActorId(target);return ActorManagerPlayerCaptureChance::Check(a,target,*this);}
    std::uint32_t GenerateRandomNumber()override{if(!physical.random)throw std::logic_error("Combat protection RNG is not bound");return physical.random();}
    std::int32_t ReadSignedWord(std::uint32_t address)override{
        if(address>actor_base && (address-actor_base)%actor_stride==804u)return static_cast<std::int32_t>(ReadWord(address));
        for(std::uint32_t offset=1176u;offset<=1192u;offset+=4u){
            if(address>actor_base && (address-actor_base)%actor_stride==offset){const auto id=ActorId(address-offset);if(actors.Kind(id)!=CombatActorKind::player)throw std::invalid_argument("Combat protection Player field");return std::bit_cast<std::int32_t>(actors.Player(id).RoleData().words[(offset-1176u)/4u]);}
        }
        throw std::out_of_range("Combat protection field");
    }
    std::int32_t ActorSlot144(std::uint32_t a)override{if(!physical.primary_state)throw std::logic_error("Combat protection primary state is not bound");return std::bit_cast<std::int32_t>(physical.primary_state(ActorId(a)));}
    std::int32_t TargetSlot168(std::uint32_t a)override{if(!physical.secondary_state)throw std::logic_error("Combat protection secondary state is not bound");return std::bit_cast<std::int32_t>(physical.secondary_state(ActorId(a)));}
    std::uint32_t Database()override{if(!physical.formulas)throw std::logic_error("Combat protection formulas are not bound");return 0x1000u;}
    float FloatElement(std::uint32_t values,std::uint32_t index)override{if(values!=Database()+184u || index<12u || index>14u)throw std::invalid_argument("Combat protection formula");return physical.formulas->FloatAt(static_cast<std::int32_t>(index));}
    std::uint32_t OpenIterator(std::uint32_t a,std::uint32_t slot)override{
        if(!physical.stage || (slot!=464u && slot!=472u))throw std::invalid_argument("Combat repeat stage iterator");
        const bool player=(actors.Kind(ActorId(a))==CombatActorKind::player)!=(slot==472u);
        const auto token=next_cursor++;joint_cursors.emplace(token,JointCursor{player?physical.stage->PlayerStage():physical.stage->Stage(),0});return token;
    }
    void DeleteIterator(std::uint32_t i,std::uint32_t flags)override{if(flags!=1u || joint_cursors.erase(i)!=1u)throw std::invalid_argument("Combat stage iterator");}
    bool HasModel(std::uint32_t id){return actors.Kind(id)==CombatActorKind::player?actors.Player(id).HasModelChild():actors.Monster(id).HasModelChild();}
    ICombatSceneModel& SceneModel(std::uint32_t id){return actors.Kind(id)==CombatActorKind::player?actors.Player(id).Cache().CurrentSceneModel():actors.Monster(id).ModelBinding().SceneModel();}
    std::array<float,3> ActorChildPosition(std::uint32_t actor)override{return SceneModel(ActorId(actor)).View().position;}
    void NormalizeVector(std::array<float,3>& v)override{(void)rw_math::Normalize(v,v);}
    std::array<float,6> ActorChildBoundingBox(std::uint32_t actor)override{
        const auto box=ActorBindBox(SceneModel(ActorId(actor)).View().actor);
        if(!box)throw std::logic_error("Combat protection actor bounds unavailable");
        return {box->maximum[0],box->maximum[1],box->maximum[2],box->minimum[0],box->minimum[1],box->minimum[2]};
    }
    std::string_view GlobalText(std::uint32_t a)override{for(const auto& item:CombatActionTaskNames::kBindings)if(item.buffer+4u==a)return item.text;throw std::out_of_range("Combat task text");}
    std::uint32_t CreateChildTask(const CheckProtectSubtaskFactorySlot&)override;
    void AddTaskAndInitialize(std::uint32_t,std::uint32_t,std::string_view,const std::array<std::uint32_t,3>&)override;
    float ActorClampedChildSize(std::uint32_t a)override{return static_cast<float>(ActorManagerScaleMetrics::ClampedSize(a,*this));}
    std::uint32_t ActorFlag(std::uint32_t a,unsigned index){
        const auto id=ActorId(a);if(actors.Kind(id)==CombatActorKind::player)return actors.Player(id).RoleData().words[index==0?6:7];
        const auto* value=actors.Monster(id).BaseProperties().Find(index==0?"PHYSICAL_ATK_TARGETT":"PHYSICAL_ATK_RANGE");
        if(!value || !std::holds_alternative<std::uint32_t>(*value))throw std::logic_error("Combat attack mode field absent");
        return std::get<std::uint32_t>(*value);
    }
    bool SourceBlocksEvent(std::uint32_t a)override{return ActorFlag(a,0)!=0;}
    std::uint32_t SourceEndsSequence(std::uint32_t a)override{return ActorFlag(a,1);}
    std::array<float,3> ActorTargetPosition(std::uint32_t a)override{
        const auto actor=ActorId(a);
        if(preparing && ParentAt(preparing).image.vtable==EndAttackTask::kVtable){
            if(!physical.formation_position)throw std::logic_error("Combat return formation is not bound");
            return physical.formation_position(actor);
        }
        return NativeCombatFixedPosition(actors.Kind(actor)==CombatActorKind::player);
    }
    std::uint32_t CreateApproachTask(const StartAttackApproachFactorySlot&)override;
    std::uint32_t SetApproachTaskTarget(std::uint32_t child,std::uint32_t actor,const std::array<float,3>& position)override;
    std::uint32_t AllocateChild(std::uint32_t size);
    void FreeChild(std::uint32_t child);
    void ConstructBase(std::uint32_t a)override{(void)base.Construct(TaskAt(a));}
    void ConstructNameNode(std::uint32_t a)override{memory.WriteDword(a,0xffffffffu);memory.WriteDword(a+4u,0);}
    void DestroyEffectSlot(std::uint32_t a)override{if(memory.ReadDword(a+4u))throw std::logic_error("Combat physical effect still active");const auto text=memory.ReadDword(a+12u);if(text)throw std::logic_error("Combat physical effect name still owned");}
    void DestroyCombatBase(std::uint32_t a)override{(void)base.Destroy(TaskAt(a));}
    void DestroyMessageBase(std::uint32_t a)override{for(unsigned i=5;i>0;--i)DestroyEffectSlot(a+96u+24u*(i-1));CleanupName(a+64u);DestroyCombatBase(a);}
    void SetProtectTarget(std::uint32_t actor,std::uint32_t target,std::uint32_t other)override{SetSelectedTarget(actor,target,other);}
    void FireEvent(std::uint32_t,std::uint32_t,std::uint32_t)override{throw std::logic_error("Combat physical child callback not bound");}
    std::uint32_t CreateChildTask(const PhysicalAttackChildFactorySlot& f)override{if(f.vtable!=PhysicalAttackChildFactory::kVtable)throw std::invalid_argument("Combat physical child factory");return PhysicalAttackChildTask::Create(*this);}
    std::uint32_t CreateChildTask(const QuickAttackChildFactorySlot& f)override{
        if(f.vtable!=QuickAttackChildFactory::kVtable)throw std::invalid_argument("Combat QuickAttack child factory");
        return NormalAttackTask::Create(*this);
    }
    void AddTaskAndInitialize(std::uint32_t c,std::uint32_t child,std::uint32_t text,const std::array<std::uint32_t,3>& timing)override{
        if(text==0x841964u)AddTaskAndInitialize(c,child,std::string_view{},timing);
        else if(text==0x8f9680u)AddTaskAndInitialize(c,child,GlobalText(text),timing);
        else throw std::invalid_argument("Combat attack child text");
    }
    void AssignActionText(std::uint32_t h,std::uint32_t source)override{if(source!=0x8fa38cu)throw std::invalid_argument("Combat physical action text");AssignName(h,"z03");}
    void EraseText(std::uint32_t,std::uint32_t,std::uint32_t)override{throw std::logic_error("Combat physical text semantic adapter");}
    void SetTextErrorFlag(std::uint32_t,std::uint8_t)override{throw std::logic_error("Combat physical text semantic adapter");}
    bool AllocateText(std::uint32_t,std::uint32_t,std::uint8_t)override{throw std::logic_error("Combat physical text semantic adapter");}
    void CopyText(std::uint32_t,std::uint32_t,std::uint32_t)override{throw std::logic_error("Combat physical text semantic adapter");}
    std::uint32_t ActorFromFacet(std::uint32_t e)override{const auto a=ActorFacetEventRecord::ActorFromFacetValue(memory.ReadDword(e));if(actors.Kind(a)!=CombatActorKind::player)throw std::invalid_argument("Combat command actor must be Player");current_actor=Address(a);return current_actor;}
    std::uint32_t CombatSystem()override{return system.Token();}
    std::uint32_t GameDatabase()override{if(!magic_exists)throw std::logic_error("Magic command not bound");return 1u;}
    std::uint32_t FindMagic(std::uint32_t db,std::uint32_t id)override{if(db!=13u || !magic_exists)throw std::logic_error("Magic database identity");return magic_exists(id)?id:0u;}
    std::uint32_t FindStunt(std::uint32_t db,std::uint32_t id)override{auto& r=Resource(CombatActionKind::Stunt);if(db!=13u || !r.exists)throw std::logic_error("Stunt command not bound");return r.exists(id)?id:0u;}
    std::uint32_t FindProperty(std::uint32_t db,std::uint32_t id)override{auto& r=Resource(CombatActionKind::Property);if(db!=1u || !r.exists)throw std::logic_error("Property command not bound");return r.exists(id)?id:0u;}
    std::uint32_t ActorManager()override{return 0x90000000u;}
    std::uint32_t CreateTask(CombatActionKind kind,std::uint32_t resource,std::uint32_t a,std::uint32_t target,std::uint32_t aux)override{
        if(kind==CombatActionKind::Magic){if(!magic_create || !resource || aux || a!=current_actor || !actors.Contains(target))throw std::invalid_argument("Combat Magic command operands");return magic_create(resource,ActorId(a),target);}
        if(kind==CombatActionKind::Stunt || kind==CombatActionKind::Property){auto& r=Resource(kind);if(!r.create || !resource || aux || a!=current_actor || !actors.Contains(target))throw std::invalid_argument("Combat resource command operands");return r.create(resource,ActorId(a),target);}
        if(kind==CombatActionKind::Defend){if(resource || target || aux || a!=current_actor)throw std::invalid_argument("Combat Defend command operands");const auto task=CombatDefendActionFactory::Create(a,*this);if(task){try{ParentAt(task).source=actors.Retain(ActorId(a));}catch(...){Cancel(task);throw;}}return task;}
        if(kind==CombatActionKind::Flee){if(resource || target || aux || a!=current_actor || !player_fled)throw std::invalid_argument("Combat Flee command operands");const auto task=CombatFleeActionFactory::Create(a,*this);if(task){try{ParentAt(task).source=actors.Retain(ActorId(a));}catch(...){Cancel(task);throw;}}return task;}
        if(kind!=CombatActionKind::Attack || resource || aux || a!=current_actor || !actors.Contains(target))throw std::invalid_argument("Combat attack command operands");
        const auto id=CombatActionFactory::Create(a,Address(target),0,*this);
        if(id){try{auto& p=ParentAt(id);p.source=actors.Retain(ActorId(a));p.target=actors.Retain(target);}
            catch(...){Cancel(id);throw;}}return id;
    }
    void DiscardCommandTask(std::uint32_t t){if(Owns(t)){Cancel(t);return;}if(magic_owns && magic_owns(t)){magic_discard(t);return;}for(auto& r:resources)if(r.owns && r.owns(t)){r.discard(t);return;}}
    void RegisterTask(std::uint32_t q,std::uint32_t t)override{if(q!=ActorManager()+96u)throw std::invalid_argument("Combat action queue");try{(void)queue->Register(t);}catch(...){if(!queue->Contains(t))DiscardCommandTask(t);throw;}}
    void AssignOwnedChild(std::uint32_t a,std::uint32_t t)override{try{queue->AssignActorChild(ActorId(a),t);}catch(...){if(!queue->Contains(t))DiscardCommandTask(t);throw;}}
    void ResetActionComponent(std::uint32_t f)override{if(f!=current_actor+716u)throw std::invalid_argument("Combat action facet");manager.SetProgress(ActorId(current_actor),0);}
    std::uint32_t ScriptEventRouter()override{return 1;}
    void DispatchStopSelect(std::uint32_t r,std::uint32_t k,std::uint32_t e,std::uint32_t mode)override{
        if(r!=1 || k!=0x8b8b78u || mode!=1)throw std::invalid_argument("Combat stop selection event");
        const auto p=memory.Allocate(4);struct Guard{ObjectMemory& m;std::uint32_t p;~Guard(){(void)m.Free(p);}} guard{memory,p};memory.WriteDword(p,e);(void)router.Dispatch("stop_select_target",p);
    }
};
struct CombatAttackActions::Impl::DefendRuntime final:IDefendSequenceRuntime,IDefendStatusChildRuntime,ICombatStatusTaskRuntime {
    Impl& p;explicit DefendRuntime(Impl& owner):p(owner){}
    std::uint32_t ReadWord(std::uint32_t a)override{return a==0x8f96f8u?0u:p.ReadWord(a);}
    std::uint8_t ReadByte(std::uint32_t a)override{return p.ReadByte(a);}
    void WriteWord(std::uint32_t a,std::uint32_t v)override{p.WriteWord(a,v);}
    void NotifyActor(std::uint32_t a)override{p.events.StartAction(p.ActorId(a));}
    std::uint32_t Allocate(std::uint32_t size)override{return p.AllocateChild(size);}
    void Free(std::uint32_t a)override{p.FreeChild(a);}
    void ConstructBase(std::uint32_t a)override{p.ConstructBase(a);}
    void DestroyBase(std::uint32_t a)override{(void)p.base.Destroy(p.TaskAt(a));}
    std::uint32_t CreateChildTask(std::uint32_t factory)override{
        if(factory!=DefendStatusTaskFactory::kVtable)throw std::invalid_argument("Combat Defend child factory");
        return DefendStatusChildTask::Create(*this);
    }
    std::uint32_t AddTaskAndInitialize(std::uint32_t c,std::uint32_t child,std::uint32_t text,const std::array<std::uint32_t,3>& timing)override{
        if(text!=0x841964u)throw std::invalid_argument("Combat Defend child label");
        p.AddTaskAndInitialize(c,child,std::string_view{},timing);return child;
    }
    void CallActor(std::uint32_t actor,std::uint32_t slot,std::uint32_t argument)override{
        if(slot!=540u || argument)throw std::invalid_argument("Combat Defend actor operation");p.events.Defend(p.ActorId(actor));
    }
    void SetStateOne(std::uint32_t actor)override{
        const auto id=p.ActorId(actor);
        if(!p.physical.set_turn_property)throw std::logic_error("Combat Defend turn property is not bound");
        p.physical.set_turn_property(id,1u);
    }
};
void CombatAttackActions::Impl::PrepareDefend(std::uint32_t task){DefendRuntime runtime(*this);(void)DefendSequenceTask::Start(task,runtime);}
void CombatAttackActions::Impl::RunDefend(std::uint32_t task){DefendRuntime runtime(*this);(void)CombatStatusTasks::Defend(task,runtime);}
struct CombatAttackActions::Impl::FleeRuntime final:IFleeSequenceRuntime,ICombatResultChildRuntime,ICombatStatusTaskRuntime,ICombatActionTaskRuntime,ICombatProbabilityRuntime {
    Impl& p;explicit FleeRuntime(Impl& owner):p(owner){}
    std::uint32_t ReadWord(std::uint32_t a)override{
        if(a==0x8f96e4u || a==0x8f960cu || a==0x8f9620u)return 0u;
        return p.ReadWord(a);
    }
    std::uint8_t ReadByte(std::uint32_t a)override{return p.ReadByte(a);}
    void WriteWord(std::uint32_t a,std::uint32_t v)override{p.WriteWord(a,v);}
    void WriteByte(std::uint32_t a,std::uint8_t v)override{p.WriteByte(a,v);}
    void NotifyActor(std::uint32_t a)override{p.events.StartAction(p.ActorId(a));}
    std::uint32_t CreateActorIterator(std::uint32_t actor,std::uint32_t slot)override{return p.OpenIterator(actor,slot);}
    bool IteratorAtEnd(std::uint32_t i)override{return p.IteratorAtEnd(i);}
    std::uint32_t IteratorValue(std::uint32_t i)override{return p.IteratorCurrent(i);}
    void IteratorNext(std::uint32_t i)override{p.IteratorNext(i);}
    std::uint32_t DestroyActorIterator(std::uint32_t i,std::uint32_t f)override{p.DeleteIterator(i,f);return 0u;}
    std::int32_t ActorPropertySix(std::uint32_t a)override{
        if(!p.physical.skill_execution)throw std::logic_error("Combat Flee skill execution is not bound");
        return std::bit_cast<std::int32_t>(p.physical.skill_execution->Property(p.ActorId(a)).QueryStat(6u));
    }
    bool ActorFlag412(std::uint32_t a)override{
        const auto id=p.ActorId(a);if(p.actors.Kind(id)==CombatActorKind::player)return false;
        const auto* value=p.actors.Monster(id).BaseProperties().Find("IS_BOSS");
        if(!value || !std::holds_alternative<std::uint32_t>(*value))throw std::logic_error("Combat Monster IS_BOSS is unavailable");
        return std::get<std::uint32_t>(*value)>0u;
    }
    bool CheckCriticalHit(float a,float b)override{return CombatProbabilityCalculator::CheckCritical(a,b,*this);}
    bool CombatFlag501()override{return p.system.ReadByte(p.system.Token()+501u)!=0u;}
    bool IsActorReady(std::uint32_t a)override{return p.IsActorReady(a);}
    std::uint32_t Allocate(std::uint32_t n)override{return p.AllocateChild(n);}
    void Free(std::uint32_t a)override{p.FreeChild(a);}
    void ConstructBase(std::uint32_t a)override{p.ConstructBase(a);}
    void DestroyBase(std::uint32_t a)override{(void)p.base.Destroy(p.TaskAt(a));}
    std::uint32_t CreateChildTask(std::uint32_t factory)override{
        if(factory==FleeCandidateChildFactory::kVtable)return FleeCandidateChildTask::Create(*this);
        if(factory==FleeFinishChildFactory::kVtable)return FleeFinishChildTask::Create(*this);
        if(factory==MissMessageChildFactory::kVtable)return MissMessageChildTask::Create(*this);
        throw std::invalid_argument("Combat Flee child factory");
    }
    std::uint32_t AddTaskAndInitialize(std::uint32_t c,std::uint32_t child,std::uint32_t text,const std::array<std::uint32_t,3>& timing)override{
        if(text!=0x841964u)throw std::invalid_argument("Combat Flee child label");p.AddTaskAndInitialize(c,child,std::string_view{},timing);return child;
    }
    void AssignText(std::uint32_t h,std::uint32_t source,std::uint32_t start,std::uint32_t count)override{
        if(start || count!=0xffffffffu || (source!=0x8fa298u && source!=0x8fa2a8u))throw std::invalid_argument("Combat Flee animation text");
        p.AssignName(h,source==0x8fa298u?"z18":"z17");
    }
    void CallActor(std::uint32_t actor,std::uint32_t slot,std::uint32_t arg)override{
        if(arg)throw std::invalid_argument("Combat Flee actor argument");const auto id=p.ActorId(actor);
        if(slot==528u)p.events.BeginFlee(id);else if(slot==536u)p.events.FleeFailed(id);
        else if(slot==532u){if(!p.player_fled)throw std::logic_error("Combat Player Fled is not bound");p.player_fled(id);}
        else throw std::invalid_argument("Combat Flee actor operation");
    }
    void SetStateOne(std::uint32_t)override{throw std::logic_error("unexpected Combat Flee state");}
    std::string ReadCString(std::uint32_t a)override{std::string result;for(unsigned i=0;i<256u;++i){const auto c=p.memory.ReadByte(a+i);if(!c)return result;result.push_back(static_cast<char>(c));}throw std::length_error("Combat Flee text");}
    std::uint32_t SkillSystem()override{return p.skills.SkillSystemAddress();}
    std::uint32_t GlobalSystem()override{return 0u;}
    void PrepareActionServices()override{(void)SkillSystem();}
    void SetActorTarget(std::uint32_t actor,std::uint32_t header,std::uint8_t mode)override{StartActorAction(actor,header,mode);}
    void StartActorAction(std::uint32_t actor,std::uint32_t header,std::uint32_t mode)override{
        if(mode)throw std::invalid_argument("Combat Flee animation mode");const auto id=p.ActorId(actor);const auto name=ReadCString(p.memory.ReadDword(header+4u));
        const auto touch=[&]{(void)p.skills.SkillSystemAddress();};
        if(p.actors.Kind(id)==CombatActorKind::player)p.actors.Player(id).Cache().PlayAction(name,0u,touch);else p.actors.Monster(id).ModelBinding().PlayAction(name,0u,touch);
    }
    std::string GetAnimationName(std::uint32_t actor)override{return std::string(p.physical.playback(p.ActorId(actor)).Action());}
    std::int32_t GetAnimationFlag(std::uint32_t actor)override{return p.physical.playback(p.ActorId(actor)).Completed()?1:0;}
    int CompareInsensitive(std::string_view a,std::string_view b)override{if(a.size()!=b.size())return 1;for(std::size_t i=0;i<a.size();++i)if(std::tolower(static_cast<unsigned char>(a[i]))!=std::tolower(static_cast<unsigned char>(b[i])))return 1;return 0;}
    std::uint32_t GameDatabase()override{return 0u;}
    float FloatArrayElement(std::uint32_t,std::uint32_t)override{throw std::logic_error("Combat Flee uses typed formulas");}
    float DatabaseFactor(std::uint32_t i)override{return p.physical.formulas->FloatAt(static_cast<std::int32_t>(i));}
    std::uint32_t RandomNumber()override{return p.physical.random();}
    std::int32_t ActorStat(std::uint32_t,std::uint32_t)override{throw std::logic_error("unexpected Combat Flee stat");}
};
void CombatAttackActions::Impl::PrepareFlee(std::uint32_t task){FleeRuntime runtime(*this);if(ParentAt(task).image.vtable==FleeSequenceTask::kVtable)(void)FleeSequenceTask::Start(task,runtime);else (void)QuickFleeSequenceTask::Start(task,runtime);}
void CombatAttackActions::Impl::RunFlee(std::uint32_t task,bool finish){FleeRuntime runtime(*this);const auto kind=TaskAt(task).vtable;if(kind==FleeFinishChildTask::kVtable){if(finish)(void)CombatStatusTasks::SetFleeTarget(task,runtime);else (void)CombatStatusTasks::Flee(task,runtime);}else if(kind==FleeCandidateChildTask::kVtable)(void)CombatActionTaskOperations::SetTarget(task,runtime);else if(kind==MissMessageChildTask::kVtable)(void)CombatActionTaskOperations::ProcessAction(task,runtime);else throw std::logic_error("foreign Combat Flee child");}
bool CombatAttackActions::Impl::FleeAnimationComplete(std::uint32_t task){FleeRuntime runtime(*this);return CombatActionTaskOperations::IsAnimationComplete(task,runtime);}
struct CombatAttackActions::Impl::FaceRuntime final:IFaceTaskCreationRuntime,ICheckProtectChildRuntime {
    Impl& p;explicit FaceRuntime(Impl& owner):p(owner){}
    std::uint32_t Allocate(std::uint32_t n)override{return p.AllocateChild(n);}
    void Free(std::uint32_t a)override{p.FreeChild(a);}
    void ConstructBase(std::uint32_t a)override{(void)p.base.Construct(p.TaskAt(a));}
    std::uint32_t ReadWord(std::uint32_t a)override{return p.ReadWord(a);}
    void WriteWord(std::uint32_t a,std::uint32_t v)override{p.WriteWord(a,v);}
    float ReadFloat(std::uint32_t a)override{return p.ReadFloat(a);}
    ActorDirectionVector ChildPosition(std::uint32_t a)override{const auto v=p.ActorChildPosition(a);return {v[0],v[1],v[2]};}
    void Normalize(ActorDirectionVector& v)override{std::array<float,3> x{v.x,v.y,v.z};p.NormalizeVector(x);v={x[0],x[1],x[2]};}
    double AngleRadians(float value)override{return std::acos(static_cast<double>(value));}
    void SetPosition(std::uint32_t a,std::uint32_t position,std::uint32_t mode)override{
        if(mode)throw std::invalid_argument("Combat approach position mode");
        p.SceneModel(p.ActorId(a)).SetPosition({p.ReadFloat(position),p.ReadFloat(position+4),p.ReadFloat(position+8)});
    }
    void SetFacing(std::uint32_t a,const ActorDirectionVector& v,std::uint32_t mode)override{
        if(mode)throw std::invalid_argument("Combat approach facing mode");
        p.SceneModel(p.ActorId(a)).SetRotationDegrees({v.x,v.y,v.z});
    }
    void SetPrepareState(std::uint32_t,std::uint32_t)override{throw std::logic_error("Combat prepare-state child not bound");}
};
struct CombatAttackActions::Impl::RunRuntime final:IRunTaskCreationRuntime {
    Impl& p;explicit RunRuntime(Impl& owner):p(owner){}
    std::uint32_t Allocate(std::uint32_t n)override{return p.AllocateChild(n);}
    void Free(std::uint32_t a)override{p.FreeChild(a);}
    void ConstructBase(std::uint32_t a)override{(void)p.base.Construct(p.TaskAt(a));}
    std::uint32_t ReadWord(std::uint32_t a)override{return p.ReadWord(a);}
    void WriteWord(std::uint32_t a,std::uint32_t v)override{p.WriteWord(a,v);}
    float ReadFloat(std::uint32_t a)override{return p.ReadFloat(a);}
    void WriteFloat(std::uint32_t a,float v)override{p.WriteFloat(a,v);}
    RunTaskPosition ChildPosition(std::uint32_t a)override{const auto v=p.ActorChildPosition(a);return {v[0],v[1],v[2]};}
    double CalculateMagnitude(const RunTaskPosition& v)override{return GameVectorMath::ApproximateMagnitude({v.x,v.y,v.z});}
    void Normalize(RunTaskPosition& v)override{std::array<float,3> x{v.x,v.y,v.z};p.NormalizeVector(x);v={x[0],x[1],x[2]};}
    void NotifyRun(std::uint32_t a,std::uint32_t payload,std::uint32_t mode)override{
        if(payload!=RunTask::kRunPayload || mode!=1)throw std::invalid_argument("Combat run animation route");
        const auto id=p.ActorId(a);
        const auto touch=[&]{(void)p.skills.SkillSystemAddress();};
        if(p.actors.Kind(id)==CombatActorKind::player)p.actors.Player(id).Cache().PlayAction("z02",1,touch);
        else p.actors.Monster(id).ModelBinding().PlayAction("z02",1,touch);
    }
    int SetChildPosition(std::uint32_t a,const RunTaskPosition& v,std::uint32_t mode)override{
        if(mode)throw std::invalid_argument("Combat run position mode");
        p.SceneModel(p.ActorId(a)).SetPosition({v.x,v.y,v.z});return 1;
    }
};
std::uint32_t CombatAttackActions::Impl::AllocateChild(std::uint32_t size){
    if(!preparing || (size!=FaceTask::kSize && size!=CheckProtectResponseTask::kSize && size!=RunTask::kSize && size!=PhysicalAttackChildTask::kSize &&
       size!=EndAttackBaseChildTask::kSize && size!=NormalAttackTask::kSize && size!=DefendStatusChildTask::kSize && size!=FleeCandidateChildTask::kSize && size!=MissMessageChildTask::kSize && size!=FleeFinishChildTask::kSize))
        throw std::logic_error("Combat action child allocation");
    auto child=std::make_unique<ChildImage>();const auto id=memory.MapBorrowedBytes(std::as_writable_bytes(std::span(child.get(),1)));
    try{children.emplace(id,std::move(child));ParentAt(preparing).unlinked.push_back(id);}
    catch(...){children.erase(id);memory.UnmapBorrowed(id);throw;}return id;
}
void CombatAttackActions::Impl::FreeChild(std::uint32_t child){
    if(preparing){auto& unlinked=ParentAt(preparing).unlinked;const auto i=std::find(unlinked.begin(),unlinked.end(),child);if(i!=unlinked.end())unlinked.erase(i);}
    if(!children.contains(child))throw std::out_of_range("foreign Combat child");
    memory.UnmapBorrowed(child);children.erase(child);
}
GomTaskBaseState& CombatAttackActions::Impl::TaskAt(std::uint32_t a){
    if(const auto i=children.find(a);i!=children.end())return i->second->base;
    if(a>=216u){const auto i=children.find(a-216u);if(i!=children.end())return i->second->embedded;}
    throw std::out_of_range("foreign Combat GOM task image");
}
void CombatAttackActions::Impl::DeleteTask(std::uint32_t a,std::uint32_t flags){
    if(flags!=1u)throw std::invalid_argument("Combat GOM child deletion flags");
    if(TaskAt(a).vtable==PhysicalAttackChildTask::kVtable){if(physical_bindings.contains(a)){messages->Release(a);physical_bindings.erase(a);}(void)base.Destroy(TaskAt(a+216u));DestroyMessageBase(a);}
    else if(TaskAt(a).vtable==FleeCandidateChildTask::kVtable || TaskAt(a).vtable==MissMessageChildTask::kVtable){CleanupName(a+64u);(void)base.Destroy(TaskAt(a));}
    else (void)base.Destroy(TaskAt(a));
    FreeChild(a);
}
void CombatAttackActions::Impl::BeginRun(std::uint32_t a){
    const auto kind=TaskAt(a).vtable;
    if(kind==FaceTask::kVtable){FaceRuntime runtime(*this);(void)FaceTask::Process(a,runtime);return;}
    if(kind==CheckProtectPositionTask::kVtable){FaceRuntime runtime(*this);(void)TranslateActorTask::Process(a,runtime);return;}
    if(kind==CheckProtectResponseTask::kVtable){(void)CombatScriptTaskOperations::SetProtectTarget(a,static_cast<IPhysicalAttackChildRuntime&>(*this));return;}
    if(kind==RunTask::kVtable){RunRuntime runtime(*this);(void)RunTask::Process(a,runtime);return;}
    if(kind==DefendStatusChildTask::kVtable){RunDefend(a);return;}
    if(kind==FleeCandidateChildTask::kVtable || kind==MissMessageChildTask::kVtable || kind==FleeFinishChildTask::kVtable){RunFlee(a,false);return;}
    if(kind==NormalAttackTask::kVtable){
        if(!physical.normal_attack)throw std::logic_error("QuickAttack damage processor is unbound");
        (void)physical.normal_attack->Process(a);return;
    }
    if(kind==PhysicalAttackChildTask::kVtable){
        if(!physical.playback || !physical.begin_effects || !physical.command || !physical.slot_active || !physical.release_effects || !physical.owns_effect_event || !physical.normal_attack || !physical.skill_execution || !physical.stage || !physical.formulas || !physical.random || !physical.secondary_state || !physical.primary_state || !physical.combat_mode || !physical.actor_ready || !physical.refresh_motion || !physical.all_ready)throw std::logic_error("Combat physical services not bound");
        const auto address=memory.ReadDword(a+60u);physical_bindings.insert(a);
        try{(void)messages->Start(a,ActorId(address),address,"z03",*this);}catch(...){physical_bindings.erase(a);throw;}return;
    }
    if(kind==EndAttackBaseChildTask::kVtable){(void)JointAttackTask::Process(a,*this);return;}
    throw std::logic_error("Combat GOM child kind not bound");
}
void CombatAttackActions::Impl::Tick(std::uint32_t a,float d){
    const auto kind=TaskAt(a).vtable;
    if(kind==RunTask::kVtable){RunRuntime runtime(*this);(void)RunTask::UpdatePosition(a,d,runtime);return;}
    if(kind!=FaceTask::kVtable && kind!=CheckProtectPositionTask::kVtable && kind!=CheckProtectResponseTask::kVtable && kind!=PhysicalAttackChildTask::kVtable && kind!=EndAttackBaseChildTask::kVtable &&
       kind!=NormalAttackTask::kVtable && kind!=DefendStatusChildTask::kVtable && kind!=FleeCandidateChildTask::kVtable && kind!=MissMessageChildTask::kVtable && kind!=FleeFinishChildTask::kVtable)throw std::logic_error("Combat GOM child kind not bound");
}
std::uint32_t CombatAttackActions::Impl::CreateChildTask(std::uint32_t factory){
    if(factory==EndAttackBaseFactory::kVtable)return EndAttackBaseChildTask::Create(*this);
    if(factory==CheckProtectSubtaskFactory::kPositionVtable)
        return CreateChildTask(CheckProtectSubtaskFactorySlot{factory});
    StartAttackApproachFactorySlot approach{factory};return CreateApproachTask(approach);
}
std::uint32_t CombatAttackActions::Impl::CreateChildTask(const CheckProtectSubtaskFactorySlot& factory){
    FaceRuntime runtime(*this);
    if(factory.vtable==CheckProtectSubtaskFactory::kPositionVtable)return CheckProtectPositionTask::Create(runtime);
    if(factory.vtable==CheckProtectSubtaskFactory::kResponseVtable)return CheckProtectResponseTask::Create(runtime);
    throw std::invalid_argument("Combat protection child factory");
}
std::uint8_t CombatAttackActions::Impl::PlayAction(std::uint32_t task,std::uint32_t id,std::string_view action){
    if(ActorId(memory.ReadDword(task+60u))!=id || action!="z03")throw std::invalid_argument("Combat physical action identity");
    const auto touch=[&]{(void)skills.SkillSystemAddress();};
    if(actors.Kind(id)==CombatActorKind::player)actors.Player(id).Cache().PlayAction("z03",0,touch);
    else actors.Monster(id).ModelBinding().PlayAction("z03",0,touch);
    return 1;
}
bool CombatAttackActions::Impl::AnimationComplete(std::uint32_t task,std::uint32_t actor,std::string_view action){
    if(ActorId(memory.ReadDword(task+60u))!=actor || action!="z03")throw std::invalid_argument("Combat physical animation identity");
    const auto& playback=physical.playback(actor);auto current=playback.Action();
    return current.size()!=3u || std::tolower(static_cast<unsigned char>(current[0]))!='z' || current[1]!='0' || current[2]!='3' || playback.Completed();
}
void CombatAttackActions::Impl::AddTaskAndInitialize(std::uint32_t c,std::uint32_t child,std::string_view name,const std::array<std::uint32_t,3>& timing){
    if(!preparing || c!=preparing+4u)throw std::logic_error("Combat GOM container identity");
    auto& p=ParentAt(preparing);const auto i=std::find(p.unlinked.begin(),p.unlinked.end(),child);
    if(i==p.unlinked.end())throw std::logic_error("Combat GOM child ownership");
    const std::string label(name);(void)gom.AddTaskAndInitialize(p.image.container,c,TaskAt(child),child,label.c_str(),{timing[0],std::bit_cast<float>(timing[1]),std::bit_cast<float>(timing[2])});p.unlinked.erase(i);
}
std::uint32_t CombatAttackActions::Impl::CreateApproachTask(const StartAttackApproachFactorySlot& factory){
    if(factory.vtable==StartAttackApproachFactory::kPrimaryVtable){FaceRuntime runtime(*this);return FaceTask::Create(runtime);}
    if(factory.vtable==StartAttackApproachFactory::kSecondaryVtable){RunRuntime runtime(*this);return RunTask::Create(runtime);}
    throw std::invalid_argument("Combat approach factory");
}
std::uint32_t CombatAttackActions::Impl::SetApproachTaskTarget(std::uint32_t child,std::uint32_t actor,const std::array<float,3>& position){
    const auto temp=memory.Allocate(12);struct Guard{ObjectMemory& memory;std::uint32_t p;~Guard(){(void)memory.Free(p);}} guard{memory,temp};
    for(unsigned i=0;i<3;++i)memory.WriteDword(temp+i*4,std::bit_cast<std::uint32_t>(position[i]));
    RunRuntime runtime(*this);return RunTask::SetTarget(child,actor,temp,runtime);
}
CombatAttackActions::CombatAttackActions(CombatActorRegistry& a,CombatSkillSystemOwner& s,CombatActorActionEvents& e,CombatSystemManagerEvents& m,ChapterCombatSystemOwner& y,NativeScriptEventRouter& r,std::uint32_t o):impl_(std::make_unique<Impl>(a,s,e,m,y,r,o)){}
CombatAttackActions::CombatAttackActions(CombatActorRegistry& a,CombatSkillSystemOwner& s,CombatActorActionEvents& e,CombatSystemManagerEvents& m,ChapterCombatSystemOwner& y,NativeScriptEventRouter& r,std::uint32_t o,CombatTaskQueue& q):impl_(std::make_unique<Impl>(a,s,e,m,y,r,o,&q)){}
void BindCombatPhysicalStateServices(CombatPhysicalActionServices& services,CombatStageEntry& stage,
    const CombatFormulaCatalog& formulas,CombatActorStateQueries& queries,CombatSystemManagerEvents& manager,
    std::function<std::uint32_t()> random){
    if(!random)throw std::invalid_argument("Combat RNG provider");
    services.stage=&stage;services.formulas=&formulas;services.random=std::move(random);
    services.secondary_state=[&queries](std::uint32_t actor){return queries.SecondaryState(actor);};
    services.primary_state=[&queries](std::uint32_t actor){return queries.PrimaryState(actor);};
    services.combat_mode=[&queries](std::uint32_t actor){return queries.CombatMode(actor);};
    services.attack_factor=[&queries](std::uint32_t actor,std::uint32_t index){return queries.AttackFactor(actor,index);};
    services.actor_ready=[&queries,&manager](std::uint32_t actor){const auto state=manager.ActionState(actor);return (state==1u || state==2u || state==5u) && queries.SecondaryState(actor)!=3u;};
    services.all_ready=[&queries,&manager]{return manager.AllObjectsReady([&queries](std::uint32_t actor){return queries.SecondaryState(actor);});};
}
CombatAttackActions::~CombatAttackActions()=default;
ICombatActionDispatchRuntime& CombatAttackActions::CommandRuntime()noexcept{return *impl_;}
bool CombatAttackActions::OwnsProtectionPayload(std::uint32_t token)const noexcept{return impl_->protection_payloads.contains(token);}
std::uint32_t CombatAttackActions::ProtectionActor(std::uint32_t token)const{if(!OwnsProtectionPayload(token))throw std::invalid_argument("foreign Combat protection payload");const auto facet=impl_->memory.ReadDword(token);if(facet<=716u)throw std::invalid_argument("invalid Combat protection facet");const auto actor=facet-716u;(void)impl_->actors.Kind(actor);return actor;}
void CombatAttackActions::BindMagicCommand(std::function<bool(std::uint32_t)> exists,std::function<std::uint32_t(std::uint32_t,std::uint32_t,std::uint32_t)> create,std::function<bool(std::uint32_t)> owns,std::function<void(std::uint32_t)> discard){auto& p=*impl_;if(p.magic_exists || !exists || !create || !owns || !discard)throw std::invalid_argument("Magic action binding");p.magic_exists=std::move(exists);p.magic_create=std::move(create);p.magic_owns=std::move(owns);p.magic_discard=std::move(discard);}
void CombatAttackActions::UnbindMagicCommand(){auto& p=*impl_;p.magic_exists={};p.magic_create={};p.magic_owns={};p.magic_discard={};}
void CombatAttackActions::BindPlayerFled(std::function<void(std::uint32_t)> fled){if(impl_->player_fled || !fled)throw std::invalid_argument("Combat Player Fled binding");impl_->player_fled=std::move(fled);}
void CombatAttackActions::UnbindPlayerFled(){impl_->player_fled={};}
void CombatAttackActions::EscapeWithSkill(std::uint32_t actor){
    auto& p=*impl_;
    if(!p.physical.stage)throw std::logic_error("Combat skill escape requires the first roster");
    Impl::FleeRuntime runtime(p);
    // Original Player slot 380 (538F00) checks the whole first monster roster.
    const auto monsters=p.physical.stage->FirstMonsters();
    const bool prohibited=std::ranges::any_of(monsters,[&](std::uint32_t monster){
        return runtime.ActorFlag412(p.Address(monster));
    });
    runtime.CallActor(p.Address(actor),(prohibited || runtime.CombatFlag501())?536u:532u,0u);
}
void CombatAttackActions::BindResourceAction(CombatActionKind kind,std::function<bool(std::uint32_t)> exists,std::function<std::uint32_t(std::uint32_t,std::uint32_t,std::uint32_t)> create,std::function<bool(std::uint32_t)> owns,std::function<void(std::uint32_t)> discard){
    if(kind==CombatActionKind::Magic){BindMagicCommand(std::move(exists),std::move(create),std::move(owns),std::move(discard));return;}
    auto& r=impl_->Resource(kind);if(r.exists || !exists || !create || !owns || !discard)throw std::invalid_argument("Combat resource action binding");r={std::move(exists),std::move(owns),std::move(create),std::move(discard)};
}
void CombatAttackActions::UnbindResourceAction(CombatActionKind kind){if(kind==CombatActionKind::Magic){UnbindMagicCommand();return;}impl_->Resource(kind)={};if(kind==CombatActionKind::Stunt)impl_->can_repeat_stunt={};if(kind==CombatActionKind::Property)impl_->can_repeat_property={};}
void CombatAttackActions::BindStuntRepeat(std::function<bool(std::uint32_t,std::uint32_t)> fn){if(!fn || impl_->can_repeat_stunt)throw std::invalid_argument("Stunt repeat binding");impl_->can_repeat_stunt=std::move(fn);}
void CombatAttackActions::BindPropertyRepeat(std::function<bool(std::uint32_t,std::uint32_t)> fn){if(!fn || impl_->can_repeat_property)throw std::invalid_argument("Property repeat binding");impl_->can_repeat_property=std::move(fn);}
CombatTaskQueue& CombatAttackActions::TaskQueue()noexcept{return *impl_->queue;}
CombatMessageActionOwner& CombatAttackActions::MessageActions()noexcept{return *impl_->messages;}
bool CombatAttackActions::Uses(const CombatActorRegistry& actors,const ChapterCombatSystemOwner& system,const NativeScriptEventRouter& router)const noexcept{return &impl_->actors==&actors && &impl_->system==&system && &impl_->router==&router;}
std::uint32_t CombatAttackActions::CreateJointAttack(std::uint32_t source,std::uint32_t target){
    auto& p=*impl_;const auto a=p.Address(source),b=p.Address(target);
    if(p.CombatInactive())throw std::logic_error("QuickAttack execution not bound");
    const auto task=CombatActionFactory::Create(a,b,1u,p);if(!task)return 0;
    try{auto& parent=p.ParentAt(task);parent.source=p.actors.Retain(source);parent.target=p.actors.Retain(target);return task;}
    catch(...){p.Cancel(task);throw;}
}
std::uint32_t CombatAttackActions::RegisterJointAttackTask(std::uint32_t task){
    auto& p=*impl_;auto& parent=p.ParentAt(task);if(parent.prepared || parent.image.vtable!=CheckProtectTask::kVtable || p.memory.ReadByte(task+56u)!=1u)throw std::invalid_argument("Combat joint action identity");
    try{return p.queue->Register(task);}catch(...){if(p.Owns(task) && !p.queue->Contains(task))p.Cancel(task);throw;}
}
void CombatAttackActions::DiscardJointAttackTask(std::uint32_t task){
    auto& p=*impl_;auto& parent=p.ParentAt(task);if(parent.prepared || parent.image.vtable!=CheckProtectTask::kVtable || p.memory.ReadByte(task+56u)!=1u || p.queue->Contains(task))throw std::logic_error("Combat joint action is not an unpublished task");p.Cancel(task);
}
void CombatAttackActions::BindPhysicalServices(CombatPhysicalActionServices services){if(!impl_->physical_bindings.empty())throw std::logic_error("Combat physical actions active");impl_->physical=std::move(services);}
void CombatAttackActions::BindQuickDeathServices(std::function<std::uint32_t(std::uint32_t,std::uint32_t)> create,
    std::function<void(std::uint32_t,std::uint32_t,INativeCombatTaskDomain&)> attach,
    std::function<void(std::uint32_t)> cancel){
    auto& p=*impl_;
    if(!create || !attach || !cancel || p.quick_death || !p.parents.empty())
        throw std::invalid_argument("QuickAttack requires an idle live death domain");
    p.quick_death=std::move(create);p.attach_quick_death=std::move(attach);p.cancel_quick_death=std::move(cancel);
}
void CombatAttackActions::Update(float d){impl_->queue->Update(d);}
void CombatAttackActions::Clear(){impl_->queue->Clear();}
std::size_t CombatAttackActions::Queued()const noexcept{return impl_->queue->Count();}
std::uint32_t CombatAttackActions::OwnedChild(std::uint32_t a)const{return impl_->queue->ActorChild(a);}
std::uint32_t CombatAttackActions::CreateRepeatFollowup(std::uint32_t actor){
    auto& p=*impl_;const auto child=p.queue->ActorChild(actor);if(!child)return 0;
    auto& property=p.Resource(CombatActionKind::Property);
    if(property.owns && property.owns(child)){
        if(!p.can_repeat_property)throw std::logic_error("Property repeat is not bound");
        struct Transition final:IUsePropertyActionRuntime{
            Impl& p;CombatAttackActions& owner;std::uint32_t actor;
            Transition(Impl& x,CombatAttackActions& y,std::uint32_t a):p(x),owner(y),actor(a){}
            std::uint32_t ReadWord(std::uint32_t a)override{return p.ReadWord(a);}
            bool IsActorReady(std::uint32_t a)override{return p.IsActorReady(a);}
            std::uint32_t OpenIterator(std::uint32_t a,std::uint32_t s)override{return p.OpenIterator(a,s);}
            bool IteratorAtEnd(std::uint32_t i)override{return p.IteratorAtEnd(i);}
            std::uint32_t IteratorCurrent(std::uint32_t i)override{return p.IteratorCurrent(i);}
            void IteratorNext(std::uint32_t i)override{p.IteratorNext(i);}
            void DestroyIterator(std::uint32_t i,std::uint32_t flags)override{p.DeleteIterator(i,flags);}
            bool PropertyExists(std::uint32_t id,std::uint32_t)override{return p.can_repeat_property(actor,id);}
            bool ActorPropertySlot8(std::uint32_t a,std::uint32_t index)override{return p.physical.skill_execution->Property(p.ActorId(a)).CommandAvailability(index)!=0u;}
            std::uint32_t UsePropertyAction(std::uint32_t r,std::uint32_t a,std::uint32_t t)override{return p.Resource(CombatActionKind::Property).create(p.memory.ReadDword(r),p.ActorId(a),p.ActorId(t));}
            std::uint32_t NormalAction(std::uint32_t a,std::uint32_t t,std::uint32_t mode)override{if(mode)throw std::invalid_argument("Property follow-up attack mode");return owner.CreateAiAttack(p.ActorId(a),p.ActorId(t));}
        } runtime{p,*this,actor};
        return UsePropertySequenceTask::CreateAction(child,p.Address(actor),runtime);
    }
    auto& stunt=p.Resource(CombatActionKind::Stunt);
    if(stunt.owns && stunt.owns(child)){
        if(!p.can_repeat_stunt)throw std::logic_error("Stunt repeat is not bound");
        struct Transition final:IStuntActionRuntime{
            Impl& p;CombatAttackActions& owner;Transition(Impl& x,CombatAttackActions& y):p(x),owner(y){}
            std::uint32_t ReadWord(std::uint32_t a)override{return p.ReadWord(a);}
            bool IsActorReady(std::uint32_t a)override{return p.IsActorReady(a);}
            std::uint32_t OpenIterator(std::uint32_t a,std::uint32_t s)override{return p.OpenIterator(a,s);}
            bool IteratorAtEnd(std::uint32_t i)override{return p.IteratorAtEnd(i);}
            std::uint32_t IteratorCurrent(std::uint32_t i)override{return p.IteratorCurrent(i);}
            void IteratorNext(std::uint32_t i)override{p.IteratorNext(i);}
            void DestroyIterator(std::uint32_t i,std::uint32_t flags)override{p.DeleteIterator(i,flags);}
            bool CanUseStunt(std::uint32_t a,std::uint32_t r)override{return p.can_repeat_stunt(p.ActorId(a),p.memory.ReadDword(r));}
            bool ActorPropertySlot8(std::uint32_t a,std::uint32_t index)override{return p.physical.skill_execution->Property(p.ActorId(a)).CommandAvailability(index)!=0u;}
            std::uint32_t StuntAction(std::uint32_t r,std::uint32_t a,std::uint32_t t)override{return p.Resource(CombatActionKind::Stunt).create(p.memory.ReadDword(r),p.ActorId(a),p.ActorId(t));}
            std::uint32_t NormalAction(std::uint32_t a,std::uint32_t t,std::uint32_t mode)override{if(mode)throw std::invalid_argument("Stunt follow-up attack mode");return owner.CreateAiAttack(p.ActorId(a),p.ActorId(t));}
        } runtime{p,*this};
        return StuntSequenceTask::CreateAction(child,p.Address(actor),runtime);
    }
    if(p.magic_owns && p.magic_owns(child)){
        struct Transition final:ICastMagicTransitionRuntime{
            Impl& p;CombatAttackActions& owner;Transition(Impl& x,CombatAttackActions& y):p(x),owner(y){}
            std::uint32_t ReadWord(std::uint32_t a)override{return p.ReadWord(a);}
            bool IsActorReady(std::uint32_t a)override{return p.IsActorReady(a);}
            std::uint32_t OpenIterator(std::uint32_t a,std::uint32_t s)override{return p.OpenIterator(a,s);}
            bool IteratorAtEnd(std::uint32_t i)override{return p.IteratorAtEnd(i);}
            std::uint32_t IteratorCurrent(std::uint32_t i)override{return p.IteratorCurrent(i);}
            void IteratorNext(std::uint32_t i)override{p.IteratorNext(i);}
            void DestroyIterator(std::uint32_t i,std::uint32_t flags)override{p.DeleteIterator(i,flags);}
            bool CanCastMagic(std::uint32_t a,std::uint32_t magic)override{const auto id=p.ActorId(a);const auto mp=p.actors.Kind(id)==CombatActorKind::player?p.actors.Player(id).CurrentStat(9u):p.actors.Monster(id).CurrentStat(9u);return std::bit_cast<std::int32_t>(p.memory.ReadDword(magic+76u))<=mp;}
            bool ActorPropertySlot8(std::uint32_t a,std::uint32_t index)override{return p.physical.skill_execution->Property(p.ActorId(a)).CommandAvailability(index)!=0u;}
            std::uint32_t MagicAction(std::uint32_t magic,std::uint32_t a,std::uint32_t t)override{return p.magic_create(p.memory.ReadDword(magic),p.ActorId(a),p.ActorId(t));}
            std::uint32_t NormalAction(std::uint32_t a,std::uint32_t t,std::uint32_t mode)override{if(mode)throw std::invalid_argument("Magic follow-up attack mode");return owner.CreateAiAttack(p.ActorId(a),p.ActorId(t));}
        } runtime{p,*this};
        return CastMagicSequenceTask::CreateNext(child,p.Address(actor),runtime);
    }
    const auto kind=p.ParentAt(child).image.vtable;
    if(kind==DefendSequenceTask::kVtable){
        if(!p.physical.actor_ready || !p.physical.actor_ready(actor))return 0u;
        const auto task=CombatDefendActionFactory::Create(p.Address(actor),p);if(!task)return 0u;
        try{p.ParentAt(task).source=p.actors.Retain(actor);return task;}catch(...){p.Cancel(task);throw;}
    }
    if(kind==FleeSequenceTask::kVtable || kind==QuickFleeSequenceTask::kVtable){
        if(!p.physical.actor_ready || !p.physical.actor_ready(actor))return 0u;
        const auto task=CombatFleeActionFactory::Create(p.Address(actor),p);if(!task)return 0u;
        try{p.ParentAt(task).source=p.actors.Retain(actor);return task;}catch(...){p.Cancel(task);throw;}
    }
    if(kind==StartAttackTask::kVtable || kind==PhysicalAttackTask::kVtable)return 0;
    if(kind!=CheckProtectTask::kVtable)throw std::logic_error("Combat repeat task kind not bound");
    const auto task=CheckProtectTask::Create(child,p.Address(actor),p);if(!task)return 0;
    try{auto& parent=p.ParentAt(task);parent.source=p.actors.Retain(p.ActorId(p.memory.ReadDword(task+44u)));parent.target=p.actors.Retain(p.ActorId(p.memory.ReadDword(task+48u)));return task;}
    catch(...){p.Cancel(task);throw;}
}
std::uint32_t CombatAttackActions::RegisterRepeatFollowup(std::uint32_t task){
    for(auto& r:impl_->resources)if(r.owns && r.owns(task)){try{return impl_->queue->Register(task);}catch(...){if(r.owns(task) && !impl_->queue->Contains(task))r.discard(task);throw;}}
    if(impl_->magic_owns && impl_->magic_owns(task)){try{return impl_->queue->Register(task);}catch(...){if(impl_->magic_owns(task) && !impl_->queue->Contains(task))impl_->magic_discard(task);throw;}}
    auto& p=*impl_;auto& parent=p.ParentAt(task);if(parent.prepared || (parent.image.vtable!=CheckProtectTask::kVtable && parent.image.vtable!=DefendSequenceTask::kVtable && parent.image.vtable!=FleeSequenceTask::kVtable && parent.image.vtable!=QuickFleeSequenceTask::kVtable) || p.queue->Contains(task))throw std::invalid_argument("Combat repeat task identity");
    try{return p.queue->Register(task);}catch(...){if(p.Owns(task) && !p.queue->Contains(task))p.Cancel(task);throw;}
}
void CombatAttackActions::DiscardRepeatFollowup(std::uint32_t task){
    for(auto& r:impl_->resources)if(r.owns && r.owns(task)){r.discard(task);return;}
    if(impl_->magic_owns && impl_->magic_owns(task)){impl_->magic_discard(task);return;}
    auto& p=*impl_;auto& parent=p.ParentAt(task);if(parent.prepared || (parent.image.vtable!=CheckProtectTask::kVtable && parent.image.vtable!=DefendSequenceTask::kVtable && parent.image.vtable!=FleeSequenceTask::kVtable && parent.image.vtable!=QuickFleeSequenceTask::kVtable) || p.queue->Contains(task))throw std::logic_error("Combat repeat task is not unpublished");p.Cancel(task);
}
std::uint32_t CombatAttackActions::CreateAiFlee(std::uint32_t source){
    auto& p=*impl_;
    // 5607E0 checks capability 5, then calls 5675B0 for the acting character.
    // Player AI uses the same entry point; the sequence handles the party split.
    if(!p.player_fled)throw std::logic_error("AI Flee result owner is not bound");
    const auto task=CombatFleeActionFactory::Create(p.Address(source),p);
    if(!task)return 0u;
    try{
        auto& parent=p.ParentAt(task);
        parent.source=p.actors.Retain(source);
        parent.ai_flee=true;
        return task;
    }catch(...){p.Cancel(task);throw;}
}
bool CombatAttackActions::IsAiFlee(std::uint32_t task) const{
    return impl_->Owns(task) && impl_->ParentAt(task).ai_flee;
}
std::uint32_t CombatAttackActions::CreateAiAttack(std::uint32_t source,std::uint32_t target){
    auto& p=*impl_;const auto a=p.Address(source),b=p.Address(target);
    const auto task=CombatActionFactory::Create(a,b,0u,p);if(!task)return 0;
    try{auto& parent=p.ParentAt(task);parent.source=p.actors.Retain(source);parent.target=p.actors.Retain(target);return task;}
    catch(...){p.Cancel(task);throw;}
}
std::uint32_t CombatAttackActions::RegisterAiAttack(std::uint32_t task){
    auto& p=*impl_;auto& parent=p.ParentAt(task);if(parent.prepared ||
        (parent.image.vtable!=QuickAttackTask::kVtable && (parent.image.vtable!=CheckProtectTask::kVtable || p.memory.ReadByte(task+56u)!=0u)) ||
        p.queue->Contains(task))throw std::invalid_argument("Combat AI attack identity");
    try{return p.queue->Register(task);}catch(...){if(p.Owns(task) && !p.queue->Contains(task))p.Cancel(task);throw;}
}
void CombatAttackActions::DiscardAiAttack(std::uint32_t task){
    auto& p=*impl_;auto& parent=p.ParentAt(task);if(parent.prepared ||
        (parent.image.vtable!=QuickAttackTask::kVtable && (parent.image.vtable!=CheckProtectTask::kVtable || p.memory.ReadByte(task+56u)!=0u)) ||
        p.queue->Contains(task))throw std::logic_error("Combat AI attack is not unpublished");p.Cancel(task);
}
}
