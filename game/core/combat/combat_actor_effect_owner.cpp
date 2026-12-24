#include "core/combat/combat_actor_effect_owner.h"
#include "core/combat/combat_actor_registry.h"
#include "core/combat/combat_monster_model.h"
#include "core/combat/combat_player_model.h"
#include "core/combat/combat_player_model_cache.h"
#include "core/combat/combat_model_binding.h"
#include "combat_hook_transform.h"
#include "core/effects/effect_playback.h"
#include "core/objects/object_memory.h"
#include "core/characters/actor_manager_effect_attachment.h"
#include "core/characters/actor_facet_event_record.h"
#include "core/effects/effect_handle.h"
#include "core/combat/native_combat_fixed_position.h"
#include "core/scripting/native_script_event_router.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <map>
#include <stdexcept>
#include <vector>

namespace pal4::portable {
namespace {
void Require(bool value,const char* text){if(!value)throw std::logic_error(text);}
EffectPlayback::Handle Handle(pal4::ActorEffectHandle h){return {h.id,h.owner};}
bool Same(std::string_view a,std::string_view b){return a.size()==b.size() && std::equal(a.begin(),a.end(),b.begin(),[](unsigned char x,unsigned char y){return std::tolower(x)==std::tolower(y);});}
constexpr char attach_domain{};
}
struct CombatActorEffectOwner::Impl {
    CombatActorRegistry& actors;EffectPlayback& effects;pal4::NativeScriptEventRouter& router;ObjectMemory& memory;
    std::uint32_t nil;std::map<std::uint32_t,CombatActorAttachedEffect> events;
    struct Entry final:pal4::IActorManagerEffectAttachmentRuntime {
        Impl& owner;std::uint32_t actor,image,head;std::uint8_t visible{};bool busy{};
        std::array<EffectPlayback::Handle,3> handles{};
        std::map<std::int32_t,std::uint32_t> dynamic;
        struct Hook {EffectPlayback::Handle handle;std::uint32_t frame;const Actor* model;ActorPlayback* playback;};
        std::vector<Hook> hooks;EffectPlayback::Handle frame_handle{},creating_handle{};
        Entry(Impl& p,std::uint32_t id,std::uint32_t address):owner(p),actor(id),image(address),head(p.memory.Allocate(12)){
            // Motion images are synthetic, not allocations in ObjectMemory.
            // ReadWord/WriteWord dispatch both the actor fields and the three
            // tree header words by address. Never let an empty tree's first
            // link alias the child, tree pointer or size during retirement.
            // ObjectMemory advances monotonically, even after Free.
            while(head<=image+848u && head+8u>=image+808u){
                (void)p.memory.Free(head);
                head=p.memory.Allocate(12);
            }
            for(auto& handle:handles)pal4::EffectHandle::Reset(handle);
        }
        ~Entry(){for(const auto& [key,node]:dynamic){(void)key;(void)owner.memory.Free(node);}(void)owner.memory.Free(head);}
        void Check(std::uint32_t address) const {if(address!=image)throw std::invalid_argument("foreign Combat attachment actor image");(void)owner.actors.Kind(actor);}
        bool Player() const{return owner.actors.Kind(actor)==CombatActorKind::player;}
        bool Active() const{return Player()?owner.actors.Player(actor).HasModelChild():owner.actors.Monster(actor).HasModelChild();}
        ICombatSceneModel& Model(){return Player()?owner.actors.Player(actor).Cache().CurrentSceneModel():owner.actors.Monster(actor).ModelBinding().SceneModel();}
        EffectPlayback::Handle& Slot(std::uint32_t address){if(address<image+868u || address>image+884u || (address-image-868u)%8u)throw std::invalid_argument("foreign Combat attachment handle");return handles[(address-image-868u)/8u];}
        std::uint32_t First() const{return dynamic.empty()?head:dynamic.begin()->second;}
        void WriteByte(std::uint32_t address,std::uint8_t value){if(address!=image+892u)throw std::out_of_range("Combat attachment byte");visible=value;}
        std::uint32_t ReadWord(std::uint32_t address){
            if(address==image+808u)return Active()?image+0x800u:0u;
            if(address==image+840u)return head;
            if(address==image+848u)return static_cast<std::uint32_t>(dynamic.size());
            if(address==head)return First();
            if(address==head+4u)return dynamic.empty()?owner.nil:First();
            if(address==head+8u)return dynamic.empty()?head:dynamic.rbegin()->second;
            throw std::out_of_range("Combat attachment/cleanup word");
        }
        void WriteWord(std::uint32_t address,std::uint32_t value){
            if(address==image+848u){Require(value==dynamic.size(),"Combat dynamic count reset before actual clear");return;}
            if(address==head || address==head+8u){Require(dynamic.empty() && value==head,"Combat dynamic header reset");return;}
            if(address==head+4u){Require(dynamic.empty() && value==owner.nil,"Combat dynamic root reset");return;}
            if(address==image+832u){if(Player())owner.actors.Player(actor).SetTurnCount(value);else owner.actors.Monster(actor).SetTurnCount(value);return;}
            throw std::out_of_range("Combat effect setup does not own actor stat words");
        }
        std::uint32_t InvokeCleanupSlot(std::uint32_t address,std::uint32_t slot,std::uint32_t argument){
            Check(address);if(slot!=24u || argument!=6u)throw std::logic_error("Combat cleanup stage callback must be supplied by retirement owner");
            return Player()?owner.actors.Player(actor).SetMirroredStageSlot(argument):owner.actors.Monster(actor).SetMirroredStageSlot(argument);
        }
        void RemoveHook(EffectPlayback::Handle h){std::erase_if(hooks,[&](const auto& item){return item.handle.id==h.id && item.handle.system==h.system;});}
        void Release(EffectPlayback::Handle& h,bool force){RemoveHook(h);owner.effects.Release(h,force);}
        void ResetEffect(std::uint32_t address,std::uint32_t slot){Check(address);Release(Slot(slot),false);}
        pal4::ActorEffectHandle LoadBottomEffect(std::uint32_t address,std::uint32_t text,std::string_view hook){
            Check(address);Require(Active() && text==image+0x800u+496u,"Combat bottom effect must use the current child name");
            return Create(Model().View().playback.ModelName(),hook);
        }
        pal4::ActorEffectHandle LoadNamedEffect(std::uint32_t address,std::string_view name,std::string_view hook){Check(address);return Create(name,hook);}
        void StoreEffect(std::uint32_t address,pal4::ActorEffectHandle h){Slot(address)=Handle(h);}
        void ResetTemporary(pal4::ActorEffectHandle h) override{auto temporary=Handle(h);pal4::EffectHandle::ResetThunk(temporary);}
        std::uint32_t ModelId(std::uint32_t address){Check(address);return Player()?owner.actors.Player(actor).RoleId():static_cast<std::uint32_t>(owner.actors.Monster(actor).Id());}
        std::uint32_t ChildClump(std::uint32_t address) override{Check(address);return Active()?image+0x800u:0u;}
        std::uint32_t CombatEffectGroup() override{return owner.effects.GroupToken();}
        pal4::ActorEffectHandle CreateEffect(std::uint32_t group,std::string_view name,const std::array<float,3>& position) override{
            Require(group==owner.effects.GroupToken(),"foreign Combat attachment effect group");
            const auto h=owner.effects.CreateUnpausedAt(name,position,1,false);creating_handle=h;return {h.id,h.system};
        }
        bool IsValid(pal4::ActorEffectHandle h) override{return owner.effects.Contains(Handle(h));}
        bool MatchesPrimaryMode(std::string_view mode) override{return Same(mode,"hook_area");}
        bool MatchesSecondaryMode(std::string_view mode) override{return Same(mode,"hook_ef_pos");}
        std::array<float,3> ActorSlot448Position(std::uint32_t address) override{Check(address);return pal4::NativeCombatFixedPosition(Player());}
        std::array<float,3> ChildPosition(std::uint32_t address) override{Check(address);return Active()?Model().View().position:std::array<float,3>{};}
        std::uint32_t ChildRotationVector(std::uint32_t address) override{Check(address);Require(Active(),"Combat attachment rotation requires current model");return image+0x800u+160u;}
        void SetVectorProperty(pal4::ActorEffectHandle h,const std::array<float,3>& value,bool additive,std::uint32_t slot) override{
            if(slot==21u)owner.effects.SetRotation(Handle(h),value,additive);
            else if(slot==23u && !additive)owner.effects.SetPosition(Handle(h),value);
            else throw std::invalid_argument("Combat attachment vector property");
        }
        void SetRotationVectorProperty(pal4::ActorEffectHandle h,std::uint32_t vector,bool additive) override{
            Require(vector==image+0x800u+160u,"foreign Combat attachment rotation vector");owner.effects.SetRotation(Handle(h),Model().RotationDegrees(),additive);
        }
        void SetFacetProperty(pal4::ActorEffectHandle h,std::string_view key,std::uint32_t facet) override{
            Require(key=="T1" && facet==image+724u,"foreign Combat actor position facet");
            owner.BindTarget(actor,Handle(h));
        }
        std::uint32_t EffectFrame(pal4::ActorEffectHandle h) override{frame_handle=Handle(h);Require(owner.effects.Contains(frame_handle),"inactive Combat attachment frame");return 1u;}
        void ProcessClumpUserData(std::uint32_t clump,std::string_view hook,std::uint32_t frame) override{
            Require(clump==image+0x800u && frame==1u,"foreign Combat attachment clump/frame");
            auto view=Model().View();if(const auto found=FindActorHookFrame(view.actor,hook)){
                hooks.push_back({frame_handle,*found,&view.actor,&view.playback});Sync();
            }
        }
        void EnableTasks(pal4::ActorEffectHandle h) override{(void)owner.effects.BeginWaiting(Handle(h));}
        pal4::ActorEffectHandle CopyEffect(pal4::ActorEffectHandle h) override{return h;}
        void DispatchAttachEffect(std::uint32_t address,pal4::ActorEffectHandle h) override{Check(address);owner.Emit(actor,image,h);}
        void ResetHandleAt(std::uint32_t address) override{pal4::EffectHandle::ResetThunk(Slot(address));}
        pal4::ActorEffectHandle Create(std::string_view resource,std::string_view mode){
            Require(!busy,"Combat attachment creation reentered");busy=true;struct Guard{bool& flag;~Guard(){flag=false;}} guard{busy};
            pal4::EffectHandle::Reset(creating_handle);
            try{return pal4::ActorManagerEffectAttachment::Create(image,resource,mode,*this);}
            catch(...){Release(creating_handle,true);throw;}
        }
        void Sync(){
            for(auto it=hooks.begin();it!=hooks.end();){
                if(!owner.effects.Contains(it->handle)){it=hooks.erase(it);continue;}
                auto view=Model().View();Require(&view.actor==it->model && &view.playback==it->playback,"Combat attachment model changed without refresh");
                std::vector<Matrix> pose;view.playback.SampleFrames(pose);Require(it->frame<pose.size(),"Combat attachment hook outside actual pose");
                owner.effects.Attach(it->handle,CombatHookWorldTransform(view.actor,pose,view.instance_transform,it->frame));++it;
            }
        }
        std::uint32_t NilNode(){return owner.nil;}
        auto FindNode(std::uint32_t node){return std::find_if(dynamic.begin(),dynamic.end(),[&](const auto& entry){return entry.second==node;});}
        std::uint32_t AdvanceTreeCursor(std::uint32_t node){auto it=FindNode(node);Require(it!=dynamic.end(),"foreign Combat dynamic cursor");return ++it==dynamic.end()?head:it->second;}
        void ResetDynamicEffect(std::uint32_t address){
            Require(address>=16u && FindNode(address-16u)!=dynamic.end(),"foreign Combat dynamic effect");
            EffectPlayback::Handle h{owner.memory.ReadDword(address),owner.memory.ReadDword(address+4u)};Release(h,false);
            owner.memory.WriteDword(address,h.id);owner.memory.WriteDword(address+4u,h.system);
        }
        void ClearTreeRange(std::uint32_t tree,std::uint32_t root){
            Require(tree==image+836u && !dynamic.empty() && root==First(),"foreign Combat dynamic tree root");
            for(const auto& [key,node]:dynamic){(void)key;(void)owner.memory.Free(node);}dynamic.clear();
        }
        void EraseTreeNode(std::uint32_t tree,std::uint32_t node){Require(tree==image+836u,"foreign Combat dynamic tree");auto it=FindNode(node);Require(it!=dynamic.end(),"foreign Combat dynamic erase");(void)owner.memory.Free(node);dynamic.erase(it);}
        void UpdateEffect(std::uint32_t address){
            auto& h=Slot(address);RemoveHook(h);owner.effects.Stop(h);
        }
        void ClearEffects(){
            for(auto& h:handles)Release(h,true);
            for(const auto& [key,node]:dynamic){(void)key;EffectPlayback::Handle h{owner.memory.ReadDword(node+16u),owner.memory.ReadDword(node+20u)};Release(h,true);owner.memory.WriteDword(node+16u,h.id);owner.memory.WriteDword(node+20u,h.system);}
            hooks.clear();
        }
        struct SetupFacade final:pal4::IActorManagerEffectSetupRuntime {
            Entry& entry;explicit SetupFacade(Entry& value):entry(value){}
            void WriteByte(std::uint32_t a,std::uint8_t v)override{entry.WriteByte(a,v);}
            void WriteWord(std::uint32_t a,std::uint32_t v)override{entry.WriteWord(a,v);}
            std::uint32_t ReadWord(std::uint32_t a)override{return entry.ReadWord(a);}
            void InvokeActorSlot(std::uint32_t,std::uint32_t,std::uint32_t)override{throw std::logic_error("Combat setup requires the real Start factory");}
            void ResetEffect(std::uint32_t a,std::uint32_t h)override{entry.ResetEffect(a,h);}
            pal4::ActorEffectHandle LoadBottomEffect(std::uint32_t a,std::uint32_t t,std::string_view h)override{return entry.LoadBottomEffect(a,t,h);}
            pal4::ActorEffectHandle LoadNamedEffect(std::uint32_t a,std::string_view n,std::string_view h)override{return entry.LoadNamedEffect(a,n,h);}
            void StoreEffect(std::uint32_t a,pal4::ActorEffectHandle h)override{entry.StoreEffect(a,h);}
            void ResetTemporary(pal4::ActorEffectHandle h)override{entry.ResetTemporary(h);}
            std::uint32_t ModelId(std::uint32_t a)override{return entry.ModelId(a);}
        } setup{*this};
        struct CleanupFacade final:pal4::IActorManagerEffectCleanupRuntime {
            Entry& entry;explicit CleanupFacade(Entry& value):entry(value){}
            std::uint32_t ReadWord(std::uint32_t a)override{return entry.ReadWord(a);}
            void WriteWord(std::uint32_t a,std::uint32_t v)override{entry.WriteWord(a,v);}
            std::uint32_t NilNode()override{return entry.NilNode();}
            std::uint32_t AdvanceTreeCursor(std::uint32_t a)override{return entry.AdvanceTreeCursor(a);}
            void ResetDynamicEffect(std::uint32_t a)override{entry.ResetDynamicEffect(a);}
            void ClearTreeRange(std::uint32_t a,std::uint32_t b)override{entry.ClearTreeRange(a,b);}
            void EraseTreeNode(std::uint32_t a,std::uint32_t b)override{entry.EraseTreeNode(a,b);}
            void UpdateEffect(std::uint32_t a)override{entry.UpdateEffect(a);}
            std::uint32_t InvokeActorSlot(std::uint32_t a,std::uint32_t s,std::uint32_t v)override{return entry.InvokeCleanupSlot(a,s,v);}
        } cleanup{*this};
    };
    std::map<std::uint32_t,std::unique_ptr<Entry>> entries;
    void BindTarget(std::uint32_t actor,EffectPlayback::Handle effect){
        Require(effect.system==effects.GroupToken() && effects.Contains(effect),"Combat live target requires an active effect in its actual group");
        auto lease=std::make_shared<CombatActorRegistry::Lease>(actors.Retain(actor));auto* registry=&actors;
        effects.SetLiveTarget(effect,"T1",[registry,actor,lease]{
            (void)lease;
            if(registry->Kind(actor)==CombatActorKind::player){
                auto& player=registry->Player(actor);
                return player.HasModelChild()?player.Cache().Current().position:std::array<float,3>{};
            }
            auto& monster=registry->Monster(actor);
            return monster.HasModelChild()?monster.ModelBinding().View().position:std::array<float,3>{};
        });
    }
    Impl(CombatActorRegistry& a,EffectPlayback& e,pal4::NativeScriptEventRouter& r,ObjectMemory& m):actors(a),effects(e),router(r),memory(m),nil(m.Allocate(4)){
        try{router.ClaimTypedPayloadOwner(this,&attach_domain);}catch(...){(void)memory.Free(nil);throw;}
    }
    ~Impl(){try{for(auto& [id,entry]:entries){(void)id;entry->ClearEffects();}entries.clear();router.ReleaseTypedPayloadOwner(this);(void)memory.Free(nil);}catch(...){std::terminate();}}
    Entry& Get(std::uint32_t actor,std::uint32_t image){
        (void)actors.Kind(actor);if(!image || image>UINT32_MAX-4096u)throw std::invalid_argument("Combat attachment actor image");
        auto it=entries.find(actor);if(it!=entries.end()){Require(it->second->image==image,"Combat attachment actor image changed");return *it->second;}
        for(const auto& [id,entry]:entries){(void)id;Require(entry->image!=image,"Combat attachment actor images alias");}
        return *entries.emplace(actor,std::make_unique<Entry>(*this,actor,image)).first->second;
    }
    void Emit(std::uint32_t actor,std::uint32_t image,pal4::ActorEffectHandle h){
        auto lease=actors.Retain(actor);const auto payload=memory.Allocate(12);
        struct Guard{Impl& self;std::uint32_t token;~Guard(){self.events.erase(token);(void)self.memory.Free(token);}} guard{*this,payload};
        struct Record final:pal4::IActorFacetEventRecordRuntime {
            ObjectMemory& memory;explicit Record(ObjectMemory& value):memory(value){}
            std::uint32_t ReadWord(std::uint32_t address)override{return memory.ReadDword(address);}
            void WriteWord(std::uint32_t address,std::uint32_t value)override{memory.WriteDword(address,value);}
            void ResetTemporaryHandle(std::uint32_t& id,std::uint32_t& group)override{
                EffectPlayback::Handle temporary{id,group};pal4::EffectHandle::ResetThunk(temporary);id=temporary.id;group=temporary.system;
            }
        } record(memory);
        (void)pal4::ActorFacetEventRecord::ConstructWithEffectHandle(payload,image,h.id,h.owner,record);
        events.emplace(payload,CombatActorAttachedEffect{actor,h.id,h.owner});(void)router.DispatchTyped("ae_attach_effect",payload,this);
    }
};
CombatActorEffectOwner::CombatActorEffectOwner(CombatActorRegistry& a,EffectPlayback& e,pal4::NativeScriptEventRouter& r,ObjectMemory& m):impl_(std::make_unique<Impl>(a,e,r,m)){}
CombatActorEffectOwner::~CombatActorEffectOwner()=default;
pal4::IActorManagerEffectSetupRuntime& CombatActorEffectOwner::Setup(std::uint32_t actor,std::uint32_t image){return impl_->Get(actor,image).setup;}
void CombatActorEffectOwner::MarkSkillChanged(std::uint32_t actor){
    auto& entry=*impl_->entries.at(actor);
    entry.WriteByte(entry.image+892u,1u);
}
void CombatActorEffectOwner::ReplaceDynamicSkill(std::uint32_t actor,std::int32_t key,
                                                 std::string_view resource,std::string_view hook){
    ReleaseDynamicSkill(actor,key);
    if(resource.empty())return;
    auto& entry=*impl_->entries.at(actor);
    auto handle=Handle(entry.Create(resource,hook));
    if(!impl_->effects.Contains(handle))return;
    try{RegisterDynamic(actor,key,handle.id,handle.system);}
    catch(...){entry.Release(handle,true);throw;}
}
void CombatActorEffectOwner::ReleaseDynamicSkill(std::uint32_t actor,std::int32_t key){
    // Roster retirement releases the effect group before removing the
    // remaining skill records. Do not recreate an already retired owner.
    const auto owner=impl_->entries.find(actor);
    if(owner==impl_->entries.end())return;
    auto& e=*owner->second;
    const auto it=e.dynamic.find(key);
    if(it==e.dynamic.end())return;
    const auto node=it->second;
    e.ResetDynamicEffect(node+16u);
    e.EraseTreeNode(e.image+836u,node);
}
bool CombatActorEffectOwner::Uses(const CombatActorRegistry& actors)const noexcept{return &impl_->actors==&actors;}
pal4::IActorManagerEffectCleanupRuntime& CombatActorEffectOwner::Cleanup(std::uint32_t actor,std::uint32_t image){return impl_->Get(actor,image).cleanup;}
pal4::ActorEffectHandle CombatActorEffectOwner::CreateNamed(std::uint32_t actor,std::uint32_t image,std::string_view resource,std::string_view hook){return impl_->Get(actor,image).Create(resource,hook);}
pal4::ActorEffectHandle CombatActorEffectOwner::CreateNamedForRegistered(std::uint32_t actor,std::string_view resource,std::string_view hook){auto& p=*impl_;(void)p.actors.Kind(actor);const auto it=p.entries.find(actor);if(it==p.entries.end())throw std::logic_error("Combat actor attachment entry is not initialized");return it->second->Create(resource,hook); }
void CombatActorEffectOwner::BindLiveTarget(std::uint32_t actor,std::uint32_t effect,std::uint32_t group){impl_->BindTarget(actor,{effect,group});}
void CombatActorEffectOwner::SyncAttachments(){for(auto& [id,entry]:impl_->entries){(void)id;entry->Sync();}}
void CombatActorEffectOwner::ClearOwnedEffects(){Require(impl_->events.empty(),"Combat attachments are dispatching");for(auto& [id,entry]:impl_->entries){(void)id;entry->ClearEffects();}}
void CombatActorEffectOwner::RetireAll(){
    Require(impl_->events.empty(),"Combat attachments are dispatching");
    for(const auto& [id,entry]:impl_->entries){(void)id;for(const auto h:entry->handles)Require(!impl_->effects.Contains(h),"live Combat attachment during retirement");for(const auto& hook:entry->hooks)Require(!impl_->effects.Contains(hook.handle),"live Combat hook during retirement");for(const auto& [key,node]:entry->dynamic){(void)key;Require(!impl_->effects.Contains({impl_->memory.ReadDword(node+16u),impl_->memory.ReadDword(node+20u)}),"live Combat dynamic effect during retirement");}}
    impl_->entries.clear();
}
bool CombatActorEffectOwner::OwnsAttachPayload(std::uint32_t token) const noexcept{return impl_->router.CurrentTypedPayloadOwner()==impl_.get() && impl_->events.contains(token);}
CombatActorAttachedEffect CombatActorEffectOwner::AttachPayload(std::uint32_t token) const{if(!OwnsAttachPayload(token))throw std::out_of_range("foreign or expired Combat attachment event");return impl_->events.at(token);}
void CombatActorEffectOwner::RegisterDynamic(std::uint32_t actor,std::int32_t key,std::uint32_t effect,std::uint32_t group){
    auto& entry=*impl_->entries.at(actor);Require(group==impl_->effects.GroupToken() && impl_->effects.Contains({effect,group}),"foreign Combat dynamic effect");
    Require(!entry.dynamic.contains(key),"Combat dynamic effect key already registered");const auto node=impl_->memory.Allocate(24);
    try{impl_->memory.WriteDword(node+16u,effect);impl_->memory.WriteDword(node+20u,group);entry.dynamic.emplace(key,node);}catch(...){(void)impl_->memory.Free(node);throw;}
}
}
