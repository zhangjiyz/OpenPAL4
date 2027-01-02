#include "core/combat/combat_player_model.h"
#include "core/combat/combat_player_model_cache.h"
#include "core/characters/original_player_data.h"
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <stdexcept>
using namespace pal4::portable;
namespace {
void Check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
struct Events final:ICombatLiveStatEvents {
    std::int32_t previous{},requested{},old_state{-1},new_state{-1}; unsigned count{},alive{},expected_index{7u};
    void MirrorCurrentStat4(std::int32_t) override {throw std::logic_error("unexpected level mirror");}
    void HealthStateChanged(std::int32_t old,std::int32_t current) override {old_state=old;new_state=current;}
    void BecameAlive() override {++alive;}
    void CurrentStatChanged(std::uint32_t index,std::int32_t old,std::int32_t value) override {
        Check(index==expected_index,"unexpected current-stat event");previous=old;requested=value;++count;
    }
};
struct CacheLifecycle final:ICombatModelLifecycle {
    unsigned frames{},cameras{},deactivations{};bool fail{};
    std::vector<std::uint32_t> parents;
    bool CombatInactive() const override{return false;}
    void InitializeFrame(Actor&,ActorPlayback&) override{++frames;}
    void DisableCamera(Actor&,ActorPlayback&) override{++cameras;}
    void Deactivate(Actor&,ActorPlayback&,std::uint32_t parent) override {
        if(fail)throw std::runtime_error("deactivation failure");
        parents.push_back(parent);++deactivations;
    }
};
struct CacheActivation final:IPlayerCacheActivation {
    unsigned calls{};bool fail{},reentered{};CombatPlayerModelCache* cache{};
    void RefreshEquipment(CombatPlayerModel&,ICombatSceneModel& model) override {
        const auto& actor=model.View().actor;
        Check(!actor.mesh.vertices.empty(),"Player cache did not load real model");++calls;
        if(cache)try{cache->Activate();}catch(const std::logic_error&){reentered=true;}
        if(fail)throw std::runtime_error("equipment activation failure");
    }
};
struct SkillRemoval final:ICombatSkillRemovalEvents {
    std::vector<CombatOwnedSkill> removed;
    void SkillRemoved(const CombatOwnedSkill& skill) override { removed.push_back(skill); }
};
}
int main(int argc,char** argv) {
    try {
        if(argc!=2)throw std::invalid_argument("expected original gamedata directory");
        const std::filesystem::path root(argv[1]);
        const auto data=ReadOriginalPlayerData(ReadOriginalDatabasePackage(root));
        auto source=std::make_shared<ArenaSource>(root);
        {
            PlayerCollections values;
            for(std::size_t i=0;i<5;++i) {
                values.indexed[i]={static_cast<std::uint32_t>(i+1u)};
                values.properties[i]={{{static_cast<std::uint32_t>(i+2u),
                                        static_cast<std::uint32_t>(i+3u)}}};
            }
            values.learned={71u,72u};
            values.forbidden={-7,42,-7};
            const auto copied=CopyPlayerCollections(values);
            Check(copied==values,"nonempty Player collections did not retain exact words and pairs");
        }
        for(unsigned i=0;i<2;++i) {
            PlayerSlot player;player.role=data.roles[i];
            player.progress=InitialPlayerProgress(player.role,data.upgrades);
            player.combat_source.Initialize(player.role,player.progress);
            player.combat_source.SetPriority(player.script_index);
            player.combat_source.AdoptTimed({17057,123,77});
            player.combat_source.AdoptPermanent({17020,124,0});
            auto savedRole=player.combat_source.Role();
            savedRole.words[1]+=17u; // Saved relationship value differs from database defaults.
            player.combat_source.RestoreSavedRoleAndCollections(savedRole,player.combat_source.Collections());
            const auto name=player.role.Text("RA_MODEL");
            player.actor=std::make_unique<Actor>(source->ReadOriginalActorResource("gamedata\\PALActor\\"+name+"\\",name,{},true));
            const auto& definition=data.equipment.definitions.begin()->second;
            std::vector<EquipmentInstance> inventory{{1,definition.id,definition}};
            player.equipment[0]=1;
            Events events;
            {
                auto changed=player.combat_source.Role();
                changed.texts[2]="saved-model-variant";
                player.combat_source.RestoreSavedRoleAndCollections(changed,player.combat_source.Collections());
                CombatPlayerModel variant(player,inventory,changed.texts[2],events);
                Check(variant.RequestedModel()==changed.texts[2],"saved model variant was not copied into Combat");
                bool mismatch=false;
                try{CombatPlayerModel invalid(player,inventory,name,events);}catch(const std::logic_error&){mismatch=true;}
                Check(mismatch,"Combat accepted a model different from the live Scene role");
                player.combat_source.RestoreSavedRoleAndCollections(savedRole,player.combat_source.Collections());
            }
            --player.progress.hp;
            bool stale=false;try{CombatPlayerModel invalid(player,inventory,name,events);}catch(const std::logic_error&){stale=true;}
            Check(stale,"stale Player source accepted");
            ++player.progress.hp;
            player.script_index=1;
            stale=false;try{CombatPlayerModel invalid(player,inventory,name,events);}catch(const std::logic_error&){stale=true;}
            Check(stale,"stale Player priority accepted");
            player.script_index=0;
            if(i==1u){
                auto saved=player.combat_source.State();
                saved.base[83]=17u;
                saved.current[83]=26u;
                player.combat_source.RestoreSavedRecords(saved.base,saved.current);
            }
            const auto scene=player.combat_source.State();
            auto expected=scene;
            expected.current[83]=expected.base[83]=0u;
            CombatPlayerModel combat(player,inventory,name,events);
            Check(player.combat_source.State().base==scene.base && player.combat_source.State().current==scene.current,
                  "Combat entry changed the Scene before writeback");
            Check(combat.RoleData().words[1]==savedRole.words[1],"saved relationship value was not copied into Combat");
            bool skill_rejected=false;try{(void)combat.RebuildStats();}catch(const std::logic_error&){skill_rejected=true;}
            Check(skill_rejected && combat.ActorState().current==expected.current,"unsupported Player skills changed stats");
            {
                CombatActorRegistry registry;const auto id=registry.Register(combat);
                CacheLifecycle lifecycle;CombatModelPool pool(source,lifecycle);CacheActivation activation;
                bool unavailable=false;try{(void)combat.Model();}catch(const std::logic_error&){unavailable=true;}
                Check(unavailable,"unbound Player exposed model");
                combat.BindCache(registry,id,pool,activation);auto& cache=combat.Cache();activation.cache=&cache;
                bool leased=false;try{registry.Unregister(id);}catch(const std::logic_error&){leased=true;}
                Check(leased,"Player cache did not retain actor");
                bool duplicate=false;try{combat.BindCache(registry,id,pool,activation);}catch(const std::logic_error&){duplicate=true;}
                Check(duplicate,"duplicate Player cache accepted");
                unavailable=false;try{(void)combat.Model();}catch(const std::logic_error&){unavailable=true;}
                Check(unavailable,"inactive Player cache exposed model");
                activation.fail=true;bool failed=false;try{cache.Activate();}catch(const std::runtime_error&){failed=true;}
                Check(failed && cache.Active() && cache.CachedCount()==1 && activation.reentered,"Player activation failure did not retain current model");
                unavailable=false;try{(void)cache.Current();}catch(const std::logic_error&){unavailable=true;}
                Check(unavailable,"failed Player activation exposed partial model");
                cache.DeactivateCurrent();
                activation.fail=false;cache.Activate();const Actor* actual=&cache.Current().actor;
                Check(cache.Active() && cache.CachedCount()==1 && lifecycle.frames==2 && lifecycle.cameras==2,"Player cache activation mismatch");
                Check(&combat.Model()==actual && !combat.Model().mesh.textures.empty(),"Player did not use cached original model");
                std::vector<Vertex> vertices;combat.Playback().Sample(vertices);Check(!vertices.empty(),"Player bind pose empty");
                cache.DeactivateCurrent();Check(!cache.Active() && cache.CachedCount()==1 && pool.CachedCount()==0,"Player deactivation returned local model");
                cache.Activate();Check(&cache.Current().actor==actual && cache.CachedCount()==1,"Player local cache missed model");
                lifecycle.fail=true;failed=false;try{cache.Close();}catch(const std::runtime_error&){failed=true;}
                Check(failed && cache.Active() && cache.CachedCount()==1,"failed Player close lost owner");
                lifecycle.fail=false;cache.Close();Check(!cache.Active() && pool.CachedCount()==1,"Player close did not return model");
                CombatPlayerModel another(player,inventory,name,events);const auto another_id=registry.Register(another);
                another.BindCache(registry,another_id,pool,activation);auto& reused=another.Cache();activation.cache=nullptr;
                reused.Activate();Check(&reused.Current().actor==actual && pool.CachedCount()==0,"Player global pool did not reuse model");
                reused.DeactivateCurrent();reused.Close();
                Check(lifecycle.parents.size()>=2 && lifecycle.parents[lifecycle.parents.size()-2]==another_id && lifecycle.parents.back()==0,
                      "Player repeated cleanup context differs");
                registry.Unregister(another_id);
                registry.Unregister(id);
            }
            Check(combat.RoleId()==1001+i && combat.RequestedModel()==name,"Player identity mismatch");
            Check(combat.RoleData()==player.combat_source.Role(),"Player Role copy mismatch");
            Check(combat.Collections()==player.combat_source.Collections(),"Player collection copy mismatch");
            for(const auto& values:combat.Collections().indexed)Check(values.empty(),"initialized indexed collection not empty");
            for(const auto& values:combat.Collections().properties)Check(values.empty(),"initialized property collection not empty");
            Check(combat.Collections().learned.empty() && combat.Collections().forbidden.empty(),"initialized learned/forbidden collection not empty");
            Check(combat.RoleData().texts[0]==player.role.Text("RA_NAME") && combat.RoleData().texts[1]==player.role.Text("RA_ICON") && combat.RoleData().texts[2]==name && combat.RoleData().texts[3]==player.role.Text("RA_TEXTURE"),"Player Role text mismatch");
            Check(combat.RoleData().words[4]==i && combat.RoleData().words[5]==1001+i && combat.RoleData().words[6]==player.role.Number("PHYSICAL_ATK_TARGET") && combat.RoleData().words[7]==player.role.Number("PHYSICAL_ATK_RANGE"),"Player Role scalar mismatch");
            for(std::size_t n=0;n<4;++n)Check(combat.RoleData().words[n]==savedRole.words[n],"Player favor copy mismatch");
            Check(combat.RoleData().sounds[0]==player.role.Text("SOUND_WOUNDED1") && combat.RoleData().sounds[1]==player.role.Text("SOUND_WOUNDED2") && combat.RoleData().sounds[2]==player.role.Text("SOUND_WOUNDED3") && combat.RoleData().sounds[3].empty() && combat.RoleData().sounds[4].empty(),"Player Role sound mismatch");
            bool wrong_model=false;try{CombatPlayerModel invalid(player,inventory,"incorrect",events);}catch(const std::logic_error&){wrong_model=true;}
            Check(wrong_model,"unowned Player model accepted");
            Check(combat.Stat(0)==static_cast<std::int32_t>(player.progress.effective.core[0]),"Player max HP mismatch");
            Check(combat.CurrentStat(7)==player.progress.hp && combat.CurrentStat(9)==player.progress.mp,"Player current values mismatch");
            const auto copied=combat.ActorState();
            Check(copied.base==expected.base && copied.current==expected.current && copied.timed==expected.timed && copied.permanent==expected.permanent,"Player actor state copy or AI initialization mismatch");
            Check(copied.current[61]==0x3f800000u && copied.current[72]==0x3f800000u,"Player original defaults mismatch");
            Check(combat.SetMirroredStageSlot(6u)==6u,"Player stage retirement slot return mismatch");
            const auto retired_slot=combat.ActorState();
            Check(retired_slot.base[82]==6u && retired_slot.current[82]==6u && combat.CurrentPropertyWord(82u)==6u,"Player stage slot was not mirrored");
            (void)combat.SetMirroredStageSlot(copied.current[82]);
            Check(combat.CurrentPropertyWord(63u)==copied.current[63],"Player extended Combat property word was not retained");
            combat.SetCurrentPropertyWord(63u,copied.current[63]);
            bool extended_write_rejected=false;try{combat.SetCurrentPropertyWord(63u,copied.current[63]^1u);}catch(const std::logic_error&){extended_write_rejected=true;}
            Check(extended_write_rejected,"unbound Player extended property write was accepted");
            combat.Skills().Adopt({17059,126u,false,4u});
            const auto with_action_skill=combat.ActorState();
            Check(with_action_skill.timed.size()==copied.timed.size()+1u &&
                  with_action_skill.timed.back()==PlayerSkillContext{17059,126u,4u} &&
                  with_action_skill.permanent==copied.permanent,
                  "Player action skill was not retained in its owned timed collection");
            SkillRemoval removed_skills;
            combat.CleanupSkills(removed_skills);
            Check(combat.Skills().Empty() && removed_skills.removed.size()==copied.timed.size()+copied.permanent.size()+1u &&
                  removed_skills.removed.back()==CombatOwnedSkill{17020,124u,true,0u} &&
                  combat.ActorState().timed.empty() && combat.ActorState().permanent.empty(),
                  "Player skill cleanup did not retire copied and newly adopted contexts");
            Check(copied.base[58]==0 && copied.current[58]==static_cast<std::uint32_t>(player.progress.hp),"base/current HP copies conflated");
            auto unsupported=player.progress;unsupported.element_bonus[0]=1;
            bool rejected_bonus=false;try{player.combat_source.UpdateProgress(unsupported);}catch(const std::logic_error&){rejected_bonus=true;}
            Check(rejected_bonus && player.combat_source.State().current==scene.current,"unsupported element bonus mutated source");
            player.combat_source.AdoptTimed({17058,125,1});
            Check(combat.ActorState().timed.empty() && player.combat_source.State().timed.size()==2,
                  "Combat skill cleanup or Scene skill ownership was not independent");
            Check(combat.Equipment()[0]==1 && combat.EquipmentInstances().size()==1 && combat.EquipmentInstances()[0].definition==definition.id,"Player equipment copy mismatch");
            player.equipment[0]=0;
            inventory.clear();
            Check(combat.Equipment()[0]==1 && combat.EquipmentInstances()[0].snapshot.id==definition.id,"Player equipment was borrowed");
            player.equipment[0]=1;
            bool missing=false;try{CombatPlayerModel invalid(player,inventory,name,events);}catch(const std::invalid_argument&){missing=true;}
            Check(missing,"missing equipment instance accepted");
            const auto old=player.progress.hp;
            Check(combat.AddCurrentStat(7,-1)==old-1 && events.count==1 && events.previous==old && events.requested==old-1,"Player HP event mismatch");
            Check(player.progress.hp==old,"Combat mutation changed Scene player");
            Check(combat.ActorState().current[58]==static_cast<std::uint32_t>(old-1) && player.combat_source.State().current[58]==static_cast<std::uint32_t>(old),"Player actor state is not independently owned");
            // Player +44h accepts all ten extended integer fields, including the
            // three slots cleared by 9107/9108 even when the target is a Player.
            for(const auto slot:{0u,1u,2u,6u}){
                events.expected_index=slot;
                const auto before=events.count;
                const auto initial=combat.CurrentStat(slot);
                const auto base=combat.IndexedStat(slot);
                const auto requested=initial==37 ? 38 : 37;
                Check(combat.SetCurrentStat(slot,requested)==requested && events.count==before+1 &&
                      events.previous==initial && events.requested==requested,"extended Player set event");
                Check(combat.SetCurrentStat(slot,requested)==requested && events.count==before+1,
                      "unchanged extended Player field emitted an event");
                Check(combat.AddCurrentStat(slot,-40)==requested-40 && events.count==before+2 &&
                      events.previous==requested && events.requested==requested-40 &&
                      combat.CurrentStat(slot)==requested-40 && combat.IndexedStat(slot)==base,
                      "extended Player delta was clamped or changed the base field");
            }
            const auto before_invalid=events.count;
            Check(combat.SetCurrentStat(10u,1)==10 && combat.AddCurrentStat(11u,2)==11 &&
                  events.count==before_invalid,"invalid extended write did not return its index without dispatch");
            bool rejected=false;try{(void)combat.CurrentStat(10);}catch(const std::out_of_range&){rejected=true;}
            Check(rejected,"invalid Player source field accepted");
            player.equipment[0]=0;player.progress.hp=0;player.progress.dead=true;
            player.combat_source.UpdateProgress(player.progress);
            Events revive_events;CombatPlayerModel dead(player,inventory,name,revive_events);
            Check(dead.ActorState().current[77]==3,"source death status mismatch");
            Check(dead.AddCurrentStat(7,1)==1 && revive_events.old_state==3 && revive_events.new_state!=3 && revive_events.alive==1,"copied status revival mismatch");
        }
        {
            PlayerRoster roster;
            roster.Prepare(data.roles,data.upgrades,[&](std::string_view model){return source->ReadOriginalActorResource("gamedata\\PALActor\\"+std::string(model)+"\\",model,{},true);});
            PlayerEquipment equipment(roster,data.equipment);
            const auto item=std::find_if(data.equipment.definitions.begin(),data.equipment.definitions.end(),[](const auto& entry){return entry.second.skill==0;});
            Check(item!=data.equipment.definitions.end(),"missing supported equipment fixture");
            equipment.Add(0,item->first);
            const auto& player=roster.Slots()[0];
            Check(player.combat_source.Ready(),"prepared Player source missing");
            Check(player.combat_source.State().current[1]==player.progress.effective.core[0],"equipment did not update Player source");
            Events events;CombatPlayerModel combat(player,equipment.Instances(),player.role.Text("RA_MODEL"),events);
            const auto hp=combat.CurrentStat(7),mp=combat.CurrentStat(9);
            (void)combat.RebuildStats();
            Check(combat.Stat(0)==static_cast<std::int32_t>(player.progress.effective.core[0]) &&
                  combat.Stat(2)==static_cast<std::int32_t>(player.progress.effective.core[2]) &&
                  combat.CurrentStat(7)==hp && combat.CurrentStat(9)==mp,"equipped Player rebuild differs from Scene stats");
            unsigned skill_batches=0;
            (void)combat.RebuildStats([&]{
                ++skill_batches;
                Check(combat.Stat(0)==static_cast<std::int32_t>(player.progress.effective.core[0]),
                      "Player skill batch ran before equipment stats");
            });
            Check(skill_batches==1,"Player skill batch was not invoked exactly once");
            const auto rebuilt=combat.ActorState();
            (void)combat.RebuildStats();
            Check(combat.ActorState().current==rebuilt.current,"repeated Player rebuild changed stats");
            const auto transferred=combat.ActorState();
            const auto role_copy=combat.RoleData();
            const auto collection_copy=combat.Collections();
            auto expected_current=player.combat_source.State().current;
            expected_current[83]=0u;
            Check(transferred.current==expected_current && transferred.base[83]==0u && !combat.EquipmentInstances().empty(),"equipped Player transfer mismatch");
            roster.Clear();
            Check(combat.ActorState().current==transferred.current && combat.RoleData()==role_copy && combat.Collections()==collection_copy && !combat.EquipmentInstances().empty(),"Player transfer depends on retired Scene owner");
        }
        std::cout<<"original Player models and copied values passed\n";return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
