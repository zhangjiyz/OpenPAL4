#include "core/scene/game_scene_renderer.h"
#include "core/base/frame_profile.h"
#include "core/scene/arena_source.h"
#include "core/scene/water_sequence.h"
#include "core/scene/bsp_world_source.h"
#include "core/effects/uv_animation.h"
#include "core/effects/effect_playback.h"
#include "core/effects/effect_cylinder.h"
#include "core/effects/effect_nested.h"
#include "core/effects/effect_sequence_anim.h"
#include "core/effects/effect_group_renderer.h"
#include "core/effects/scene_render_queue.h"
#include "core/effects/atomic_distance.h"
#include "core/scene/clump_distance_source.h"
#include "core/scene/scene_pass.h"
#include "core/characters/character_shadow_pass.h"
#include "core/session/fog_state.h"
#include "core/scene/scene_objects.h"
#include "core/scene/scene_npcs.h"
#include "core/characters/player.h"
#include "core/characters/player_equipment.h"
#include "core/characters/player_action.h"
#include "core/combat/combat_player_equipment.h"
#include "core/characters/monster_graphics_resume.h"
#include "core/resources/game_resource_frame_view.h"
#include <array>
#include <bit>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <map>
#include <set>

namespace pal4::portable {
namespace {
void Require(bool ok,const std::string& error){if(!ok)throw std::runtime_error(error);}
void Contract(bool ok,const char* error){if(!ok)throw std::logic_error(error);}
struct SceneResource {
    Scene source;
    std::shared_ptr<const std::vector<std::uint8_t>> uvBytes;
    std::unique_ptr<SceneRenderer> renderer;
    std::unique_ptr<UvAnimationDictionary> uv;
    WorldUvAppearanceProvider uv_provider;
    bool bound_uv{},diagnostic_uv{};
    bool sky{};
    SceneCulling culling{SceneCulling::clockwise};
    std::string kind;
    std::shared_ptr<EnvironmentDistanceState::Binding> distance;
    struct Prepared {
        std::vector<DrawAppearance> appearance;
        SceneRenderOptions options;
        SceneWorldLayer View()const{return {appearance,options};}
    };
    Prepared Prepare(float seconds,const std::array<float,3>& eye,SceneRenderQueue* queue=nullptr) {
        Prepared frame;
        if(uv_provider)frame.appearance=uv_provider(kind);
        else if(uv)frame.appearance=uv->Evaluate(source,seconds);
        else Require(!bound_uv,"chapter drawing requires its world UV resource owner");
        Require(frame.appearance.empty()||frame.appearance.size()==source.draws.size(),"chapter UV appearance count differs");
        auto& options=frame.options;options.culling=culling;options.alpha_cutoff=0;options.sky=sky;
        options.alpha_queue=source.dff_source?queue:nullptr;
        if(options.alpha_queue)options.world_alpha_sort_eye=eye;
        if(distance){
            distance->instance.BeginWorldFrame(distance->source->world_frames,eye);
            options.atomic_appearance=[state=distance](std::size_t index){
                return state->instance.EvaluateAtomic(index);
            };
            options.reuse_atomic_appearance=true;
            options.atomic_appearance_read_only=true;
        }
        return frame;
    }
    void Draw(float seconds,const std::array<float,3>& eye,SceneRenderQueue* queue=nullptr) {
        const auto frame=Prepare(seconds,eye,queue);renderer->Render(frame.appearance,frame.options);
    }
};
struct ActorResource {
    Actor source;
    const Actor* cpu_owner{};bool native_animation{};
    std::shared_ptr<ActorRenderer> renderer;
    std::unique_ptr<ScenePlayerWeaponVisuals> weapon_visuals;
    std::vector<std::uint32_t> triangles;
    std::vector<std::vector<std::size_t>> atomic_draws;
    std::string name;std::optional<std::uint32_t> gobType;
    std::shared_ptr<const Actor> shadow_source;
    std::shared_ptr<ShadowHookNames> shadow_names;
    bool uv_absence_verified{},script_npc{};
    std::weak_ptr<SceneObjectResource> binding;
    bool restoreBinding{};
    bool prepared{},visible{},worldSubmitted{},characterSubmitted{};
    bool player_scene_geometry{true};
    std::vector<DrawAppearance> appearance;
    ActorAtomicAppearance atomic_appearance;
    std::uint32_t submitted_triangles{};
    explicit ActorResource(RenderBackend& backend,const Actor& source,bool build=true):source(source),cpu_owner(&source),renderer(backend.createActor()) {
        if(build)renderer->Build(source);
        for(const auto& draw:source.mesh.draws)triangles.push_back(draw.count/3);
        if(source.render_bindings){
            atomic_draws.resize(source.render_bindings->atomics.size());
            for(std::size_t draw=0;draw<source.render_bindings->draws.size();++draw)atomic_draws.at(source.render_bindings->draws[draw].atomic).push_back(draw);
        }
    }
    std::uint32_t Count(std::span<const DrawAppearance> values)const{
        std::uint32_t count{};for(std::size_t i=0;i<triangles.size();++i)if(values.empty()||values[i].visible)count+=triangles[i];return count;
    }
    ActorAtomicAppearance CountedAppearance(ActorAtomicAppearance callback){
        if(!callback)return {};
        Require(source.render_bindings&&source.render_bindings->draws.size()==triangles.size(),"chapter Atomic callbacks require source bindings");
        return [this,callback=std::move(callback)](const ActorAtomicContext& context){
            const auto values=callback(context);
            Require(values.empty()||values.size()==triangles.size(),"chapter Atomic appearance count mismatch");
            for(auto draw:atomic_draws.at(context.atomic))
                if(values.empty()||values[draw].visible)submitted_triangles+=triangles[draw];
            return values;
        };
    }
    std::uint32_t Render(std::span<const DrawAppearance> draw_appearance,ActorRenderOptions options){
        submitted_triangles=0;const bool callbacks=bool(options.atomic_appearance);
        options.atomic_appearance=CountedAppearance(std::move(options.atomic_appearance));
        renderer->Render(draw_appearance,options);return callbacks?submitted_triangles:Count(draw_appearance);
    }
    std::uint32_t Draw(std::span<const Matrix> frames,const Matrix& model,std::span<const DrawAppearance> draw_appearance,SceneRenderQueue& queue,
                       std::function<void(const SceneSubmission&)> observer,ActorAtomicAppearance callback) {
        Contract(!native_animation&&binding.expired()&&!worldSubmitted,"native or world-bound chapter actor cannot use draw-time frame/root overrides");
        Require(draw_appearance.empty() || draw_appearance.size()==triangles.size(),"chapter actor draw_appearance count mismatch");
        renderer->SetFrames(frames);renderer->SetInstanceMatrix(model);
        ActorRenderOptions options;options.alpha_queue=&queue;options.submission_observer=std::move(observer);options.atomic_appearance=std::move(callback);
        return Render(draw_appearance,std::move(options));
    }
};
}
struct ChapterObjectRuntimeState::Data {
    ChapterShadowMode shadowMode{ChapterShadowMode::original};
    struct Layer {
        Scene source;
        std::shared_ptr<const std::vector<std::uint8_t>> uv;
        bool sky{};
        std::string kind;
        std::shared_ptr<EnvironmentDistanceState::Binding> distance;
        WorldUvAppearanceProvider uv_provider;
        bool bound_uv{},diagnostic_uv{};
        SceneCulling culling{SceneCulling::clockwise};
    };
    struct Object {
        Actor source;
        ActorRuntimeState runtime;
        std::string name;
        std::optional<std::uint32_t> type;
        bool bound{};
        const Actor* owner{};bool native_animation{};
        std::shared_ptr<const Actor> shadow_source;
        std::shared_ptr<ShadowHookNames> shadow_names;
        bool uv_absence_verified{},script_npc{};
    };
    Layer world;
    std::optional<FogConfigState> fog;
    std::vector<Layer> environment;
    std::shared_ptr<const WaterSequence> water;
    WaterClock clock;
    std::vector<std::optional<Object>> actors;
    struct Dynamic { std::uint32_t identity; Actor source; ActorRuntimeState runtime; };
    std::vector<Dynamic> dynamic;
    SceneWorldRuntimeState membership;
    std::vector<std::size_t> members;
    std::vector<std::uint32_t> dynamic_members;
};
struct ChapterRuntimeState::Data {
    struct Player {
        Actor source;ActorRuntimeState runtime;const Actor* owner{};bool native_animation{},bound{};
        std::shared_ptr<const Actor> shadow_source;
        std::shared_ptr<ShadowHookNames> shadow_names;
        bool uv_absence_verified{};
        bool scene_geometry{true};
    };
    ChapterObjectRuntimeState objects;
    std::array<std::optional<Player>,4> players;
    EffectGroupRenderer::Snapshot effects;
    RenderFrameRuntimeState frames;
};
const RenderFrameRuntimeState& ChapterRuntimeState::FrameState()const{
    Contract(bool(data_),"empty chapter resource checkpoint");return data_->frames;
}
const ActorRuntimeState& ChapterRuntimeState::PlayerState(std::size_t slot)const{
    Contract(bool(data_)&&slot<data_->players.size()&&data_->players[slot].has_value(),"chapter checkpoint player slot absent");
    return data_->players[slot]->runtime;
}
const ActorRuntimeState& ChapterRuntimeState::ArenaActorState(std::size_t index)const{
    Contract(bool(data_)&&bool(data_->objects.data_),"empty chapter actor resource checkpoint");
    return data_->objects.data_->actors.at(index).value().runtime;
}
std::size_t ChapterRuntimeState::PlayerCount()const{
    Contract(bool(data_),"empty chapter resource checkpoint");
    return std::count_if(data_->players.begin(),data_->players.end(),[](const auto& player){return player.has_value();});
}
std::size_t ChapterRuntimeState::EffectResourceCount()const{
    Contract(bool(data_),"empty chapter resource checkpoint");std::size_t count{};
    for(const auto& [token,effects]:data_->effects){(void)token;for(const auto& effect:effects)count+=effect.uploaded;}
    return count;
}
struct ChapterSceneRenderer::Impl {
    explicit Impl(RenderBackend& owner,ChapterShadowMode mode):backend(owner),shadowMode(mode),effects(owner){}
    RenderBackend& backend;
    ChapterShadowMode shadowMode;
    SceneResource world;
    std::optional<FogConfigState> fog;
    std::vector<SceneResource> environment;
    std::shared_ptr<SceneWorldRenderer> worldBinding;
    std::unique_ptr<SceneRenderer> diagnosticAlternateWorld;
    std::unique_ptr<SceneWorldRenderer> diagnosticAlternateBinding;
    bool diagnosticAlternateSelected{};
    std::vector<std::unique_ptr<ActorResource>> actors;
    struct DynamicActor { std::unique_ptr<ActorResource> actor; SceneWorldActorHandle handle; };
    std::map<std::uint32_t,DynamicActor> dynamic;
    std::array<std::unique_ptr<ActorResource>,4> players;
    std::array<std::unique_ptr<ChapterCharacterShadowPass>,4> characterShadows;
    std::unique_ptr<ChapterTreeShadowPass> treeShadows;
    EffectGroupRenderer effects;
    SceneFrameQueues queues;
    std::unique_ptr<ArenaSequenceRenderList> sequence;
    std::shared_ptr<const WaterSequence> water;
    bool renders_water_sequence{};
    WaterClock clock;
    void BindSequence(std::shared_ptr<const WaterSequence> source,WaterClock saved={}){
        water=std::move(source);clock=saved;
        renders_water_sequence=false;
        std::vector<ArenaSequenceRenderList::RenderResource> entries;
        if(water){
            std::shared_ptr<SceneRenderer> renderer=backend.createScene();
            if(auto* material=dynamic_cast<SequenceMaterial*>(renderer.get())){
                renderer->Build(water->mesh);
                renders_water_sequence=true;
                entries.emplace_back([this,renderer,material](std::uint32_t){
                    clock.Update(seconds,*water);
                    material->SelectFrame(clock.frame);
                    SceneRenderOptions options;options.alpha_cutoff=0;
                    if(water->uses_environment_clump)options.culling=SceneCulling::none;
                    renderer->Render({},options);
                });
            }
        }
        const bool enabled=!entries.empty();
        sequence=std::make_unique<ArenaSequenceRenderList>(enabled,std::move(entries));
    }
    ChapterSubmissionObserver observer;
    bool frame{},worldDrawn{},scenePass{};float seconds{};std::array<float,3> eye{};
    ~Impl(){queues.Clear();if(frame){std::string ignored;backend.device().endFrame(ignored);backend.device().present(ignored);} if(worldBinding&&!dynamic.empty()){try{std::vector<SceneWorldActorHandle> handles;for(const auto& [id,item]:dynamic){(void)id;if(item.handle.value)handles.push_back(item.handle);}if(!handles.empty()){if(worldBinding->GraphicsAbandoned())worldBinding->AbandonActors(handles);else worldBinding->DetachActors(handles);}}catch(...){std::terminate();}}}
    void DrawSkyBackdrop(){
        for(auto& layer:environment)if(layer.kind=="sky")layer.Draw(seconds,eye);
    }
    SceneWorldRenderer* ActiveWorldBinding()const{
        return diagnosticAlternateSelected ? diagnosticAlternateBinding.get() : worldBinding.get();
    }
    std::function<void(const SceneSubmission&)> Observe(ChapterSubmissionKind kind,std::size_t index)const{
        if(!observer)return {};
        return [sink=observer,kind,index](const SceneSubmission& event){sink(kind,index,event);};
    }
    std::vector<SceneWorldActor> ObjectViews(){
        std::vector<SceneWorldActor> views;
        for(std::size_t i=0;i<actors.size();++i){
            if(!actors[i])continue;
            auto resource=actors[i]->binding.lock();
            Contract(!actors[i]->restoreBinding||bool(resource),"chapter objects have not resumed their restored resources");
            if(!resource)continue;
            const auto* prepared=dynamic_cast<const RestoredSceneObjectResource*>(resource.get());
            Contract(!prepared||!prepared->PreparedForResume(),"chapter object resume has not committed");
            const auto handle=resource->WorldHandle();if(!handle.value)continue;
            Contract(actors[i]->prepared,"chapter world object appearance was not prepared before camera begin");
            ActorRenderOptions options;options.alpha_queue=&queues.Get(SceneQueueRole::geometry);
            options.atomic_appearance=actors[i]->CountedAppearance(actors[i]->atomic_appearance);
            options.submission_observer=Observe(ChapterSubmissionKind::actor,i);
            views.push_back({handle,actors[i]->visible,actors[i]->appearance,std::move(options)});
        }
        for(auto& [id,item]:dynamic){
            ActorRenderOptions options;options.alpha_queue=&queues.Get(SceneQueueRole::geometry);
            options.submission_observer=Observe(ChapterSubmissionKind::actor,id);
            views.push_back({item.handle,true,{},std::move(options)});
        }
        return views;
    }
};
ChapterSceneRenderer::ChapterSceneRenderer(RenderBackend& backend,ChapterShadowMode mode):impl_(std::make_shared<Impl>(backend,mode)){}
ChapterSceneRenderer::~ChapterSceneRenderer()=default;
void ChapterSceneRenderer::LoadArena(const ArenaResources& arena,ArenaSource& source,EnvironmentDistanceState* distance){Contract(impl_->dynamic.empty()&&std::none_of(impl_->actors.begin(),impl_->actors.end(),[](const auto& actor){return actor&&actor->script_npc;}),"retire dynamic actors before changing scenes");LoadArenaImpl(arena,source,distance,false);}
void ChapterSceneRenderer::LoadArenaForDiagnostics(const ArenaResources& arena,ArenaSource& source,EnvironmentDistanceState* distance){Contract(impl_->dynamic.empty()&&std::none_of(impl_->actors.begin(),impl_->actors.end(),[](const auto& actor){return actor&&actor->script_npc;}),"retire dynamic actors before changing scenes");LoadArenaImpl(arena,source,distance,true);}
void ChapterSceneRenderer::PrepareAlternateWorldForDiagnostics(const Scene& variant){
    auto& scene=*impl_;
    Contract(!scene.frame && scene.queues.Empty() && scene.world.diagnostic_uv && scene.worldBinding,
             "alternate BSP requires an idle diagnostic world");
    const auto& original=scene.world.source;
    Contract(variant.bsp_source && original.bsp_source && !variant.dff_source &&
             variant.draws.size()==original.draws.size() && variant.textures.size()==original.textures.size() &&
             variant.bsp_source->texture_names==original.bsp_source->texture_names,
             "alternate BSP requires the original draw/material layout");
    for(std::size_t i=0;i<variant.draws.size();++i){
        const auto& a=original.draws[i];const auto& b=variant.draws[i];
        Contract(a.diffuse==b.diffuse && a.lightmap==b.lightmap && a.uv_animations==b.uv_animations &&
                 std::equal(std::begin(a.color),std::end(a.color),std::begin(b.color)),
                 "alternate BSP changed an original draw material");
    }
    auto alternate=scene.backend.createScene();
    alternate->Build(variant);
    std::vector<SceneRenderer*> layers;
    for(auto& layer:scene.environment)
        if(layer.kind!="sky" && layer.kind!="water")layers.push_back(layer.renderer.get());
    auto binding=scene.backend.createSceneWorld(*alternate,layers);
    Contract(bool(binding),"alternate BSP requires world-sector backend support");
    // Retire the old binding first, while its scene owner is still alive.
    scene.diagnosticAlternateBinding=std::move(binding);
    scene.diagnosticAlternateWorld=std::move(alternate);
}
void ChapterSceneRenderer::SelectAlternateWorldForDiagnostics(bool enabled){
    auto& scene=*impl_;
    Contract(!scene.frame && scene.queues.Empty(),"alternate BSP selection requires an idle frame");
    Contract(!enabled || bool(scene.diagnosticAlternateBinding),"alternate BSP is not prepared");
    scene.diagnosticAlternateSelected=enabled;
}
void ChapterSceneRenderer::BindUvSource(WorldUvAppearanceProvider provider){
    Require(!impl_->frame&&bool(provider)&&bool(impl_->world.renderer),"chapter UV binding requires an idle loaded world");
    Require(!impl_->world.diagnostic_uv,"diagnostic UV fixtures cannot bind a game clock");
    impl_->world.uv_provider=provider;for(auto& layer:impl_->environment)layer.uv_provider=provider;
}
void ChapterSceneRenderer::LoadArenaImpl(const ArenaResources& arena,ArenaSource& source,EnvironmentDistanceState* distance,bool diagnostic) {
    Require(!impl_->frame,"cannot replace chapter resources during a frame");
    auto next=std::make_shared<Impl>(impl_->backend,impl_->shadowMode);
    next->observer=impl_->observer;
    next->fog=source.ReadOriginalFogConfig(arena.description.world,arena.description.scene);
    next->BindSequence(ReadWaterSequence(source,arena.description.world,arena.description.scene));
    const auto directory="gamedata\\PALWorld\\"+arena.description.world+"\\"+arena.description.scene+"\\";
    const auto build=[&](const Scene& scene,const std::string& member,bool sky){
        SceneResource resource;resource.source=scene;resource.sky=sky;
        resource.uvBytes=scene.uv_dictionary;
        if(!resource.uvBytes)if(auto bytes=source.ReadObjectMember(directory,member))
            resource.uvBytes=std::make_shared<const std::vector<std::uint8_t>>(std::move(*bytes));
        resource.source.uv_dictionary=resource.uvBytes;
        resource.renderer=next->backend.createScene();resource.renderer->Build(resource.source);
        bool bound=false;for(const auto& draw:scene.draws)for(const auto& name:draw.uv_animations)bound|=!name.empty();
        if(scene.uv_bindings)for(const auto& material:scene.uv_bindings->materials)for(const auto& name:material)bound|=!name.empty();
        // A streamed material slot without a layer dictionary is static in RW.
        resource.bound_uv=bound&&bool(resource.uvBytes);resource.diagnostic_uv=diagnostic;
        if(diagnostic&&resource.uvBytes)resource.uv=std::make_unique<UvAnimationDictionary>(resource.uvBytes);
        return resource;
    };
    next->world=build(arena.world,arena.description.scene+".uva",false);
    for(const auto& layer:arena.environment){
        auto resource=build(layer.mesh,arena.description.scene+"_"+layer.kind+".uva",layer.kind=="sky");
        resource.kind=layer.kind;
        resource.culling=next->backend.environmentLayerCulling(
            arena.description.world,arena.description.scene,layer.kind);
        next->environment.push_back(std::move(resource));
    }
    for(const auto& actor:arena.actors){
        auto resource=std::make_unique<ActorResource>(next->backend,actor.actor);resource->name=actor.name;resource->gobType=actor.gob_type;
        if(!actor.gob_type){
            const auto record=std::find_if(arena.catalog.npcs.begin(),arena.catalog.npcs.end(),[&](const auto& npc){return npc.name==actor.name;});
            Require(record!=arena.catalog.npcs.end(),"arena NPC resource has no original catalog record");
            const auto path="gamedata\\PALActor\\"+record->resource+"\\";
            const auto uva=source.ReadObjectMember(path,record->resource+".uva");
            Require(actor.actor.render_bindings&&actor.actor.render_bindings->material_uv_animations,"original NPC UV material metadata missing");
            bool boundUv=false;for(const auto& slots:*actor.actor.render_bindings->material_uv_animations)for(const auto& name:slots)boundUv|=!name.empty();
            resource->uv_absence_verified=!uva&&!boundUv;
            if(next->shadowMode==ChapterShadowMode::original)if(auto shadow=source.ReadOriginalShadowActorResource(path,record->resource,actor.actor)){
                resource->shadow_source=std::make_shared<const Actor>(std::move(*shadow));
                resource->shadow_names=source.ReadOriginalShadowHookNames();
            }
        }
        next->actors.push_back(std::move(resource));
    }
    // GameArenaSceneResourceLoader::Load (IDA518A40) initializes the actual
    // world's ambient light to RGBA1 before reading its lightmap config.
    // Match that existing game-side assignment at the new GPU boundary.
    std::string error;Require(next->backend.device().setAmbientLight({1,1,1,1},error),error);
    if(distance)for(auto& layer:next->environment)if(layer.kind=="clip" || layer.kind=="trans")
        layer.distance=distance->Bind(layer.kind,layer.renderer->DistanceSource());
    if(arena.world.bsp_source){
        std::vector<SceneRenderer*> environment;
        for(auto& layer:next->environment)if(layer.kind!="sky"&&layer.kind!="water")environment.push_back(layer.renderer.get());
        next->worldBinding=next->backend.createSceneWorld(*next->world.renderer,environment);
        Require(bool(next->worldBinding),"chapter original BSP requires world-sector backend support");
    }
    if(next->shadowMode==ChapterShadowMode::original && arena.description.world=="Q01"&&arena.description.scene=="Q01")
        next->treeShadows=std::make_unique<ChapterTreeShadowPass>(next->backend,arena);
    // Rebind persistent canonical owners only after all destination resources
    // exist. Cameras must have left the old scene. Roll back earlier successful
    // handoffs if a later owner rejects, before publishing any new arena.
    std::array<std::shared_ptr<SceneObjectResource>,4> rebound;std::size_t reboundCount{};
    try{
        for(auto& player:impl_->players)if(player)if(auto owner=player->binding.lock()){
            Contract(bool(next->worldBinding),"persistent player requires an actual destination BSP");
            owner->RebindWorld(next->worldBinding,0x2000);rebound[reboundCount++]=std::move(owner);
        }
    }catch(...){for(std::size_t i=0;i<reboundCount;++i)rebound[i]->RebindWorld(impl_->worldBinding,0x2000);throw;}
    // Player producers belong to the unchanged roster, not the arena. All
    // potentially failing arena work completed before transferring these owners.
    for(std::size_t i=0;i<impl_->players.size();++i)if(impl_->players[i]&&impl_->players[i]->native_animation)
        next->players[i]=std::move(impl_->players[i]);
    impl_.swap(next);
}
void ChapterSceneRenderer::BindPlayer(std::size_t slot,const Actor& actor) {
    Require(slot<impl_->players.size() && !impl_->frame,"invalid chapter player upload phase");
    if(const auto& current=impl_->players[slot];current&&current->native_animation){
        Contract(current->cpu_owner==&actor,"retire actual player producer before changing its CPU model owner");return;
    }
    auto next=std::make_unique<ActorResource>(impl_->backend,actor);
    impl_->characterShadows[slot].reset();impl_->players[slot]=std::move(next);
}
void ChapterSceneRenderer::BindPlayerResource(std::uint32_t slot,PlayerRoster& roster,ArenaSource& source){
    Contract(!impl_->frame&&impl_->worldBinding&&roster.Prepared()&&slot<4,"player resource binding requires its prepared roster and actual world");
    const auto& player=roster.Slots()[slot];
    if(const auto owner=roster.Resource(slot)){
        Contract(impl_->players[slot]&&impl_->players[slot]->cpu_owner==player.actor.get()&&impl_->players[slot]->binding.lock()==owner,
                 "persistent player resource belongs to a different renderer/model");return;
    }
    Contract(!impl_->players[slot]||(!impl_->players[slot]->native_animation&&impl_->players[slot]->binding.expired()),
             "canonical player resource must be created before animation selection");
    auto actor=std::make_unique<ActorResource>(impl_->backend,*player.actor);
    const auto model=std::string(player.role.Text("RA_MODEL"));const auto path="gamedata\\PALActor\\"+model+"\\";
    const auto uva=source.ReadObjectMember(path,model+".uva");
    Contract(player.actor->render_bindings&&player.actor->render_bindings->material_uv_animations,"original player UV material metadata missing");
    bool boundUv=false;for(const auto& slots:*player.actor->render_bindings->material_uv_animations)for(const auto& name:slots)boundUv|=!name.empty();
    Contract(!uva&&!boundUv,"present player UVA requires its actual resource schema binding");
    auto storage=std::make_shared<ActorResourceStorage>();GameResourceFrameView(*storage).Construct();
    (*storage)[5]=roster.ActorIdentity(slot);(*storage)[6]=1;
    SceneActorResourceServices services;services.canonical_storage=storage;services.uv_absence_verified=true;
    actor->uv_absence_verified=true;
    if(impl_->shadowMode==ChapterShadowMode::original)if(auto shadow=source.ReadOriginalShadowActorResource(path,model,*player.actor)){
        actor->shadow_source=std::make_shared<const Actor>(std::move(*shadow));actor->shadow_names=source.ReadOriginalShadowHookNames();
        services.create_shadow=[scene=std::weak_ptr<Impl>(impl_),asset=actor->shadow_source,names=actor->shadow_names,slot](auto words,auto main){
            const auto owner=scene.lock();Contract(owner&&!owner->frame,"player shadow creating world is retired or drawing");
            const auto shadowIdentity=0x4000000u+slot*16u;
            return std::make_unique<ActorShadowBinding>(owner->backend,words,*asset,names,ActorShadowIdentities{shadowIdentity,shadowIdentity+4,0x2000},
                owner->worldBinding,MakeActorShadowPoseSource(std::move(main)));
        };
    }
    auto owner=BindSceneObjectResource(actor->renderer,impl_->worldBinding,true,std::move(services));
    owner->InitializeActorResource(*storage);owner->SetActorPosition(player.position);owner->SetActorRotation(player.rotation);
    roster.BindResource(slot,{storage,owner});actor->native_animation=true;actor->binding=owner;
    impl_->characterShadows[slot].reset();impl_->players[slot]=std::move(actor);
}
void ChapterSceneRenderer::RetireDetachedPlayer(std::uint32_t slot){
    Contract(!impl_->frame && slot<impl_->players.size() && impl_->players[slot] &&
             !impl_->players[slot]->player_scene_geometry,"retiring player graphics requires a detached scene resource");
    impl_->characterShadows[slot].reset();
    impl_->players[slot].reset();
}
ActorPoseConsumer ChapterSceneRenderer::PlayerAnimationConsumer(std::size_t slot,const Actor& actor){
    Contract(slot<impl_->players.size()&&!impl_->frame,"invalid player consumer phase");
    if(!impl_->players[slot])BindPlayer(slot,actor);
    auto& resource=*impl_->players[slot];Contract(resource.cpu_owner==&actor,"player animation model owner differs from uploaded resource");
    auto binding=resource.binding.lock();
    auto consumer=binding?binding->AnimationConsumer():resource.renderer->OriginalAnimationConsumer();resource.native_animation=true;return consumer;
}
ActorPoseConsumer ChapterSceneRenderer::NpcAnimationConsumer(std::size_t index,const Actor& actor){
    Contract(!impl_->frame&&index<impl_->actors.size()&&impl_->actors[index],"invalid NPC consumer phase");
    auto& resource=*impl_->actors[index];
    Contract(!resource.gobType&&resource.cpu_owner==&actor&&resource.binding.expired()&&!resource.restoreBinding,
             "NPC animation model owner differs from actual arena resource");
    auto consumer=resource.renderer->OriginalAnimationConsumer();resource.native_animation=true;return consumer;
}
void ChapterSceneRenderer::PrepareAnimatedNpc(std::size_t index,const Matrix& model){
    Contract(!impl_->frame&&index<impl_->actors.size()&&impl_->actors[index]&&impl_->actors[index]->native_animation,"NPC root preparation requires its actual producer outside a frame");
    Contract(impl_->actors[index]->binding.expired(),"world-bound NPC roots belong to their actual game events");
    auto& resource=*impl_->actors[index];resource.renderer->SetInstanceMatrix(model);resource.prepared=true;
}
std::uint32_t ChapterSceneRenderer::DrawAnimatedNpc(std::size_t index,std::span<const DrawAppearance> appearance,ActorAtomicAppearance callback){
    Contract(impl_->frame&&index<impl_->actors.size()&&impl_->actors[index]&&impl_->actors[index]->native_animation&&impl_->actors[index]->prepared,
             "native NPC draw requires pre-camera root preparation");
    auto& resource=*impl_->actors[index];Require(appearance.empty()||appearance.size()==resource.triangles.size(),"NPC appearance count mismatch");
    Contract(resource.binding.expired()&&!resource.worldSubmitted,"world-bound NPC cannot be submitted again as an explicit character");
    ActorRenderOptions options;options.alpha_queue=&impl_->queues.Get(SceneQueueRole::geometry);
    options.submission_observer=impl_->Observe(ChapterSubmissionKind::actor,index);
    options.atomic_appearance=std::move(callback);return resource.Render(appearance,std::move(options));
}
NpcSceneResourceFactory ChapterSceneRenderer::NpcResourceFactory(NpcShadowResources shadows){
    if(impl_->shadowMode==ChapterShadowMode::disabled)shadows=NpcShadowResources::omit_disabled_by_user;
    Contract(!impl_->frame&&bool(impl_->worldBinding),"NPC resource factory requires an uploaded original world outside a frame");
    Contract(shadows==NpcShadowResources::load_original||shadows==NpcShadowResources::omit_for_actor_checkpoint_diagnostic||
             shadows==NpcShadowResources::omit_disabled_by_user,"unknown NPC shadow resource policy");
    return [scene=std::weak_ptr<Impl>(impl_),shadows](std::size_t index,const SceneNpcState& state,const Actor& source){
        const auto owner=scene.lock();Contract(bool(owner)&&!owner->frame,"NPC resource factory's scene is retired or drawing");
        Contract(state.actor<owner->actors.size()&&owner->actors[state.actor],"NPC resource factory has no arena actor");auto& actor=*owner->actors[state.actor];
        Contract(!actor.gobType&&actor.name==state.name&&actor.cpu_owner==&source,"NPC resource factory source identity mismatch");
        Contract(actor.binding.expired()&&!actor.restoreBinding,"NPC resource is already borrowed or requires restoration");
        Contract(actor.uv_absence_verified,"present NPC UVA requires its actual resource schema binding");
        SceneActorResourceServices services;services.uv_absence_verified=true;
        if(shadows==NpcShadowResources::load_original&&actor.shadow_source){
            Contract(index<65536,"NPC shadow identity domain exceeded");
            services.create_shadow=[scene,asset=actor.shadow_source,names=actor.shadow_names,index](std::span<std::uint32_t> words,std::shared_ptr<ActorRenderer> main){
                const auto owner=scene.lock();Contract(bool(owner)&&!owner->frame,"NPC shadow creating owner is retired or drawing");
                const auto shadow=0x3000000u+static_cast<std::uint32_t>(index)*16u;
                return std::make_unique<ActorShadowBinding>(owner->backend,words,*asset,names,ActorShadowIdentities{shadow,shadow+4,0x2000},owner->worldBinding,MakeActorShadowPoseSource(std::move(main)));
            };
        }
        auto resource=BindSceneObjectResource(actor.renderer,owner->worldBinding,!source.clips.empty(),std::move(services));
        actor.native_animation=!source.clips.empty();actor.binding=resource;return resource;
    };
}
std::shared_ptr<SceneObjectResource> ChapterSceneRenderer::RegisterScriptNpc(
    std::size_t index,const SceneNpcState& state,const Actor& source,ArenaSource& assets){
    auto& s=*impl_;
    Contract(!s.frame&&s.queues.Empty()&&bool(s.worldBinding),"script NPC registration requires idle world");
    Contract(state.actor>=s.actors.size() || !s.actors[state.actor],"script NPC actor identity is already registered");
    Contract(!state.resource.empty(),"script NPC original resource name is missing");
    auto actor=std::make_unique<ActorResource>(s.backend,source);
    actor->name=state.name;actor->script_npc=true;
    const auto path="gamedata\\PALActor\\"+state.resource+"\\";
    const auto uva=assets.ReadObjectMember(path,state.resource+".uva");
    Require(source.render_bindings&&source.render_bindings->material_uv_animations,"original NPC UV material metadata missing");
    bool bound_uv=false;
    for(const auto& slots:*source.render_bindings->material_uv_animations)for(const auto& name:slots)bound_uv|=!name.empty();
    actor->uv_absence_verified=!uva&&!bound_uv;
    if(s.shadowMode==ChapterShadowMode::original)if(auto shadow=assets.ReadOriginalShadowActorResource(path,state.resource,source)){
        actor->shadow_source=std::make_shared<const Actor>(std::move(*shadow));
        actor->shadow_names=assets.ReadOriginalShadowHookNames();
    }
    if(state.actor>=s.actors.size())s.actors.resize(state.actor+1);
    s.actors[state.actor]=std::move(actor);
    try{return NpcResourceFactory()(index,state,source);}
    catch(...){s.actors[state.actor].reset();throw;}
}
void ChapterSceneRenderer::UnregisterScriptNpc(std::size_t index){
    auto& s=*impl_;
    Contract(!s.frame&&s.queues.Empty()&&bool(s.worldBinding),"script NPC retirement requires idle world");
    Contract(index<s.actors.size()&&s.actors[index]&&s.actors[index]->script_npc,"unknown script NPC actor identity");
    auto& actor=*s.actors[index];
    Contract(actor.binding.expired()&&!actor.restoreBinding&&!s.worldBinding->ActorHandle(*actor.renderer).value,
             "script NPC resource must retire before its renderer");
    s.actors[index].reset();
}
std::uint32_t ChapterSceneRenderer::DrawPreparedNpc(std::size_t index){
    Contract(impl_->frame&&!impl_->scenePass&&index<impl_->actors.size()&&impl_->actors[index],"explicit NPC draw outside character phase");
    auto& actor=*impl_->actors[index];const auto binding=actor.binding.lock();
    Contract(!actor.gobType&&bool(binding)&&actor.prepared&&!actor.worldSubmitted&&!actor.characterSubmitted,
             "explicit NPC draw requires its actual prepared native resource");
    Contract(!binding->GraphicsRetired()&&!binding->WorldHandle().value,"world-owned NPC cannot also use explicit character draw");
    if(!actor.visible)return 0;
    ActorRenderOptions options;options.alpha_queue=&impl_->queues.Get(SceneQueueRole::geometry);
    options.submission_observer=impl_->Observe(ChapterSubmissionKind::actor,index);
    options.atomic_appearance=actor.atomic_appearance;
    actor.characterSubmitted=true;std::uint32_t count{};
    (void)binding->RenderActorBody([&](const std::array<float,4>& sphere){
        SphereVisibility visibility;std::string error;
        Require(impl_->backend.device().classifySphere(sphere,visibility,error),error);
        return visibility!=SphereVisibility::outside;
    },[&]{count=actor.Render(actor.appearance,std::move(options));});
    return count;
}
NpcSceneResourceRestoreFactory ChapterSceneRenderer::NpcResourceRestoreFactory(){
    Contract(!impl_->frame&&bool(impl_->worldBinding),"NPC restore factory requires an idle restored world");
    return [scene=std::weak_ptr<Impl>(impl_)](std::size_t,const SceneNpcState& state,const Actor& source,const Matrix& model){
        const auto owner=scene.lock();Contract(bool(owner)&&!owner->frame,"NPC restore factory's scene is retired or drawing");
        Contract(state.actor<owner->actors.size()&&owner->actors[state.actor],"NPC restore factory has no arena actor");auto& actor=*owner->actors[state.actor];
        Contract(actor.restoreBinding&&!actor.gobType&&actor.name==state.name&&actor.cpu_owner==&source,"NPC restore factory source identity mismatch");
        Contract(actor.binding.expired(),"NPC restored resource already has an actual owner");
        const auto handle=owner->worldBinding->ActorHandle(*actor.renderer);
        Contract(bool(handle.value)==state.world_attached,"NPC restored membership differs from actual game state");
        auto resource=RestoreSceneObjectResource(actor.renderer,owner->worldBinding,model,handle,!source.clips.empty());
        actor.binding=resource;return resource;
    };
}
NpcSceneCompleteResourceRestoreFactory ChapterSceneRenderer::NpcCompleteResourceRestoreFactory(){
    Contract(!impl_->frame&&bool(impl_->worldBinding),"complete NPC restore factory requires an idle restored world");
    return [scene=std::weak_ptr<Impl>(impl_)](std::size_t index,const SceneNpcState& state,const Actor& source,const Matrix& model,
                                           std::span<std::uint32_t> words,const SceneObjectGraphicsRuntimeState& saved){
        const auto owner=scene.lock();Contract(owner&&!owner->frame,"complete NPC restore scene is retired or drawing");
        Contract(index<65536&&state.actor<owner->actors.size()&&owner->actors[state.actor],"complete NPC restore has no original actor identity");
        auto& actor=*owner->actors[state.actor];
        Contract(actor.restoreBinding&&!actor.gobType&&actor.name==state.name&&actor.cpu_owner==&source&&actor.binding.expired(),"complete NPC restore source/owner identity differs");
        Contract(actor.uv_absence_verified&&bool(actor.shadow_source)==saved.shadow.has_value(),"complete NPC restore original shadow/UV source differs");
        const auto handle=owner->worldBinding->ActorHandle(*actor.renderer);
        Contract(bool(handle.value)==state.world_attached,"complete NPC restore world membership differs");
        Contract(actor.renderer->CaptureRuntimeState()==saved.actor,"complete NPC restore main checkpoint differs");
        std::unique_ptr<ActorShadowBinding> shadow;
        if(saved.shadow){
            Contract(bool(actor.shadow_names),"complete NPC restore original hook source missing");
            const auto identity=0x6000000u+static_cast<std::uint32_t>(index)*16u;
            shadow=ActorShadowBinding::RestoreRuntimeState(owner->backend,words,*actor.shadow_source,actor.shadow_names,
                ActorShadowIdentities{identity,identity+4,0x2000},owner->worldBinding,MakeActorShadowPoseSource(actor.renderer),*saved.shadow);
        }
        auto resource=RestoreCanonicalSceneObjectResource(actor.renderer,owner->worldBinding,model,handle,words,saved.actor,
            std::move(shadow),actor.uv_absence_verified,!source.clips.empty());
        actor.binding=resource;return resource;
    };
}
PlayerResourceRestoreFactory ChapterSceneRenderer::PlayerCompleteResourceRestoreFactory(){
    Contract(!impl_->frame&&bool(impl_->worldBinding),"complete player restore requires an idle restored world");
    return [scene=std::weak_ptr<Impl>(impl_)](std::uint32_t slot,const Actor& source,const Matrix& model,
            std::shared_ptr<ActorResourceStorage> words,const SceneObjectGraphicsRuntimeState& saved){
        const auto owner=scene.lock();Contract(owner&&!owner->frame,"complete player restore scene is retired or drawing");
        Contract(slot<owner->players.size()&&owner->players[slot]&&words,"complete player restore has no original slot/storage");
        auto& actor=*owner->players[slot];
        Contract(actor.restoreBinding&&actor.native_animation&&actor.cpu_owner==&source&&actor.binding.expired(),"complete player restore source/owner identity differs");
        Contract((*words)[5]==PlayerRoster::ActorIdentityValue(slot)&&(*words)[6]==1,"complete player restore canonical identity/mode differs");
        Contract(actor.uv_absence_verified&&bool(actor.shadow_source)==saved.shadow.has_value(),"complete player restore shadow/UV source differs");
        Contract(!owner->worldBinding->ActorHandle(*actor.renderer).value,"complete player restore unexpectedly has world membership");
        Contract(actor.renderer->CaptureRuntimeState()==saved.actor,"complete player restore main checkpoint differs");
        std::unique_ptr<ActorShadowBinding> shadow;
        if(saved.shadow){
            Contract(bool(actor.shadow_names),"complete player restore hook source missing");
            const auto identity=0x7000000u+slot*16u;
            shadow=ActorShadowBinding::RestoreRuntimeState(owner->backend,*words,*actor.shadow_source,actor.shadow_names,
                ActorShadowIdentities{identity,identity+4,0x2000},owner->worldBinding,MakeActorShadowPoseSource(actor.renderer),*saved.shadow);
        }
        auto resource=RestoreCanonicalSceneObjectResource(actor.renderer,owner->worldBinding,model,{},std::move(words),saved.actor,
            std::move(shadow),actor.uv_absence_verified,!source.clips.empty());
        actor.binding=resource;return resource;
    };
}
PlayerPoseConsumerFactory ChapterSceneRenderer::RestoredPlayerPoseFactory(){
    return [scene=std::weak_ptr<Impl>(impl_)](std::uint32_t slot,const Actor& source){
        const auto owner=scene.lock();Contract(owner&&!owner->frame&&slot<owner->players.size()&&owner->players[slot],"restored player pose owner is unavailable");
        auto& actor=*owner->players[slot];Contract(actor.cpu_owner==&source,"restored player CPU identity differs");
        if(auto binding=actor.binding.lock())return binding->AnimationConsumer();
        Contract(!actor.restoreBinding,"canonical player must be committed before creating a future producer");
        return actor.renderer->OriginalAnimationConsumer();
    };
}
void ChapterSceneRenderer::ResumePlayerGraphicsWithShadows(PlayerActions& actions,const RenderFrameRuntimeState& frame){
    auto plan=actions.PrepareResourceGraphics(PlayerCompleteResourceRestoreFactory(),RestoredPlayerPoseFactory());
    RestoreFrameRuntimeStateWithShadows(frame);
    plan->CommitValidated();
}
void ChapterSceneRenderer::ResumeSceneGraphicsWithShadows(SceneObjects& objects,SceneNpcs& npcs,PlayerActions& actions,const RenderFrameRuntimeState& frame,MonsterGraphicsResume* monsters){
    auto objectPlan=objects.GraphicsBindingCount()?objects.PrepareGraphics(ObjectResourceRestoreFactory()):nullptr;
    auto npcPlan=npcs.PrepareWorldGraphicsWithShadows(NpcCompleteResourceRestoreFactory());
    auto playerPlan=actions.PrepareResourceGraphics(PlayerCompleteResourceRestoreFactory(),RestoredPlayerPoseFactory());
    // Later factories may have touched earlier candidates. Revalidate every
    // domain before the Frame layer's own final native publication.
    if(objectPlan)objectPlan->Validate();
    npcPlan->Validate();playerPlan->Validate();
    std::vector<ActorRenderer*> external;if(monsters){monsters->Validate();external=monsters->Renderers();}
    RestoreFrameRuntimeStateWithShadows(frame,external);
    if(objectPlan)objectPlan->CommitValidated();
    npcPlan->CommitValidated();playerPlan->CommitValidated();
    if(monsters)monsters->CommitValidated();
}
void ChapterSceneRenderer::ResumeNpcGraphicsWithShadows(SceneNpcs& npcs,const RenderFrameRuntimeState& frame){
    auto plan=npcs.PrepareWorldGraphicsWithShadows(NpcCompleteResourceRestoreFactory());
    // Restore validates/allocates the complete resource domain before its own
    // nonthrowing native publication. Candidate destruction on rejection keeps
    // the original CPU collection frozen and returns its new shadow identities.
    RestoreFrameRuntimeStateWithShadows(frame);
    plan->CommitValidated();
}
void ChapterSceneRenderer::PrepareAnimatedPlayer(std::size_t slot,const Matrix& model){
    Contract(!impl_->frame&&slot<impl_->players.size()&&impl_->players[slot]&&impl_->players[slot]->native_animation,
             "native player preparation requires its actual producer outside a frame");
    auto& player=*impl_->players[slot];Contract(player.binding.expired(),"canonical player roots belong to actual game events");player.renderer->SetInstanceMatrix(model);player.prepared=true;
}
ActorRenderer& ChapterSceneRenderer::AttachmentPlayerRenderer(std::size_t slot){
    Contract(!impl_->frame && slot<impl_->players.size() && impl_->players[slot],"attachment player renderer unavailable");return *impl_->players[slot]->renderer;
}
void ChapterSceneRenderer::SetPlayerWeaponVisuals(std::size_t slot,std::shared_ptr<ArenaSource> source,
    const PlayerSlot& player,std::span<const EquipmentInstance> instances,EffectTextures* textures,
    std::function<std::optional<std::vector<std::uint8_t>>(std::string_view)> reader,ParticleRandom* random){
    auto& renderer=AttachmentPlayerRenderer(slot);
    auto& visuals=impl_->players[slot]->weapon_visuals;
    visuals.reset();
    visuals=LoadScenePlayerWeaponVisuals(impl_->backend,renderer,std::move(source),player,instances,textures,std::move(reader),random);
}
void ChapterSceneRenderer::ClearPlayerWeaponVisuals(std::size_t slot){
    Contract(!impl_->frame && slot<impl_->players.size(),"scene weapon cleanup requires idle resources");
    if(impl_->players[slot])impl_->players[slot]->weapon_visuals.reset();
}
void ChapterSceneRenderer::AdvancePlayerWeaponVisuals(float seconds){
    for(auto& player:impl_->players)if(player && player->weapon_visuals)player->weapon_visuals->Advance(seconds);
}
ActorRenderer& ChapterSceneRenderer::AttachmentGobRenderer(std::size_t actor){
    Contract(!impl_->frame && actor<impl_->actors.size() && impl_->actors[actor],"attachment GOB renderer unavailable");return *impl_->actors[actor]->renderer;
}
void ChapterSceneRenderer::DrawAttachment(std::size_t actor){
    Contract(impl_->frame && actor<impl_->actors.size() && impl_->actors[actor],"attachment draw requires active frame");
    ActorRenderOptions options;options.alpha_queue=&impl_->queues.Get(SceneQueueRole::geometry);
    (void)impl_->actors[actor]->Render({},std::move(options));
}
void ChapterSceneRenderer::PrepareBoundPlayer(std::size_t slot){
    Contract(!impl_->frame&&slot<impl_->players.size()&&impl_->players[slot],"canonical player preparation outside loaded idle owner");
    auto& player=*impl_->players[slot];const auto binding=player.binding.lock();
    Contract(binding&&!binding->GraphicsRetired()&&!binding->WorldHandle().value,"canonical player requires actual explicit resource owner");player.prepared=true;
}
void ChapterSceneRenderer::SetPlayerSceneGeometry(std::size_t slot,bool enabled){
    Contract(!impl_->frame&&slot<impl_->players.size()&&impl_->players[slot],"player geometry binding requires a live idle resource");
    const auto binding=impl_->players[slot]->binding.lock();
    Contract(binding&&!binding->GraphicsRetired()&&!binding->WorldHandle().value,"player geometry binding requires its explicit canonical resource");
    impl_->players[slot]->player_scene_geometry=enabled;
}
bool ChapterSceneRenderer::PlayerSceneGeometryRegistered(std::size_t slot)const{
    Contract(slot<impl_->players.size()&&impl_->players[slot],"player geometry query requires its actual resource");
    return impl_->players[slot]->player_scene_geometry;
}
std::uint32_t ChapterSceneRenderer::DrawAnimatedPlayer(std::size_t slot,std::span<const DrawAppearance> appearance,ActorAtomicAppearance callback){
    Contract(impl_->frame&&slot<impl_->players.size()&&impl_->players[slot]&&impl_->players[slot]->native_animation&&impl_->players[slot]->prepared,
             "native player draw requires pre-camera root preparation");
    auto& player=*impl_->players[slot];Require(appearance.empty()||appearance.size()==player.triangles.size(),"player appearance count mismatch");
    Contract(player.player_scene_geometry,"explicit player draw without active scene geometry queue binding");
    Contract(!player.characterSubmitted,"player character resource submitted twice in one frame");player.characterSubmitted=true;
    ActorRenderOptions options;options.alpha_queue=&impl_->queues.Get(SceneQueueRole::geometry);options.submission_observer=impl_->Observe(ChapterSubmissionKind::player,slot);
    options.atomic_appearance=std::move(callback);
    if(player.weapon_visuals)player.weapon_visuals->Render(*options.alpha_queue);
    if(auto binding=player.binding.lock()){
        std::uint32_t count{};
        (void)binding->RenderActorBody([&](const std::array<float,4>& sphere){SphereVisibility visible;std::string error;
            Require(impl_->backend.device().classifySphere(sphere,visible,error),error);return visible!=SphereVisibility::outside;
        },[&]{count=player.Render(appearance,std::move(options));});return count;
    }
    return player.Render(appearance,std::move(options));
}
void ChapterSceneRenderer::Clear(){Contract(impl_->dynamic.empty(),"retire dynamic actors before clearing the scene");auto next=std::make_shared<Impl>(impl_->backend,impl_->shadowMode);impl_.swap(next);}
SceneObjectResourceFactory ChapterSceneRenderer::ObjectResourceFactory(){
    Contract(!impl_->frame&&bool(impl_->worldBinding),"chapter object factory requires an uploaded original world outside a frame");
    return [scene=std::weak_ptr<Impl>(impl_)](std::size_t,const SceneObjectState& state){
        auto owner=scene.lock();Contract(bool(owner)&&!owner->frame,"chapter object factory's scene is retired or drawing");
        Contract(state.actor&&*state.actor<owner->actors.size(),"chapter object factory has no arena actor");
        auto& actor=*owner->actors[*state.actor];
        Contract(actor.name==state.name&&actor.gobType==state.type,"chapter object factory source identity mismatch");
        Contract(!actor.restoreBinding,"restored chapter object requires the resume factory");
        Contract(actor.binding.expired(),"chapter object already has an actual resource owner");
        auto resource=BindSceneObjectResource(actor.renderer,owner->worldBinding);
        actor.binding=resource;return resource;
    };
}
ChapterObjectRuntimeState ChapterSceneRenderer::CaptureObjectRuntimeState()const{
    const auto& s=*impl_;
    Contract(s.effects.EmptyResources()&&std::none_of(s.players.begin(),s.players.end(),[](const auto& player){return bool(player);}),
             "chapter object checkpoint does not cover player/effect owners or their global Frame order");
    return CaptureObjectResources();
}
ChapterObjectRuntimeState ChapterSceneRenderer::CaptureObjectResources()const{
    const auto& s=*impl_;
    Contract(!s.frame&&s.queues.Empty()&&bool(s.worldBinding),"chapter checkpoint requires an idle uploaded original world");
    auto data=std::make_shared<ChapterObjectRuntimeState::Data>();
    data->shadowMode=s.shadowMode;
    data->fog=s.fog;
    data->water=s.water;data->clock=s.clock;
    const auto save=[](const SceneResource& layer){
        return ChapterObjectRuntimeState::Data::Layer{layer.source,layer.uvBytes,layer.sky,layer.kind,layer.distance,layer.uv_provider,layer.bound_uv,layer.diagnostic_uv,layer.culling};
    };
    data->world=save(s.world);for(const auto& layer:s.environment)data->environment.push_back(save(layer));
    std::vector<SceneWorldActorHandle> handles;
    for(std::size_t i=0;i<s.actors.size();++i){
        if(!s.actors[i]){data->actors.emplace_back(std::nullopt);continue;}
        const auto& actor=*s.actors[i];const auto binding=actor.binding.lock();
        Contract(!actor.restoreBinding||bool(binding),"chapter restore bindings are not fully resumed");
        const auto* prepared=dynamic_cast<const RestoredSceneObjectResource*>(binding.get());
        Contract(!prepared||!prepared->PreparedForResume(),"chapter cannot checkpoint uncommitted resume resources");
        const auto handle=s.worldBinding->ActorHandle(*actor.renderer);
        Contract(!binding||(!binding->GraphicsRetired()&&binding->WorldHandle()==handle),"chapter object binding is retired or has foreign membership");
        Contract(!handle.value||bool(binding),"chapter world entry has no actual game resource owner");
        data->actors.emplace_back(ChapterObjectRuntimeState::Data::Object{actor.source,actor.renderer->CaptureRuntimeState(),actor.name,actor.gobType,bool(binding),actor.cpu_owner,actor.native_animation,
            actor.shadow_source,actor.shadow_names,actor.uv_absence_verified,actor.script_npc});
        if(handle.value){handles.push_back(handle);data->members.push_back(i);}
    }
    for(const auto& [id,item]:s.dynamic){
        Contract(s.worldBinding->ActorHandle(*item.actor->renderer)==item.handle,"dynamic actor membership differs");
        data->dynamic.push_back({id,item.actor->source,item.actor->renderer->CaptureRuntimeState()});
        data->dynamic_members.push_back(id);handles.push_back(item.handle);
    }
    data->membership=s.worldBinding->CaptureRuntimeState(handles);
    ChapterObjectRuntimeState state;state.data_=std::move(data);return state;
}
ChapterRuntimeState ChapterSceneRenderer::CaptureRuntimeState(std::span<ActorRenderer* const> external)const{
    return CaptureRuntimeStateImpl(external,false);
}
ChapterRuntimeState ChapterSceneRenderer::CaptureRuntimeStateWithShadows(std::span<ActorRenderer* const> external)const{
    return CaptureRuntimeStateImpl(external,true);
}
ChapterRuntimeState ChapterSceneRenderer::CaptureRuntimeStateImpl(std::span<ActorRenderer* const> external,bool shadows)const{
    auto data=std::make_shared<ChapterRuntimeState::Data>();data->objects=CaptureObjectResources();
    for(std::size_t i=0;i<impl_->players.size();++i)if(const auto& player=impl_->players[i]){
        const auto binding=player->binding.lock();
        const auto* prepared=dynamic_cast<const RestoredSceneObjectResource*>(binding.get());
        Contract(!player->restoreBinding||bool(binding),"chapter player restore binding is not resumed");
        Contract(!prepared||!prepared->PreparedForResume(),"chapter cannot checkpoint an uncommitted player candidate");
        Contract((shadows||!binding)&&(!binding||(!binding->GraphicsRetired()&&!binding->WorldHandle().value))&&player->renderer->WorldBindingCount()==0,
                 "chapter internal player has an uncoordinated external/world binding");
        data->players[i]=ChapterRuntimeState::Data::Player{player->source,player->renderer->CaptureRuntimeState(),player->cpu_owner,player->native_animation,
            bool(binding),player->shadow_source,player->shadow_names,player->uv_absence_verified,player->player_scene_geometry};
    }
    data->effects=impl_->effects.Capture();
    // Frame collection also rejects independently owned clean roots. Current
    // immediate effect renderers own textures/streams and no Frames; a backend
    // with additional unregistered Frame owners must reject this capture.
    data->frames=CaptureFrameRuntimeStateImpl(external,shadows);
    ChapterRuntimeState state;state.data_=std::move(data);return state;
}
void ChapterSceneRenderer::RestoreRuntimeState(const ChapterRuntimeState& state,std::span<ActorRenderer* const> external){
    RestoreRuntimeStateImpl(state,external,true);
}
void ChapterSceneRenderer::RestoreResourceRuntimeState(const ChapterRuntimeState& state,std::span<ActorRenderer* const> external){
    RestoreRuntimeStateImpl(state,external,false);
}
void ChapterSceneRenderer::RestoreRuntimeStateImpl(const ChapterRuntimeState& state,std::span<ActorRenderer* const> external,bool frames){
    Contract(bool(state.data_),"empty chapter resource checkpoint");
    if(frames)for(const auto& player:state.data_->players)Contract(!player||!player->bound,"canonical players require prepared component restoration before global Frames");
    Contract(!impl_->frame&&impl_->queues.Empty()&&!impl_->world.renderer&&impl_->actors.empty()&&impl_->effects.EmptyResources()&&
             std::none_of(impl_->players.begin(),impl_->players.end(),[](const auto& player){return bool(player);}),
             "chapter resource restoration requires a fresh empty resource owner");
    // Keep every candidate resource local until its actor/world state and the
    // complete Frame/camera layer have validated. No game producer is replayed.
    const auto original=impl_->backend.CaptureFrameRuntimeState({},external);
    auto candidate=std::make_unique<ChapterSceneRenderer>(impl_->backend,impl_->shadowMode);
    const auto ambient=[&](const auto& saved){
        std::string error;
        if(saved){std::array<float,4> color;for(unsigned i=0;i<4;++i)color[i]=std::bit_cast<float>((*saved)[i]);Require(impl_->backend.device().setAmbientLight(color,error),error);}
        else Require(impl_->backend.device().clearAmbientLight(error),error);
    };
    try{
        candidate->SetSubmissionObserver(impl_->observer);
        candidate->RestoreObjectRuntimeState(state.data_->objects);
        for(std::size_t i=0;i<state.data_->players.size();++i)if(const auto& player=state.data_->players[i]){
            auto resource=std::make_unique<ActorResource>(impl_->backend,player->source,false);
            resource->renderer->RestoreRuntimeState(player->source,player->runtime);
            resource->cpu_owner=player->owner;resource->native_animation=player->native_animation;
            resource->restoreBinding=player->bound;resource->shadow_source=player->shadow_source;
            resource->shadow_names=player->shadow_names;resource->uv_absence_verified=player->uv_absence_verified;
            resource->player_scene_geometry=player->scene_geometry;
            candidate->impl_->players[i]=std::move(resource);
        }
        candidate->impl_->effects.Restore(state.data_->effects);
        if(frames){ambient(state.data_->frames.camera.ambient);candidate->RestoreFrameRuntimeState(state.data_->frames,external);}
        impl_.swap(candidate->impl_);
    }catch(...){
        // Candidate construction can touch ambient/camera/dirty-root state.
        // Release its actual resources before restoring the original empty
        // domain and external owners. No partial candidate is published.
        candidate.reset();ambient(original.camera.ambient);impl_->backend.RestoreFrameRuntimeState(original,{},external);throw;
    }
}
void ChapterSceneRenderer::RestoreObjectRuntimeState(const ChapterObjectRuntimeState& state){
    Contract(bool(state.data_),"empty chapter object checkpoint");
    Contract(state.data_->shadowMode==impl_->shadowMode,"chapter checkpoint shadow configuration differs");
    Contract(!impl_->frame&&impl_->queues.Empty()&&!impl_->world.renderer&&impl_->actors.empty()&&impl_->effects.EmptyResources()&&
             std::none_of(impl_->players.begin(),impl_->players.end(),[](const auto& player){return bool(player);}),
             "chapter restoration requires a fresh empty resource owner");
    const auto& data=*state.data_;auto next=std::make_shared<Impl>(impl_->backend,impl_->shadowMode);next->observer=impl_->observer;
    next->fog=data.fog;
    const auto build=[&](const ChapterObjectRuntimeState::Data::Layer& saved){
        SceneResource layer;layer.source=saved.source;layer.sky=saved.sky;layer.kind=saved.kind;layer.uvBytes=saved.uv;layer.distance=saved.distance;
        layer.uv_provider=saved.uv_provider;layer.bound_uv=saved.bound_uv;layer.diagnostic_uv=saved.diagnostic_uv;
        layer.culling=saved.culling;
        layer.renderer=next->backend.createScene();layer.renderer->Build(layer.source);
        if(layer.diagnostic_uv&&layer.uvBytes)layer.uv=std::make_unique<UvAnimationDictionary>(layer.uvBytes);
        return layer;
    };
    next->world=build(data.world);for(const auto& layer:data.environment)next->environment.push_back(build(layer));
    for(const auto& optional:data.actors){
        if(!optional){next->actors.push_back(nullptr);continue;}
        const auto& saved=*optional;
        auto actor=std::make_unique<ActorResource>(next->backend,saved.source,false);
        actor->renderer->RestoreRuntimeState(saved.source,saved.runtime);actor->name=saved.name;actor->gobType=saved.type;
        actor->cpu_owner=saved.owner;actor->native_animation=saved.native_animation;
        actor->shadow_source=saved.shadow_source;actor->shadow_names=saved.shadow_names;actor->uv_absence_verified=saved.uv_absence_verified;
        actor->restoreBinding=saved.bound;actor->script_npc=saved.script_npc;next->actors.push_back(std::move(actor));
    }
    for(const auto& saved:data.dynamic){
        auto actor=std::make_unique<ActorResource>(next->backend,saved.source,false);
        actor->renderer->RestoreRuntimeState(saved.source,saved.runtime);
        const auto [it,inserted]=next->dynamic.emplace(saved.identity,Impl::DynamicActor{std::move(actor),{}});
        Contract(inserted,"duplicate dynamic actor identity in checkpoint");
    }
    std::vector<SceneRenderer*> layers;for(auto& layer:next->environment)if(layer.kind!="sky"&&layer.kind!="water")layers.push_back(layer.renderer.get());
    next->worldBinding=next->backend.createSceneWorld(*next->world.renderer,layers);
    Require(bool(next->worldBinding),"chapter restore requires original BSP world support");
    std::vector<ActorRenderer*> actors;for(auto i:data.members)actors.push_back(next->actors.at(i)->renderer.get());
    for(auto id:data.dynamic_members)actors.push_back(next->dynamic.at(id).actor->renderer.get());
    const auto handles=next->worldBinding->RestoreRuntimeState(data.membership,actors);
    Require(handles.size()==actors.size(),"chapter restore returned incomplete world handles");
    for(std::size_t i=0;i<data.dynamic_members.size();++i)next->dynamic.at(data.dynamic_members[i]).handle=handles[data.members.size()+i];
    next->BindSequence(data.water,data.clock);
    std::string error;Require(next->backend.device().setAmbientLight({1,1,1,1},error),error);
    impl_.swap(next);
}
SceneObjectResourceRestoreFactory ChapterSceneRenderer::ObjectResourceRestoreFactory(){
    Contract(!impl_->frame&&bool(impl_->worldBinding),"chapter resume factory requires an idle restored world");
    return [scene=std::weak_ptr<Impl>(impl_)](std::size_t,const SceneObjectState& state,const Matrix& model){
        const auto owner=scene.lock();Contract(bool(owner)&&!owner->frame,"chapter resume factory's scene is retired or drawing");
        Contract(state.actor&&*state.actor<owner->actors.size(),"chapter resume factory has no arena actor");
        auto& actor=*owner->actors[*state.actor];
        Contract(actor.restoreBinding&&actor.name==state.name&&actor.gobType==state.type,"chapter resume source identity mismatch");
        Contract(actor.binding.expired(),"chapter restored object already has an actual resource owner");
        const auto handle=owner->worldBinding->ActorHandle(*actor.renderer);
        Contract(bool(handle.value)==state.world_attached,"chapter resume membership differs from game state");
        auto resource=RestoreSceneObjectResource(actor.renderer,owner->worldBinding,model,handle);
        actor.binding=resource;return resource;
    };
}
RenderFrameRuntimeState ChapterSceneRenderer::CaptureFrameRuntimeState(std::span<ActorRenderer* const> external)const{
    return CaptureFrameRuntimeStateImpl(external,false);
}
RenderFrameRuntimeState ChapterSceneRenderer::CaptureFrameRuntimeStateWithShadows(std::span<ActorRenderer* const> external)const{
    return CaptureFrameRuntimeStateImpl(external,true);
}
RenderFrameRuntimeState ChapterSceneRenderer::CaptureFrameRuntimeStateImpl(std::span<ActorRenderer* const> external,bool shadows)const{
    Contract(!impl_->treeShadows||!impl_->treeShadows->HasLiveResources(),
             "chapter Frame checkpoint requires disposable tree shadow GPU owners to be invalidated");
    Contract(std::none_of(impl_->characterShadows.begin(),impl_->characterShadows.end(),[](const auto& shadow){return bool(shadow);}),
             "chapter Frame checkpoint requires disposable character preview shadows to be retired");
    Contract(!impl_->frame&&impl_->queues.Empty()&&std::none_of(impl_->players.begin(),impl_->players.end(),[](const auto& p){return p&&p->prepared;})&&
             std::none_of(impl_->actors.begin(),impl_->actors.end(),[](const auto& a){return a&&a->native_animation&&a->prepared;}),
             "chapter Frame checkpoint requires retired queues/preparations outside a frame");
    std::vector<SceneRenderer*> scenes{impl_->world.renderer.get()};for(const auto& layer:impl_->environment)scenes.push_back(layer.renderer.get());
    std::vector<ActorRenderer*> actors;for(const auto& actor:impl_->actors)if(actor)actors.push_back(actor->renderer.get());
    for(const auto& [id,item]:impl_->dynamic){(void)id;actors.push_back(item.actor->renderer.get());}
    for(const auto& player:impl_->players)if(player)actors.push_back(player->renderer.get());
    actors.insert(actors.end(),external.begin(),external.end());
    if(shadows){
        std::vector<std::shared_ptr<SceneObjectResource>> owners;std::vector<const ActorShadowMask*> masks;
        const auto add=[&](const auto& actor){if(auto binding=actor.binding.lock()){if(auto* mask=binding->BorrowShadowFrameMask()){masks.push_back(mask);owners.push_back(std::move(binding));}}};
        for(const auto& actor:impl_->actors)if(actor)add(*actor);
        for(const auto& player:impl_->players)if(player)add(*player);
        return impl_->backend.CaptureFrameRuntimeStateWithShadows(scenes,actors,masks);
    }
    return impl_->backend.CaptureFrameRuntimeState(scenes,actors);
}
void ChapterSceneRenderer::RestoreFrameRuntimeState(const RenderFrameRuntimeState& state,std::span<ActorRenderer* const> external){
    RestoreFrameRuntimeStateImpl(state,external,false);
}
void ChapterSceneRenderer::RestoreFrameRuntimeStateWithShadows(const RenderFrameRuntimeState& state,std::span<ActorRenderer* const> external){
    RestoreFrameRuntimeStateImpl(state,external,true);
}
void ChapterSceneRenderer::RestoreFrameRuntimeStateImpl(const RenderFrameRuntimeState& state,std::span<ActorRenderer* const> external,bool shadows){
    Contract(!impl_->treeShadows||!impl_->treeShadows->HasLiveResources(),
             "chapter Frame restore requires disposable tree shadow GPU owners to be invalidated");
    Contract(std::none_of(impl_->characterShadows.begin(),impl_->characterShadows.end(),[](const auto& shadow){return bool(shadow);}),
             "chapter Frame restore requires disposable character preview shadows to be retired");
    Contract(!impl_->frame&&impl_->queues.Empty(),"chapter Frame restoration requires retired queues outside a frame");
    std::vector<SceneRenderer*> scenes{impl_->world.renderer.get()};for(const auto& layer:impl_->environment)scenes.push_back(layer.renderer.get());
    std::vector<ActorRenderer*> actors;for(const auto& actor:impl_->actors)if(actor)actors.push_back(actor->renderer.get());
    for(const auto& [id,item]:impl_->dynamic){(void)id;actors.push_back(item.actor->renderer.get());}
    for(const auto& player:impl_->players)if(player)actors.push_back(player->renderer.get());
    actors.insert(actors.end(),external.begin(),external.end());
    if(shadows){
        std::vector<std::shared_ptr<SceneObjectResource>> owners;std::vector<const ActorShadowMask*> masks;
        const auto add=[&](const auto& actor){if(auto binding=actor.binding.lock()){if(auto* mask=binding->BorrowShadowFrameMask()){masks.push_back(mask);owners.push_back(std::move(binding));}}};
        for(const auto& actor:impl_->actors)if(actor)add(*actor);
        for(const auto& player:impl_->players)if(player)add(*player);
        impl_->backend.RestoreFrameRuntimeStateWithShadows(state,scenes,actors,masks);return;
    }
    impl_->backend.RestoreFrameRuntimeState(state,scenes,actors);
}
bool ChapterSceneRenderer::ObjectResourceBound(std::size_t actor)const{const auto& resource=impl_->actors.at(actor);return resource&&!resource->binding.expired();}
std::uint32_t ChapterSceneRenderer::PrepareObject(std::size_t actor,bool visible,std::span<const DrawAppearance> appearance,ActorAtomicAppearance callback){
    Contract(!impl_->frame,"chapter object appearance must be prepared before camera begin");
    auto& target=*impl_->actors.at(actor);const auto resource=target.binding.lock();Contract(bool(resource),"chapter object has no actual resource binding");
    Contract(appearance.empty()||appearance.size()==target.triangles.size(),"chapter object appearance count mismatch");
    Contract(appearance.empty()||!callback,"chapter object has both deferred and precomputed appearance");
    std::vector<DrawAppearance> next(appearance.begin(),appearance.end());target.appearance=std::move(next);target.visible=visible;target.prepared=true;
    target.atomic_appearance=std::move(callback);target.submitted_triangles=0;
    return visible&&resource->WorldHandle().value&&!target.atomic_appearance?target.Count(target.appearance):0;
}
std::uint32_t ChapterSceneRenderer::PreparedObjectTriangles(std::size_t actor)const{
    const auto& resource=*impl_->actors.at(actor);
    Contract(impl_->frame&&resource.prepared,"chapter object counts require its actual prepared frame");
    return !resource.visible?0:resource.atomic_appearance?resource.submitted_triangles:resource.Count(resource.appearance);
}
void ChapterSceneRenderer::SynchronizeWorldObjects(){
    Require(!impl_->frame&&bool(impl_->worldBinding),"chapter world synchronization requires its creating owner before camera begin");
    impl_->worldBinding->Synchronize();
}
void ChapterSceneRenderer::AddDynamicWorldActor(std::uint32_t identity,const Actor& source,const Matrix& transform){
    auto& s=*impl_;
    Contract(identity&&!s.frame&&s.queues.Empty()&&bool(s.worldBinding),"dynamic actor requires an identity and idle world");
    Contract(!s.dynamic.contains(identity),"dynamic actor identity already exists");
    auto actor=std::make_unique<ActorResource>(s.backend,source);
    actor->renderer->SetInstanceMatrix(transform);
    const auto [it,inserted]=s.dynamic.emplace(identity,Impl::DynamicActor{std::move(actor),{}});
    Contract(inserted,"dynamic actor identity already exists");
    try{
        ActorRenderer* value=it->second.actor->renderer.get();
        const auto handles=s.worldBinding->AttachActors(std::span<ActorRenderer* const>(&value,1));
        Require(handles.size()==1&&handles[0].value,"dynamic actor world attachment failed");
        it->second.handle=handles[0];
    }catch(...){s.dynamic.erase(it);throw;}
}
void ChapterSceneRenderer::SetDynamicWorldActorTransform(std::uint32_t identity,const Matrix& transform){
    Contract(!impl_->frame&&impl_->queues.Empty(),"dynamic actor transform requires an idle frame");
    impl_->dynamic.at(identity).actor->renderer->SetInstanceMatrix(transform);
}
void ChapterSceneRenderer::SetDynamicWorldActorColour(std::uint32_t identity,std::uint32_t colour){
    Contract(!impl_->frame&&impl_->queues.Empty(),"dynamic actor colour requires an idle frame");
    impl_->dynamic.at(identity).actor->renderer->SetMaterialColor(colour);
}
ActorPoseConsumer ChapterSceneRenderer::DynamicWorldActorAnimationConsumer(std::uint32_t identity){
    Contract(!impl_->frame&&impl_->queues.Empty(),"dynamic actor animation requires an idle frame");
    return impl_->dynamic.at(identity).actor->renderer->OriginalAnimationConsumer();
}
void ChapterSceneRenderer::RemoveDynamicWorldActor(std::uint32_t identity){
    auto& s=*impl_;Contract(!s.frame&&s.queues.Empty(),"dynamic actor retirement requires an idle frame");
    const auto it=s.dynamic.find(identity);Contract(it!=s.dynamic.end(),"unknown dynamic actor identity");
    const auto handle=it->second.handle;s.worldBinding->DetachActors(std::span<const SceneWorldActorHandle>(&handle,1));
    s.dynamic.erase(it);
}
bool ChapterSceneRenderer::HasDynamicWorldActor(std::uint32_t identity)const noexcept{return impl_->dynamic.contains(identity);}
std::size_t ChapterSceneRenderer::DynamicWorldActorCount()const{
    const auto& s=*impl_;Contract(bool(s.worldBinding),"dynamic actor count requires a live world");
    for(const auto& [id,item]:s.dynamic){(void)id;Contract(item.handle.value&&s.worldBinding->ActorHandle(*item.actor->renderer)==item.handle,"dynamic actor lost world membership");}
    return s.dynamic.size();
}
std::vector<SceneWorldAssociation> ChapterSceneRenderer::WorldAssociations()const{
    Require(bool(impl_->worldBinding),"chapter world associations require their actual world");
    std::map<std::uint64_t,std::size_t> identities;
    for(std::size_t i=0;i<impl_->actors.size();++i){
        if(!impl_->actors[i])continue;
        const auto handle=impl_->worldBinding->ActorHandle(*impl_->actors[i]->renderer);
        if(handle.value)Require(identities.emplace(handle.value,i).second,"duplicate chapter object world entry");
    }
    std::map<std::uint64_t,std::uint32_t> dynamicIdentities;
    for(const auto& [id,item]:impl_->dynamic)
        Require(dynamicIdentities.emplace(item.handle.value,id).second,"duplicate dynamic actor world entry");
    auto ties=impl_->worldBinding->Associations();
    for(auto& tie:ties)if(tie.actor){
        const auto found=identities.find(tie.handle.value);
        if(found!=identities.end()){tie.resource=found->second;continue;}
        const auto dynamic=dynamicIdentities.find(tie.handle.value);
        Require(dynamic!=dynamicIdentities.end(),"chapter world association has no current object owner");
        tie.resource=dynamic->second;tie.dynamic_actor=true;
    }
    return ties;
}
void ChapterSceneRenderer::SetSubmissionObserver(ChapterSubmissionObserver observer){Require(!impl_->frame,"chapter observer cannot change during a frame");impl_->observer=std::move(observer);}
void ChapterSceneRenderer::SetDiagnosticWorldCulling(SceneCulling culling){Require(!impl_->frame,"chapter culling cannot change during a frame");impl_->world.culling=culling;}
SceneRenderQueue& ChapterSceneRenderer::FrameQueue(SceneQueueRole role){Require(impl_->frame&&!impl_->scenePass,"chapter frame queue is outside its submission phase");return impl_->queues.Get(role);}
void ChapterSceneRenderer::BeginFrame(const RenderCamera& camera,float seconds,IEffectCameraObjectRenderFactory* camera_effects){
    Require(!impl_->frame && impl_->world.renderer && std::isfinite(seconds) && seconds>=0,"invalid chapter render frame");
    Require(impl_->queues.Empty(),"previous chapter queues were not drained");
#ifdef __SWITCH__
    const auto actors=[&]{profile::Scope timing("vulkan.begin.object_views");return impl_->ObjectViews();}();
#else
    const auto actors=impl_->ObjectViews();
#endif
    Contract(!impl_->diagnosticAlternateSelected || actors.empty(),"alternate BSP does not own game world entries");
    std::string error;auto& device=impl_->backend.device();
#ifdef __SWITCH__
    {profile::Scope timing("vulkan.begin.camera_setup");
#endif
    Require(device.setCamera(camera,error),error);
    if(camera_effects)camera_effects->ApplyPendingCameraOverrides(device);
#ifdef __SWITCH__
    }
    {profile::Scope timing("vulkan.begin.world_sync");
#endif
    if(auto* binding=impl_->ActiveWorldBinding())binding->Synchronize();
#ifdef __SWITCH__
    }
    {profile::Scope timing("vulkan.begin.device");
#endif
    Require(device.beginFrame({0,0,0,255},error),error);
#ifdef __SWITCH__
    }
#endif
    impl_->seconds=seconds;impl_->eye=camera.eye;impl_->frame=true;impl_->worldDrawn=impl_->scenePass=false;
}
void ChapterSceneRenderer::DrawWorld(){
    Require(impl_->frame && !impl_->worldDrawn,"invalid chapter world draw phase");
    // Vulkan world cutouts can color-blend and write depth in the same draw.
    // A late sky cannot then replace black in a partially covered pixel.
    // Draw the existing non-depth-writing sky once, before those world draws.
    if(impl_->backend.needsSkyBackdropBeforeWorld()) {
        profile::Scope timing("scene.world.sky_backdrop");
        impl_->DrawSkyBackdrop();
    }
    auto world=impl_->world.Prepare(impl_->seconds,impl_->eye);
    world.options.submission_observer=impl_->Observe(ChapterSubmissionKind::world,0u);
    if(impl_->backend.defersWorldAlphaUntilOpaque()){
        // Sort translucent world surfaces together with character geometry.
        // A later, separate world flush traps the clear color under fur edges.
        world.options.alpha_queue=&impl_->queues.Get(SceneQueueRole::geometry);
        world.options.world_alpha_sort_eye=impl_->eye;
    }
    if(auto* binding=impl_->ActiveWorldBinding()){
        std::vector<SceneResource::Prepared> prepared;
        for(std::size_t i=0;i<impl_->environment.size();++i){auto& layer=impl_->environment[i];if(layer.kind!="sky"&&layer.kind!="water"){
            auto frame=layer.Prepare(impl_->seconds,impl_->eye,&impl_->queues.Get(SceneQueueRole::environment));frame.options.submission_observer=impl_->Observe(ChapterSubmissionKind::environment,i);prepared.push_back(std::move(frame));
        }}
        std::vector<SceneWorldLayer> views;for(const auto& frame:prepared)views.push_back(frame.View());
        const auto actors=impl_->ObjectViews();
        for(auto& actor:impl_->actors)if(actor)if(auto resource=actor->binding.lock())if(resource->WorldHandle().value)actor->worldSubmitted=true;
        binding->Render(world.appearance,world.options,views,actors);
    }else{
        impl_->world.renderer->Render(world.appearance,world.options);
        for(auto& layer:impl_->environment)if(layer.kind!="sky" && layer.kind!="water")layer.Draw(impl_->seconds,impl_->eye,&impl_->queues.Get(SceneQueueRole::environment));
    }
    impl_->worldDrawn=true;
}
void ChapterSceneRenderer::UpdatePlayerShadow(std::size_t slot,std::span<const Matrix> frames,const Matrix& model,
    const std::array<float,3>& sunDirection,float strength){
    Require(!impl_->frame&&slot<impl_->players.size()&&bool(impl_->players[slot]),
            "player shadow update requires a bound player before camera begin");
    if(impl_->shadowMode==ChapterShadowMode::disabled)return;
    auto& shadow=impl_->characterShadows[slot];
    if(!shadow)shadow=std::make_unique<ChapterCharacterShadowPass>(impl_->backend,impl_->players[slot]->source);
    shadow->Update(frames,model,sunDirection,strength);
}
ShadowProjectionStats ChapterSceneRenderer::DrawCharacterShadows(){
    Require(impl_->frame&&impl_->worldDrawn&&!impl_->scenePass&&bool(impl_->worldBinding),
            "character shadow projection requires the active frame after the world");
    ShadowProjectionStats total;
    for(const auto& shadow:impl_->characterShadows)if(shadow&&shadow->Ready()){
        const auto stats=shadow->Draw([world=impl_->worldBinding](const auto& box,const auto& visit){world->QueryShadowGround(box,visit);});
        total.triangles+=stats.triangles;total.batches+=stats.batches;total.vertices+=stats.vertices;
    }
    return total;
}
void ChapterSceneRenderer::SetTreeShadowsEnabled(bool enabled){
    if(impl_->shadowMode==ChapterShadowMode::disabled)return;
    Contract(bool(impl_->treeShadows),"tree shadows require the original Q01/Q01 arena");
    impl_->treeShadows->SetEnabled(enabled);
}
void ChapterSceneRenderer::UpdateTreeShadows(const std::array<float,3>& sunDirection,float strength,unsigned refreshBudget,const std::array<float,3>& focusPosition){
    if(impl_->shadowMode==ChapterShadowMode::disabled){Require(!impl_->frame,"tree shadow updates require an idle chapter renderer");return;}
    Require(!impl_->frame&&bool(impl_->treeShadows),"tree shadow updates require an idle Q01/Q01 arena");
    impl_->treeShadows->Update(sunDirection,strength,refreshBudget,focusPosition);
}
ShadowProjectionStats ChapterSceneRenderer::DrawTreeShadows(){
    if(impl_->shadowMode==ChapterShadowMode::disabled){Require(impl_->frame,"tree shadow draw requires an active frame");return {};}
    Require(impl_->frame&&impl_->worldDrawn&&!impl_->scenePass&&bool(impl_->worldBinding)&&bool(impl_->treeShadows),
            "tree shadow projection requires the active Q01 frame after the world");
    return impl_->treeShadows->Draw(*impl_->worldBinding);
}
ChapterTreeShadowStats ChapterSceneRenderer::TreeShadowStats()const{
    return impl_->treeShadows?impl_->treeShadows->Stats():ChapterTreeShadowStats{};
}
void ChapterSceneRenderer::InvalidateTreeShadows(){
    Require(!impl_->frame,"tree shadow invalidation requires an idle chapter renderer");
    if(impl_->treeShadows)impl_->treeShadows->Invalidate();
}
RenderTexturePixels ChapterSceneRenderer::CapturePlayerShadowMask(std::size_t slot)const{
    Require(!impl_->frame&&slot<impl_->characterShadows.size()&&bool(impl_->characterShadows[slot]),
            "player shadow mask capture requires an idle updated slot");
    return impl_->characterShadows[slot]->CaptureMask();
}
void ChapterSceneRenderer::InvalidateCharacterShadows(){
    Require(!impl_->frame,"character shadow invalidation requires an idle chapter renderer");
    for(auto& shadow:impl_->characterShadows)shadow.reset();
}
void ChapterSceneRenderer::DrawScenePass(){
    Require(impl_->frame && impl_->worldDrawn && !impl_->scenePass,"invalid chapter scene tail phase");
    Require(bool(impl_->sequence),"chapter sequence owner is not loaded");
    std::function<void()> sky,water;
    for(auto& layer:impl_->environment){
        if(layer.kind=="sky"&&!impl_->backend.needsSkyBackdropBeforeWorld())sky=[this]{impl_->DrawSkyBackdrop();};
        // A scene can animate the same clump that was discovered as an
        // environment layer. Do not submit the static copy over the animation.
        if(layer.kind=="water" && !(impl_->renders_water_sequence && impl_->water->uses_environment_clump))
            water=[this]{for(auto& resource:impl_->environment)if(resource.kind=="water")resource.Draw(impl_->seconds,impl_->eye);};
    }
    RenderChapterScenePass({true,1,std::move(sky),std::move(water),*impl_->sequence},impl_->queues);
    impl_->scenePass=true;
}
void ChapterSceneRenderer::ReplayWorldForDiagnostics(){
    Require(impl_->frame&&impl_->scenePass,"world replay requires the completed scene pass");
    const auto world=impl_->world.Prepare(impl_->seconds,impl_->eye);
    auto& renderer=impl_->diagnosticAlternateSelected?*impl_->diagnosticAlternateWorld:*impl_->world.renderer;
    renderer.Render(world.appearance,world.options);
}
const std::optional<FogConfigState>& ChapterSceneRenderer::SceneFogConfig()const{return impl_->fog;}
void ChapterSceneRenderer::ApplySceneRenderState(){
    Contract(impl_->frame,"scene render-state apply requires the active main frame");
    ApplyChapterFog(impl_->fog,impl_->backend.device());
}
void ChapterSceneRenderer::ClearSceneRenderState(){
    Contract(impl_->frame,"scene render-state clear requires the active main frame");
    ClearChapterFog(impl_->fog,impl_->backend.device());
}
std::uint32_t ChapterSceneRenderer::DrawActor(std::size_t actor,std::span<const Matrix> frames,const Matrix& model,std::span<const DrawAppearance> appearance,ActorAtomicAppearance callback){
    Require(impl_->frame && actor<impl_->actors.size() && impl_->actors[actor],"invalid chapter scene actor draw");
    return impl_->actors[actor]->Draw(frames,model,appearance,impl_->queues.Get(SceneQueueRole::geometry),impl_->Observe(ChapterSubmissionKind::actor,actor),std::move(callback));
}
std::uint32_t ChapterSceneRenderer::DrawPlayer(std::size_t slot,std::span<const Matrix> frames,const Matrix& model,std::span<const DrawAppearance> appearance,ActorAtomicAppearance callback){
    Require(impl_->frame && slot<impl_->players.size() && impl_->players[slot],"unbound chapter player draw");
    Contract(!impl_->players[slot]->native_animation,"native player animation cannot use draw-time palette overrides");
    return impl_->players[slot]->Draw(frames,model,appearance,impl_->queues.Get(SceneQueueRole::geometry),impl_->Observe(ChapterSubmissionKind::player,slot),std::move(callback));
}
void ChapterSceneRenderer::EndFrame(){
    Require(impl_->frame,"chapter frame already ended");impl_->frame=false;
    impl_->queues.Clear();
    for(auto& actor:impl_->actors)if(actor){actor->prepared=actor->worldSubmitted=actor->characterSubmitted=false;actor->appearance.clear();actor->atomic_appearance={};}
    for(auto& player:impl_->players)if(player)player->prepared=player->characterSubmitted=false;
    std::string error;auto& device=impl_->backend.device();Require(device.endFrame(error),error);Require(device.present(error),error);
}
std::uint32_t ChapterSceneRenderer::DrawEffects(const EffectPlayback& playback,const Matrix& view_projection,
                                               const std::array<float,3>& camera,EffectParticleLook look){
    Require(impl_->frame && impl_->scenePass,"chapter effect draw before scene tail");
    {profile::Scope timing("effects.prepare");impl_->effects.Prepare(playback,view_projection,camera,look);}
    profile::Scope timing("effects.draw");
    return impl_->effects.Draw();
}
const SceneRenderStats& ChapterSceneRenderer::WorldStats()const{Require(bool(impl_->world.renderer),"chapter world not uploaded");return impl_->world.renderer->stats();}
const ActorRenderStats& ChapterSceneRenderer::PlayerStats(std::size_t slot)const{
    Require(slot<impl_->players.size()&&bool(impl_->players[slot]),"chapter player stats require a bound resource");return impl_->players[slot]->renderer->stats();
}
const ActorRenderStats& ChapterSceneRenderer::ActorStats(std::size_t index)const{
    Require(index<impl_->actors.size()&&impl_->actors[index],"chapter actor stats require a bound resource");return impl_->actors[index]->renderer->stats();
}
std::size_t ChapterSceneRenderer::ActorCount()const{return impl_->actors.size();}
RenderBackend& ChapterSceneRenderer::Backend(){return impl_->backend;}
}
