#include "core/characters/monster_scene_runtime.h"
#include "core/base/frame_profile.h"

#include <stdexcept>
#include <cmath>
#include <set>
#include <utility>

namespace pal4::portable {

MonsterSceneRuntime::MonsterSceneRuntime(std::uint64_t generation,
    std::shared_ptr<ArenaSource> source,
    std::span<const SceneMonster> monsters,
    std::span<const ScenePath> paths,
    MonsterMovementWorld::Random random,
    MonsterMovementLimits limits,MonsterPoseConsumerFactory pose_factory,MonsterRootConsumerFactory root_factory) {
    resources_ = std::make_unique<MonsterSceneResources>(generation,
        std::move(source), monsters, paths,std::move(pose_factory),std::move(root_factory));
    world_ = std::make_unique<MonsterMovementWorld>(generation,
        resources_->Paths(), std::move(random), limits);
    movement_ = std::make_unique<MonsterMovement>(*world_);
}

MonsterSceneRuntime::~MonsterSceneRuntime() = default;

bool MonsterSceneRuntime::Closed() const noexcept {
    return !resources_ && !world_ && !movement_ && !actors_;
}

void MonsterSceneRuntime::RequireOpen() const {
    if (Closed()) throw std::logic_error("monster scene runtime is closed");
}

MonsterSceneResources& MonsterSceneRuntime::Resources() {
    RequireOpen();
    return *resources_;
}

SceneMonsterInstances& MonsterSceneRuntime::Monsters() {
    return Resources().Monsters();
}

MonsterMovementWorld& MonsterSceneRuntime::World() {
    RequireOpen();
    return *world_;
}

MonsterMovement& MonsterSceneRuntime::Movement() {
    RequireOpen();
    return *movement_;
}

bool MonsterSceneRuntime::ActorsBound() const noexcept {
    return actors_ && !actors_closed_ && !actors_->Closed();
}

bool MonsterSceneRuntime::Failed() const noexcept {
    return failed_ || (actors_ && actors_->Failed());
}

std::size_t MonsterSceneRuntime::ActorCount() const noexcept {
    return ActorsBound() ? actors_->Size() : 0;
}

MonsterSceneActor& MonsterSceneRuntime::Actor(std::size_t index) {
    RequireOpen();
    if(!ActorsBound())throw std::logic_error("monster scene actors are not bound");
    return actors_->At(index);
}

MonsterSceneActor* MonsterSceneRuntime::FindActor(std::string_view name) {
    RequireOpen();
    if(!ActorsBound())throw std::logic_error("monster scene actors are not bound");
    const auto handle=Monsters().Find(name);
    if(!handle)return nullptr;
    for(std::size_t i=0;i<ActorCount();++i)
        if(Actor(i).Handle()==*handle)return &Actor(i);
    throw std::logic_error("monster record has no live actor owner");
}

void MonsterSceneRuntime::AdoptActors(std::vector<std::unique_ptr<MonsterSceneActor>> actors,
    MonsterSceneFrame::Obstacles obstacles) {
    RequireOpen();
    if(actors_ || actors_closed_)throw std::logic_error("monster scene actors already closed or bound");
    const auto order=Monsters().OriginalTraversalOrder();
    for(const auto& actor:actors) {
        if(!actor)throw std::invalid_argument("monster actor set contains a null owner");
        if(!actor->UsesInstances(Monsters()))
            throw std::invalid_argument("monster actor belongs to another instance owner");
    }
    if(actors.size()!=order.size())throw std::invalid_argument("monster actor set is incomplete");
    for(std::size_t i=0;i<order.size();++i) {
        if(actors[i]->Handle()!=Monsters().Handle(order[i]))
            throw std::invalid_argument("monster actors are not in original MST traversal order");
    }
    if(chase_disabled_)
        for(auto& actor:actors)actor->Frame().SetChaseDisabled(true);
    actors_=std::make_unique<MonsterSceneActors>(*world_,*movement_,std::move(obstacles),std::move(actors));
}

void MonsterSceneRuntime::Advance(float elapsed,std::uint32_t argument) {
    RequireOpen();
    if(failed_)throw std::logic_error("monster scene runtime failed");
    if(!ActorsBound())throw std::logic_error("monster scene actors are not bound");
    try {
        actors_->Advance(elapsed,argument);
        if(lifecycle_){
            profile::Scope timing("monsters.lifecycle");
            lifecycle_->Advance(elapsed);
        }
    } catch(...) {
        failed_=true;
        throw;
    }
}

void MonsterSceneRuntime::AdvanceEmpty(float elapsed) {
    RequireOpen();
    if(!ActorsBound() || ActorCount()!=0 || Monsters().Size()!=0 || lifecycle_ || World().Stats().helpers!=0)
        throw std::logic_error("empty monster frame requires no world consumers");
    Advance(elapsed,0);
}

void MonsterSceneRuntime::BindLifecycle(IMonsterSceneLifecycle& owner){
    if(!ActorsBound() || lifecycle_)throw std::logic_error("monster lifecycle binding order");
    lifecycle_=&owner;
}
void MonsterSceneRuntime::UnbindLifecycle(IMonsterSceneLifecycle& owner){
    if(lifecycle_!=&owner)throw std::logic_error("monster lifecycle ownership changed");
    lifecycle_=nullptr;
}

void MonsterSceneRuntime::CreateActors(const MonsterSceneActorBindings& bindings) {
    RequireOpen();
    if(actors_ || actors_closed_ || orientation_)
        throw std::logic_error("monster scene actors already closed or bound");
    if((!bindings.identity_domain && !bindings.tokens) || !bindings.manager_radius || !bindings.identifiers ||
       !bindings.collision || !bindings.obstacles)
        throw std::invalid_argument("monster actor production services are incomplete");
    auto orientation=std::make_unique<MonsterOrientation>(*world_,Monsters(),bindings.ground,bindings.orientation_caches);
    std::vector<std::unique_ptr<MonsterSceneActor>> actors;
    const auto order=Monsters().OriginalTraversalOrder();actors.reserve(order.size());
    std::set<std::uint32_t> managers,clumps;
    for(const auto index:order) {
        const auto handle=Monsters().Handle(index);
        if(bindings.identity_domain){
            auto radius=bindings.manager_radius;
            actors.push_back(std::make_unique<MonsterSceneActor>(*world_,Monsters(),handle,*orientation,
                [radius,handle]{return radius(handle);},bindings.identifiers,bindings.actor_package,
                *bindings.identity_domain,1,0,bindings.floor,bindings.collision_mesh,bindings.collision,bindings.scene_services));
            continue;
        }
        const auto tokens=bindings.tokens(handle);
        if(!tokens.manager || !tokens.clump || !managers.insert(tokens.manager).second || !clumps.insert(tokens.clump).second)
            throw std::invalid_argument("monster actor tokens are zero or duplicated");
        auto radius=bindings.manager_radius;
        actors.push_back(std::make_unique<MonsterSceneActor>(*world_,Monsters(),handle,*orientation,
            [radius,handle]{return radius(handle);},bindings.identifiers,bindings.actor_package,
            tokens.manager,tokens.clump,tokens.mode,tokens.extra,bindings.floor,bindings.collision_mesh,
            bindings.collision,bindings.scene_services));
    }
    AdoptActors(std::move(actors),bindings.obstacles);
    orientation_=std::move(orientation);
}
void MonsterSceneRuntime::SetChaseDisabled(bool disabled) {
    RequireOpen();
    if(chase_disabled_==disabled)return;
    if(ActorsBound())
        for(std::size_t i=0;i<actors_->Size();++i)
            actors_->At(i).Frame().SetChaseDisabled(disabled);
    chase_disabled_=disabled;
}
void MonsterSceneRuntime::SetPursuitStopped(bool stopped,float elapsed) {
    RequireOpen();
    if(Failed() || !ActorsBound())throw std::logic_error("monster scene control owner is not bound or has failed");
    if(!std::isfinite(elapsed) || elapsed<0)throw std::invalid_argument("invalid monster control time");
    try{actors_->SetPursuitStopped(stopped,elapsed);}catch(...){failed_=true;throw;}
}
MonsterSceneRenderResult MonsterSceneRuntime::Render(std::uint32_t camera,IMonsterSceneRenderServices& services){
    RequireOpen();
    if(!camera)throw std::invalid_argument("monster scene render requires a camera");
    if(!ActorsBound() || Failed())throw std::logic_error("monster scene render owner is not bound or has failed");
    try{return actors_->Render(camera,services);}catch(...){failed_=true;throw;}
}

void MonsterSceneRuntime::CloseActors() {
    RequireOpen();
    if(lifecycle_)throw std::logic_error("unbind monster lifecycle before actors");
    if(!actors_) {
        if(world_->Stats().helpers!=0)
            throw std::logic_error("monster scene runtime still has unowned helpers");
        actors_closed_=true;
        return;
    }
    actors_->Close();
    if(world_->Stats().helpers!=0)
        throw std::logic_error("monster scene runtime still has helpers after actor close");
    actors_.reset();
    orientation_.reset();
    actors_closed_=true;
}

void MonsterSceneRuntime::Close() {
    if (Closed()) return;
    CloseActors();
    if (world_->Stats().helpers != 0)
        throw std::logic_error("monster scene runtime still has borrowed helpers");
    world_->Close();
    movement_.reset();
    world_.reset();
    resources_.reset();
}

} // namespace pal4::portable
