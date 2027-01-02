#include "core/combat/combat_skill_execution.h"
#include "core/combat/combat_action_animation.h"
#include "core/combat/combat_global_strings.h"
#include "core/combat/combat_stage_entry.h"
#include <tinyxml.h>
#include "core/combat/combat_property_chain.h"
#include "core/combat/combat_monster_state_events.h"
#include "core/combat/combat_actor_effect_owner.h"
#include "core/combat/combat_actor_start_factory.h"
#include "core/combat/combat_system_manager_events.h"
#include "core/effects/effect_playback.h"
#include "core/combat/combat_model_binding.h"
#include "core/effects/effect_document.h"
#include "core/resources/package.h"
#include "core/resources/game_path.h"
#include "core/effects/native_effect_sound.h"
#include "core/effects/render_device.h"
#include <fstream>
#include "core/objects/object_memory.h"

#include "core/combat/combat_monster_model.h"
#include "core/combat/combat_player_model.h"
#include "core/scene/arena_source.h"
#include "core/characters/player.h"
#include "core/combat/original_combat_data.h"
#include "core/resources/original_database.h"
#include "core/characters/original_player_data.h"
#include "core/characters/native_player_basic_field_schema.h"
#include "core/combat/native_skill_numeric.h"
#include "core/base/random_number_generator.h"

#include <bit>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace pal4;
using namespace pal4::portable;

namespace pal4::portable { void TestConcurrentSkillRouter(CombatSkillSystemOwner&); }

namespace {
CombatSkillExecution* execution_ptr{};

void Check(bool value,const char* message) {
    if(!value)throw std::runtime_error(message);
}
struct ModelLifecycle final:ICombatModelLifecycle {
    bool CombatInactive() const override{return false;}
    void InitializeFrame(Actor&,ActorPlayback&) override{}
    void DisableCamera(Actor&,ActorPlayback&) override{}
    void Deactivate(Actor&,ActorPlayback&,std::uint32_t) override{}
};

struct StatEvents final : ICombatLiveStatEvents {
    void MirrorCurrentStat4(std::int32_t) override {}
    void HealthStateChanged(std::int32_t,std::int32_t) override {}
    void BecameAlive() override {}
    void CurrentStatChanged(std::uint32_t,std::int32_t,std::int32_t) override {}
};

class TempDirectory final {
public:
    explicit TempDirectory(std::filesystem::path path):path_(std::move(path)) {
        Check(std::filesystem::create_directory(path_),"temporary directory creation");
    }
    ~TempDirectory(){std::error_code error;std::filesystem::remove_all(path_,error);}
    const std::filesystem::path& Path()const noexcept{return path_;}
private:
    std::filesystem::path path_;
};

bool HasSkill(const CombatSkillCollection& skills,std::int32_t id,std::uint64_t context) {
    const auto matches=[&](const auto& list){return std::any_of(list.begin(),list.end(),[&](const auto& skill){
        return !skill.tombstone && skill.id==id && skill.context==context;
    });};
    return matches(skills.Timed()) || matches(skills.Permanent());
}
}

