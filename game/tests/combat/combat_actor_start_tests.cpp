#include "core/combat/combat_role_actor_payload.h"
#include "core/combat/combat_ready_formation.h"
#include "core/combat/combat_actor_start.h"
#include "core/combat/combat_monster_state_events.h"
#include "core/combat/combat_monster_alive_events.h"
#include "core/combat/combat_property_chain.h"
#include "core/combat/combat_world_scene.h"
#include "core/combat/combat_player_model_cache.h"
#include "core/characters/original_player_data.h"
#include "core/combat/combat_actor_action_events.h"
#include "core/combat/portable_combat_actor_state_queries.h"
#include "core/combat/combat_skill_execution.h"
#include "core/combat/combat_skill_system_owner.h"
#include "core/combat/combat_attack_actions.h"
#include "core/combat/combat_command_selection.h"
#include "core/combat/combat_target_command_owner.h"
#include "core/combat/system_owner.h"
#include "core/combat/combat_formula_catalog.h"
#include "core/combat/combat_normal_attack_processor.h"
#include "core/combat/combat_normal_attack_effects.h"
#include "core/combat/combat_normal_attack_probability.h"
#include "core/combat/combat_system_manager_aoe_runtime.h"
#include "media/audio/sound.h"
#include "core/base/random_number_generator.h"
#include <tinyxml.h>
#include <filesystem>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

