#include "core/characters/monster_scene_actor.h"
#include "core/characters/actor_resource_initialization.h"
#include "core/objects/base_object_activity.h"
#include "core/objects/base_object_callback_data.h"
#include "core/resources/game_resource_manager.h"
#include <algorithm>
#include <bit>
#include <exception>
#include <stdexcept>
#include <utility>

namespace pal4::portable {
struct MonsterSceneActor::Impl {
    Impl(MonsterMovementWorld& value,SceneMonsterInstances& instances,SceneMonsterHandle h,std::uint32_t token)
        :world(value),actors(&instances),actor(h),manager(token),owned_storage(std::make_unique<ObjectMemory>()),storage(*owned_storage){}
    Impl(MonsterMovementWorld& value,SceneMonsterInstances& instances,SceneMonsterHandle h,IMonsterActorIdentityDomain& identities)
        :world(value),actors(&instances),actor(h),owned_storage(std::make_unique<ObjectMemory>(identities.Memory(),SharedObjectMemoryTag{})),storage(*owned_storage),identity(&identities){}
    MonsterMovementWorld& world;
    SceneMonsterInstances* actors;
    SceneMonsterHandle actor;std::uint32_t manager{};
    std::unique_ptr<ObjectMemory> owned_storage;
    ObjectMemory& storage;
    MonsterBehaviorManagerState state{};
    IMonsterActorIdentityDomain* identity{};
    BinaryXmlNode memory;
    std::uint32_t label_token{};std::size_t label_size{};
    std::unique_ptr<MonsterMovementBehavior> behavior;
    std::unique_ptr<ActorResourceFrame> resource;
    std::unique_ptr<MonsterBaseMotion> motion;
    std::unique_ptr<MonsterPursuitFrame> frame;
    std::unique_ptr<MonsterEncounterStorage> encounter;
    const bool* scene_close_allowed{};
    bool closed{},rendering{};
    ~Impl(){try{Close();}catch(...) {}}
    void Close(){
        if(closed)return;
        if(rendering || (scene_close_allowed && !*scene_close_allowed) || world.InGridFrame() || (frame && frame->Busy()) || (motion && motion->Busy()) || (behavior && behavior->IsBusy()))
            throw std::logic_error("monster actor close during active frame");
        std::exception_ptr error;
        frame.reset();
        if(motion){
            try{if(!motion->Close())throw std::logic_error("monster animation binding was replaced");}catch(...){error=std::current_exception();}
            motion.reset();
        }
        resource.reset();
        if(encounter){try{encounter->Close();}catch(...){if(!error)error=std::current_exception();}encounter.reset();}
        if(behavior){try{behavior->Close();}catch(...){if(!error)error=std::current_exception();}behavior.reset();}
        closed=true;
        if(owned_storage && storage.OwnedAllocationCount() && !error)error=std::make_exception_ptr(std::logic_error("monster object allocations remain"));
        if(identity && manager){try{identity->Unbind(manager);}catch(...){if(!error)error=std::current_exception();}manager=0;}
        if(error)std::rethrow_exception(error);
    }
    void RequireOpen() const {if(closed || !frame)throw std::logic_error("monster scene actor is closed");}
};
MonsterSceneActor::MonsterSceneActor(MonsterMovementWorld& world,SceneMonsterInstances& actors,SceneMonsterHandle actor,
    MonsterOrientation& orientation,MonsterMovementBehavior::Radius radius,MonsterMovementBehavior::Identifier identifiers,
    PackageReader& package,std::uint32_t manager,std::uint32_t clump,std::uint32_t mode,std::uint32_t extra,
    CollisionSurface& floor,const CollisionMesh& mesh,MovementCollisionQuery collision,IMonsterPursuitSceneServices& services)
    :impl_(std::make_unique<Impl>(world,actors,actor,manager)) {
    Initialize(orientation,std::move(radius),std::move(identifiers),package,clump,mode,extra,floor,mesh,std::move(collision),services);
}
MonsterSceneActor::MonsterSceneActor(MonsterMovementWorld& world,SceneMonsterInstances& actors,SceneMonsterHandle actor,
    MonsterOrientation& orientation,MonsterMovementBehavior::Radius radius,MonsterMovementBehavior::Identifier identifiers,
    PackageReader& package,IMonsterActorIdentityDomain& identity,std::uint32_t mode,std::uint32_t extra,
    CollisionSurface& floor,const CollisionMesh& mesh,MovementCollisionQuery collision,IMonsterPursuitSceneServices& services)
    :impl_(std::make_unique<Impl>(world,actors,actor,identity)) {
    const auto tokens=identity.Bind(actor,impl_->state);impl_->manager=tokens.manager;
    Initialize(orientation,std::move(radius),std::move(identifiers),package,tokens.clump,mode,extra,floor,mesh,std::move(collision),services);
}
void MonsterSceneActor::Initialize(MonsterOrientation& orientation,MonsterMovementBehavior::Radius radius,
    MonsterMovementBehavior::Identifier identifiers,PackageReader& package,std::uint32_t clump,std::uint32_t mode,std::uint32_t extra,
    CollisionSurface& floor,const CollisionMesh& mesh,MovementCollisionQuery collision,IMonsterPursuitSceneServices& services) {
    auto& s=*impl_;
    auto& world=s.world;auto& actors=*s.actors;const auto actor=s.actor;const auto manager=s.manager;
    s.behavior=std::make_unique<MonsterMovementBehavior>(world,actors,actor,s.memory,orientation,std::move(radius),std::move(identifiers),s.state,manager,s.storage,MonsterBehaviorPreparation::Component);
    BindConstructedActorResource(actors,actor,s.state,manager,clump,mode,extra,package,
        s.identity?s.identity->Frame(clump,actor):0);
    const auto& name=actors.Source(actor).name;
    if(s.state.words[1])throw std::logic_error("monster label already bound");
    s.label_size=name.size();s.label_token=s.storage.Allocate(static_cast<std::uint32_t>(name.size()+1));s.state.words[1]=s.label_token;
    for(std::size_t i=0;i<name.size();++i)s.storage.WriteByte(s.label_token+static_cast<std::uint32_t>(i),static_cast<std::uint8_t>(name[i]));
    s.resource=std::make_unique<ActorResourceFrame>(actors,actor,s.state,package);
    const auto height=std::bit_cast<float>(s.state.words[0xdc/4]);
    s.motion=std::make_unique<MonsterBaseMotion>(actors,actor,s.state,manager,floor,height,std::move(collision),[&s](auto& state,float dt){(void)s.resource->Update(state,dt);},&s.storage);
    s.behavior->InitializeComponent(*s.motion);
    s.encounter=std::make_unique<MonsterEncounterStorage>(s.state,s.storage);
    s.frame=std::make_unique<MonsterPursuitFrame>(actors,actor,s.state,manager,s.behavior->SourceToken(),s.behavior->BehaviorChildToken(),*s.behavior,*s.motion,floor,mesh,services);
}
MonsterSceneActor::~MonsterSceneActor()=default;
MonsterBehaviorManagerState& MonsterSceneActor::State(){impl_->RequireOpen();return impl_->state;}
MonsterMovementBehavior& MonsterSceneActor::Behavior(){impl_->RequireOpen();return *impl_->behavior;}
MonsterBaseMotion& MonsterSceneActor::Motion(){impl_->RequireOpen();return *impl_->motion;}
MonsterPursuitFrame& MonsterSceneActor::Frame(){impl_->RequireOpen();return *impl_->frame;}
MonsterEncounterStorage& MonsterSceneActor::Encounter(){impl_->RequireOpen();return *impl_->encounter;}
std::uint32_t MonsterSceneActor::EnterPursuit(std::uint32_t target){
    auto& s=*impl_;s.RequireOpen();
    if(s.rendering || s.frame->Busy() || s.motion->Busy())throw std::logic_error("monster pursuit entry during actor activity");
    // Nearby allies can also be recruited directly, without a proximity check.
    if(s.frame->ChaseDisabled())return 0u;
    return s.behavior->EnterPursuit(s.state,s.manager,target,s.storage,[&s](auto record){return s.encounter->ReleaseHistoryRecord(record);});
}
std::uint32_t MonsterSceneActor::ManagerToken() const noexcept{return impl_->manager;}
std::uint32_t MonsterSceneActor::CleanupSceneBehavior(){
    auto& s=*impl_;s.RequireOpen();
    if(s.rendering||s.frame->Busy()||s.motion->Busy())throw std::logic_error("monster cleanup during actor activity");
    return s.behavior->CleanupSceneBehavior(s.storage,[&s](auto record){return s.encounter->ReleaseHistoryRecord(record);});
}
std::string_view MonsterSceneActor::AnimationName() const{
    impl_->RequireOpen();
    if(impl_->rendering||impl_->frame->Busy()||impl_->motion->Busy()||impl_->behavior->IsBusy())
        throw std::logic_error("monster animation query during actor activity");
    return impl_->actors->Action(impl_->actor);
}
bool MonsterSceneActor::SelectAnimation(std::string_view name){
    auto& s=*impl_;s.RequireOpen();
    if(s.rendering||s.world.InGridFrame()||s.frame->Busy()||s.motion->Busy()||s.behavior->IsBusy())
        throw std::logic_error("monster animation selection during actor activity");
    return s.actors->SelectAction(s.actor,name);
}
void MonsterSceneActor::RestartAnimation(){
    auto& s=*impl_;s.RequireOpen();
    if(s.rendering||s.world.InGridFrame()||s.frame->Busy()||s.motion->Busy()||s.behavior->IsBusy())
        throw std::logic_error("monster animation restart during actor activity");
    s.actors->Playback(s.actor).SetRestart(true);
}
std::uint32_t MonsterSceneActor::RestartAnimationFlag() const{
    impl_->RequireOpen();
    if(impl_->rendering||impl_->world.InGridFrame()||impl_->frame->Busy()||impl_->motion->Busy()||impl_->behavior->IsBusy())
        throw std::logic_error("monster animation restart flag query during actor activity");
    return impl_->actors->Playback(impl_->actor).RestartFlag();
}
void MonsterSceneActor::SetRestartAnimationFlag(std::uint32_t value){
    auto& s=*impl_;s.RequireOpen();
    if(s.rendering||s.world.InGridFrame()||s.frame->Busy()||s.motion->Busy()||s.behavior->IsBusy())
        throw std::logic_error("monster animation restart flag mutation during actor activity");
    s.actors->Playback(s.actor).SetRestartFlagBits(value);
}
std::uint32_t MonsterSceneActor::ReplaceBehaviorComponent(std::uint32_t source,
                                                          bool dispatch_fields){
    auto& s=*impl_;s.RequireOpen();
    if(s.rendering||s.world.InGridFrame()||s.frame->Busy()||s.motion->Busy()||s.behavior->IsBusy())
        throw std::logic_error("monster component replacement during actor activity");
    return s.behavior->ReplaceComponent(source,dispatch_fields,[&s](auto record){
        return s.encounter->ReleaseHistoryRecord(record);
    });
}
SceneMonsterHandle MonsterSceneActor::Handle() const noexcept{return impl_->actor;}
bool MonsterSceneActor::UsesInstances(const SceneMonsterInstances& actors) const noexcept{return impl_->actors==&actors;}
std::string MonsterSceneActor::Label() const{
    impl_->RequireOpen();
    if(!impl_->label_token || impl_->state.words[1]!=impl_->label_token)throw std::logic_error("monster label ownership changed");
    std::string value(impl_->label_size,'\0');
    for(std::size_t i=0;i<value.size();++i)value[i]=static_cast<char>(impl_->storage.ReadByte(impl_->label_token+static_cast<std::uint32_t>(i)));
    return value;
}
MonsterSceneRenderResult MonsterSceneActor::Render(std::uint32_t camera,IMonsterSceneRenderServices& services){
    auto& s=*impl_;s.RequireOpen();
    if(!camera || s.rendering || s.world.InGridFrame() || s.frame->Busy() || s.motion->Busy() || s.behavior->IsBusy())
        throw std::logic_error("monster scene render is not ready");
    s.rendering=true;struct Guard{bool& busy;~Guard(){busy=false;}} guard{s.rendering};
    struct Runtime final:IBaseObjectActivityRuntime,GameResourceManagerRuntimeStub,ICollisionActorCallbackRuntime {
        Impl& owner;IMonsterSceneRenderServices& services;BaseObjectState base;MonsterSceneRenderResult result;
        Runtime(Impl& o,IMonsterSceneRenderServices& v):owner(o),services(v){Reload();}
        void Reload(){std::copy_n(owner.state.words.begin(),base.words.size(),base.words.begin());}
        void Publish(){std::copy(base.words.begin(),base.words.end(),owner.state.words.begin());}
        bool FrustumTestSphere(std::uint32_t camera,std::uint32_t* sphere) override{
            std::array<float,4> value{};for(unsigned i=0;i<4;++i)value[i]=std::bit_cast<float>(sphere[i]);
            return services.FrustumTestSphere(owner.actor,camera,value);
        }
        void RenderClumpRaw(std::uint32_t clump) override{
            if(clump!=owner.state.words[5])throw std::logic_error("monster render body identity changed");
            services.DrawClump(owner.actor,clump);
        }
        bool RenderClump(BaseObjectState& state,std::uint32_t camera) override{
            if(&state!=&base)throw std::logic_error("monster render image mismatch");
            ++result.active_objects;
            GameResourceManager resource;std::copy_n(base.words.begin(),resource.words.size(),resource.words.begin());
            const bool passed=resource.RenderClump(camera,*this);base.words[7]=resource.words[7];
            result.render_successes+=passed;result.visible_objects+=passed && resource.words[6]!=0;
            return passed;
        }
        void ProcessAnimation(BaseObjectState& state,std::uint32_t offset,std::uint32_t camera) override{
            if(&state!=&base || offset!=0x170)throw std::logic_error("monster render animation slot mismatch");
            Publish();try{result.animation_calls+=owner.actors->Playback(owner.actor).ProcessRenderAnimation(camera);}
            catch(...){Reload();throw;}Reload();
        }
        std::uint32_t UpdateCharacter(BaseObjectState& state,std::uint32_t offset,std::uint32_t object) override{
            if(&state!=&base || offset!=0x564 || object!=owner.manager)throw std::logic_error("monster render collision slot mismatch");
            Publish();CollisionActorState collision;std::copy_n(base.words.begin()+0x564/4,collision.words.size(),collision.words.begin());
            ++result.character_updates;
            try{const auto value=CollisionActor::DispatchCallbacks(collision,object+offset,object,*this);Reload();return value;}
            catch(...){Reload();throw;}
        }
        void Output(std::uint32_t callback,std::uint32_t to,std::uint32_t from,std::uint32_t parent) override{
            if(callback!=0x7e1840 || parent!=owner.manager || to!=parent+0x564+132 || from!=parent+0x564+120)
                throw std::invalid_argument("foreign monster output callback");
            // The original 7E1840 body is exactly RET. Only this identified
            // callback has no side effects; unknown callbacks remain errors.
        }
        void Path(std::uint32_t callback,std::uint32_t path,std::uint32_t parent) override{
            if(callback!=0x444320 || parent!=owner.manager || path!=parent+0x564+44)
                throw std::invalid_argument("foreign monster path callback");
            (void)BaseObjectCallbackData::SetProperty1544(base,parent,path);Publish();
        }
        std::uint32_t Move(std::uint32_t callback,std::uint32_t position,std::uint32_t point,std::uint32_t parent) override{
            if(callback!=0x444330 || parent!=owner.manager || position!=parent+0x564+12 ||
               point!=owner.state.words[(0x564+23*4)/4]+8)
                throw std::invalid_argument("foreign monster movement callback");
            BaseObjectCallbackRecord record;
            std::copy_n(owner.state.words.begin(),record.words.size(),record.words.begin());
            const auto vector=[&](std::uint32_t address){
                if(address==position)return BaseObjectVector3{
                    std::bit_cast<float>(owner.state.words[(0x564+12)/4]),
                    std::bit_cast<float>(owner.state.words[(0x564+16)/4]),
                    std::bit_cast<float>(owner.state.words[(0x564+20)/4])};
                return BaseObjectVector3{std::bit_cast<float>(owner.storage.ReadDword(address)),
                    std::bit_cast<float>(owner.storage.ReadDword(address+4)),
                    std::bit_cast<float>(owner.storage.ReadDword(address+8))};
            };
            const auto updated=BaseObjectCallbackData::SetPositionAndTransformData(record,parent,vector(position),vector(point));
            std::copy(record.words.begin(),record.words.end(),owner.state.words.begin());Reload();return updated;
        }
    } runtime(s,services);
    try{(void)BaseObjectActivity::UpdateState(runtime.base,s.manager,camera,runtime);runtime.Publish();return runtime.result;}
    catch(...){runtime.Publish();throw;}
}
void MonsterSceneActor::Close(){impl_->Close();}
bool MonsterSceneActor::CanAttachScene() const noexcept{return !impl_->closed && impl_->frame && !impl_->scene_close_allowed;}
void MonsterSceneActor::AttachScene(const bool* allow_close){
    impl_->RequireOpen();
    if(!allow_close || impl_->scene_close_allowed)throw std::logic_error("monster actor already belongs to a scene");
    impl_->motion->InitializeCollisionBinding();
    impl_->scene_close_allowed=allow_close;
}
}