int main(int argc,char** argv) {
    try {
        if(argc!=2)throw std::invalid_argument("expected original gamedata directory");
        const std::filesystem::path game_data(argv[1]);
        const auto database=ReadOriginalDatabasePackage(game_data);
        auto combat=ReadOriginalCombatData(database);
        auto player_data=ReadOriginalPlayerData(database);
        Check(combat.stunt.contains(15001) && combat.skills.contains(17057) &&
              combat.skills.contains(17011) && combat.skills.contains(17001) &&
              combat.skills.contains(17006),"original M01 Stunt skill chain records are absent");
        Check(std::get<std::uint32_t>(*combat.stunt.at(15001).Find("ATTACHED_SKILL"))==17057u &&
              std::get<std::uint32_t>(*combat.skills.at(17057).Find("FUNCTION"))==9136u &&
              std::get<std::uint32_t>(*combat.skills.at(17011).Find("FUNCTION"))==9118u &&
              std::get<std::uint32_t>(*combat.skills.at(17001).Find("FUNCTION"))==9000u &&
              std::get<std::uint32_t>(*combat.skills.at(17006).Find("FUNCTION"))==9105u,
              "original M01 callback chain changed");
        for(unsigned i=2;i<=9;++i){
            const auto* parameter=combat.skills.at(17001).Find("SKILL_PARAM_"+std::to_string(i));
            if(!parameter || !std::holds_alternative<float>(*parameter))throw std::logic_error("original 17001 outcome field missing");
            const auto id=static_cast<std::int32_t>(TruncateSkillFloat(std::get<float>(*parameter)));
            if(!id)continue;
            const auto found=combat.skills.find(id);
            if(found==combat.skills.end())throw std::logic_error("original 17001 outcome skill missing");
            std::cout<<"M01 17001 outcome="<<id<<" exist_time="<<std::get<std::uint32_t>(*found->second.Find("EXIST_TIME"))
                     <<" mutex="<<std::get<std::uint32_t>(*found->second.Find("MUTEX_ID"))<<'\n';
        }
        auto extended=combat.skills.at(17057);
        extended.fields["ID"]=18000u;
        extended.fields["FUNCTION"]=9001u;
        extended.fields["SKILL_PARAM_1"]=1.0f;
        extended.fields["SKILL_PARAM_2"]=40.0f;
        extended.fields["SKILL_PARAM_3"]=0.0f;
        extended.fields["SKILL_PARAM_4"]=0.0f;
        combat.skills.emplace(18000,std::move(extended));
        // Isolate the original 天心葵 rule from its independent 17064 particle effect.
        auto wake=combat.skills.at(7254);
        wake.fields["ID"]=18006u;
        wake.fields["ATTACHED_SKILL"]=0u;
        Check(combat.skills.emplace(18006,std::move(wake)).second,"7254 fixture ID collision");
        auto recovery_outcome = combat.skills.at(17001);
        recovery_outcome.fields["ID"] = 18004u;
        recovery_outcome.fields["ATTACHED_SKILL"] = 0u;
        recovery_outcome.fields["SKILL_PARAM_1"] = 1.0f;
        recovery_outcome.fields["SKILL_PARAM_2"] = 17008.0f;
        for (unsigned i = 3; i <= 9; ++i)
            recovery_outcome.fields["SKILL_PARAM_" + std::to_string(i)] = 0.0f;
        combat.skills.emplace(18004, std::move(recovery_outcome));
        // Use a guaranteed 9000 application to exercise original timed records
        // without involving a casting task or the unrelated spell animation.
        for(const auto id:{7045,7312,7313,7318,7319,7300,7302,7303}){
            auto apply=combat.skills.at(17001);
            apply.fields["ID"]=static_cast<std::uint32_t>(id+20000);
            apply.fields["SKILL_PARAM_2"]=static_cast<float>(id);
            Check(combat.skills.emplace(id+20000,std::move(apply)).second,"status fixture collision");
        }
        for(const auto id : {18001u,18002u,18003u}) {
            auto batch=combat.skills.at(17057);
            batch.fields["ID"]=id;
            batch.fields["FUNCTION"]=9101u;
            batch.fields["TRIGER"]=id==18003u?8u:7u;
            batch.fields["ATTACHED_SKILL"]=0u;
            combat.skills.emplace(static_cast<std::int32_t>(id),std::move(batch));
        }

        // Isolate the original 3040 decision from its visual tail (17064),
        // which requires a live scene and actor attachment service.
        Check(database.properties.at(3040).attached_skill==7242,"3040 entry changed");
        auto poison_branch=combat.skills.at(7242);
        Check(std::get<std::uint32_t>(*poison_branch.Find("FUNCTION"))==9134u &&
              std::get<std::uint32_t>(*poison_branch.Find("ATTACHED_SKILL"))==17064u,
              "3040 condition or visual tail changed");
        poison_branch.fields["ID"]=18005u;
        poison_branch.fields["ATTACHED_SKILL"]=0u;
        // Report-shaped fixture: 17184 is not present in the original database.
        // Clone 7242 solely to reproduce its reported ID and callback together.
        auto reported_branch=poison_branch;
        reported_branch.fields["ID"]=17184u;
        Check(combat.skills.emplace(17184,std::move(reported_branch)).second,"reported fixture ID collision");
        Check(combat.skills.emplace(18005,std::move(poison_branch)).second,"3040 fixture ID collision");
        CombatActorRegistry registry;
        StatEvents monster_events,player_events;
        CombatMonsterModel monster(combat,2501,0u);
        (void)monster.BindStats(monster_events);
        const auto monster_id=registry.Register(monster);
        const auto basic_schema=NativePlayerBasicFieldSchema::Build();
        const auto event_field=std::find_if(basic_schema.begin(),basic_schema.end(),
            [](const auto& field){return field.name=="EAST_B";});
        Check(event_field!=basic_schema.end(),"original event 40 BASIC field is absent");

        ArenaSource arena(game_data);
        PlayerRoster players;
        players.Prepare(player_data.roles,player_data.upgrades,[&](std::string_view model){
            return arena.ReadOriginalActorResource(
                "gamedata\\PALActor\\"+std::string(model)+"\\",model,{},true);
        });
        const auto& player=players.Slots()[0];
        CombatPlayerModel combat_player(player,{},player.role.Text("RA_MODEL"),player_events);
        const auto player_hp_before=combat_player.CurrentStat(7u);
        const auto player_factor_before=combat_player.CurrentPropertyWord(63u);
        const auto player_id=registry.Register(combat_player);
        const auto water_field=std::find_if(basic_schema.begin(),basic_schema.end(),
            [](const auto& field){return field.name=="EASA_WATER_IMMUNITY";});
        Check(water_field!=basic_schema.end(),"original event 58 BASIC field is absent");
        const auto player_before=combat_player.ActorState();
        const auto event_word=player_before.current[(event_field->slot_offset-0x658u)/4u];
        const auto event_value=event_field->type==2u?std::bit_cast<float>(event_word):
            static_cast<float>(std::bit_cast<std::int32_t>(event_word));
        combat.skills.at(18000).fields["SKILL_PARAM_3"]=static_cast<float>(TruncateSkillFloat(event_value));
        const auto water_word=player_before.current[(water_field->slot_offset-0x658u)/4u];
        const auto water_value=water_field->type==2u?std::bit_cast<float>(water_word):
            static_cast<float>(std::bit_cast<std::int32_t>(water_word));
        Check(std::fabs(std::fabs(static_cast<double>(water_value))-1.0)>1.0e-4,
              "original M01 target unexpectedly matches Skill17057's immunity condition");
        const auto source_sp_before=monster.CurrentStat(8u);

        RandomNumberGenerator random;
        random.Seed(0x12345678u);
        const auto suffix=std::chrono::steady_clock::now().time_since_epoch().count();
        TempDirectory output(std::filesystem::temp_directory_path()/
            ("pal4-combat-skill-execution-"+std::to_string(suffix)));
        CombatSkillSystemOwner skill_system(combat,random,output.Path(),[]{return 0x13572468u;});
        (void)skill_system.Construct();
        NativeScriptEventRouter router;
        for(int count : {1,2,3}) {
            // AI 24's assigned 5842 and ordinary 5840 have different roster gates.
            ChapterCombatRuntime* runtime{};
            ChapterCombatRuntime host([]{return std::optional<std::int32_t>{1};},
                [](std::string_view text){return std::string(text);},[](std::uint32_t){},
                [&](std::uint32_t,std::uint32_t request){runtime->AssignRequest(request);});
            runtime=&host;
            TiXmlElement root("CombatParam");
            for(int i=0;i<count;++i){
                auto* child=new TiXmlElement("CbMonster");
                child->SetAttribute("MonsterId",2701);child->SetAttribute("CombatPosition",i);
                root.LinkEndChild(child);
            }
            host.DispatchCombat(3,root);
            ChapterCombatRequestConfig config(host);
            ModelLifecycle lifecycle;
            CombatModelPool pool(std::make_shared<ArenaSource>(game_data),lifecycle);
            StatEvents stats;
            CombatActorRegistry actors;
            CombatRoster roster(combat,actors);
            roster.CreateMonsters(config,host.AssignedRequest(),count);
            for(const auto& frog:roster.Monsters())(void)frog->BindStats(stats);
            CombatStageEntry stage(roster,router);
            CombatSkillExecution execution(skill_system,actors,router,random);
            execution.BindOutcomeTargets(stage);
            const auto frog=roster.MonsterActor(0);
            std::vector<std::uint32_t> summoned;
            const auto observer=router.Subscribe(router.Key("summon"),2u,[&](std::uint32_t token){
                const auto words=execution.ReadEventPayload(token);
                Check(words.size()==2 && words[1]<=1u,"unexpected frog summon payload");
                if(words[1])summoned.push_back(words[0]);
            });
            for(int stunt : {5842,5840}) {
                const auto skill=std::get<std::uint32_t>(*combat.stunt.at(stunt).Find("ATTACHED_SKILL"));
                if(count!=2 || stunt!=5842){
                    execution.TriggerSkillForTarget(frog,skill,frog);
                    continue;
                }
                // Use the real 501 clip at the roster boundary. Calling 17022
                // directly would miss a child retired before its ATK message.
                Check(std::get<std::string>(*combat.stunt.at(stunt).Find("ANIMATION")).empty(),
                      "5842 must exercise the missing-animation fallback");
                auto& caster=actors.Monster(frog);
                caster.BindModel(actors,frog,pool);
                caster.ModelBinding().Refresh();
                auto& playback=caster.Playback();
                const auto request=CombatGlobalStrings::kPhysicalAttackAnimation;
                unsigned attacks{};
                playback.BindMessageCallback([&](std::span<const std::byte> event){
                    Check(event.size()>=192,"truncated frog animation event");
                    const std::string_view prefix(reinterpret_cast<const char*>(event.data()+128),3);
                    if(CombatActionAnimationName(prefix,"atk")=="atk"){
                        ++attacks;
                        execution.TriggerSkillForTarget(frog,skill,frog);
                    }
                });
                caster.ModelBinding().PlayAction(request,0,[&]{(void)skill_system.SkillSystemAddress();});
                Check(playback.Action()=="Z03" && CombatActionAnimationName(playback.Action(),"X01")!="X01",
                      "frog fallback or interrupted-action identity");
                for(int frame=0;frame<600 && CombatActionAnimationName(playback.Action(),request)==request &&
                    !playback.Completed();++frame)playback.Advance(1.f/60.f);
                playback.UnbindMessageCallback();
                const bool completed=playback.Completed();
                caster.ModelBinding().Detach();
                Check(completed && attacks==1,"frog fallback must reach exactly one ATK");
            }
            Check(router.Unsubscribe(observer),"frog summon observer retirement");
            execution.UnbindOutcomeTargets(stage);
            Check(summoned==(count<=2?std::vector<std::uint32_t>{2709,2701}:std::vector<std::uint32_t>{2701}),
                  "5842/5840 roster gates or summoned monster IDs");
        }
        {
            struct NoParticles final : ParticleRandom {
                unsigned Time() override {return 1;}
                void Seed(unsigned) override {}
                int Next15() override {throw std::logic_error("unexpected 3040 particle");}
            } particle_random;
            EffectTextures textures([](auto)->std::optional<std::vector<std::uint8_t>>{return {};});
            ParticleCounts particles;
            EffectObjectCounts objects;
            EffectPlayback playback([](auto)->EffectPlan{throw std::logic_error("unexpected 3040 effect");},
                                    textures,particle_random,particles,objects);
            // M07: merging several field groups can put a marked monster behind
            // all six occupied slots. It is prepared but never gets slot setup.
            {
                struct Schedule final : ICombatSchedulingContext {
                    std::uint32_t TargetId() const override {return 2518;}
                    void SetState(std::uint32_t) override {}
                    std::uint32_t CombatState() const override {return 1;}
                    void TouchSkillSystem() override {}
                    void TouchGlobalSystem() override {}
                } schedule;
                CombatActorRegistry actors;
                NativeScriptEventRouter events;
                ObjectMemory memory;
                CombatActorEffectOwner attachments(actors,playback,events,memory);
                struct Host final : ICombatActorStartHost {
                    CombatActorEffectOwner* owner{};
                    void ValidateReady() override {}
                    IActorManagerEffectSetupRuntime& Effects(std::uint32_t actor,std::uint32_t image) override {
                        return owner->Setup(actor,image);
                    }
                    CombatActorEffectOwner* SkillEffects() noexcept override {return owner;}
                } host;
                host.owner=&attachments;
                CombatSystemManagerEvents manager(actors,events,schedule);
                CombatActorStartFactory factory(skill_system,random,players,host);
                auto services=factory.Create(actors,events,manager,schedule);
                CombatMonsterModel reserve(combat,2518,6u);
                const auto actor=actors.Register(reserve);
                auto retire=[&]{
                    factory.PrepareRetirement();
                    factory.RetireMonster(reserve,actor);
                    attachments.RetireAll();
                    actors.Unregister(actor);
                };
                try {
                    services->PrepareMonster(reserve,actor);
                    services->ApplyMonsterEntrySkill(actor,17020u);
                    Check(reserve.Slot()==6u && !reserve.HasModelChild() &&
                          HasSkill(reserve.Skills(),17020,actor),
                          "incense reserve must receive its own skill without taking a stage slot");
                } catch(const std::exception& e) {
                    std::cerr<<"reserve incense: "<<e.what()<<std::endl;
                    retire();
                    throw;
                }
                retire();
            }
            // Synthetic motion images can fall inside the system allocator's
            // address range. Place the first tree header (after the 4-byte nil)
            // on each field touched by the attachment and retirement facades.
            for(const auto offset : {808u, 824u, 832u, 840u, 844u, 848u}) {
                CombatActorRegistry actors;
                const auto actor=actors.Register(monster);
                constexpr auto image=0x10001000u;
                ObjectMemory memory(ObjectMemoryLimits{image+offset-4u});
                {
                    CombatActorEffectOwner effects(actors,playback,router,memory);
                    auto& cleanup=effects.Cleanup(actor,image);
                    const auto head=cleanup.ReadWord(image+840u);
                    // Exercise the first retirement step before inspecting the
                    // header. An aliased +808/+848 looks like a live node and
                    // used to send a foreign handle to ResetDynamicEffect.
                    const auto first=cleanup.ReadWord(head);
                    if(first!=head)cleanup.ResetDynamicEffect(first+16u);
                    Check(first==head && cleanup.ReadWord(head+4u)==cleanup.NilNode()
                          && cleanup.ReadWord(head+8u)==head && cleanup.ReadWord(image+848u)==0u,
                          "empty dynamic tree aliased a motion field");
                    cleanup.WriteWord(head,head);
                    cleanup.WriteWord(head+4u,cleanup.NilNode());
                    cleanup.WriteWord(head+8u,head);
                }
                actors.Unregister(actor);
            }
            const auto saved=random;
            {
                // Slot 268 must install a timed skill, not just run the 9100 setter.
                StatEvents events;
                CombatMonsterModel victim(combat,2501,0u);
                (void)victim.BindStats(events);
                CombatActorRegistry actors;
                const auto actor=actors.Register(victim);
                {
                    ObjectMemory memory;
                    CombatActorEffectOwner effects(actors,playback,router,memory);
                    (void)effects.Setup(actor,memory.Allocate(4096));
                    CombatSkillExecution execution(skill_system,actors,router,random);
                    execution.BindActorEffects(effects);
                    try {
                        (void)execution.RebuildMonsterStats(actor);
                        execution.ApplySelfStatus(actor,17020u);
                        auto& marked=execution.Property(actor);
                        Check(HasSkill(victim.Skills(),17020,actor) && marked.Query244()==6u &&
                              marked.QueryAiType()==99u &&
                              execution.StatusIconIds(actor,false)==std::vector<std::int32_t>{5},
                              "field incense did not install the original confusion status");
                        execution.AdvanceTimedSkills(actor,2u);
                        Check(marked.Query244()==6u,"field incense expired early");
                        execution.AdvanceTimedSkills(actor,1u);
                        Check(!marked.Query244() && !HasSkill(victim.Skills(),17020,actor),
                              "field incense did not expire after three turns");
                    } catch(const std::exception& e){
                        std::cerr<<"field incense: "<<e.what()<<std::endl;
                        execution.CleanupActorSkills(actor);execution.UnbindActorEffects(effects);
                        throw;
                    }
                    execution.CleanupActorSkills(actor);execution.UnbindActorEffects(effects);
                }
                actors.Unregister(actor);
            }
            for (const int status : {7315,7313}) {
                StatEvents events;
                CombatPlayerModel target(player,{},player.role.Text("RA_MODEL"),events);
                CombatActorRegistry actors;
                const auto source=actors.Register(monster);
                const auto recipient=actors.Register(target);
                {
                    ObjectMemory memory;
                    CombatActorEffectOwner effects(actors,playback,router,memory);
                    (void)effects.Setup(recipient,memory.Allocate(4096));
                    CombatSkillExecution execution(skill_system,actors,router,random);
                    execution.BindActorEffects(effects);
                    target.Skills().Adopt({status,source,false,0u});
                    execution.ProcessSkill(status,source,source,recipient);
                    const bool asleep=status==7315;
                    Check(execution.Property(recipient).Query244()==(asleep?4u:2u),"9001 target status fixture");
                    execution.ProcessSkill(18006,source,source,recipient);
                    Check(execution.Property(recipient).Query244()==(asleep?0u:2u) &&
                          HasSkill(target.Skills(),status,source)!=asleep &&
                          !HasSkill(target.Skills(),7344,source) && !HasSkill(monster.Skills(),7344,recipient),
                          "7254 must wake only a sleeping recipient without adopting the cleanup skill");
                    execution.CleanupActorSkills(recipient);
                    execution.UnbindActorEffects(effects);
                }
                actors.Unregister(recipient);
                actors.Unregister(source);
            }
            random=saved;
            for (const auto fixture : {17184u,18005u}) for (const bool poisoned : {false,true}) {
                // Both records derive from original 7242, with its visual tail
                // removed. 17184 is synthetic and matches the report's ID only.
                const auto& branch=combat.skills.at(static_cast<std::int32_t>(fixture));
                Check(std::get<std::uint32_t>(*branch.Find("FUNCTION"))==9134u,
                      "7242-derived fixture no longer uses the conditional callback");
                CombatMonsterModel victim(combat,2501,0u);
                StatEvents events;(void)victim.BindStats(events);
                CombatActorRegistry actors;const auto actor=actors.Register(victim);
                if(poisoned) victim.Skills().Adopt({17006,actor,true,0u});
                {
                    ObjectMemory memory;
                    CombatActorEffectOwner effects(actors,playback,router,memory);
                    (void)effects.Setup(actor,memory.Allocate(4096));
                    CombatSkillExecution execution(skill_system,actors,router,random);
                    execution.BindActorEffects(effects);
                    try {
                        execution.ApplySelfStatus(actor,fixture);
                        Check(HasSkill(victim.Skills(),17006,actor)==poisoned,
                              "7242 preview altered the live poison list");
                        execution.CleanupActorSkills(actor);
                        execution.UnbindActorEffects(effects);
                    } catch(...) {
                        execution.CleanupActorSkills(actor);
                        execution.UnbindActorEffects(effects);
                        throw;
                    }
                }
                actors.Unregister(actor);
            }
            random=saved;
            for (const int poison : {17006,17007,17008,17009,17010,0}) {
                StatEvents events;
                CombatPlayerModel target(player,{},player.role.Text("RA_MODEL"),events);
                CombatActorRegistry actors;
                const auto source=actors.Register(monster);
                const auto recipient=actors.Register(target);
                if (poison) target.Skills().Adopt({poison,source,false,0u});
                const auto before=target.CurrentStat(7u);
                {
                    ObjectMemory memory;
                    CombatActorEffectOwner effects(actors,playback,router,memory);
                    (void)effects.Setup(recipient,memory.Allocate(4096));
                    CombatSkillExecution execution(skill_system,actors,router,random);
                    execution.BindActorEffects(effects);
                    execution.ProcessSkill(18005,source,source,recipient);
                    if (poison) {
                        Check(target.CurrentStat(7u)==before && std::ranges::none_of(target.Skills().Permanent(),
                            [poison](const auto& item){return item.id==poison && !item.tombstone;}),
                            "3040 did not cure poison without damage");
                    } else Check(before>0 && target.CurrentStat(7u)==0,"3040 healthy target not defeated");
                    execution.CleanupActorSkills(recipient);
                    execution.UnbindActorEffects(effects);
                }
                actors.Unregister(recipient);
                actors.Unregister(source);
            }
            for (const int action : {17024,17092,17093,17094}) {
                StatEvents caster_events,target_events;
                CombatMonsterModel caster(combat,2501,0u);
                (void)caster.BindStats(caster_events);
                CombatPlayerModel target(player,{},player.role.Text("RA_MODEL"),target_events);
                CombatActorRegistry actors;
                const auto source=actors.Register(caster);
                const auto recipient=actors.Register(target);
                const int first=action==17094 ? 17023 : 7445;
                for (auto* skills : {&caster.Skills(),&target.Skills()}) {
                    skills->Adopt({first,source,true,0u});
                    if (action!=17094) skills->Adopt({17049,source,false,0u});
                    skills->Adopt({17006,source,false,0u});
                }
                {
                    ObjectMemory memory;
                    CombatActorEffectOwner effects(actors,playback,router,memory);
                    (void)effects.Setup(source,memory.Allocate(4096));
                    (void)effects.Setup(recipient,memory.Allocate(4096));
                    CombatSkillExecution execution(skill_system,actors,router,random);
                    execution.BindActorEffects(effects);
                    const auto expected_damage=action==17024 ? 7422u : action==17092 ? 7424u : 0u;
                    unsigned hits=0;
                    execution.BindSkillDamage([&](auto,auto record,auto from,auto to){
                        Check(skill_system.ReadSkillWord(record)==expected_damage &&
                              from==source && to==recipient,"9135 changed the damage followup");
                        ++hits;
                    });
                    execution.ProcessSkill(action,source,source,recipient);
                    execution.UnbindSkillDamage();
                    Check(hits==(expected_damage ? 1u : 0u),"9135 damage followup count");
                    Check(!HasSkill(caster.Skills(),first,source) &&
                          !HasSkill(caster.Skills(),17049,source) &&
                          HasSkill(caster.Skills(),17006,source) &&
                          HasSkill(target.Skills(),first,source) &&
                          (action==17094 || HasSkill(target.Skills(),17049,source)) &&
                          HasSkill(target.Skills(),17006,source),
                          "9135 did not remove exactly the caster's listed skills");
                    execution.CleanupActorSkills(source);
                    execution.CleanupActorSkills(recipient);
                    execution.UnbindActorEffects(effects);
                }
                actors.Unregister(recipient);
                actors.Unregister(source);
            }
            {
                // 5522 -> 7421 -> 7445 owns a separate, persistent actor effect.
                ModelLifecycle lifecycle;
                struct Random final:ParticleRandom {
                    unsigned Time() override{return 1;}
                    void Seed(unsigned) override{}
                    int Next15() override{return 12345;}
                } rng;
                struct MutedSound final:INativeEffectSound {
                    std::uint32_t Play(std::string_view,bool,bool,const std::array<float,3>&,float,float) override{return 0;}
                    bool Exists(std::uint32_t) override{return false;}
                    bool Playing(std::uint32_t) override{return false;}
                    bool Stop(std::uint32_t) override{return false;}
                    bool SetPosition(std::uint32_t,const std::array<float,3>&) override{return false;}
                } sound;
                std::ifstream file(ResolveOriginalPath(game_data/"effect.cpk"),std::ios::binary);
                PackageReader package(file);
                const EffectMemberReader read=[&](std::string_view name){return package.ReadIfPresent(name);};
                EffectDocuments documents(read);EffectTextures live_textures(read);
                EffectPlayback live([&](std::string_view name){return ReadEffectPlan(*documents.Load(name));},
                                    live_textures,rng,particles,objects,&sound);
                RenderCamera camera;camera.eye={0.f,40.f,-400.f};
                live.SetSceneCamera(camera);
                struct TestScene final:ICombatModelScene {
                    ICombatSceneModel* active{};
                    void Activate(ICombatSceneModel& model)override{active=&model;}
                    void Deactivate(ICombatSceneModel& model)override{RequireMutation(model);active=nullptr;}
                    bool Contains(const ICombatSceneModel& model)const noexcept override{return active==&model;}
                    void RequireMutation(const ICombatSceneModel& model)const override{Check(Contains(model),"foreign scene model");}
                } scene;
                unsigned alpha_updates{};
                CombatModelPool pool(std::make_shared<ArenaSource>(game_data),lifecycle,[&](const Actor& actor){
                    return CombatActorRenderConsumers{
                        [&actor,clip=static_cast<const AnimationClip*>(nullptr),time=0.f](const ActorPoseEvent& e) mutable {
                            ActorPoseResult pose;
                            if(e.operation==ActorPoseOperation::select)clip=e.clip;
                            if(e.operation==ActorPoseOperation::set_time)time=e.value;
                            if(e.operation==ActorPoseOperation::add_time)time+=e.value;
                            if(e.operation==ActorPoseOperation::update_matrices)
                                SampleActorClipFrames(actor,clip,time,AnimationTimeMode::clamp,pose.frames);
                            pose.time=time;
                            return pose;
                        },
                        [](const ActorRootEvent&){Matrix root{};root[0]=root[5]=root[10]=root[15]=1.f;return root;},
                        [](std::uint32_t){},[&]{++alpha_updates;}};
                });
                CombatActorRegistry actors;StatEvents stats;
                CombatMonsterModel caster(combat,2501,0u);
                (void)caster.BindStats(stats);
                const auto source=actors.Register(caster);
                caster.BindModel(actors,source,pool);caster.ModelBinding().Refresh();
                caster.ModelBinding().EnterScene(scene);
                {
                    ObjectMemory memory;
                    CombatActorEffectOwner effects(actors,live,router,memory);
                    (void)effects.Setup(source,memory.Allocate(4096));
                    CombatSkillExecution execution(skill_system,actors,router,random);
                    execution.BindActorEffects(effects);
                    try {
                        // Original item 3062 -> 7264 -> 7318 + 17066 (including its live effect).
                        execution.ProcessSkill(7264,source,source,source);
                        Check(alpha_updates && HasSkill(caster.Skills(),7318,source) && execution.Property(source).Query252()==1u,
                              "original mirror item did not apply EAST_C1");
                        execution.AdvanceTimedSkills(source,3u);
                        Check(!HasSkill(caster.Skills(),7318,source) && !execution.Property(source).Query252(),
                              "mirror state survived its three turns");
                        // Do not advance the item cast's independent visual track
                        // during the following 7445 attachment lifetime test.
                        live.Clear();
                    } catch(const std::exception& e){
                        std::cerr<<"mirror item: "<<e.what()<<std::endl;
                        execution.CleanupActorSkills(source);execution.UnbindActorEffects(effects);
                        live.Clear();throw;
                    }
                    EffectPlayback::Handle aura{};
                    const auto observer=router.Subscribe(router.Key("ae_attach_effect"),2u,[&](auto token){
                        const auto event=effects.AttachPayload(token);
                        Check(event.actor==source && !live.Contains(aura),"duplicate skill attachment");
                        aura={event.id,event.group};
                    });
                    try {
                        execution.ProcessSkill(7421,source,source,source);
                        Check(HasSkill(caster.Skills(),7445,source) && live.Name(aura)=="H_TM05.3",
                              "7421 did not install the 7445 attachment");
                        for(unsigned frame=0;frame<600;++frame)live.Advance(1.f/60.f);
                        Check(live.Contains(aura),"7445 attachment expired after cast");
                        execution.ProcessSkill(17093,source,source,source);
                        Check(!live.Contains(aura),"9135 removed 7445 but left its attachment");
                    }catch(...){
                        (void)router.Unsubscribe(observer);
                        execution.CleanupActorSkills(source);execution.UnbindActorEffects(effects);
                        live.Clear();throw;
                    }
                    execution.ProcessSkill(7421,source,source,source);
                    Check(live.Contains(aura),"missing attachment before roster retirement");
                    effects.ClearOwnedEffects();
                    effects.RetireAll();
                    Check(!live.Contains(aura),"retired actor retained its attachment");
                    Check(router.Unsubscribe(observer),"attachment observer retirement");
                    execution.CleanupActorSkills(source);execution.UnbindActorEffects(effects);
                    live.Clear();
                }
                caster.ModelBinding().Detach();actors.Unregister(source);
                std::cout<<"7421: persistent 7445 attachment and 17093 removal passed\n";
            }
            random=saved;
            std::cout<<"3040: all five poisons and healthy target passed; 9135: four caster lists passed\n";
        }
        {
            PlayerSlot scene_source;
            scene_source.role=player.role;
            scene_source.progress=player.progress;
            scene_source.combat_source=player.combat_source;
            const auto& model=player.role.Text("RA_MODEL");
            scene_source.actor=std::make_unique<Actor>(arena.ReadOriginalActorResource(
                "gamedata\\PALActor\\"+model+"\\",model,{},true));
            const auto scene_token=ScenePlayerSkillToken(players.ActorIdentity(0));
            scene_source.combat_source.AdoptPermanent({7400,scene_token,0});
            StatEvents events;
            CombatPlayerModel reserve(scene_source,{},model,events);
            CombatActorRegistry reserves;
            const auto id=reserves.Register(reserve);
            {
                CombatSkillExecution execution(skill_system,reserves,router,random);
                const auto address=0x20000000u+id*0x1000u;
                const auto beast_word=PlayerActorState::race_attack_first_word+6u;
                const auto expected=std::bit_cast<float>(reserve.BasePropertyWord(beast_word))+0.5f;
                unsigned calls{};
                const auto observe=router.Subscribe(router.Key("ae_triger_skill"),1u,[&](std::uint32_t token){
                    const auto words=execution.ReadEventPayload(token);
                    Check(words.size()==5u && words[3]==address && skill_system.ReadSkillWord(words[1])==7400u,
                          "copied Scene passive did not use the reserve Combat actor as its source");
                    ++calls;
                });
                (void)execution.RebuildPlayerStats(id);
                Check(std::bit_cast<float>(reserve.CurrentPropertyWord(beast_word))==expected,
                      "7400 did not apply its original +0.5 Beast race modifier");
                (void)execution.RebuildPlayerStats(id);
                Check(std::bit_cast<float>(reserve.CurrentPropertyWord(beast_word))==expected,
                      "7400 compounded across stat rebuilds");
                Check(router.Unsubscribe(observe) && calls==2u && !reserve.HasModelChild() &&
                      reserve.ActorState().permanent.front().context==scene_token,
                      "reserve growth did not retain the original Scene passive for writeback");
                // The original 5515 followup runs even when none of its listed skills are active.
                execution.ProcessSkill(17046,id,id,id);
                Check(std::bit_cast<float>(reserve.CurrentPropertyWord(beast_word))==expected &&
                      HasSkill(reserve.Skills(),7400,scene_token),
                      "original 9131 list cleanup changed an unlisted passive");
                execution.CleanupActorSkills(id);
            }
            reserves.Unregister(id);
        }
        // 搜囊探宝 / 凌空摘星 against a Player. Both callbacks invoke +44h
        // even for empty loot slots. Seed 3 rolls 386, 499 (mod 1000).
        for(const auto stunt:{5507,5508}){
            const auto saved=random;
            const auto& lingsha=players.Slots()[1];
            StatEvents caster_events,target_events;
            CombatPlayerModel caster(lingsha,{},lingsha.role.Text("RA_MODEL"),caster_events);
            CombatPlayerModel target(player,{},player.role.Text("RA_MODEL"),target_events);
            CombatActorRegistry actors;
            const auto source=actors.Register(caster);
            const auto recipient=actors.Register(target);
            {
                CombatSkillExecution execution(skill_system,actors,router,random);
                const auto skill=std::get<std::uint32_t>(*combat.stunt.at(stunt).Find("ATTACHED_SKILL"));
                unsigned hits=0;
                execution.BindSkillDamage([&](auto,auto record,auto from,auto to){
                    Check(skill_system.ReadSkillWord(record)==7401u && from==source && to==recipient,
                          "7408 changed the damage followup");
                    ++hits;
                });
                for(auto slot:{0u,1u,2u})target.SetIndexedStat(slot,17);
                random.Seed(3u);
                const auto draws=execution.RandomDraws();
                execution.TriggerSkillForTarget(source,skill,recipient);
                execution.UnbindSkillDamage();
                Check(execution.RandomDraws()==draws+2u && hits==(stunt==5508 ? 1u : 0u),
                      "original loot callback chain changed");
                for(auto slot:{0u,1u,2u})
                    Check(target.CurrentStat(slot)==0 && target.IndexedStat(slot)==0,
                          "9107/9108 did not clear both current and base Player loot slots");
            }
            actors.Unregister(recipient);
            actors.Unregister(source);
            random=saved;
        }
        {
            StatEvents dynamic_monster_events,dynamic_player_events;
            CombatMonsterModel dynamic_monster(combat,2501,0u);
            (void)dynamic_monster.BindStats(dynamic_monster_events);
            CombatPlayerModel dynamic_player(player,{},player.role.Text("RA_MODEL"),dynamic_player_events);
            CombatActorRegistry dynamic_registry;
            CombatSkillExecution dynamic(skill_system,dynamic_registry,router,random);
            const auto first=dynamic_registry.Register(dynamic_monster);
            const auto second=dynamic_registry.Register(dynamic_player);
            try {
                bool rejected=false;
                try{(void)dynamic.Property(first);}catch(const std::out_of_range&){rejected=true;}
                Check(rejected,"unregistered dynamic Skill actor accepted");
                const auto index_before=random.Index();rejected=false;
                try{dynamic.ProcessSkill(17057,first,first,second);}catch(const std::out_of_range&){rejected=true;}
                Check(rejected && random.Index()==index_before,"unregistered Skill actor executed or consumed RNG");
                dynamic.RegisterActor(first);dynamic.RegisterActor(second);
                const auto saved_random=random;
                const auto player_stat=dynamic_player.CurrentStat(3u);
                const auto monster_stat=dynamic_monster.CurrentStat(3u);
                dynamic.ProcessSkill(17103,first,first,second);
                Check(dynamic_player.CurrentStat(3u)==player_stat+1 && dynamic_monster.CurrentStat(3u)==monster_stat,
                    "9110 must increment only the recipient's current slot 3");
                dynamic.ProcessSkill(7692,first,first,second);
                Check(dynamic_player.CurrentStat(3u)==player_stat+4 && HasSkill(dynamic_player.Skills(),7693,first),
                    "7692 copied 9110 evaluation must not double its live +3 delta");
                dynamic.CleanupActorSkills(second);
                (void)dynamic_player.SetCurrentStat(3u,player_stat);
                dynamic.ProcessSkill(17103,second,second,first);
                Check(dynamic_monster.CurrentStat(3u)==monster_stat+1 && dynamic_player.CurrentStat(3u)==player_stat,
                    "9110 must support monster recipients");
                (void)dynamic_monster.SetCurrentStat(3u,monster_stat);
                random=saved_random;
                const auto* first_property=&dynamic.Property(first);
                rejected=false;try{dynamic.RegisterActor(first);}catch(const std::logic_error&){rejected=true;}
                Check(rejected && &dynamic.Property(first)==first_property,"dynamic Skill actor duplicated or replaced property");
                // Original 7409 (烟雨夺魂): slot 380 belongs to the caster, and
                // the monster implementation is a no-op after the same random gate.
                std::vector<std::uint32_t> escaping;
                dynamic.BindSkillEscape([&](std::uint32_t actor){escaping.push_back(actor);});
                const auto draws=dynamic.RandomDraws();
                dynamic.ProcessSkill(7409,first,second,first);
                dynamic.ProcessSkill(7409,second,first,second);
                dynamic.UnbindSkillEscape();
                Check(escaping==std::vector<std::uint32_t>{second} && dynamic.RandomDraws()==draws+2u,
                      "original 9130 did not escape through the caster with exactly one draw per invocation");
                random=saved_random;
                // Original Fire Warmth buff, applied by H_XS008 during combat.
                for(const auto actor:{first,second}){
                    constexpr std::uint32_t fire_word=15u;
                    const bool player=actor==second;
                    const auto read_word=[&](std::uint32_t word){
                        return player?dynamic_player.CurrentPropertyWord(word):dynamic_monster.CurrentPropertyWord(word);
                    };
                    const auto before=read_word(fire_word);
                    const auto neighbor=read_word(fire_word+1u);
                    const auto address=0x20000000u+actor*0x1000u;
                    unsigned changes{};
                    const auto sub=router.Subscribe(router.Key(player?"re_attack_added_changed":"me_attack_added_changed"),1u,
                        [&](std::uint32_t token){
                            const auto words=dynamic.ReadEventPayload(token);
                            Check(words.size()==3u && words[0]==address+716u && words[1]==2u && words[2]==before,
                                  "Fire Warmth did not send the original integer property change");
                            ++changes;
                        });
                    dynamic.ProcessSkill(7563,actor,actor,actor);
                    Check(read_word(fire_word)==before+35u && read_word(fire_word+1u)==neighbor && changes==1u,
                          "Fire Warmth failed to update just the live fire attack bonus by 35");
                    Check(router.Unsubscribe(sub),"Fire Warmth property observer was lost");
                    if(player)dynamic_player.SetCurrentPropertyWord(fire_word,before);
                    else dynamic_monster.SetCurrentPropertyWord(fire_word,before);
                }
                random=saved_random;
                // H_XS010 (7509 -> 7550) and the five elemental variants share
                // the EXTRACT binding. Exercise the actual 9100 event and setter.
                for(const auto actor:{first,second}){
                    const bool player=actor==second;
                    const auto address=0x20000000u+actor*0x1000u;
                    const auto read=[&](unsigned word){
                        return player?dynamic_player.CurrentPropertyWord(word):dynamic_monster.CurrentPropertyWord(word);
                    };
                    for(unsigned channel=0;channel<6u;++channel){
                        const unsigned word=25u+channel;
                        const auto before=read(word),left=read(word-1u),right=read(word+1u);
                        unsigned changes{};
                        const auto sub=router.Subscribe(router.Key(player?"re_attack_extract_changed":"me_attack_extract_changed"),1u,
                            [&](std::uint32_t token){
                                const auto words=dynamic.ReadEventPayload(token);
                                Check(words.size()==3u && words[0]==address+716u && words[1]==channel && words[2]==before,
                                      "EXTRACT changed the wrong actor, channel or previous value");
                                ++changes;
                            });
                        dynamic.ProcessSkill(7550+channel,actor,actor,actor);
                        const auto expected=std::bit_cast<float>(before)-(channel==0u?1.f:0.25f);
                        Check(std::bit_cast<float>(read(word))==expected && changes==1u &&
                              read(word-1u)==left && read(word+1u)==right,"EXTRACT did not update only its own float");
                        Check(router.Unsubscribe(sub),"EXTRACT observer was lost");
                        if(player)dynamic_player.SetCurrentPropertyWord(word,before);
                        else dynamic_monster.SetCurrentPropertyWord(word,before);
                    }
                }
                random=saved_random;
                // 7685..7687 combine elemental and status immunities. Their
                // original 9100 records use assignment, not additive bonuses.
                // Reported EASB regressions: M19 bondage (63), M15 sleep
                // (66), M18 disorder (68). Assert the original records still
                // reach the live setters exercised below, for both actor kinds.
                for(const auto [skill,event]:std::array<std::pair<unsigned,float>,3>{{
                        {7673u,63.f},{7676u,66.f},{7678u,68.f}}}) {
                    const auto& original=combat.skills.at(static_cast<int>(skill));
                    Check(std::get<std::uint32_t>(*original.Find("FUNCTION"))==9100u &&
                          std::get<float>(*original.Find("SKILL_PARAM_4"))==event,
                          "reported EASB original skill/event mapping changed");
                }
                const auto verify_immunities=[&](auto& model,unsigned actor,const char* event_a,const char* event_b){
                    for(unsigned skill=7668u;skill<=7678u;++skill){
                        const bool elemental=skill<7673u;
                        const auto channel=skill-(elemental?7667u:7672u);
                        const auto word=(elemental?36u:42u)+channel;
                        const auto original=model.CurrentPropertyWord(word);
                        constexpr auto previous=std::bit_cast<std::uint32_t>(.25f);
                        model.SetCurrentPropertyWord(word,previous);
                        auto expected=model.ActorState().current;
                        expected[word]=std::bit_cast<std::uint32_t>(1.f);
                        unsigned changes{};
                        const auto sub=router.Subscribe(router.Key(elemental?event_a:event_b),1u,
                            [&](std::uint32_t token){
                                const auto payload=dynamic.ReadEventPayload(token);
                                Check(payload.size()==3u && payload[0]==0x20000000u+actor*0x1000u+716u &&
                                      payload[1]==channel && payload[2]==previous &&
                                      model.CurrentPropertyWord(word)==expected[word],"incorrect immunity change event");
                                ++changes;
                            });
                        dynamic.ProcessSkill(skill,actor,actor,actor);
                        Check(model.ActorState().current==expected && changes==1u,"immunity assignment changed the wrong word");
                        // Prescription 8083 grants 7034, another seal immunity setter.
                        dynamic.ProcessSkill(skill==7674u?7034u:skill,actor,actor,actor);
                        Check(model.ActorState().current==expected && changes==1u,"unchanged immunity notified twice");
                        Check(router.Unsubscribe(sub),"immunity observer was lost");
                        model.SetCurrentPropertyWord(word,original);
                    }
                };
                verify_immunities(dynamic_monster,first,"me_immunity_a_changed","me_immunity_b_changed");
                verify_immunities(dynamic_player,second,"re_immunity_a_changed","re_immunity_b_changed");
                random=saved_random;
                // The actual recovery record must preview on copies without changing live stats.
                const auto recovery_player_before = dynamic_player.ActorState().current;
                const auto recovery_monster_before = dynamic_monster.ActorState().current;
                const auto recovery_draws = dynamic.RandomDraws();
                dynamic.ProcessSkill(18004, first, first, second);
                Check(dynamic.RandomDraws() >= recovery_draws + 3u &&
                      HasSkill(dynamic_player.Skills(), 17008, first),
                      "original 17008 recovery did not traverse the copied-property pass");
                Check(dynamic_player.ActorState().current == recovery_player_before &&
                      dynamic_monster.ActorState().current == recovery_monster_before,
                      "copied-property recovery modified a live actor");
                dynamic.CleanupActorSkills(second);
                // Exercise the real recovery/snapshot event-record lifecycle beyond
                // logical ordinal 256; all scratch tokens must be retired each time.
                for(unsigned iteration=0;iteration<300u;++iteration){
                    dynamic.ProcessSkill(18004,first,first,second);
                    dynamic.CleanupActorSkills(second);
                }
                Check(dynamic_player.ActorState().current==recovery_player_before &&
                      dynamic_monster.ActorState().current==recovery_monster_before,
                      "repeated scratch recovery mutated live actors");
                random=saved_random;
                dynamic.ProcessSkill(17057,first,first,second);
                Check(HasSkill(dynamic_player.Skills(),17006,first),"dynamic actor context skill missing");
                rejected=false;try{dynamic.RetireActor(first);}catch(const std::logic_error&){rejected=true;}
                Check(rejected && &dynamic.Property(first)==first_property,"dynamic Skill actor retired with incoming context");
                dynamic.CleanupActorSkills(second);random=saved_random;
                dynamic.RetireActor(first);dynamic_registry.Unregister(first);
                Check(dynamic.Property(second).ActorId()==second,"retiring one actor lost another property");
                const auto replacement=dynamic_registry.Register(dynamic_monster);
                dynamic.RegisterActor(replacement);
                Check(replacement!=first && dynamic.Property(replacement).ActorId()==replacement,
                      "dynamic Skill actor re-registration failed");
                dynamic.RetireActor(replacement);dynamic_registry.Unregister(replacement);
                dynamic.RetireActor(second);dynamic_registry.Unregister(second);
                Check(dynamic_registry.Size()==0u,"dynamic Skill actor retirement leaked owners");
            } catch(const std::exception& e) {
                std::cerr<<"dynamic M01 skill fixture: "<<e.what()<<std::endl;
                for(const auto actor:dynamic_registry.ActorIds())dynamic.CleanupActorSkills(actor);
                throw;
            }
        }
        {
            // The real 定气 outcome must apply its trigger-1 status as it is
            // registered, before a later 9116 spell can set the target's HP.
            const auto saved=random;
            StatEvents dragon_events,caster_events;
            CombatMonsterModel dragon(combat,2604,0u);
            (void)dragon.BindStats(dragon_events);
            CombatPlayerModel caster(player,{},player.role.Text("RA_MODEL"),caster_events);
            CombatActorRegistry encounter;
            const auto dragon_id=encounter.Register(dragon);
            const auto caster_id=encounter.Register(caster);
            {
                CombatSkillExecution execution(skill_system,encounter,router,random);
                auto& chain=execution.Property(dragon_id);
                const auto start=dragon.Stat(0u)-100;
                (void)chain.SetCurrentStat(7u,start);
                Check(start>39 && dragon.CurrentStat(7u)==start,"invalid original dragon HP baseline");
                bool applied{};
                const auto added=router.Subscribe(router.Key("ae_add_skill"),1u,[&](std::uint32_t token){
                    const auto words=execution.ReadEventPayload(token);
                    if(skill_system.ReadSkillWord(words[1])!=17108u)return;
                    Check(!applied && words.size()==3u && words[0]==words[2]+716u &&
                          chain.Query252()==5u,"17108 must set EAST_C5 before its add event");
                    applied=true;
                });
                try {
                    execution.ProcessSkill(17107,dragon_id,dragon_id,dragon_id);
                    Check(applied && HasSkill(dragon.Skills(),17108,dragon_id) &&
                          router.Unsubscribe(added),"17107 did not install and activate 17108");
                    unsigned impacts{};
                    const auto before_spell=dragon.CurrentStat(7u);
                    std::int32_t before_impact{}, after_impact{}, write_result{};
                    std::uint32_t impact_status{};
                    execution.BindSkillDamage([&](std::uint32_t function,std::uint32_t record,
                                                  std::uint32_t source,std::uint32_t target){
                        Check(function==0x5806d0u && skill_system.ReadSkillWord(record)==7518u &&
                              source==caster_id && target==dragon_id,"unexpected wind spell callback");
                        ++impacts;
                        before_impact=dragon.CurrentStat(7u);
                        impact_status=chain.Query252();
                        write_result=chain.SetCurrentStat(7u,before_impact-39);
                        after_impact=dragon.CurrentStat(7u);
                    });
                    execution.ProcessSkill(7518,caster_id,caster_id,dragon_id);
                    execution.UnbindSkillDamage();
                    if(impacts!=1u || dragon.CurrentStat(7u)!=start+39)
                        std::cerr<<"9116 impacts="<<impacts<<" requested_baseline="<<start
                                 <<" before_spell="<<before_spell<<" before_impact="<<before_impact
                                 <<" impact_status="<<impact_status<<" write_result="<<write_result
                                 <<" after_impact="<<after_impact<<" final_hp="<<dragon.CurrentStat(7u)
                                 <<" final_status="<<chain.Query252()<<std::endl;
                    Check(impacts==1u && dragon.CurrentStat(7u)==start+39,
                          "original 9116 dispatch did not reflect HP damage after 17108");
                    (void)chain.SetCurrentStat(7u,start);
                    Check(dragon.CurrentStat(7u)==start,
                          "the 9116 dispatch did not clear the reactive property notification");
                } catch(const std::exception& e) {
                    std::cerr<<"M15 immediate skill fixture: "<<e.what()<<std::endl;
                    (void)router.Unsubscribe(added);
                    execution.CleanupActorSkills(dragon_id);
                    throw;
                }
                execution.CleanupActorSkills(dragon_id);
            }
            encounter.Unregister(caster_id);
            encounter.Unregister(dragon_id);
            random=saved;
        }
        {
            // A 7533 wrapper must not outlive its timed entry. Apply the
            // original effect directly, then rebuild without an active entry.
            StatEvents events;
            CombatMonsterModel mist(combat,2564,0u);
            (void)mist.BindStats(events);
            const auto actor=registry.Register(mist);
            {
                CombatSkillExecution execution(skill_system,registry,router,random);
                (void)execution.RebuildMonsterStats(actor);
                auto& property=execution.Property(actor);
                const auto image=property.ActorImage();
                const auto health=mist.CurrentStat(7u);
                const auto& invisibility=combat.skills.at(7533);
                Check(std::get<std::uint32_t>(*invisibility.Find("EXIST_TIME"))==3u,
                      "original invisibility duration changed");
                execution.ProcessSkill(7533,actor,actor,actor);
                Check(property.Query252()==4u && !property.AllowsDamage(0),
                      "original invisibility must reject normal damage");
                Check(mist.Skills().Empty(),"direct effect unexpectedly installed a live skill");
                (void)execution.RebuildMonsterStats(actor);
                Check(property.ActorImage()==image && property.HasOnlyBase() &&
                      property.Query252()==0u && property.AllowsDamage(0) &&
                      mist.CurrentStat(7u)==health,
                      "stat rebuild kept retired invisibility or changed actor identity or health");
            }
            registry.Unregister(actor);
        }
        {
            const auto saved=random;
            CombatActorRegistry status_actors;
            struct StatusServices final:ICombatSystemState,ICombatMonsterStateServices {
                std::uint32_t TargetId()const override{return 0u;}
                void SetState(std::uint32_t)override{throw std::logic_error("unexpected battle transition");}
                ICombatSystemState& CanonicalState()override{return *this;}
                void MirrorLevel(CombatMonsterModel&,std::int32_t)override{}
                void BecomeAlive(CombatMonsterModel&,std::uint32_t)override{}
            } services;
            CombatMonsterStateEvents changes(status_actors,router,services,services);
            CombatMonsterModel victim(combat,2501,0u),attacker(combat,2501,1u);
            const auto actor=status_actors.Register(victim);
            const auto opponent=status_actors.Register(attacker);
            (void)changes.BindMonster(actor,victim);
            (void)changes.BindMonster(opponent,attacker);
            struct RetireStatusActors {
                CombatMonsterStateEvents& changes;
                CombatActorRegistry& actors;
                std::uint32_t actor,opponent;
                ~RetireStatusActors(){
                    for(const auto id:{opponent,actor}){
                        changes.RetireMonster(id);
                        actors.Unregister(id);
                    }
                }
            } retire{changes,status_actors,actor,opponent};
            {
                CombatSkillExecution execution(skill_system,status_actors,router,random,&changes);
                (void)execution.RebuildMonsterStats(opponent);
                (void)execution.RebuildMonsterStats(actor);
                (void)execution.Property(opponent).SetCurrentStat(7u,attacker.Stat(0u));
                (void)execution.Property(actor).SetCurrentStat(7u,victim.Stat(0u));
                const auto source_hp=attacker.CurrentStat(7u);
                try {
                    const auto icons=[&](bool permanent){
                        auto ids=execution.StatusIconIds(actor,permanent);
                        std::erase_if(ids,[](auto id){return id<=0;});
                        return ids;
                    };
                    for(int id=17001;id<=17005;++id){
                        execution.ProcessSkill(id,actor,actor,actor);
                        Check(icons(true)==std::vector<std::int32_t>{id-17001+7},
                              "five poisons should replace the previous permanent group 39 state");
                    }
                    for(const auto id:{7045,7312,7313,7318})
                        execution.ProcessSkill(id+20000,actor,actor,actor);
                    auto& chain=execution.Property(actor);
                    const auto hp=victim.CurrentStat(7u);
                    const std::array hit{chain.ActorImage(),opponent};
                    Check(chain.Query252()==1u,"mirror status missing");
                    Check(source_hp>4 && hp>4,"mirror fixture has insufficient HP");
                    (void)chain.Forward36(actor,hit);
                    (void)chain.SetCurrentStat(7u,hp);
                    (void)chain.AddAttackHealth(opponent,-2);
                    Check(victim.CurrentStat(7u)==hp && attacker.CurrentStat(7u)==source_hp-2,
                          "mirror failed to redirect physical HP loss");
                    (void)chain.Forward44(actor,hit);
                    (void)chain.SetCurrentStat(7u,hp-1);
                    (void)chain.Forward40(actor,hit);
                    (void)chain.SetCurrentStat(7u,hp-2);
                    Check(victim.CurrentStat(7u)==hp-2 && attacker.CurrentStat(7u)==source_hp-3,
                          "mirror must reflect stunts but not magic or subsequent writes");
                    for(const auto id:{7319,7300,7303,7302})
                        execution.ProcessSkill(id+20000,actor,actor,actor);
                    Check(chain.Query252()==2u && icons(true)==std::vector<std::int32_t>{11} &&
                          icons(false)==std::vector<std::int32_t>({7,2,13,20,19}),
                          "status refresh merged lifetimes or retained mutex peers");
                    execution.AdvanceTimedSkills(actor,1u);
                    execution.ProcessSkill(27302,actor,actor,actor);
                    execution.AdvanceTimedSkills(actor,0u);
                    const auto& active=victim.Skills().Timed();
                    Check(active.size()==5u && active.back().id==7302 && active.back().elapsed==0u &&
                          active.front().elapsed==1u,"refresh should reset only its own duration");
                }
                catch(const std::exception& e){
                    std::cerr<<"status refresh: "<<e.what()<<std::endl;
                    execution.CleanupActorSkills(actor);
                    throw;
                }
                execution.CleanupActorSkills(actor);
            }
            random=saved;
        }
        {
            // M10A: the wine boss's 7808 enters 17106, whose 17079 preview
            // branches to a second probability check on non-immune targets.
            const auto saved=random;
            StatEvents events;
            CombatMonsterModel wine(combat,2585,1u),victim(combat,2530,0u);
            (void)wine.BindStats(events);
            (void)victim.BindStats(events);
            const auto source=registry.Register(wine),target=registry.Register(victim);
            {
                CombatSkillExecution execution(skill_system,registry,router,random);
                (void)execution.RebuildMonsterStats(source);
                (void)execution.RebuildMonsterStats(target);
                const auto health=victim.CurrentStat(7u);
                const auto draws=execution.RandomDraws();
                execution.ProcessSkill(17106,source,source,target);
                Check(execution.RandomDraws()>=draws+3u && victim.CurrentStat(7u)==health &&
                      HasSkill(victim.Skills(),17079,source) && !HasSkill(victim.Skills(),17006,source),
                      "M10A preview skipped nested checks or applied poison to the live target");
                execution.CleanupActorSkills(target);
                const auto fire=std::find_if(basic_schema.begin(),basic_schema.end(),
                    [](const auto& field){return field.name=="EASA_FIRE_IMMUNITY";});
                Check(fire!=basic_schema.end(),"M10A event 59 missing");
                victim.SetCurrentPropertyWord((fire->slot_offset-0x658u)/4u,
                    fire->type==2u?std::bit_cast<std::uint32_t>(1.0f):1u);
                const auto immune_draws=execution.RandomDraws();
                execution.ProcessSkill(17106,source,source,target);
                Check(execution.RandomDraws()==immune_draws+1u && victim.CurrentStat(7u)==health,
                      "M10A preview ignored the current immunity or ran the nested poison branch");
                execution.CleanupActorSkills(target);
            }
            registry.Unregister(target);
            registry.Unregister(source);
            random=saved;
        }
        {
            // Original M13A 7752 uses counter == 3 and one MT draw to select
            // the real 2601 record. A failed gate must not consume a draw.
            const auto saved=random;
            StatEvents events;
            CombatMonsterModel boss(combat,2589,1u);
            (void)boss.BindStats(events);
            const auto actor=registry.Register(boss);
            {
                CombatSkillExecution execution(skill_system,registry,router,random);
                Check(boss.PassiveSkillIds()==std::vector<std::int32_t>{7749},
                      "M13 original Monster passive table changed");
                const auto leases=registry.BorrowCount(actor);
                const auto addition=router.Subscribe(router.Key("ae_add_skill"),1u,[&](std::uint32_t token){
                    const auto words=execution.ReadEventPayload(token);
                    Check(words.size()==3u && skill_system.ReadSkillWord(words[1])==7749u &&
                          words[0]==words[2]+716u,"M13 passive event did not retain its own context");
                });
                execution.ResetMonsterSkills(actor);
                execution.ResetMonsterSkills(actor);
                (void)execution.RebuildMonsterStats(actor);
                Check(boss.Skills().Permanent().size()==1u && HasSkill(boss.Skills(),7749,actor) &&
                      registry.BorrowCount(actor)==leases+1u && router.Unsubscribe(addition),
                      "M13 passive reset did not retain exactly one self-context");
                const auto draws=execution.RandomDraws();
                boss.SetTurnCount(2u);
                execution.ProcessSkill(7752,actor,actor,actor);
                Check(boss.PendingTurnEvents()==0u && execution.RandomDraws()==draws,
                      "M13 conditional selection accepted the wrong turn");
                boss.SetTurnCount(3u);
                execution.ProcessSkill(7752,actor,actor,actor);
                Check(boss.PendingTurnEvents()==2601u && execution.RandomDraws()==draws+1u,
                      "M13 original selection did not publish one 2601 record");
                const auto* property=&execution.Property(actor);
                boss.CopyPendingRecord(combat,2601);
                execution.ResetMonsterSkills(actor);
                (void)execution.RebuildMonsterStats(actor);
                Check(boss.PassiveSkillIds().empty() && boss.Skills().Empty() &&
                      registry.BorrowCount(actor)==leases,"M13 replacement retained old passive context");
                Check(&registry.Monster(actor)==&boss && &execution.Property(actor)==property &&
                      boss.Id()==2601 && boss.Slot()==1u && boss.TurnCount()==3u,
                      "M13 original record copy changed the actor, action counter, or stage identity");
                boss.SetPendingTurnEvents(0u);
            }
            registry.Unregister(actor);
            random=saved;
        }
        {
            RandomNumberGenerator foreign_random;
            bool rejected = false;
            try { CombatSkillExecution invalid(skill_system, registry, router, foreign_random); }
            catch (const std::invalid_argument&) { rejected = true; }
            Check(rejected, "Skill execution accepted a different RNG than its SkillSystem");
        }
        std::vector<std::int32_t> callback_ids;
        std::size_t batch_callback_start{};
        const auto subscription=router.Subscribe(router.Key("ae_call_fun_id"),1u,[&](std::uint32_t token){
            const auto payload=execution_ptr->ReadEventPayload(token);
            Check(payload.size()==4u,"SkillSystem function event payload width");
            callback_ids.push_back(std::bit_cast<std::int32_t>(payload[3]));
        });
        std::exception_ptr primary_error;
        {
            CombatSkillExecution execution(skill_system,registry,router,random);
            execution_ptr=&execution;
            try {
                TestConcurrentSkillRouter(skill_system);
                const auto& money_skill=combat.skills.at(7811);
                Check(std::get<std::uint32_t>(*money_skill.Find("FUNCTION"))==9123u &&
                      std::get<float>(*money_skill.Find("SKILL_PARAM_1"))==9999.f,
                      "original boss money transfer record changed");
                std::vector<std::pair<std::string_view,std::int32_t>> money_trace;
                execution.BindLootInventory([](std::uint32_t,std::int32_t){throw std::logic_error("unexpected money skill item transfer");},
                    [&](std::int32_t value){money_trace.emplace_back("inventory",value);});
                const auto observe_money=[&](std::string_view event){return router.Subscribe(router.Key(event),1u,[&,event](std::uint32_t token){
                    const auto payload=execution.ReadEventPayload(token);
                    Check(payload.size()==1,"Combat money payload width");
                    money_trace.emplace_back(event,std::bit_cast<std::int32_t>(payload.front()));
                });};
                const auto money=observe_money("add_money"),picked_money=observe_money("add_picked_money");
                const auto before_money_rng=execution.RandomDraws();
                execution.ProcessSkill(7811,monster_id,monster_id,monster_id);
                Check(money_trace.empty(),"Monster money virtual must not emit a transfer");
                execution.ProcessSkill(7811,monster_id,monster_id,player_id);
                execution.ProcessSkill(7811,player_id,player_id,player_id);
                Check(money_trace==decltype(money_trace){
                    {"inventory",-9999},{"add_money",-9999},{"add_picked_money",-9999},
                    {"inventory",-9999},{"add_money",-9999},{"add_picked_money",-9999},
                    {"inventory",9999},{"add_money",9999},{"add_picked_money",9999}} &&
                    execution.RandomDraws()==before_money_rng,"Original 7811 debit/credit, event order, or untouched RNG changed");
                Check(router.Unsubscribe(money) && router.Unsubscribe(picked_money),"money observers did not retire");
                execution.UnbindLootInventory();
                Check(callback_ids==std::vector<std::int32_t>{9123,9123,9123},
                      "original money function did not dispatch for each actor pairing");
                callback_ids.clear(); // The remaining assertions describe a separate M01 skill chain.
                std::uint32_t immunity_token{};
                const auto immunity=router.Subscribe(router.Key("ae_immunity_normal"),3u,[&](std::uint32_t token){
                    immunity_token=token;
                    Check(execution.EventPayloadActor(token)==player_id,"immunity payload decoded the wrong actor");
                });
                (void)execution.NotifyImmunityNormal(player_id);
                Check(router.Unsubscribe(immunity) && immunity_token!=0u,"immunity event was not dispatched");
                bool expired_rejected{};
                try{(void)execution.EventPayloadActor(immunity_token);}catch(const std::invalid_argument&){expired_rejected=true;}
                Check(expired_rejected,"expired immunity payload was accepted");
                const auto draws_before=execution.RandomDraws();
                execution.ProcessSkill(17057,monster_id,monster_id,player_id);
                const auto factor=std::bit_cast<float>(player_factor_before);
                const auto scaled=static_cast<float>(static_cast<double>(player_hp_before)*static_cast<double>(-0.15f));
                const auto increment=static_cast<float>(scaled*factor);
                const auto expected_hp=TruncateSkillFloat(static_cast<float>(player_hp_before)+increment);
                if(combat_player.CurrentStat(7u)!=expected_hp)
                    std::cerr<<"17057 HP before="<<player_hp_before<<" factor="<<factor
                             <<" factor_after="<<std::bit_cast<float>(combat_player.CurrentPropertyWord(63u))
                             <<" expected="<<expected_hp<<" actual="<<combat_player.CurrentStat(7u)<<std::endl;
                Check(combat_player.CurrentStat(7u)==expected_hp,
                      "M01 Skill17057 did not apply the original CA_HP percentage event");
                Check(factor!=0.0f && combat_player.CurrentPropertyWord(63u)==0u,
                      "newly attached M01 Skill17006 did not immediately clear the original CA_HP factor");
                Check(execution.RandomDraws()>draws_before,"original event/skill callbacks did not use the shared RNG");
                Check(registry.BorrowCount(monster_id)>0u && registry.BorrowCount(player_id)>0u,
                      "SkillSystem provider did not retain real actor property owners");

                const auto draws_before_extended=execution.RandomDraws();
                const auto hp_before_extended=combat_player.CurrentStat(7u);
                execution.ProcessSkill(18000,monster_id,monster_id,player_id);
                Check(execution.RandomDraws()==draws_before_extended+1u &&
                      combat_player.CurrentStat(7u)==hp_before_extended,
                      "9001 extended callback did not consume one roll and preserve the matching zero outcome");
                Check(HasSkill(combat_player.Skills(),17006,monster_id),
                      "9000 ApplyOutcome did not retain the selected Player skill context");
                // The same frog can poison the player on successive turns.
                // Check the actual collection, not just deduplication in the HUD.
                const auto poison_icon=std::bit_cast<std::int32_t>(
                    skill_system.ReadSkillWord(skill_system.FindSkill(17006)+64u));
                const auto leases_before=registry.BorrowCount(monster_id);
                for(int repeat=0;repeat<2;++repeat){
                    execution.ProcessSkill(17001,monster_id,monster_id,player_id);
                    const auto icons=execution.StatusIconIds(player_id,true);
                    Check(poison_icon>0 && std::count(icons.begin(),icons.end(),poison_icon)==1 &&
                          HasSkill(combat_player.Skills(),17006,monster_id),
                          "M01 repeated water poison installed more than one active state");
                    execution.AdvanceTimedSkills(player_id,0u);
                    Check(registry.BorrowCount(monster_id)==leases_before &&
                          combat_player.CurrentPropertyWord(63u)==0u,
                          "water poison refresh leaked a caster lease or lost its active effect");
                }
                execution.CleanupActorSkills(player_id);
                Check(combat_player.Skills().Empty(),"Player model skill cleanup retained the selected action context");

                monster.Skills().Adopt({18001,player_id,true,0u});
                monster.Skills().Adopt({18002,monster_id,false,0u});
                monster.Skills().Adopt({18003,0xdeadbeefu,false,0u});
                const auto icon=[&](std::int32_t id){return std::bit_cast<std::int32_t>(skill_system.ReadSkillWord(skill_system.FindSkill(id)+64u));};
                Check(execution.StatusIconIds(monster_id,true)==std::vector<std::int32_t>{icon(18001)} &&
                      execution.StatusIconIds(monster_id,false)==std::vector<std::int32_t>({icon(18002),icon(18003)}),
                      "Role status icons did not preserve real skill collection order");
                std::vector<std::uint32_t> batch_ids,batch_contexts;
                const auto trigger_subscription=router.Subscribe(router.Key("ae_triger_skill"),1u,[&](std::uint32_t token){
                    const auto values=execution.ReadEventPayload(token);
                    Check(values.size()==5u && values[0]==0x20000000u+monster_id*0x1000u+716u && values[4]==7u,
                          "batch trigger event actor or trigger mismatch");
                    batch_ids.push_back(skill_system.ReadSkillWord(values[1]));
                    batch_contexts.push_back(values[3]);
                });
                batch_callback_start=callback_ids.size();
                execution.ProcessActorSkillBatch(monster_id,7u,player_id);
                Check(router.Unsubscribe(trigger_subscription),"batch trigger observer did not retire");
                Check(batch_ids==std::vector<std::uint32_t>({18001u,18002u}) &&
                      batch_contexts==std::vector<std::uint32_t>({0x20000000u+player_id*0x1000u,0x20000000u+monster_id*0x1000u}),
                      "batch did not use original permanent/timed order and live source contexts");
                bool context_rejected{};
                try {execution.ProcessActorSkillBatch(monster_id,8u,player_id);}
                catch(const std::exception&){context_rejected=true;}
                Check(context_rejected,"batch accepted a matching skill with no live source actor");
                const auto mutator=router.Subscribe(router.Key("ae_triger_skill"),1u,[&](std::uint32_t){
                    monster.Skills().Adopt({18003,monster_id,false,0u});
                });
                bool mutation_rejected{};
                try {execution.ProcessActorSkillBatch(monster_id,7u,player_id);}
                catch(const std::logic_error&){mutation_rejected=true;}
                Check(router.Unsubscribe(mutator) && mutation_rejected,
                      "batch did not reject source collection mutation");
            } catch (...) {
                primary_error=std::current_exception();
            }
            try { execution.CleanupActorSkills(player_id); }
            catch (...) { if (!primary_error) primary_error=std::current_exception(); }
            try { execution.CleanupActorSkills(monster_id); }
            catch (...) { if (!primary_error) primary_error=std::current_exception(); }
            execution_ptr=nullptr;
        }
        (void)router.Unsubscribe(subscription);
        if(primary_error) {
            skill_system.Destroy();
            registry.Unregister(player_id);
            registry.Unregister(monster_id);
            std::rethrow_exception(primary_error);
        }
        Check(monster.CurrentStat(8u)==source_sp_before,
              "SkillSystem callbacks changed Stunt rage outside the Stunt action owner");
        const auto function_id=[&](std::int32_t id) {
            const auto* field=combat.skills.at(id).Find("FUNCTION");
            Check(field && std::holds_alternative<std::uint32_t>(*field),
                  "original Skill FUNCTION field is absent");
            return std::bit_cast<std::int32_t>(std::get<std::uint32_t>(*field));
        };
        const std::vector<std::int32_t> expected_callbacks{
            function_id(17057),function_id(17011),function_id(17001),
            function_id(17006),function_id(18000),
            function_id(17001),function_id(17006),
            function_id(17001),function_id(17006),9101,9101};
        Check(batch_callback_start==9u && callback_ids==expected_callbacks,
              "original SkillSystem FUNCTION callback payloads were not delivered in chain order");
        Check(registry.BorrowCount(monster_id)==0u && registry.BorrowCount(player_id)==0u,
              "SkillSystem provider retained actors after destruction");

        skill_system.Destroy();
        registry.Unregister(player_id);
        registry.Unregister(monster_id);
        std::cout<<"original M01 Combat SkillSystem execution passed\n";
        return 0;
    } catch(const std::exception& error) {
        std::cerr<<error.what()<<'\n';
        return 1;
    }
}