using namespace pal4::portable;
namespace pal4::portable {
void TestNormalAttackProbability(CombatActorRegistry&,const CombatFormulaCatalog&,CombatSkillSystemOwner&,std::uint32_t,std::uint32_t);
void TestCombatNormalAttackEffects(CombatActorRegistry&,ChapterCombatSystemOwner&,CombatSkillExecution&,CombatNormalAttackProbability&,pal4::RandomNumberGenerator&,std::uint32_t,std::uint32_t);
void TestCombatPrimaryStateTransition(CombatActorRegistry&,std::uint32_t,CombatSkillExecution&,CombatSkillSystemOwner&,CombatMonsterStateEvents&,pal4::NativeScriptEventRouter&,const OriginalCombatData&);
void TestCombatDeathEvent(CombatSkillExecution&,CombatMonsterModel&,CombatMonsterStateEvents&,pal4::NativeScriptEventRouter&,std::uint32_t);
void TestCombatQuickDead(ChapterCombatSystemOwner&,CombatActorRegistry&,CombatSkillSystemOwner&,CombatSkillExecution&,CombatActorActionEvents&,std::uint32_t,std::uint32_t);
void TestCombatJointEventOwner(ObjectMemory&,CombatActorRegistry&,pal4::NativeScriptEventRouter&,std::uint32_t,std::uint32_t);
}
namespace {
void Check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
void CheckLingshaStunt(ActorPlayback& playback){
    std::vector<std::string> messages;
    playback.BindMessageCallback([&](std::span<const std::byte> event){
        Check(event.size()>=192,"short T06 message");
        const std::string_view name(reinterpret_cast<const char*>(event.data()+128),64);
        messages.emplace_back(name.substr(0,name.find('\0')));
    });
    Check(playback.Select("T06"),"missing T06 clip");
    playback.SetRestart(false);
    for(int n=0;n<600 && !playback.Completed();++n)playback.Advance(1.f/60);
    playback.UnbindMessageCallback();
    // Exercise real dispatch, including both cached and newly loaded costumes.
    Check(playback.Completed() && messages==std::vector<std::string>{
        "ef1","ef2","ef3","ATK","ATK2","ATK3","ATK4","ATK5","ATK6","ATK7","ATK8","efs1","efs2"},
        "stunt 5512 lost attacks or duplicated effects on costume change");
}
const char* test_stage = "initialization";

void ReportTerminate() noexcept {
    std::fprintf(stderr, "actor_start_contract terminate at %s", test_stage);
    if (auto error=std::current_exception()) {
        try {std::rethrow_exception(error);}
        catch (const std::exception& e) {std::fprintf(stderr,": %s",e.what());}
        catch (...) {std::fputs(": non-standard exception",stderr);}
    }
    std::fputc('\n',stderr);std::fflush(stderr);std::abort();
}
struct Events final:ICombatLiveStatEvents {
    void MirrorCurrentStat4(std::int32_t) override{}
    void HealthStateChanged(std::int32_t,std::int32_t) override{}
    void BecameAlive() override{}
    void CurrentStatChanged(std::uint32_t,std::int32_t,std::int32_t) override{}
};
struct AttackSelection final:ICombatAttackSelection {
    std::uint32_t AttackMode(std::uint32_t) override{return 0;}
    std::optional<std::uint32_t> FirstOpposingActor(std::uint32_t) override{throw std::logic_error("manual attack must not request automatic target");}
};
struct TargetVisuals final:ICombatTargetVisuals {
    std::uint32_t selected{};
    void SetSelected(std::uint32_t actor,bool on) override{if(on)selected=actor;else {Check(selected==actor,"target highlight identity");selected=0;}}
};
struct TrackedHands final:ICombatChildResources {
    std::vector<std::pair<bool,bool>> calls;
    void Deactivate() override{}
    void Close() override{}
    void SetHandActive(bool right,bool active) override{calls.emplace_back(right,active);}
};
struct ScriptFallback final:IScriptContextServices {
    ScriptResponse Invoke(const ScriptRequest&) override{throw std::logic_error("unexpected sound script call");}
};
struct ObservedHit final:ICombatNormalAttackEffects {
    std::vector<std::uint32_t> targets;
    std::uint8_t Handle(std::uint32_t,std::uint32_t target) override{targets.push_back(target);return 1;}
};
struct SystemState final:ICombatSchedulingContext {
    std::uint32_t target{2500},state{1};unsigned skill_touches{},global_touches{};
    std::uint32_t TargetId() const override{return target;}
    void SetState(std::uint32_t value) override{state=value;}
    std::uint32_t CombatState() const override{return state;}
    void TouchSkillSystem() override{++skill_touches;}
    void TouchGlobalSystem() override{++global_touches;}
};
struct Skills final:ICombatSkillRemovalEvents {void SkillRemoved(const CombatOwnedSkill&) override{throw std::logic_error("unexpected skill");}};
struct Lifecycle final:ICombatModelLifecycle {
    bool CombatInactive() const override{return false;}
    void InitializeFrame(Actor&,ActorPlayback&) override{}
    void DisableCamera(Actor&,ActorPlayback&) override{}
    void Deactivate(Actor&,ActorPlayback&,std::uint32_t) override{}
};
struct Equipment final:IPlayerCacheActivation {
    void RefreshEquipment(CombatPlayerModel&,ICombatSceneModel&) override{}
};
struct World final:ICombatWorldModelServices {
    void Activate(const CombatBoundModelView& model,const Scene& world) override{Check(!model.actor.mesh.vertices.empty() && !world.vertices.empty(),"missing real world/model");}
    void Deactivate(const CombatBoundModelView&,const Scene&) override{}
};
struct Entry final:ICombatActorStartServices {
    Events& events;Skills skills;std::vector<std::string> trace;bool ready{true},fail_prepare{},first_state_seen{};SystemState* system{};CombatSystemManagerEvents* scheduler{};
    explicit Entry(Events& e):events(e){}
    void ValidateReady() override{if(!ready)throw std::logic_error("controlled unready");}
    void PreparePlayerSource(std::uint32_t index) override{trace.push_back("source"+std::to_string(index));}
    void PrepareMonster(CombatMonsterModel& model,std::uint32_t) override{
        trace.push_back("monster");if(fail_prepare)throw std::runtime_error("controlled prepare failure");
        if(system && model.Id()==2501){first_state_seen=system->state==6;system->state=1;}
        model.CleanupSkills(skills);(void)model.RebuildStats();
    }
    void PreparePlayer(CombatPlayerModel&,std::uint32_t) override{trace.push_back("player");}
    void ApplyMonsterEntrySkill(std::uint32_t actor,std::uint32_t skill) override{
        Check(actor && skill==17020u && scheduler->ActionState(actor)==1u,"field status before monster joined");
        trace.push_back("incense");
    }
    void InitializeMonster(CombatMonsterModel&,std::uint32_t actor,std::uint32_t slot,CombatStageEntry& stage) override{
        trace.push_back("monster-slot"+std::to_string(slot));scheduler->SetActionState(actor,1);stage.Join(actor);
    }
    void InitializePlayer(CombatPlayerModel&,std::uint32_t actor,std::uint32_t slot,CombatStageEntry& stage) override{
        trace.push_back("player-slot"+std::to_string(slot));scheduler->SetActionState(actor,1);stage.JoinPlayer(actor);
    }
};
}
int main(int argc,char** argv){
    std::set_terminate(ReportTerminate);
    try{
        if(argc!=2)throw std::invalid_argument("expected original gamedata directory");
        const std::filesystem::path path(argv[1]);auto source=std::make_shared<ArenaSource>(path);
        const auto database=ReadOriginalDatabasePackage(path);const auto data=ReadOriginalCombatData(database);
        const auto player_data=ReadOriginalPlayerData(database);
        const auto load_actor=[&](std::string_view name){
            return source->ReadOriginalActorResource("gamedata\\PALActor\\"+std::string(name)+"\\",name,{},true);
        };
        PlayerRoster players;players.Prepare(player_data.roles,player_data.upgrades,load_actor);
        for(unsigned i=1;i<4;++i)const_cast<PlayerSlot&>(players.Slots()[i]).inventory_enabled=true;
        PlayerEquipment inventory(players,player_data.equipment);Events events;Equipment equipment;
        std::array<CombatRoster::PlayerBinding,4> bindings{};
        for(auto& binding:bindings)binding={&events,&equipment};
        {
            // One platform, no reload. Q06 changes all three costumes at 70200,
            // then restores Tianhe and Mengli before Lingsha.
            CombatActorRegistry actors;Lifecycle life;CombatModelPool models(source,life);
            CombatRoster normal(data,actors,models),quick(data,actors);
            const auto change=[&](unsigned slot,const char* name){
                players.ReplaceDetachedModel(slot,name,std::make_unique<Actor>(load_actor(name)));
            };
            const auto enter=[&](std::array<std::string_view,3> expected){
                for(auto* battle:{&normal,&quick}){
                    battle->CreatePlayers(players,inventory.Instances(),bindings);
                    Check(battle->Players().size()==4,"garb changed party membership");
                    for(const auto& entry:battle->Players()){
                        const auto index=entry.source_index;
                        const auto& slot=players.Slots()[index];
                        if(index<expected.size())
                            Check(entry.model->RequestedModel()==expected[index],"Combat reused an earlier costume");
                        if(battle->HasModelPool()){
                            entry.model->Cache().Activate();
                            Check(entry.model->Cache().Current().playback.ModelName()==slot.role.Text("RA_MODEL") &&
                                  entry.model->Model().mesh.vertices.size()==slot.actor->mesh.vertices.size(),
                                  "Combat loaded the wrong costume geometry");
                            if(index==1)CheckLingshaStunt(entry.model->Cache().Current().playback);
                        }
                    }
                    battle->Clear();
                    Check(!actors.Size(),"garb regression leaked Combat players");
                }
            };
            enter({"101","103","106"});
            change(0,"102");change(1,"104");change(2,"107");
            enter({"102","104","107"});
            change(0,"101");change(2,"106");
            enter({"101","104","106"});
            change(1,"103");
            enter({"101","103","106"});
            models.Clear();
            std::cout<<"Combat garb: original -> Qionghua -> partial return -> original (normal and quick) passed\n";
        }
        ChapterCombatRuntime* current{};
        ChapterCombatRuntime host([]{return std::optional<std::int32_t>{1};},[](std::string_view s){return std::string(s);},
            [](std::uint32_t){},[&](std::uint32_t,std::uint32_t h){current->AssignRequest(h);});current=&host;
        TiXmlElement request("CombatParam");
        for(int id:{2500,2501}){
            auto* child=new TiXmlElement("CbMonster");
            child->SetAttribute("MonsterId",id);child->SetAttribute("CombatPosition",2);
            child->SetAttribute("MonsterAbState",id==2500?1:0);
            request.LinkEndChild(child);
        }
        host.DispatchCombat(3,request);ChapterCombatRequestConfig config(host);
        CombatActorRegistry registry;Lifecycle lifecycle;CombatModelPool pool(source,lifecycle);CombatRoster roster(data,registry,pool);
        pal4::NativeScriptEventRouter router;World renderer;CombatWorldScene world(source,"M01",registry,router,renderer);
        SystemState system;CombatSystemManagerEvents scheduler(registry,router,system);
        CombatMonsterAliveEvents monster_services(registry,router,scheduler,system);
        SystemState foreign_system;const auto before_mismatch=router.SubscriptionCount();bool state_mismatch=false;
        try{CombatMonsterStateEvents invalid(registry,router,foreign_system,monster_services);}catch(const std::invalid_argument&){state_mismatch=true;}
        Check(state_mismatch && router.SubscriptionCount()==before_mismatch && !registry.Size(),"foreign Combat state owner accepted or mutated event domain");
        CombatMonsterStateEvents stat_events(registry,router,system,monster_services);
        bool duplicate_domain=false;try{CombatMonsterStateEvents duplicate(registry,router,system,monster_services);}catch(const std::logic_error&){duplicate_domain=true;}
        Check(duplicate_domain,"duplicate typed event owner accepted");
        std::vector<std::uint32_t> record_tokens;std::vector<CombatStatEventRecord> state_records;
        bool nesting{},foreign_rejected{},retirement_blocked{},unregister_blocked{},exercise_nested{},nested_actual{};
        std::uint32_t nested_actor{};
        const auto state_observer=router.Subscribe(router.Key("me_state_changed"),2,[&](std::uint32_t token){
            if(!router.CurrentTypedPayloadOwner()){
                try{(void)stat_events.Record(token);}catch(const std::out_of_range&){foreign_rejected=true;}return;
            }
            record_tokens.push_back(token);state_records.push_back(stat_events.Record(token));
            const auto event_actor=state_records.back().actor;
            if(exercise_nested){
                exercise_nested=false;
                (void)registry.Monster(nested_actor).Damage().SetCurrent(7,0);
                nested_actual=true;
            }
            if(!nesting){
                nesting=true;
                try{stat_events.RetireMonster(event_actor);}catch(const std::logic_error&){retirement_blocked=true;}
                try{registry.Unregister(event_actor);}catch(const std::logic_error&){unregister_blocked=true;}
                const auto before=system.state;(void)router.Dispatch("me_state_changed",token);
                Check(system.state==before,"foreign nested event changed CombatSystem");
                nesting=false;
            }
        });
        CombatStageEntry* stage_ptr{};unsigned readiness_calls{};
        const auto readiness=router.Subscribe(router.Key("re_join_stage"),2,[&](std::uint32_t actor){
            Check(stage_ptr && !stage_ptr->PlayerStage().empty() && stage_ptr->PlayerStage().back()==actor,"Player stage insertion followed readiness");++readiness_calls;
        });
        CombatStageEntry stage(roster,router,world);stage_ptr=&stage;scheduler.BindStage(stage);
        Entry entry(events);entry.system=&system;entry.scheduler=&scheduler;
        CombatMonsterStatStartServices production_stats(stat_events,entry);CombatSchedulingStartServices scheduling(scheduler,production_stats);
        CombatActorRegistry foreign_registry;pal4::NativeScriptEventRouter foreign_router;
        const auto subscriptions=router.SubscriptionCount();bool mismatch=false;
        try{CombatActorStart invalid(roster,foreign_registry,stage,router,config,players,inventory.Instances(),bindings,entry);}catch(const std::invalid_argument&){mismatch=true;}
        Check(mismatch && router.SubscriptionCount()==subscriptions,"foreign registry was accepted or subscribed");
        mismatch=false;try{CombatActorStart invalid(roster,registry,stage,foreign_router,config,players,inventory.Instances(),bindings,entry);}catch(const std::invalid_argument&){mismatch=true;}
        Check(mismatch && !foreign_router.SubscriptionCount(),"foreign router was accepted or subscribed");
        bool blocked=false;try{roster.CreateMonsters(config,host.AssignedRequest(),2);}catch(const std::logic_error&){blocked=true;}
        Check(blocked && roster.Monsters().empty(),"ordinary stage-bound roster creation was accepted");
        {
            CombatActorStart start(roster,registry,stage,router,config,players,inventory.Stock(),bindings,scheduling);
            const auto previous_capacity=inventory.Instances().capacity();
            std::uint32_t available_definition{};
            for(const auto& [id,definition]:player_data.equipment.definitions){
                (void)definition;if(inventory.Acquire(id)){available_definition=id;break;}
            }
            Check(available_definition!=0,"original equipment catalog has no acquirable item");
            while(inventory.Instances().capacity()==previous_capacity)
                Check(inventory.Acquire(available_definition)!=0,"equipment growth failed");
            Check(inventory.Instances().capacity()>previous_capacity,"equipment storage did not grow after Start construction");
            entry.ready=false;bool rejected=false;try{start.CreateMonsters(host.AssignedRequest(),2);}catch(const std::logic_error&){rejected=true;}
            Check(rejected && roster.Monsters().empty(),"unready creation mutated roster");entry.ready=true;
            start.CreateMonsters(host.AssignedRequest(),2);
            system.state=3;scheduler.Pause();
            Check(scheduler.Paused(),"SystemManager did not pause");
            start.CreatePlayers();
            Check(!scheduler.Paused(),"ready stage insertion did not resume SystemManager");
            system.state=1;
            Check(start.HasPlayers() && roster.Players().size()==4 && stage.Stage().size()==2 && stage.PlayerStage().size()==3 && world.ModelCount()==5,"actor creation did not retain reserve or join real stage/world");
            Check(entry.trace==std::vector<std::string>{"monster","monster-slot2","incense","monster","monster-slot0","source0","player","player-slot0","source1","player","player-slot1","source2","player","player-slot2","source3","player"},"actor creation order or slot selection differs");
            Check(roster.Players()[3].position==3 && !roster.Players()[3].model->Cache().Active(),"full Player formation changed or initialized reserve");
            unsigned checked=0;
            ValidateCombatReadyFormation(roster,stage.PlayerStage(),registry,[&](auto actor){(void)scheduler.ActionState(actor);++checked;});
            Check(checked==3,"ready gate did not validate exactly the staged players");
            {
                pal4::NativeScriptEventRouter probe_router;
                unsigned alive_seen=0;const auto sub=probe_router.Subscribe(probe_router.Key("ae_become_alive"),2,[&](std::uint32_t payload){
                    Check(DecodeCombatRoleAliveActor(registry,payload)==payload,"Role alive actor changed");++alive_seen;
                });
                (void)probe_router.Dispatch("ae_become_alive",stage.PlayerStage().front());
                (void)probe_router.Dispatch("ae_become_alive",stage.Stage().front());
                Check(alive_seen==2,"Role alive dispatcher lost Player or Monster");
                bool foreign=false;try{(void)DecodeCombatRoleAliveActor(registry,0xffffffffu);}catch(const std::invalid_argument&){foreign=true;}
                Check(foreign,"Role alive accepted foreign actor");Check(probe_router.Unsubscribe(sub),"Role alive test subscription leaked");
            }
            auto duplicate_stage=stage.PlayerStage();duplicate_stage[1]=duplicate_stage[0];bool invalid=false;
            try{ValidateCombatReadyFormation(roster,duplicate_stage,registry,[](auto){});}catch(const std::logic_error&){invalid=true;}
            Check(invalid,"ready gate accepted duplicate staged player");

            {
                const auto reserve=roster.Players()[3].actor;
                unsigned leaves{},scene_leaves{};
                const auto stage_event=router.Subscribe(router.Key("re_leave_stage"),2,[&](std::uint32_t id){
                    Check(id==reserve,"reserve leave changed actor identity");++leaves;
                });
                const auto scene_event=router.Subscribe(router.Key("re_leave_scene"),3,[&](std::uint32_t){++scene_leaves;});
                stage.LeavePlayer(reserve);
                Check(router.Unsubscribe(stage_event) && router.Unsubscribe(scene_event),"reserve leave observers leaked");
                Check(leaves==1 && scene_leaves==0 && stage.PlayerStage().size()==3 &&
                    !roster.Players()[3].model->Cache().Active() && world.ModelCount()==5,
                    "empty reserve cache did not preserve original leave event and live stage");
            }
            Check(readiness_calls==3,"Player readiness observer count differs");
            Check(scheduler.Count()==5,"SystemManager did not retain staged actors");
            {
                // A revive can arrive with a status wrapper still installed.
                // Forward slot 92 through the live chain, not a guessed base.
                test_stage="revive with active player status";
                const auto actor=stage.PlayerStage().front();
                CombatPropertyChainOwner chain(registry,actor);
                const auto initial=chain.PropertyCount();
                Check(chain.SetPrimaryStatus(2u,{})==2u && chain.PropertyCount()!=initial,
                      "revive fixture did not install a status");
                unsigned lookups{};
                CombatMonsterAliveEvents alive(registry,router,scheduler,system,
                    [&](std::uint32_t id)->CombatPropertyChainOwner& {
                        Check(id==actor,"revive looked up a different actor");++lookups;return chain;
                    });
                alive.BecomePlayerAlive(actor);
                Check(lookups && scheduler.Count()==5u && chain.Query244()==2u,
                      "revive did not retain the live player chain and stage");
                (void)chain.SetPrimaryStatus(0u,[](std::uint32_t){});
                test_stage="initialization";
            }
            {
                // A reserve owns a live facet, not a stage motion receiver.
                test_stage="late revive scheduled an off-stage actor";
                const auto reserve=roster.Players()[3].actor;
                (void)router.Dispatch("ae_become_alive",reserve);
                const bool staged=std::find(stage.PlayerStage().begin(),stage.PlayerStage().end(),reserve)!=stage.PlayerStage().end();
                const auto scheduled=scheduler.Count();
                if(scheduled!=5u)(void)router.Dispatch("re_leave_stage",reserve);
                Check(!staged && scheduled==5u,"late revive scheduled an off-stage actor");
                test_stage="initialization";
            }
            {
                pal4::RandomNumberGenerator random;
                CombatSkillSystemOwner skill_system(data,random,std::filesystem::temp_directory_path());
                (void)skill_system.Construct();
                CombatSkillExecution execution(skill_system,registry,router,random);
                CombatActorStateQueries state_queries(execution);
                CombatActorActionEvents actions(registry,router,skill_system,execution,scheduler);
                const auto actor=stage.PlayerStage().front();std::vector<std::string> action_trace;std::uint32_t expired{};
                Check(scheduler.TurnCount(actor)==0 && registry.Player(actor).TurnCount()==0,"Combat turn counter was not initialized");
                scheduler.SetTurnCount(actor,7);Check(registry.Player(actor).TurnCount()==7,"manager did not write actor turn counter");
                registry.Player(actor).SetTurnCount(4);Check(scheduler.TurnCount(actor)==4,"manager did not read actor turn counter");
                scheduler.SetTurnCount(actor,0);
                const auto formulas=CombatFormulaCatalog::ReadFromGameData(path);
                {
                    CombatSystemManagerAoERuntime rates(registry,scheduler,formulas,random,
                        [](std::uint32_t)->std::int32_t {throw std::logic_error("rate test must not resolve StartType");});
                    const auto random_before=random;
                    const auto expected_rate=[&](std::uint32_t id){
                        const auto speed=std::bit_cast<std::int32_t>(registry.Kind(id)==CombatActorKind::player?
                            registry.Player(id).CurrentPropertyWord(6u):registry.Monster(id).CurrentPropertyWord(6u));
                        const auto raw=static_cast<double>(formulas.FloatAt(10))-
                            static_cast<double>(formulas.FloatAt(11))*static_cast<float>(speed);
                        return static_cast<float>(64.0/(raw<0.0?static_cast<double>(0.01f):raw));
                    };
                    auto& player=registry.Player(actor);
                    const auto experience=player.CurrentStat(5u);
                    Check(experience!=std::bit_cast<std::int32_t>(player.CurrentPropertyWord(6u)),
                        "original Player experience and effective speed must differ in the rate fixture");
                    const auto player_rate=rates.ObjectRate(actor);
                    Check(player_rate==expected_rate(actor) && rates.ObjectRate(stage.Stage().front())==expected_rate(stage.Stage().front()),
                        "Combat ATB rate did not consume original Player/Monster effective speed");
                    struct RestoreExperience{CombatPlayerModel& player;std::int32_t value;~RestoreExperience(){(void)player.SetCurrentStat(5u,value);}} restore{player,experience};
                    (void)player.SetCurrentStat(5u,experience+10000);
                    Check(rates.ObjectRate(actor)==player_rate,"Combat ATB rate depends on Player experience");
                    Check(random.Index()==random_before.Index(),"deterministic Combat ATB rate consumed RNG");
                }
                TestNormalAttackProbability(registry,formulas,skill_system,actor,stage.Stage().front());
                {
                    ChapterCombatSystemOwner effects_system;
                    CombatNormalAttackProbability probability(registry,formulas,skill_system);
                    const auto monster=stage.Stage().front();
                    test_stage = "primary state fixture";
                    TestCombatPrimaryStateTransition(registry,monster,execution,skill_system,stat_events,router,data);
                    test_stage = "normal attack fixture";
                    TestCombatNormalAttackEffects(registry,effects_system,execution,probability,random,monster,actor);
                    test_stage = "normal attack fixture complete";
                }
                test_stage = "effects system destroyed";
                const auto observe_state=router.Subscribe(router.Key("ae_state_changed"),1,[&](std::uint32_t token){
                    Check(actions.OwnsCurrentPayload(token) && actions.Actor(token)==actor && actions.Facet(token)==actor+716u,"state event record identity");
                    Check(registry.Player(actor).FacetState()==2 && scheduler.ActionState(actor)==2,"state event did not see canonical actor state");
                    expired=token;action_trace.emplace_back("state");
                });
                const auto observe_start=router.Subscribe(router.Key("ae_start_action"),1,[&](std::uint32_t token){
                    Check(actions.Actor(token)==actor && registry.Player(actor).FacetState()==2,"start event record or state");
                    action_trace.emplace_back("start");
                });
                test_stage = "first action start";
                actions.StartAction(actor);
                test_stage = "first action returned";
                Check(action_trace==std::vector<std::string>{"state","start"},"Combat action event ordering");
                bool expired_rejected=false;try{(void)actions.Actor(expired);}catch(const std::out_of_range&){expired_rejected=true;}
                Check(expired_rejected,"Combat action record outlived dispatch");
                Check(router.Unsubscribe(observe_state) && router.Unsubscribe(observe_start),"action observers leaked");
                std::vector<std::string> end_trace;
                const auto observe_end_state=router.Subscribe(router.Key("ae_state_changed"),1,[&](std::uint32_t token){
                    Check(actions.Actor(token)==actor && scheduler.ActionState(actor)==1,"end state event identity");end_trace.emplace_back("state");
                });
                const auto observe_end=router.Subscribe(router.Key("ae_end_action"),1,[&](std::uint32_t token){
                    Check(actions.Actor(token)==actor && scheduler.ActionState(actor)==1,"end action event identity");end_trace.emplace_back("end");
                });
                test_stage = "end action";
                actions.EndAction(actor,[&](std::uint32_t id,std::uint32_t flag){Check(id==actor && flag==1,"end action motion identity");end_trace.emplace_back("motion");});
                Check(end_trace==std::vector<std::string>{"state","motion","end"},"Combat end action ordering");
                Check(router.Unsubscribe(observe_end_state) && router.Unsubscribe(observe_end),"end action observers leaked");
                scheduler.SetActionState(actor,1);Check(registry.Player(actor).FacetState()==1,"scheduler did not write model state");
                registry.Player(actor).SetFacetState(5);Check(scheduler.ActionState(actor)==5,"scheduler did not read model state");
                scheduler.SetActionState(actor,1);
                test_stage = "nested action";
                const auto other=stage.PlayerStage().at(1);bool nested_seen=false;
                test_stage = "nested state subscription";
                const auto nested_state=router.Subscribe(router.Key("ae_state_changed"),1,[&](std::uint32_t token){
                    test_stage = "nested state callback";
                    if(actions.Actor(token)==other){nested_seen=true;Check(scheduler.ActionState(other)==2,"nested state not committed");}
                });
                test_stage = "nested start subscription";
                const auto nested_start=router.Subscribe(router.Key("ae_start_action"),1,[&](std::uint32_t token){
                    test_stage = "nested start callback identity";
                    Check(actions.Actor(token)==actor,"outer action identity");
                    test_stage = "nested SetState dispatch";
                    actions.SetState(other,2,true);
                    test_stage = "nested payload restoration";
                    Check(actions.OwnsCurrentPayload(token) && actions.Actor(token)==actor,"nested action record was not restored");
                });
                test_stage = "nested StartAction dispatch";
                actions.StartAction(actor);
                test_stage = "nested action verification";
                Check(nested_seen,"nested state event was not dispatched");
                scheduler.SetActionState(actor,1);scheduler.SetActionState(other,1);
                test_stage = "nested observer unsubscribe";
                Check(router.Unsubscribe(nested_state) && router.Unsubscribe(nested_start),"nested observers leaked");
                test_stage = "player animation fixture";
                {
                    auto& cache=registry.Player(actor).Cache();auto& model=cache.CurrentSceneModel();
                    auto hands=std::make_unique<TrackedHands>();auto* observed=hands.get();model.AdoptResources(std::move(hands));
                    unsigned touches{};cache.PlayAction("z02",1,[&]{(void)skill_system.SkillSystemAddress();++touches;});
                    Check(observed->calls==std::vector<std::pair<bool,bool>>{{false,true},{true,true}} && touches==1,
                        "Run action did not activate left then right attachments");
                    const auto before=std::string(model.View().playback.Action());
                    cache.PlayAction("pal4_missing_action_fixture",1,[&]{(void)skill_system.SkillSystemAddress();++touches;});
                    Check(observed->calls.size()==2 && touches==2 && model.View().playback.Action()==before,
                        "missing action did not preserve original same-model fallback");
                }
                {
                    test_stage = "monster animation fixture";
                    auto& monster=registry.Monster(stage.Stage().front());unsigned touches{};
                    monster.ModelBinding().PlayAction("z02",1,[&]{(void)skill_system.SkillSystemAddress();++touches;});
                    Check(touches==1 && monster.Playback().RestartFlag()==1u,"Monster action did not use real playback and SkillSystem");
                }
                {
                    test_stage = "target command fixture setup";
                    ChapterCombatSystemOwner system_image;auto& memory=system_image.Memory();
                    const auto owner=memory.Allocate(80);AttackSelection selection;TargetVisuals visuals;
                    CombatAttackActions attacks(registry,skill_system,actions,scheduler,system_image,router,owner);
                    test_stage = "player and monster AI flee routing";
                    attacks.BindPlayerFled([](std::uint32_t){throw std::logic_error("unpublished AI flee produced a result");});
                    const auto inactive=system_image.ReadByte(system_image.Token()+516u);
                    for(const auto quick:{0u,1u}){
                        system_image.WriteByte(system_image.Token()+516u,static_cast<std::uint8_t>(quick));
                        for(const auto source_id:{actor,stage.Stage().front()}){
                            const auto leases=registry.BorrowCount(source_id);
                            const auto flee=attacks.CreateAiFlee(source_id);
                            Check(flee && attacks.IsAiFlee(flee) && registry.BorrowCount(source_id)==leases+1,
                                  "AI Flee must route a registered actor of either side through the Flee domain");
                            attacks.DiscardRepeatFollowup(flee);
                            Check(!attacks.IsAiFlee(flee) && registry.BorrowCount(source_id)==leases && !attacks.Queued(),
                                  "unpublished AI Flee retained its task or actor");
                        }
                    }
                    system_image.WriteByte(system_image.Token()+516u,inactive);
                    attacks.UnbindPlayerFled();
                    CombatCommandSelection commands(memory,registry,router,selection);
                    const auto subscriptions_without_target=router.SubscriptionCount();
                    CombatTargetCommandOwner target(memory,registry,stage,router,commands,visuals,owner,attacks.CommandRuntime(),state_queries);
                    Check(router.SubscriptionCount()==subscriptions_without_target+6u,"target must bind start, commit and four stop events");
                    test_stage = "target command dispatch";
                    Check(!target.CanCycleTarget(),"closed picker accepted target cycling");
                    const auto foe=stage.Stage().front();commands.DispatchAttack(actor);
                    TestCombatJointEventOwner(memory,registry,router,actor,foe);
                    Check(target.Active() && target.CurrentTarget()==foe && visuals.selected==foe,"real stage target selection");
                    Check(target.CanCycleTarget(),"second monster not available for target cycling");
                    target.Select(stage.Stage().back());
                    Check(target.CanCycleTarget() && visuals.selected==stage.Stage().back() && !attacks.Queued(),
                          "changing target should only move the selection");
                    target.Select(foe);
                    test_stage = "target command confirm";
                    target.Confirm();
                    Check(!target.CanCycleTarget(),"confirmed target still accepted cycling");
                    Check(!target.Active() && !visuals.selected && attacks.Queued()==1 && attacks.OwnedChild(actor)!=0,
                        "57C4B0 did not retain two distinct real Attack tasks");
                    Check(scheduler.ActionState(actor)==2 && system_image.ReadWord(system_image.Token()+508)==2,
                        "Attack registration did not run StartAction");
                    auto& source_model=registry.Player(actor).Cache().CurrentSceneModel();
                    const auto before=source_model.View().position;bool pending=false;unsigned frames=0;
                    test_stage = "target attack update";
                    for(;frames<600 && !pending;++frames){
                        try{attacks.Update(0.016f);}catch(const std::logic_error& e){
                            if(std::string_view(e.what())!="Combat physical services not bound")throw;
                            pending=true;
                        }
                    }
                    const auto after=source_model.View().position;
                    Check(pending && frames>3 && (std::abs(after[0]-before[0])+std::abs(after[2]-before[2]))>0.1f,
                        "StartAttack did not run real approach before PhysicalAttack boundary");
                    test_stage = "target attack clear";
                    attacks.Clear();
                    Check(attacks.Queued()==0 && attacks.OwnedChild(actor)==0,"Attack tasks were not retired");
                    ScriptFallback fallback;SoundServices sound(fallback,1,[&](std::string_view name){return ReadOriginalSound(path,name);});
                    ObservedHit hit;CombatNormalAttackProcessor normal(registry,stage,system_image,formulas,sound,hit);
                    const auto embedded=memory.Allocate(76);constexpr std::uint32_t actor_base=0x80000000u,stride=0x1000u;
                    memory.WriteDword(embedded+60,actor_base+actor*stride);memory.WriteDword(embedded+64,actor_base+foe*stride);
                    test_stage = "target normal attack";
                    (void)normal.Process(embedded);
                    Check(!hit.targets.empty(),"normal attack processor did not dispatch the real stage target");
                    (void)memory.Free(embedded);
                    test_stage = "target command close";
                    target.Close();target.Close();
                    Check(router.SubscriptionCount()==subscriptions_without_target,"target close retained stage-bound subscriptions");
                    bool target_closed=false;try{target.ResetCommandState();}catch(const std::logic_error&){target_closed=true;}
                    Check(target_closed,"closed target owner accepted command reset");
                    scheduler.SetActionState(actor,1);(void)memory.Free(owner);
                    test_stage = "target command fixture destruction";
                }
                test_stage = "death fixtures";
                const auto death_actor=stage.Stage().back();
                const auto saved_system_state=system.state;
                TestCombatDeathEvent(execution,registry.Monster(death_actor),stat_events,router,death_actor);
                {
                    ChapterCombatSystemOwner death_system;
                    TestCombatQuickDead(death_system,registry,skill_system,execution,actions,death_actor,actor);
                }
                (void)registry.Monster(death_actor).SetHealthState(1u);
                system.state=saved_system_state;
                test_stage = "leaving execution scope";
            }
            test_stage = "execution scope destroyed";
            const auto duplicate=roster.MonsterActor(0);scheduler.SetProgress(duplicate,20);
            const auto touches=system.global_touches;(void)router.Dispatch("ae_become_alive",duplicate);
            Check(scheduler.Progress(duplicate)==0 && scheduler.Count()==5 && system.global_touches==touches,"duplicate alive did not reset progress without update");
            Check(entry.first_state_seen && system.state==1 && state_records.size()>=2 && state_records[0].index==4 && state_records[0].previous==0 && state_records[0].requested==3,"Monster state event match/nonmatch differs");
            Check(foreign_rejected && retirement_blocked && unregister_blocked,"event ownership was not protected during dispatch");
            bool expired=false;try{(void)stat_events.Record(record_tokens[0]);}catch(const std::out_of_range&){expired=true;}
            Check(expired,"Combat state event record survived synchronous dispatch");
            system.state=1;nested_actor=roster.MonsterActor(1);exercise_nested=true;
            (void)roster.Monsters()[0]->Damage().SetCurrent(7,0);
            Check(nested_actual && system.state==6,"nested real Monster state dispatch lost its owner");
        }
        while(!stage.PlayerStage().empty())stage.LeavePlayer(stage.PlayerStage().back());
        while(!stage.Stage().empty()){
            const auto actor=stage.Stage().back();registry.Monster(actor).ModelBinding().Detach();(void)router.Dispatch("me_leave_stage",actor);
        }
        stage.Close();
        for(const auto& player:roster.Players())scheduler.RetireActor(player.actor);
        for(std::size_t i=0;i<roster.Monsters().size();++i){scheduler.RetireActor(roster.MonsterActor(i));stat_events.RetireMonster(roster.MonsterActor(i));}
        roster.Clear();scheduler.Close();
        {
            CombatRoster empty(data,registry,pool);CombatStageEntry closed_stage(empty,router,world);Entry owner_services(events);
            CombatActorStart owner(empty,registry,closed_stage,router,config,players,inventory.Instances(),bindings,owner_services);
            closed_stage.Close();bool rejected=false;
            try{owner.CreateMonsters(host.AssignedRequest(),2);}catch(const std::invalid_argument&){rejected=true;}
            Check(rejected && empty.Monsters().empty(),"closed stage allowed actor creation");
        }
        {
            CombatRoster partial(data,registry,pool);CombatStageEntry next(partial,router,world);Entry failing(events);failing.fail_prepare=true;CombatMonsterStatStartServices failed_stats(stat_events,failing);
            {
                CombatActorStart start(partial,registry,next,router,config,players,inventory.Instances(),bindings,failed_stats);
                bool rejected=false;try{start.CreateMonsters(host.AssignedRequest(),2);}catch(const std::runtime_error&){rejected=true;}
                Check(rejected && partial.Monsters().size()==1 && next.Stage().empty() && !start.HasPlayers(),"failed creation did not preserve inserted owner");
            }
            next.Close();
            bool closed=false;try{CombatActorStart invalid(partial,registry,next,router,config,players,inventory.Instances(),bindings,failing);}catch(const std::invalid_argument&){closed=true;}
            Check(closed,"closed stage accepted");stat_events.RetireMonster(partial.MonsterActor(0));partial.Clear();
        }
        Check(router.Unsubscribe(readiness) && router.Unsubscribe(state_observer),"test observers leaked");world.Close();pool.Clear();
        Check(!registry.Size() && router.SubscriptionCount()==1,"actor creation owners leaked");
        std::cout<<"original Combat actor start passed\n";return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
