#include "core/combat/combat_reaction_owner.h"
#include "core/combat/combat_actor_start_motion.h"
#include "core/combat/combat_result_child_tasks.h"
#include "core/combat/combat_miss_actions.h"

static_assert(pal4::portable::CombatReactionChildSizeSupported(pal4::FleeCandidateChildTask::kSize),
              "FinalHit sequence must allocate its original 84-byte first child");
static_assert(!pal4::portable::CombatReactionChildSizeSupported(85u),
              "unrecognized child image sizes must remain rejected");

#include "core/combat/combat_monster_model.h"
#include "core/combat/combat_player_model.h"
#include "core/combat/combat_player_model_cache.h"
#include "core/combat/combat_model_binding.h"
#include "core/scene/arena_source.h"
#include "core/combat/original_combat_data.h"
#include "core/resources/original_database.h"
#include "core/characters/original_player_data.h"
#include "core/scripting/native_script_event_router.h"
#include "core/combat/combat_actor_event_dispatcher.h"
#include "core/combat/combat_actor_action_events.h"
#include "core/combat/combat_system_manager_events.h"
#include "core/combat/combat_stage_entry.h"
#include "core/combat/combat_skill_system_owner.h"
#include "core/combat/combat_skill_execution.h"
#include "core/combat/combat_message_action_owner.h"
#include "core/combat/combat_miss_actions.h"
#include "core/combat/combat_attack_actions.h"
#include "core/combat/combat_task_queue.h"
#include "core/combat/portable_combat_actor_state_queries.h"
#include "media/audio/sound.h"
#include "core/combat/system_owner.h"
#include "core/objects/object_memory.h"
#include "core/base/random_number_generator.h"

#include <array>
#include <algorithm>
#include <filesystem>
#include <exception>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <vector>
#include <map>

using namespace pal4;
using namespace pal4::portable;

namespace {
void Check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

struct StatEvents final : ICombatLiveStatEvents {
    void MirrorCurrentStat4(std::int32_t) override {}
    void HealthStateChanged(std::int32_t, std::int32_t) override {}
    void BecameAlive() override {}
    void CurrentStatChanged(std::uint32_t, std::int32_t, std::int32_t) override {}
};
struct Scheduling final : ICombatSchedulingContext {
    std::uint32_t TargetId() const override { return 0; }
    void SetState(std::uint32_t) override {}
    std::uint32_t CombatState() const override { return 1; }
    void TouchSkillSystem() override {}
    void TouchGlobalSystem() override {}
};
struct NoDeath final : ICombatReactionDeathTasks {
    unsigned wounded{},fend{};bool last_quick{},last_fend_quick{};
    std::uint32_t CreateWoundedSuccessor(std::uint32_t,bool quick) override{++wounded;last_quick=quick;return 0u;}
    std::uint32_t CreateFendOffSuccessor(std::uint32_t,bool quick) override{++fend;last_fend_quick=quick;return 0u;}
};
struct NoScript final : IScriptContextServices {
    ScriptResponse Invoke(const ScriptRequest&) override{throw std::logic_error("unexpected sound fallback");}
};
struct EmptyStageServices final : ICombatStageServices {
    std::uint32_t SceneJoinSubscription() const override { throw std::logic_error("empty fixture cannot join world"); }
    std::uint32_t PlayerSceneJoinSubscription() const override { throw std::logic_error("empty fixture cannot join world"); }
};
struct RecordingDispatcher final : ICombatActorEventDispatcher {
    std::map<std::uint32_t,std::vector<std::uint32_t>> payloads;
    std::function<void(std::uint32_t)> observe;
    std::uint32_t next{1};
    std::uint32_t DispatchActorEvent(std::string_view name,std::uint32_t actor,
        std::optional<std::uint32_t> target) override {
        if((name!="ae_fend_offed" && name!="ae_attack_missed") || !target)throw std::invalid_argument("reaction event");
        const auto token=next++;
        payloads.emplace(token,std::vector<std::uint32_t>{0x20000000u+actor*0x1000u+716u,0x20000000u+*target*0x1000u});
        struct Retire {RecordingDispatcher& owner;std::uint32_t token;~Retire(){owner.payloads.erase(token);}} retire{*this,token};
        observe(token);return 1;
    }
    const std::vector<std::uint32_t>& Read(std::uint32_t token) const {
        const auto i=payloads.find(token);if(i==payloads.end())throw std::invalid_argument("expired reaction payload");return i->second;
    }
};
struct MessageServices final : ICombatMessageActionServices {
    ActorPlayback& playback; unsigned commands{},begun{},released{},stopped{};std::uint32_t stop_context{17u};
    explicit MessageServices(ActorPlayback& p):playback(p){}
    ActorPlayback& Playback(std::uint32_t) override{return playback;}
    void BeginEffects(std::uint32_t) override{++begun;}
    void ReleaseEffects(std::uint32_t) override{++released;}
    bool OwnsEffectEvent(std::uint32_t) const override{return false;}
    std::uint8_t PlayAction(std::uint32_t,std::uint32_t,std::string_view action) override{
        return playback.SelectCaseInsensitive(action)?1u:0u;
    }
    bool AnimationComplete(std::uint32_t,std::uint32_t,std::string_view) override{return playback.Completed();}
    bool EffectSlotActive(std::uint32_t) override{return false;}
    void HandleEffectEvent(std::uint32_t,std::uint32_t context,bool active) override{
        if(context!=stop_context || active)throw std::logic_error("unexpected fixture effect stop");
        ++stopped;
    }
    std::uint32_t ProcessCommand(std::uint32_t,std::string_view) override{++commands;return 0;}
    std::uint32_t ProcessEffectMessage(std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t) override{throw std::logic_error("unexpected fixture effect event");}
};
struct FendServices final : ICombatFendOffServices {
    ICombatMessageActionServices& message;std::uint32_t expected_actor{};unsigned refreshed{};
    FendServices(ICombatMessageActionServices& service,std::uint32_t actor):message(service),expected_actor(actor){}
    void RefreshMotion(std::uint32_t actor,std::uint32_t flag) override{
        if(actor!=expected_actor || flag)throw std::invalid_argument("FendOff motion identity");
        ++refreshed;
    }
    ICombatMessageActionServices& MessageServices(std::uint32_t) override{return message;}
};

}

