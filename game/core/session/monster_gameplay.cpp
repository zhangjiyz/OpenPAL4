#include "core/session/monster_gameplay.h"
#include "core/session/field_battle_music.h"
#include "core/session/game_session.h"
#include "core/combat/handoff.h"
#include "core/session/monster_scene_owner.h"
#include "core/characters/monster_scene_interaction.h"
#include "core/characters/monster_scene_gameplay.h"
#include "core/characters/monster_scene_lifecycle.h"
#include "core/characters/monster_collision_callbacks.h"
#include "core/characters/monster_script_visibility.h"
#include "core/characters/monster_blend.h"
#include "core/characters/monster_scene_graphics.h"
#include <iomanip>
#include <stdexcept>
namespace pal4::portable {
namespace {
ChapterHost& Ready(ChapterHost& h){
    if(!h.arena||!h.monster_scene_runtime||!h.monster_graphics||!h.scene_collision||
       !h.combat_host||!h.combat_scripts||!h.monster_scripts||!h.game||!h.arena_skill_state||!h.actor_package||!h.monster_grid_identifiers)
        throw std::logic_error("populated monster composition requires actual chapter/Combat owners");
    if(h.monster_scene_runtime->Monsters().Size()!=h.arena->catalog.monsters.size()||h.arena->catalog.monsters.empty())
        throw std::logic_error("populated monster composition does not match arena");
    if(h.combat_scripts->HandoffBound())throw std::logic_error("chapter monster script handoff already belongs to another owner");
    return h;
}
}
struct ChapterMonsterGameplay::Impl {
    ChapterHost& host;
    MonsterSceneRuntime& scene;
    ChapterCombatHandoff request,scratch;
    FieldBattleMusic field_music;
    ChapterMonsterIdentities identities;
    MonsterPlayerView players;
    MonsterChapterInteraction scripts;
    MonsterSceneGameplay gameplay;
    ChapterMonsterSceneOwner actors;
    std::unique_ptr<MonsterSceneLifecycle> lifecycle;
    std::unique_ptr<MonsterCollisionCallbacks> callbacks;
    struct BlendBackend final:MonsterBlendBackend {
        Impl& p;explicit BlendBackend(Impl& value):p(value){}
        unsigned Find(std::string_view name)override{auto* a=p.scene.FindActor(name);return a?a->ManagerToken():0;}
        std::string_view Name(unsigned token)override{return p.scene.Monsters().Source(p.Actor(token).Handle()).name;}
        unsigned FindInfo(std::string_view name)override{auto* a=p.scene.FindActor(name);return a?a->Behavior().SourceToken():0;}
        void Leave(unsigned token)override{(void)p.lifecycle->LeaveScript(p.Actor(token).Handle());}
        void Enter(unsigned token)override{(void)p.lifecycle->EnterScript(p.Actor(token).Handle());}
        void SetActive(unsigned token)override{p.Actor(token).State().words[0x1f0/4]=1;}
        bool Select(unsigned token,std::string_view name,float blend)override{return SelectMonsterBlendAction(p.scene.Monsters().Playback(p.Actor(token).Handle()),name,blend);}
        void Replace(unsigned token,unsigned source)override{(void)p.Actor(token).ReplaceBehaviorComponent(source,true);}
        void SetColor(unsigned token,unsigned color)override{p.host.monster_graphics->SetMaterialColor(p.Actor(token).Handle(),color);}
    } blend_backend{*this};
    MonsterBlends blends{blend_backend};
    bool closed{},script_bound{};
    MonsterSceneActor& Actor(std::uint32_t manager){
        for(std::size_t i=0;i<scene.ActorCount();++i)if(scene.Actor(i).ManagerToken()==manager)return scene.Actor(i);
        throw std::invalid_argument("chapter monster manager is not owned");
    }
    explicit Impl(ChapterHost& h):host(Ready(h)),scene(*h.monster_scene_runtime),
        request(*h.combat_host),scratch(*h.combat_host),identities(scene.Monsters()),players(h.players,h.controller),
        scripts({h.controller,*h.game,
            [&]{return MonsterSceneScripts::ModulePath(host.arena->description.world,(host.arena->runtime_scene.empty()?host.arena->description.scene:host.arena->runtime_scene));},
            [&](std::string_view function){return StartChapterMonsterScript(host,function);},
            [](std::string_view function){throw std::runtime_error("missing monster scene script: "+std::string(function));},
            [&](std::uint32_t manager,std::uint32_t flag){
                if(flag!=0x40000000u||!lifecycle)throw std::logic_error("invalid chapter monster active-record binding");
                (void)lifecycle->Enqueue(Actor(manager).Handle());
            },
            [&](std::uint32_t manager){if(!lifecycle)throw std::logic_error("monster movement owner missing");lifecycle->UnregisterMovement(Actor(manager).Handle());}}),
        gameplay(scene,players,h.arena->collision,scripts,*h.arena_skill_state,request,
            [&]{return host.arena->description.world;},
            [&](std::string_view name){
                if(host.application_states && host.application_states->CurrentStateId()==3u) {
                    // Only the monster encounter handoff reaches this callback.
                    // SDL still owns the scene track until the next media poll.
                    field_music.Begin(host.settings.field_battle_music_resume,host.game_media.get());
                    host.trace<<"field encounter monster="<<name<<" world="<<host.arena->description.world
                              <<" story="<<host.game_globals[0]<<std::endl;
                    host.trace<<"field encounter participants:";
                    for(const auto& participant:request.StateNames())
                        host.trace<<' '<<std::quoted(participant);
                    host.trace<<std::endl;
                }
            }),
        actors(scene,{*h.actor_package,h.arena->collision,gameplay,{},*h.monster_grid_identifiers,h.arena->world,&identities,h.scene_load_generation}){
        try{
            gameplay.Bind();
            lifecycle=std::make_unique<MonsterSceneLifecycle>(scene,*h.monster_graphics,*h.scene_collision);
            callbacks=std::make_unique<MonsterCollisionCallbacks>(MonsterCollisionServices{
                scene,players,h.controller,scripts,scratch,
                [&](std::uint32_t manager){return lifecycle->Registered(Actor(manager).Handle());},
                [&]{if(closed||!scene.ActorsBound()||host.monster_scene_runtime.get()!=&scene)throw std::logic_error("retired chapter monster callbacks");},
                [&]{host.scene_collision->InterruptEventTraversal();},
                [&]{request.ClearStateNames();},[&]{return host.arena->description.world;},
                [&](std::uint32_t manager,float elapsed){gameplay.DispatchCombatPositions(manager,elapsed);},
                [&](std::uint32_t manager,std::int32_t mode){
                    if(host.recovery)host.recovery->Checkpoint(host);
                    gameplay.InitializeCombat(manager,mode);
                },
                [&](std::uint32_t callback,bool entering,std::uint32_t previous){
                    if(!host.scene_events)throw std::logic_error("EVF collision fallback is not bound");
                    host.scene_events->OnCollision(callback,entering,previous);
                },[]{return true;} // This host loads original current-world CSB.
            });
            h.combat_scripts->BindHandoff(request);script_bound=true;
        }catch(...){lifecycle.reset();gameplay.Unbind();actors.Close();throw;}
    }
    void Close(){
        if(closed)return;
        blends.Clear();
        if(script_bound&&host.combat_scripts->HandoffBound())host.combat_scripts->UnbindHandoff();
        script_bound=false;
        lifecycle.reset();callbacks.reset();gameplay.Unbind();actors.Close();closed=true;
    }
    ~Impl(){try{Close();}catch(...){std::terminate();}}
};
ChapterMonsterGameplay::ChapterMonsterGameplay(ChapterHost& host):impl_(std::make_unique<Impl>(host)){}
ChapterMonsterGameplay::~ChapterMonsterGameplay()=default;
void ChapterMonsterGameplay::Close(){impl_->Close();}
void ChapterMonsterGameplay::CollisionEvent(std::uint32_t callback,bool entering,std::uint32_t previous){
    if(impl_->closed)throw std::logic_error("chapter monster gameplay is closed");
    impl_->callbacks->Event(callback,entering,previous);
}
std::size_t ChapterMonsterGameplay::ActorCount()const{return impl_->closed?0:impl_->scene.ActorCount();}
std::uint32_t ChapterMonsterGameplay::WorldToken()const{return impl_->actors.WorldToken();}
bool ChapterMonsterGameplay::SetHide(std::string_view name,bool enabled){
    if(impl_->closed)throw std::logic_error("chapter monster gameplay is closed");
    return SetMonsterScriptHide(impl_->scene,*impl_->lifecycle,name,enabled);
}
bool ChapterMonsterGameplay::SetVisible(std::string_view name,bool visible){
    if(impl_->closed)throw std::logic_error("chapter monster gameplay is closed");
    return SetMonsterScriptVisible(impl_->scene,*impl_->lifecycle,name,visible);
}
bool ChapterMonsterGameplay::GetVisible(std::string_view name) const{
    if(impl_->closed)throw std::logic_error("chapter monster gameplay is closed");
    return GetMonsterScriptVisible(impl_->scene,name);
}
ScriptResponse ChapterMonsterGameplay::StartBlend(ScriptToken token,std::string_view name,float duration,bool wait,bool in){
    if(impl_->closed)throw std::logic_error("chapter monster gameplay is closed");
    return impl_->blends.Start(token,name,duration,wait,in);
}
std::vector<ScriptToken> ChapterMonsterGameplay::AdvanceBlends(float elapsed){
    if(impl_->closed)throw std::logic_error("chapter monster gameplay is closed");
    return impl_->blends.Advance(elapsed);
}
bool ChapterMonsterGameplay::CancelBlend(ScriptToken token){return !impl_->closed && impl_->blends.Cancel(token);}
void ChapterMonsterGameplay::LeaveCombatStateMonsters(){
    if(impl_->closed)throw std::logic_error("chapter monster gameplay is closed");
    // 58F080: remove scene participation, keeping the MST manager/model owned.
    // 58F0B0 clears the retained collection later, after music restoration.
    for(const auto& name:impl_->request.StateNames())
        (void)impl_->lifecycle->LeaveScript(name);
}
FieldBattleMusic& ChapterMonsterGameplay::FieldMusic(){return impl_->field_music;}
void ChapterMonsterGameplay::ClearCombatStateMonsters(){
    if(impl_->closed)throw std::logic_error("chapter monster gameplay is closed");
    impl_->field_music={};
    impl_->request.ClearStateNames();
}
void ChapterMonsterGameplay::WriteReport(std::ostream& output)const{
    if(impl_->closed)throw std::logic_error("chapter monster gameplay is closed");
    WriteMonsterSceneState(impl_->scene,*impl_->lifecycle,output);
}
}
