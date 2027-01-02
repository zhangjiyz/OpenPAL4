#pragma once
#include "core/combat/combat_model_binding.h"
#include "core/characters/actor_root_events.h"
#include "core/combat/combat_player_model_cache.h"
#include "core/combat/combat_player_model.h"
#include "core/combat/combat_monster_model.h"
#include "core/combat/combat_model_lifecycle.h"
#include "core/characters/actor_manager_actor_pool.h"
#include "core/characters/actor_manager_player_animation_cache.h"
#include "core/characters/actor_manager_player_stage_lifecycle.h"
#include "core/scripting/native_script_event_router.h"
#include "core/characters/actor_manager_combat_actor_binding.h"
#include "core/characters/actor_manager_combat_actor_events.h"
#include "core/combat/combat_global_strings.h"
#include "core/resources/resource_rotation_angle.h"
#include "core/characters/actor_animation_control.h"
#include "core/combat/native_skill_numeric.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <exception>
#include <map>
#include <stdexcept>
#include <utility>
#include <vector>

namespace pal4::portable {
struct CombatModelPool::Impl final : IActorManagerModelPoolRuntime {
    struct Child final:ICombatSceneModel {
        std::uint32_t token{},parent{};
        std::string name;
        Actor actor;
        std::unique_ptr<ActorPlayback> playback;
        std::array<float,3> position{};
        std::array<float,3> rotation{};
        std::array<float,3> scale{1.f,1.f,1.f};
        Matrix instance_transform{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
        ActorRootConsumer root_consumer;
        std::function<void(std::uint32_t)> material_consumer;
        std::function<void()> alpha_consumer;
        std::function<Matrix(std::array<float,3>)> position_consumer,rotation_consumer;
        std::function<Matrix(std::array<float,3>)> scale_consumer;
        std::function<ActorRenderer&()> renderer_consumer;
        std::uint32_t material_rgba{0xffffffffu};
        CombatModelCamera camera;
        std::unique_ptr<ICombatChildResources> resources;
        ICombatModelScene* scene{};bool scene_busy{};
        CombatBoundModelView View() override{
            if(!parent || !playback)throw std::logic_error("Combat child is not associated");
            return {actor,*playback,parent,position,instance_transform,resources.get()};
        }
        ActorRenderer& Renderer() override{if(!renderer_consumer)throw std::logic_error("Combat model renderer unavailable");return renderer_consumer();}
        void EnterScene(ICombatModelScene& next) override{
            if(scene_busy || !parent)throw std::logic_error("Combat scene requires an associated idle child");
            if(scene && scene!=&next)throw std::logic_error("Combat child already belongs to another scene");
            struct Guard{bool& flag;~Guard(){flag=false;}} guard{scene_busy};scene_busy=true;
            auto* previous=scene;scene=&next;
            try{next.Activate(*this);if(!next.Contains(*this))throw std::logic_error("Combat scene did not publish ownership");}
            catch(...){if(!next.Contains(*this))scene=previous;throw;}
        }
        void DetachScene() override{
            if(scene_busy)throw std::logic_error("Combat scene detach reentered");
            struct Guard{bool& flag;~Guard(){flag=false;}} guard{scene_busy};scene_busy=true;
            if(scene){scene->Deactivate(*this);scene=nullptr;}
        }
        void RequireMutation() const override{
            if(!parent || scene_busy)throw std::logic_error("Combat child position requires an associated idle child");
            if(scene)scene->RequireMutation(*this);
        }
        void SetPosition(std::array<float,3> value) override{
            RequireMutation();
            if(position_consumer)instance_transform=position_consumer(value);
            else if(root_consumer)
                (void)RebuildActorRootFrame(root_consumer,value,rotation,scale);
            position=value;
        }
        void SetRotationDegrees(std::array<float,3> value) override{
            RequireMutation();
            for(auto& angle:value){
                if(!std::isfinite(angle))throw std::invalid_argument("nonfinite Combat model rotation");
                angle=pal4::NormalizeResourceRotationAngle(angle);
            }
            if(rotation_consumer)instance_transform=rotation_consumer(value);
            else if(root_consumer)(void)RebuildActorRootFrame(root_consumer,position,value,scale);
            rotation=value;
        }
        std::array<float,3> RotationDegrees() const noexcept override{return rotation;}
        void SetScale(std::array<float,3> value) override{
            RequireMutation();
            for(const auto component:value)if(!std::isfinite(component))throw std::invalid_argument("nonfinite Combat model scale");
            if(position_consumer){
                if(!scale_consumer)throw std::logic_error("Combat canonical model scaling is not bound");
                instance_transform=scale_consumer(value);
            }else if(root_consumer && (value[0]>0.f || value[1]>0.f || value[2]>0.f))
                (void)RebuildActorRootFrame(root_consumer,position,rotation,value);
            scale=value;
        }
        std::array<float,3> Scale() const noexcept override{return scale;}
        void SetMaterialColor(std::uint32_t value) override{
            RequireMutation();
            if(root_consumer && !material_consumer)throw std::logic_error("Combat renderer material consumer unavailable");
            if(material_consumer)material_consumer(value);
            ApplyCombatModelMaterial(actor,value);material_rgba=value;
        }
        void ResetAlphaAndQueue(float alpha) override{
            RequireMutation();
            if(!scene || !material_consumer || !alpha_consumer)
                throw std::logic_error("Combat alpha reset requires a bound body and queue");
            const bool left=resources && resources->HasHand(false);
            const bool right=resources && resources->HasHand(true);
            struct Runtime final:IActorAnimationControlRuntime {
                Child& child;bool left,right;Runtime(Child& value,bool l,bool r):child(value),left(l),right(r){}
                std::uint32_t ReadWord(std::uint32_t a)override{
                    if(a==0x1000u+20u)return 0x3000u;
                    if(a==0x1000u+644u)return left?0x4000u:0u;
                    if(a==0x1000u+1108u)return right?0x5000u:0u;
                    throw std::out_of_range("Combat alpha actor field");
                }
                std::int64_t FloatToInteger(float value)override{return TruncateSkillFloat(value);}
                void InvokeActorSlot24(std::uint32_t a,std::uint32_t color)override{
                    if(a==0x1000u)child.SetMaterialColor(color);
                    else if(a==0x1000u+624u && left)child.resources->SetHandMaterialColor(false,color);
                    else if(a==0x1000u+1088u && right)child.resources->SetHandMaterialColor(true,color);
                    else throw std::invalid_argument("Combat alpha actor");
                }
                std::uint32_t ProcessClumpAtomics(std::uint32_t clump,std::uint32_t queue)override{
                    if(queue!=0x2000u)throw std::invalid_argument("Combat alpha queue");
                    if(clump==0x3000u)child.alpha_consumer();
                    else if(clump==0x4000u && left)child.resources->RefreshHandAlphaBindings(false);
                    else if(clump==0x5000u && right)child.resources->RefreshHandAlphaBindings(true);
                    else throw std::invalid_argument("Combat alpha clump");
                    return clump;
                }
                void RenderCamera(std::uint32_t,std::uint32_t)override{throw std::logic_error("Combat alpha camera unavailable");}
                void CleanupCamera(std::uint32_t)override{throw std::logic_error("Combat alpha camera cleanup unavailable");}
            } runtime(*this,left,right);
            (void)ActorAnimationControl::SetAlpha(0x1000u,alpha,0x2000u,runtime);
        }
        void RequireSceneMutation() const{if(scene)scene->RequireMutation(*this);}
        ICombatChildResources* Resources() noexcept override{return resources.get();}
        void AdoptResources(std::unique_ptr<ICombatChildResources> value) override{
            RequireMutation();
            if(!value || resources)throw std::logic_error("Combat child resources already owned or invalid");
            resources=std::move(value);
        }
    };
    std::shared_ptr<ArenaSource> source;
    ICombatModelLifecycle& lifecycle;
    CombatActorRenderBindingFactory render_bindings;
    std::vector<std::unique_ptr<Child>> cache;
    std::unique_ptr<Child> outgoing;
    std::unique_ptr<Child>* incoming{};
    std::uint32_t next{1};bool busy{};
    Impl(std::shared_ptr<ArenaSource> s,ICombatModelLifecycle& l,
         CombatActorRenderBindingFactory bindings={})
        :source(std::move(s)),lifecycle(l),render_bindings(std::move(bindings)){
        if(!source)throw std::invalid_argument("Combat model pool requires resources");
        cache.reserve(12);
    }
    bool CombatInactive() override{return lifecycle.CombatInactive();}
    std::size_t CachedCount() override{return cache.size();}
    std::string CachedName(std::size_t i) override{return cache.at(i)->name;}
    std::uint32_t ExtractCached(std::size_t i) override{
        outgoing=std::move(cache.at(i));cache.erase(cache.begin()+i);return outgoing->token;
    }
    static std::optional<std::vector<std::uint8_t>> ReadAnimationMember(ArenaSource& source,std::string_view member);
    std::uint32_t CreateModel(std::string_view value) override{
        if(!next)throw std::overflow_error("Combat model token space exhausted");
        auto child=std::make_unique<Child>();child->token=next++;child->name=value;
        child->scale_consumer=[this,owner=child.get()](std::array<float,3> scale){return lifecycle.SetScale(owner->actor,scale);};
        child->renderer_consumer=[this,owner=child.get()]()->ActorRenderer&{return lifecycle.Renderer(owner->actor);};
        const auto directory="gamedata\\PALActor\\"+child->name+"\\";
        child->actor=source->ReadOriginalActorResource(directory,child->name,{},true);
        PrepareActorInstanceRoot(child->actor);
        CombatActorRenderConsumers consumers;
        if(render_bindings){
            consumers=render_bindings(child->actor);
            if(!consumers.animation || !consumers.root)
                throw std::logic_error("Combat renderer must bind original animation and root consumers");
            auto* owner=child.get();
            child->material_consumer=std::move(consumers.material);
            child->alpha_consumer=std::move(consumers.refresh_alpha);
            child->position_consumer=std::move(consumers.position);
            child->rotation_consumer=std::move(consumers.rotation);
            if(bool(child->position_consumer)!=bool(child->rotation_consumer))
                throw std::logic_error("Combat canonical root consumers are incomplete");
            child->root_consumer=[owner,consume=std::move(consumers.root)](const ActorRootEvent& event){
                const auto transform=consume(event);
                owner->instance_transform=transform;
                return transform;
            };
        }
        child->playback=std::make_unique<ActorPlayback>(child->actor,child->name,[s=source](std::string_view member){
            return ReadAnimationMember(*s,member);
        },ActorMessageCallback{},false,ActorClipLoader{},std::move(consumers.animation));
        outgoing=std::move(child);return outgoing->token;
    }
    void DeactivateModel(std::uint32_t token,std::uint32_t) override{
        if(!incoming || !*incoming || (*incoming)->token!=token)throw std::logic_error("Combat model owner mismatch");
        (*incoming)->DetachScene();
        if((*incoming)->resources)(*incoming)->resources->Deactivate();
        lifecycle.Deactivate((*incoming)->actor,*(*incoming)->playback,(*incoming)->parent);
        (*incoming)->parent=0;
    }
    void EvictOldest() override{if(cache.front()->resources)cache.front()->resources->Close();cache.erase(cache.begin());}
    void AppendModel(std::uint32_t token) override{
        if(!incoming || !*incoming || (*incoming)->token!=token)throw std::logic_error("Combat pool return mismatch");
        cache.push_back(std::move(*incoming));
    }
    std::unique_ptr<Child> Take(std::string_view name){
        if(busy)throw std::logic_error("Combat model pool reentered");
        struct Guard{bool& busy;~Guard(){busy=false;}} guard{busy};busy=true;
        (void)ActorManagerActorPool::TakeOrCreate(name,*this);return std::move(outgoing);
    }
    void Return(std::unique_ptr<Child>& child){
        if(busy)throw std::logic_error("Combat model pool reentered");
        struct Guard{Impl& p;~Guard(){p.incoming=nullptr;p.busy=false;}} guard{*this};busy=true;incoming=&child;
        ActorManagerActorPool::Return(12,child?child->token:0,0,*this);
    }
    void Initialize(Child& child){
        if(render_bindings && (!child.playback->PoseConsumerRequired() || !child.root_consumer))
            throw std::logic_error("Combat renderer binding was lost while model was cached");
        child.playback->SetRestart(false);
        const auto lower=[](unsigned char c){return c>='A' && c<='Z'?c+('a'-'A'):c;};
        const auto expected=CombatGlobalStrings::kDefaultAnimation;
        for(const auto& clip:child.actor.clips){
            if(clip.name.size()==expected.size() && std::equal(clip.name.begin(),clip.name.end(),expected.begin(),
                [&](char a,char b){return lower(static_cast<unsigned char>(a))==lower(static_cast<unsigned char>(b));})){
                (void)child.playback->Select(clip.name);break;
            }
        }
        std::vector<Matrix> frames;child.playback->SampleFrames(frames);
        ApplyCombatModelMaterial(child.actor,child.material_rgba);
        lifecycle.InitializeFrame(child.actor,*child.playback);
    }
};
}