struct Lifecycle final:ICombatModelLifecycle {
    bool CombatInactive()const override{return false;}
    void InitializeFrame(Actor&,ActorPlayback&)override{}
    void DisableCamera(Actor&,ActorPlayback&)override{}
    void Deactivate(Actor&,ActorPlayback&,std::uint32_t)override{}
};
struct CacheActivation final:IPlayerCacheActivation {
    void RefreshEquipment(CombatPlayerModel&,ICombatSceneModel&)override{}
};

bool ContainsCaseInsensitive(std::string_view text,std::string_view needle) {
    if(needle.size()>text.size())return false;
    for(std::size_t start=0;start+needle.size()<=text.size();++start) {
        bool same=true;
        for(std::size_t i=0;i<needle.size();++i) {
            auto a=text[start+i],b=needle[i];
            if(a>='A'&&a<='Z')a=static_cast<char>(a+('a'-'A'));
            if(b>='A'&&b<='Z')b=static_cast<char>(b+('a'-'A'));
            if(a!=b){same=false;break;}
        }
        if(same)return true;
    }
    return false;
}

int main(int argc, char** argv) {
    try {
        if (argc != 2) throw std::invalid_argument("expected original gamedata directory");
        const std::filesystem::path root(argv[1]);
        const auto database = ReadOriginalDatabasePackage(root);
        const auto combat = ReadOriginalCombatData(database);
        const auto player_data = ReadOriginalPlayerData(database);
        auto arena = std::make_shared<ArenaSource>(root);
        PlayerRoster player_roster;
        player_roster.Prepare(player_data.roles,player_data.upgrades,[&](std::string_view model){
            return arena->ReadOriginalActorResource(
                "gamedata\\PALActor\\"+std::string(model)+"\\",model,{},true);
        });
        CombatActorRegistry registry;
        StatEvents monster_events,missing_monster_events,player_events;
        Lifecycle lifecycle;
        CombatModelPool model_pool(arena,lifecycle);
        CombatMonsterModel monster(combat, 2579, 0u);
        (void)monster.BindStats(monster_events);
        const auto monster_id = registry.Register(monster);
        CombatMonsterModel missing_fend_monster(combat,2501,0u);
        (void)missing_fend_monster.BindStats(missing_monster_events);
        const auto missing_monster_id=registry.Register(missing_fend_monster);
        const auto& player_slot=player_roster.Slots()[0];
        CombatPlayerModel player(player_slot,{},player_slot.role.Text("RA_MODEL"),player_events);
        const auto player_id=registry.Register(player);
        monster.BindModel(registry,monster_id,model_pool);
        monster.ModelBinding().Refresh();
        missing_fend_monster.BindModel(registry,missing_monster_id,model_pool);
        missing_fend_monster.ModelBinding().Refresh();
        CacheActivation activation;
        player.BindCache(registry,player_id,model_pool,activation);
        player.Cache().Activate();
        auto& playback=monster.Playback();
        auto& missing_fend_playback=missing_fend_monster.Playback();
        auto& player_playback=player.Cache().Current().playback;
        const auto source_action_before=playback.Action();
        Check(monster.FacetState()==0u && player.FacetState()==0u,
              "reaction participants did not start in the original default facet state");
        NativeScriptEventRouter router;
        {
        RandomNumberGenerator random;
        CombatSkillSystemOwner skills(combat,random,std::filesystem::temp_directory_path());
        (void)skills.Construct();
        Scheduling scheduling;
        CombatSystemManagerEvents manager(registry,router,scheduling);
        CombatRoster empty_roster(combat,registry,model_pool);
        EmptyStageServices stage_services;
        CombatStageEntry stage(empty_roster,router,stage_services);
        manager.BindStage(stage);
        manager.BindActor(monster_id);manager.BindActor(missing_monster_id);manager.BindActor(player_id);
        std::exception_ptr failure;
        try {
        CombatSkillExecution execution(skills,registry,router,random);
        CombatActorActionEvents actions(registry,router,skills,execution,manager);
        RecordingDispatcher dispatcher;
        const auto monster_borrows_before=registry.BorrowCount(monster_id);
        const auto missing_monster_borrows_before=registry.BorrowCount(missing_monster_id);
        const auto player_borrows_before=registry.BorrowCount(player_id);
        unsigned fend_off_events{}, state_events{};
        bool fail_fend_off_observer{};
        std::uint32_t last_fend_off_token{};
        std::array<std::uint32_t, 2> fend_payload{};
        std::uint32_t state_payload{};
        dispatcher.observe = [&](std::uint32_t data) {
                const auto payload = dispatcher.Read(data);
                if (payload.size() != 2u) throw std::runtime_error("FendOff payload width");
                last_fend_off_token = data;
                fend_payload = {payload[0], payload[1]};
                ++fend_off_events;
                if (fail_fend_off_observer)
                    throw std::runtime_error("intentional FendOff observer failure");
            };
        const auto state_token = router.Subscribe(router.Key("ae_state_changed"), 1u,
            [&](std::uint32_t data) {
                state_payload = actions.Facet(data);
                ++state_events;
            });

        {
            CombatReactionOwner reaction(registry, execution, actions, dispatcher,
                [&](std::uint32_t id) -> ActorPlayback& {
                    if (id == monster_id) return monster.Playback();
                    if (id == missing_monster_id) return missing_fend_playback;
                    if (id == player_id) return player.Cache().Current().playback;
                    throw std::out_of_range("foreign playback actor");
                });
            std::vector<std::string> amf_messages;
            player_playback.BindMessageCallback([&](std::span<const std::byte> event){
                if(event.size()<192u)throw std::runtime_error("truncated original target AMF message");
                const auto* first=reinterpret_cast<const char*>(event.data()+128u);
                const auto* last=std::find(first,first+64u,'\0');
                if(last==first+64u)throw std::runtime_error("unterminated original Monster AMF message");
                amf_messages.emplace_back(first,last);
            });
            reaction.BeginFendOff(monster_id,player_id);
            Check(registry.BorrowCount(monster_id)==monster_borrows_before+1u &&
                  registry.BorrowCount(player_id)==player_borrows_before+1u,
                  "FendOff did not retain both registered participants");
            Check(playback.Action()==source_action_before,
                  "FendOff changed the source Monster motion");
            Check(player_playback.Action().size()==3u &&
                  (player_playback.Action()=="z05" || player_playback.Action()=="Z05"),
                  "FendOff did not select original z05 on the target Player");
            player_playback.Advance(player_playback.Duration());
            std::ostringstream playback_report;player_playback.WriteReport(playback_report);
            const auto amf_report=playback_report.str();
            Check(ContainsCaseInsensitive(amf_report,"z05.amf") &&
                  amf_report.find("\"bytes\":0")==std::string::npos,
                  "FendOff playback did not load original target z05 AMF");
            Check(!amf_messages.empty(),"original target z05 AMF did not dispatch its actual messages");
            reaction.ProcessFendOffImpact(monster_id);
            Check(fend_off_events == 1u &&
                  fend_payload[0] == 0x20000000u + monster_id * 0x1000u + 716u &&
                  fend_payload[1] == 0x20000000u + player_id * 0x1000u,
                  "shared FendOff impact caller did not route the original notification");
            Check(monster.FacetState()==0u && player.FacetState()==0u &&
                  state_events==0u && playback.Action()==source_action_before &&
                  (player_playback.Action()=="z05" || player_playback.Action()=="Z05"),
                  "FendOff event/property60 changed actor state before the prep child");
            reaction.PrepareAction(player_id);
            Check(player.FacetState()==1u && monster.FacetState()==0u &&
                  state_events==1u &&
                  state_payload==player_id+716u &&
                  (player_playback.Action()=="z01" || player_playback.Action()=="Z01") &&
                  playback.Action()==source_action_before,
                  "original target preparation child did not set target state and motion");
            Check(playback.Action().size()==3u &&
                  (playback.Action()=="z01" || playback.Action()=="Z01"),
                  "shared prepare action did not select the original model motion");
            bool retired_payload_rejected{};
            try { (void)dispatcher.Read(last_fend_off_token); }
            catch (const std::invalid_argument&) { retired_payload_rejected=true; }
            Check(retired_payload_rejected,
                  "FendOff event payload outlived its synchronous callback");
            reaction.EndFendOff(monster_id);
            Check(registry.BorrowCount(monster_id)==monster_borrows_before &&
                  registry.BorrowCount(player_id)==player_borrows_before,
                  "ending FendOff did not release its action participant leases");
            reaction.Close();
        }
        Check(registry.BorrowCount(monster_id)==monster_borrows_before &&
              registry.BorrowCount(player_id)==player_borrows_before,
              "closing FendOff did not release its property-chain participant lease");

        Check(!missing_fend_playback.SelectCaseInsensitive("z05"),
              "Monster 2501 model unexpectedly contains an original z05 motion");
        const auto missing_motion_before=missing_fend_playback.Action();
        {
            CombatReactionOwner reaction(registry, execution, actions, dispatcher,
                [&](std::uint32_t id) -> ActorPlayback& {
                    if (id == monster_id) return playback;
                    if (id == missing_monster_id) return missing_fend_playback;
                    if (id == player_id) return player_playback;
                    throw std::out_of_range("foreign playback actor");
                });
            reaction.BeginFendOff(player_id,missing_monster_id);
            Check(reaction.ActiveCount()==1u &&
                  missing_fend_playback.Action()==missing_motion_before &&
                  registry.BorrowCount(missing_monster_id)==missing_monster_borrows_before+1u &&
                  registry.BorrowCount(player_id)==player_borrows_before+1u,
                  "missing original z05 did not preserve motion and action ownership");
            reaction.EndFendOff(player_id);
            Check(reaction.ActiveCount()==0u &&
                  registry.BorrowCount(missing_monster_id)==missing_monster_borrows_before &&
                  registry.BorrowCount(player_id)==player_borrows_before,
                  "missing-motion FendOff did not release its participants");
            reaction.Close();
        }

        {
            CombatReactionOwner reaction(registry, execution, actions, dispatcher,
                [&](std::uint32_t id) -> ActorPlayback& {
                    if (id == monster_id) return monster.Playback();
                    if (id == player_id) return player_playback;
                    throw std::out_of_range("foreign playback actor");
                });
            if (playback.SelectCaseInsensitive("z05")) {
                reaction.BeginFendOff(player_id,monster_id);
                Check(player_playback.Action()=="z01" || player_playback.Action()=="Z01",
                      "reversed FendOff changed source Player motion");
                Check(playback.Action()=="z05" || playback.Action()=="Z05",
                      "reversed FendOff did not select original z05 on the target Monster");
                reaction.ProcessFendOffImpact(player_id);
                Check(state_events==1u && player.FacetState()==1u &&
                      monster.FacetState()==0u &&
                      (playback.Action()=="z05" || playback.Action()=="Z05"),
                      "reverse event/property60 prepared actors before the target prep child");
                reaction.PrepareAction(monster_id);
                Check(fend_off_events==2u &&
                      fend_payload[0]==0x20000000u+player_id*0x1000u+716u &&
                      fend_payload[1]==0x20000000u+monster_id*0x1000u &&
                      state_events==2u &&
                      state_payload==monster_id+716u &&
                      player.FacetState()==1u && monster.FacetState()==1u &&
                      (player_playback.Action()=="z01" || player_playback.Action()=="Z01") &&
                      (playback.Action()=="z01" || playback.Action()=="Z01"),
                      "reversed FendOff confused source, target, or property receiver");
                reaction.EndFendOff(player_id);
            } else {
                const auto monster_motion_before=playback.Action();
                reaction.BeginFendOff(player_id,monster_id);
                Check(reaction.ActiveCount()==1u &&
                      playback.Action()==monster_motion_before &&
                      registry.BorrowCount(player_id)==player_borrows_before+1u &&
                      registry.BorrowCount(monster_id)==monster_borrows_before+1u,
                      "target Monster missing z05 did not preserve original no-op behavior");
                reaction.EndFendOff(player_id);
                Check(registry.BorrowCount(player_id)==player_borrows_before &&
                      registry.BorrowCount(monster_id)==monster_borrows_before,
                      "Monster missing-motion FendOff leaked participant leases");
            }
            reaction.Close();
        }

        {
            CombatReactionOwner reaction(registry, execution, actions, dispatcher,
                [&](std::uint32_t id) -> ActorPlayback& {
                    if (id == monster_id) return monster.Playback();
                    if (id == missing_monster_id) return missing_fend_playback;
                    if (id == player_id) return player_playback;
                    throw std::out_of_range("foreign playback actor");
                });
            reaction.BeginFendOff(monster_id,player_id);
            const auto state_events_before_failure=state_events;
            fail_fend_off_observer=true;
            bool observer_failure_caught{};
            try { reaction.ProcessFendOffImpact(monster_id); }
            catch (const std::runtime_error&) { observer_failure_caught=true; }
            fail_fend_off_observer=false;
            Check(observer_failure_caught && reaction.ActiveCount()==1u &&
                  state_events==state_events_before_failure,
                  "FendOff observer failure did not retire its dispatch without preparing");
            bool retired_payload_rejected{};
            try { (void)dispatcher.Read(last_fend_off_token); }
            catch (const std::invalid_argument&) { retired_payload_rejected=true; }
            Check(retired_payload_rejected,
                  "failed FendOff dispatch retained its temporary payload");
            reaction.EndFendOff(monster_id);
            reaction.Close();
        }
        Check(registry.BorrowCount(monster_id)==monster_borrows_before &&
              registry.BorrowCount(missing_monster_id)==missing_monster_borrows_before &&
              registry.BorrowCount(player_id)==player_borrows_before,
              "FendOff failure cleanup leaked participant leases");
        {
            CombatReactionOwner reaction(registry,execution,actions,dispatcher,
                [&](std::uint32_t id)->ActorPlayback& {
                    if(id==player_id)return player_playback;
                    if(id==monster_id)return playback;
                    throw std::out_of_range("foreign FendOff actor");
                });
            const auto before=fend_off_events;
            reaction.ProcessFendOffImpact(monster_id,player_id);
            Check(fend_off_events==before+1u && reaction.ActiveCount()==0u,
                  "GOM impact unexpectedly required or started an animation");
            reaction.Close();
        }
        player_playback.UnbindMessageCallback();
        {
            ChapterCombatSystemOwner system;
            system.WriteByte(system.Token()+516u,0u);
            CombatAttackActions attack(registry,skills,actions,manager,system,router,system.Token());
            CombatReactionOwner reaction(registry,execution,actions,dispatcher,
                [&](std::uint32_t id)->ActorPlayback& {
                    if(id==player_id)return player_playback;
                    if(id==monster_id)return playback;
                    if(id==missing_monster_id)return missing_fend_playback;
                    throw std::out_of_range("foreign Miss actor");
                });
            CombatActorStateQueries states(execution);
            NoDeath no_death;NoScript no_script;
            SoundServices sound(no_script,1u,[&](std::string_view name){return ReadOriginalSound(root,name);});
            MessageServices fend_message(player_playback);fend_message.stop_context=0u;
            FendServices fend_services(fend_message,player_id);
            CombatMissActions miss(system,registry,skills,execution,reaction,dispatcher,attack.TaskQueue());
            struct ClearQueue {CombatAttackActions& attack;~ClearQueue(){attack.Clear();}} clear{attack};
            const auto source_leases=registry.BorrowCount(monster_id);
            const auto target_leases=registry.BorrowCount(player_id);
            dispatcher.observe=[](std::uint32_t){throw std::runtime_error("controlled Miss observer failure");};
            bool miss_failure{};
            try{(void)miss.Register(monster_id,player_id);}catch(const std::runtime_error&){miss_failure=true;}
            Check(miss_failure && attack.Queued()==0u && registry.BorrowCount(monster_id)==source_leases &&
                  registry.BorrowCount(player_id)==target_leases,"failed Miss registration retained task or actor leases");
            unsigned misses{};
            dispatcher.observe=[&](std::uint32_t token){
                const auto& payload=dispatcher.Read(token);
                Check(payload.size()==2u && payload[0]==0x20000000u+monster_id*0x1000u+716u &&
                      payload[1]==0x20000000u+player_id*0x1000u,"Miss event identities");
                ++misses;
            };
            (void)miss.Register(monster_id,player_id);
            Check(attack.Queued()==1u && misses==1u,"Miss was not registered and notified");
            for(unsigned frame=0;frame<600u && attack.Queued();++frame){
                player_playback.Advance(0.02f);attack.Update(0.02f);
            }
            Check(attack.Queued()==0u && player.FacetState()==1u,
                  "Miss did not complete its real animation and preparation child");
            system.WriteByte(system.Token()+516u,1u);
            (void)miss.Register(monster_id,player_id);
            Check(attack.Queued()==1u && misses==1u,"QuickMiss did not retain its empty Start");
            attack.Update(0.02f);
            Check(attack.Queued()==0u && misses==1u,"QuickMiss did not retire without a normal Miss event");
            system.WriteByte(system.Token()+516u,0u);
            dispatcher.observe=[&](std::uint32_t token){
                const auto& payload=dispatcher.Read(token);
                Check(payload.size()==2u && payload[0]==0x20000000u+player_id*0x1000u+716u &&
                      payload[1]==0x20000000u+monster_id*0x1000u,"reverse Miss event identities");
                ++misses;
            };
            (void)miss.Register(player_id,monster_id);
            Check(attack.Queued()==1u && misses==2u,"Monster Miss was not registered");
            for(unsigned frame=0;frame<600u && attack.Queued();++frame){
                playback.Advance(0.02f);attack.Update(0.02f);
            }
            Check(attack.Queued()==0u && monster.FacetState()==1u,
                  "Monster Miss did not finish its real action and preparation child");
            miss.BindWounded(states,actions,sound,no_death);
            const auto successor=miss.CreateWounded(player_id,monster_id);
            Check(successor && miss.Owns(successor) && attack.Queued()==0u,
                  "Wounded successor must be owned but not queued");
            (void)attack.TaskQueue().Register(successor);
            for(unsigned frame=0;frame<600u && attack.Queued();++frame){
                player_playback.Advance(0.02f);attack.Update(0.02f);
            }
            Check(attack.Queued()==0u && no_death.wounded==1u,
                  "Wounded successor did not complete through the real queue");
            (void)miss.RegisterWounded(player_id,monster_id);
            Check(attack.Queued()==1u,"nonfatal Wounded was not registered");
            bool saw_wounded_animation=false;
            for(unsigned frame=0;frame<600u && attack.Queued();++frame){
                player_playback.Advance(0.02f);attack.Update(0.02f);
                saw_wounded_animation |= player_playback.Action()=="Z04";
            }
            Check(saw_wounded_animation,"Wounded must play original Z04, not casting Z07");
            Check(attack.Queued()==0u && player.FacetState()==1u && no_death.wounded==2u,
                  "nonfatal Wounded did not finish its real action and preparation child");
            system.WriteByte(system.Token()+516u,1u);
            (void)miss.RegisterWounded(player_id,monster_id);
            Check(attack.Queued()==1u,"QuickWounded was not registered");
            attack.Update(0.02f);
            Check(attack.Queued()==0u && no_death.wounded==3u && no_death.last_quick,
                  "QuickWounded did not route its real successor variant");
            system.WriteByte(system.Token()+516u,0u);
            dispatcher.observe=[&](std::uint32_t token){
                const auto& payload=dispatcher.Read(token);
                Check(payload.size()==2u && payload[0]==0x20000000u+monster_id*0x1000u+716u &&
                      payload[1]==0x20000000u+player_id*0x1000u,"FendOff queue event identities");
                ++fend_off_events;
            };
            miss.BindFendOff(states,actions,no_death,attack.MessageActions(),fend_services);
            const auto events_before=fend_off_events;
            (void)miss.RegisterFendOff(monster_id,player_id);
            Check(attack.Queued()==1u && fend_services.refreshed==1u && fend_off_events==events_before,
                  "FendOff did not prepare its task before impact");
            for(unsigned frame=0;frame<600u && attack.Queued();++frame){
                player_playback.Advance(0.02f);attack.Update(0.02f);
            }
            Check(attack.Queued()==0u && fend_off_events==events_before+1u && no_death.fend==1u &&
                  fend_message.commands>0u && fend_message.stopped==5u && fend_message.released==1u,
                  "FendOff did not complete impact, z05, effects and successor");
            system.WriteByte(system.Token()+516u,1u);
            (void)miss.RegisterFendOff(monster_id,player_id);
            attack.Update(0.02f);
            Check(attack.Queued()==0u && no_death.fend==2u && no_death.last_fend_quick &&
                  fend_services.refreshed==1u,"QuickFendOff did not retain its original empty Start");
            system.WriteByte(system.Token()+516u,0u);
            dispatcher.observe=[](std::uint32_t){};
            (void)miss.Register(monster_id,player_id);
            attack.Update(0.02f); // Enter the original animation child while the model exists.
            player.Cache().DeactivateCurrent();
            Check(!player.HasModelChild(), "Miss retirement fixture retained its model");
            unsigned touches{};
            player.Cache().PlayAction("z06",0,[&]{++touches;});
            Check(touches==0u,"model-free action touched the SkillSystem");
            for(unsigned frame=0;frame<600u && attack.Queued();++frame) attack.Update(0.02f);
            Check(attack.Queued()==0u, "Miss did not finish after its actor model retired");
            player.Cache().Activate();
            (void)miss.Register(monster_id,player_id);
            player.Cache().DeactivateCurrent(); // Child starts only after the model has left.
            for(unsigned frame=0;frame<600u && attack.Queued();++frame) attack.Update(0.02f);
            Check(attack.Queued()==0u, "Miss did not start and finish without an actor model");
            player.Cache().Activate();
            miss.Close();miss.Close();
            bool closed_rejected=false;try{(void)miss.RegisterMiss(monster_id,player_id);}catch(const std::logic_error&){closed_rejected=true;}
            Check(closed_rejected,"closed Combat reaction domain accepted a new task");
            reaction.Close();
        }
        {
            unsigned motion_calls{}, playback_calls{};
            CombatActorStartMotion motion(registry,execution,scheduling);
            CombatReactionOwner reaction(registry,execution,actions,dispatcher,
                [&](std::uint32_t)->ActorPlayback& { ++playback_calls; return player_playback; },
                [&](std::uint32_t id,std::uint32_t flags) {
                    Check(id==player_id && flags==1u,"prepare did not dispatch actor slot 396");
                    ++motion_calls;
                    motion.Update(id,flags);
                });
            motion.Bind(player_id,0u,stage);
            motion.Retire(player_id);
            player.Cache().DeactivateCurrent();
            const auto prior_state=player.FacetState();
            reaction.PrepareAction(player_id);
            Check(motion_calls==1u && playback_calls==0u && player.FacetState()==prior_state,
                  "retired actor prepare bypassed motion or touched playback/state");
            bool missing_image=false;
            try { (void)motion.ActorImage(player_id); } catch(const std::out_of_range&) { missing_image=true; }
            Check(missing_image,"late prepare recreated a retired actor image");
            player.Cache().Activate();
            for(auto id:{player_id,0u}){
                bool rejected=false;
                try { motion.Update(id,1u); } catch(const std::out_of_range&) { rejected=true; }
                Check(rejected,"missing motion binding accepted for live or unknown actor");
            }
            motion.Bind(player_id,0u,stage);
            try { reaction.PrepareAction(player_id); }
            catch(...) { motion.Retire(player_id); throw; }
            motion.Retire(player_id);
            Check(motion_calls==2u && playback_calls==0u,
                  "active actor prepare did not dispatch original motion");
            reaction.Close();
        }
        {
            ObjectMemory memory;
            const auto task=memory.Allocate(216u);
            const auto address=0x80000000u+player_id*0x1000u;
            memory.WriteDword(task+60u,address);
            MessageServices services(player_playback);
            CombatMessageActionOwner owner(memory,registry,router);
            const auto before=router.SubscriptionCount();
            const auto started=owner.Start(task,player_id,address,"z05",services);
            struct ReleaseMessage {CombatMessageActionOwner& owner;std::uint32_t task;bool active{true};
                ~ReleaseMessage(){if(active)owner.Release(task);}} release{owner,task};
            Check(started!=0u,"message action did not select original z05");
            Check(router.SubscriptionCount()==before+2u && services.begun==1u,
                  "message action did not bind original event subscriptions");
            player_playback.Advance(player_playback.Duration());
            Check(services.commands>0u && owner.Complete(task),
                  "message action did not consume original AMF or finish playback");
            owner.Release(task);
            release.active=false;
            Check(router.SubscriptionCount()==before && services.released==1u,
                  "message action did not release its subscriptions and effects");
            (void)owner.Start(task,player_id,address,"z05",services);
            release.active=true;
            owner.Stop(task,17u);
            release.active=false;
            Check(services.stopped==5u && services.released==2u && router.SubscriptionCount()==before,
                  "message action stop did not process all five effect slots");
            (void)memory.Free(task);
        }
        (void)router.Unsubscribe(state_token);
        } catch (...) { failure=std::current_exception(); }
        manager.RetireActor(player_id);manager.RetireActor(missing_monster_id);manager.RetireActor(monster_id);
        manager.UnbindStage(stage);stage.Close();
        skills.Destroy();
        if(failure)std::rethrow_exception(failure);
        }
        player.Cache().DeactivateCurrent();
        player.Cache().Close();
        missing_fend_monster.ModelBinding().Detach();
        monster.ModelBinding().Detach();
        model_pool.Clear();
        registry.Unregister(player_id);
        registry.Unregister(missing_monster_id);
        registry.Unregister(monster_id);
        std::cout << "portable FendOff original model/AMF contract passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
