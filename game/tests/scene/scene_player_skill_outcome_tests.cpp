#include "scene_player_skill_outcome_fixture.h"
#include "core/characters/original_player_data.h"
#include "core/characters/player.h"
#include "core/characters/native_player_basic_field_schema.h"
#include "core/combat/combat_health_state.h"
#include "core/scene/scene_player_equipment_refresh.h"
#include "core/scene/scene_player_skill_collection.h"
#include "core/scene/scene_stunt_recovery.h"
#include "core/inventory/inventory.h"
#include "core/combat/original_combat_data.h"
#include "core/resources/original_database.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>

using namespace pal4::portable;
namespace {
class ValueHost final : public IScenePlayerSkillPropertyHost {
public:
    std::uint32_t ScriptToken() const override { return 0x12000000u; }
    pal4::GameManagerPropertyState ReadProperties() const override { return state_; }
    void WriteProperties(const pal4::GameManagerPropertyState& next) override { state_ = next; }

private:
    pal4::GameManagerPropertyState state_{};
};

void VerifyRecoveries(const OriginalDatabaseCatalogs& database,CombatSkillSystemOwner& system) {
    for(int id=5000;id<5030;++id){
        const bool field_magic=id==5001 || id==5005 || id==5022 || id==5026;
        if(CanUseSceneMagic(system,id)!=field_magic)
            throw std::logic_error("Wrong original field Magic eligibility: "+std::to_string(id));
    }
    unsigned supported=0;
    for(const auto& [id,item]:database.properties) {
        (void)id;
        if(item.category==0 && (item.target_type==1u || item.target_type==3u) &&
           item.attached_skill && CanUseSceneRecovery(system,static_cast<std::int32_t>(*item.attached_skill)))
            ++supported;
    }
    if(supported!=33 || !CanUseSceneRecovery(system,7206) || !CanUseSceneRecovery(system,7232) ||
       !CanUseSceneRecovery(system,7235) || system.IsConstructed())
        throw std::logic_error("Scene recovery capability check changed or constructed the system: supported="+
            std::to_string(supported));

    (void)system.Construct();
    const auto players=ReadOriginalPlayerData(database);
    auto progress=InitialPlayerProgress(players.roles[0],players.upgrades);
    progress.hp=1;
    progress.mp=1;
    ScenePlayerCombatSource source;
    source.Initialize(players.roles[0],progress);
    pal4::GameManagerPropertyState state{};
    const auto& initial=source.State();
    std::copy(initial.base.begin(),initial.base.end(),state.words.begin()+1);
    std::copy_n(initial.current.begin(),state.words.size()-85u,state.words.begin()+85);
    ValueHost host;
    host.WriteProperties(state);
    ScenePlayerSkillExecution execution(system,host);
    execution.Process(system.FindSkill(7206));
    if(host.ReadProperties().words[145]!=progress.effective.core[2] || host.ReadProperties().words[143]!=1u)
        throw std::logic_error("Mouse fruit did not restore only MP to its cap");
    host.WriteProperties(state);
    execution.Process(system.FindSkill(7204));
    if(host.ReadProperties().words[143]!=progress.effective.core[0] || host.ReadProperties().words[145]!=1u)
        throw std::logic_error("Gentian did not restore only HP to its cap");
    host.WriteProperties(state);
    execution.Process(system.FindSkill(7212));
    const auto food=host.ReadProperties();
    const auto hp=1u+static_cast<unsigned>(progress.effective.core[0]*0.4f);
    const auto mp=1u+static_cast<unsigned>(progress.effective.core[2]*0.1f);
    if(food.words[143]!=hp || food.words[145]!=mp)
        throw std::logic_error("Food did not apply both original proportional recovery amounts");
    auto dead=state;
    dead.words[143]=0u;
    pal4::GameManagerPropertyAccess::Set162(dead,3);
    for(const auto& [skill,fraction]:std::array{
        std::pair{7231,0.1f},std::pair{7232,0.5f},std::pair{7233,1.0f}}){
        host.WriteProperties(dead);
        execution.Process(system.FindSkill(skill));
        const auto revived=host.ReadProperties();
        if(revived.words[143]!=static_cast<unsigned>(progress.effective.core[0]*fraction) ||
           revived.words[145]!=1u || pal4::GameManagerPropertyAccess::Get162(revived)==3u)
            throw std::logic_error("Original revive failed: "+std::to_string(skill));
    }
}

void VerifyStunt(const OriginalDatabaseCatalogs& database,CombatSkillSystemOwner& system) {
    const auto data=ReadOriginalPlayerData(database);
    PlayerRoster roster;
    roster.Prepare(data.roles,data.upgrades,[](std::string_view){
        Actor actor;actor.frames.resize(1);actor.mesh.vertices.resize(1);return actor;
    });
    PlayerEquipment equipment(roster,data.equipment);
    if(!equipment.ChangePartyMembership(1,true) || !equipment.ChangePartyMembership(2,true))
        throw std::logic_error("Cannot add stunt party");
    const auto& slots=roster.Slots();
    const auto prepare=[&](unsigned i,int rage,bool learned,bool forbidden){
        auto progress=slots[i].progress;
        progress.base.core[0]=progress.effective.core[0]=1000;
        progress.hp=1;progress.mp=20;progress.rage=rage;
        auto source=slots[i].combat_source;
        source.UpdateProgress(progress);
        auto collections=source.Collections();
        collections.learned.clear();
        collections.forbidden.clear();
        if(learned)collections.learned.push_back(5513);
        if(i==2)collections.learned.push_back(5514);
        if(forbidden)collections.forbidden.push_back(5513);
        source.ApplyCombatState(source.State(),source.Role(),std::move(collections));
        roster.ApplyCombatResult(i,std::move(source),slots[i].equipment,progress);
    };
    prepare(0,30,false,false);prepare(1,30,false,false);prepare(2,10,false,false);
    const auto inactive=slots[3].combat_source.State().current;
    const PropertyCatalog catalog{{3098,{3098,0,"Myrrh"}},{3096,{3096,0,"Clove"}}};
    Inventory items(catalog);items.Add(3098,1);items.Add(3096,1);
    const auto use=[&](std::optional<unsigned> choice){
        return UseSceneStunt(system,roster,items,{},5513,2,choice);
    };
    using Result=SceneStuntResult;
    const auto rng=system.Random().Index();
    if(UseSceneStunt(system,roster,items,{},5514,2,std::nullopt)!=Result::unavailable)
        throw std::logic_error("battle-only stunt offered in system menu");
    if(use(1)!=Result::unavailable)throw std::logic_error("unlearned stunt accepted");
    prepare(2,10,true,true);
    if(use(1)!=Result::unavailable)throw std::logic_error("forbidden stunt accepted");
    prepare(2,9,true,false);
    if(use(1)!=Result::insufficient_rage || items.Count(3098)!=1 || items.Count(3096)!=1)
        throw std::logic_error("stunt spent ingredients without enough rage");
    prepare(2,10,true,false);
    if(use({})!=Result::ready || use(3)!=Result::unavailable)
        throw std::logic_error("stunt preview or target validation");
    items.Remove(3096,1);
    if(use(1)!=Result::unavailable || items.Count(3098)!=1 || slots[2].progress.rage!=10 ||
       slots[0].progress.hp!=1 || slots[1].progress.hp!=1 || system.Random().Index()!=rng)
        throw std::logic_error("stunt spent resources after late ingredient removal");
    items.Add(3096,1);
    if(use(0)!=Result::applied || items.Count(3096) || items.Count(3098) ||
       slots[2].progress.rage!=0 || slots[2].combat_source.State().current[59]!=0 ||
       slots[3].combat_source.State().current!=inactive || use(1)!=Result::insufficient_rage)
        throw std::logic_error("stunt cost, reserve or repeat-cast failure");
    const auto fraction=std::get<float>(*system.OriginalData().skills.at(7413).Find("SKILL_PARAM_5"));
    for(unsigned i=0;i<3;++i){
        const auto& p=slots[i].progress;
        if(p.hp!=1+std::lround(1000*fraction) || p.mp!=20 || (i!=2 && p.rage!=30))
            throw std::logic_error("stunt did not heal the active party exactly once");
    }
    std::cout<<"5513 party HP="<<slots[0].progress.hp<<" rage=0 items=0/0; inactive unchanged\n";
}

void VerifyMagic(const OriginalDatabaseCatalogs& database,CombatSkillSystemOwner& system) {
    const auto data=ReadOriginalPlayerData(database);
    PlayerRoster roster;
    roster.Prepare(data.roles,data.upgrades,[](std::string_view){
        Actor actor;actor.frames.resize(1);actor.mesh.vertices.resize(1);return actor;
    });
    PlayerEquipment equipment(roster,data.equipment);
    if(!equipment.ChangePartyMembership(1,true))throw std::logic_error("Cannot add magic target");
    const auto& slots=roster.Slots();
    for(unsigned i=0;i<2;++i){
        auto progress=slots[i].progress;
        progress.base.core[0]=progress.effective.core[0]=1000;
        progress.base.core[2]=progress.effective.core[2]=200;
        progress.hp=1;progress.mp=125;
        auto source=slots[i].combat_source;
        source.UpdateProgress(progress);
        roster.ApplyCombatResult(i,std::move(source),slots[i].equipment,progress);
    }
    const auto inactive=slots[2].combat_source.State().current;
    if(ApplySceneMagic(system,roster,5002,0,1,{}) || ApplySceneMagic(system,roster,5001,0,2,{}) ||
       !ApplySceneMagic(system,roster,5001,0,1,{}) ||
       slots[0].progress.hp!=1 || slots[0].progress.mp!=100 || slots[0].combat_source.State().current[60]!=100 ||
       slots[1].progress.hp!=501 || slots[1].progress.mp!=125)
        throw std::logic_error("Single-target Magic did not separate caster and recipient");
    if(!ApplySceneMagic(system,roster,5005,0,1,{}) || slots[0].progress.hp!=801 ||
       slots[0].progress.mp!=0 || slots[1].progress.hp!=1000 || slots[1].progress.mp!=125 ||
       slots[2].combat_source.State().current!=inactive)
        throw std::logic_error("Party Magic cost, membership or HP cap mismatch");
    const auto index=system.Random().Index();
    if(ApplySceneMagic(system,roster,5001,0,0,{}) || system.Random().Index()!=index ||
       slots[0].progress.hp!=801 || slots[0].progress.mp!=0)
        throw std::logic_error("Failed Magic cast changed vitals or RNG");
    if(!ApplySceneMagic(system,roster,5026,1,1,{}) || slots[1].progress.mp!=85 ||
       slots[1].combat_source.State().current[60]!=85)
        throw std::logic_error("Self-target Magic did not retain the cost");
}

void VerifyCleansing(const OriginalDatabaseCatalogs& database,CombatSkillSystemOwner& system) {
    const auto fields=pal4::NativePlayerBasicFieldSchema::Build();
    const auto locate=[&](std::string_view name){
        const auto found=std::find_if(fields.begin(),fields.end(),[&](const auto& f){return f.name==name;});
        if(found==fields.end())throw std::logic_error("Missing native status field");
        return (found->slot_offset-0x658u)/4u;
    };
    const auto group=locate("EAST_B"),other=locate("EAST_C");
    const auto players=ReadOriginalPlayerData(database);
    const auto progress=InitialPlayerProgress(players.roles[0],players.upgrades);
    ScenePlayerCombatSource source;
    source.Initialize(players.roles[0],progress);
    const auto test=[&](unsigned condition,std::int32_t medicine,bool matched){
        auto state=source.State();
        StagedScenePlayerSkillPropertyHost host(state,0x12000000u);
        ScenePlayerSkillExecution execution(system,host);
        unsigned refreshes{};
        ScenePlayerSkillCollection* active{};
        const auto refresh=[&]{
            ++refreshes;
            RefreshStagedScenePlayer(state,host.ScriptToken(),{}, {},active);
        };
        if(condition)state.timed.push_back({7311+static_cast<std::int32_t>(condition),host.ScriptToken(),0});
        state.timed.push_back({7318,host.ScriptToken(),0});
        state.permanent.push_back({7344,host.ScriptToken(),0});
        ScenePlayerSkillCollection collection(system,execution,state.timed,state.permanent,refresh,[]{});
        active=&collection;
        execution.BindCollection(collection);
        state.current[58]=1u;
        refresh();
        if(state.current[group]!=condition || state.current[other]!=1u)
            throw std::logic_error("Original timed skill did not produce the requested status");
        const auto initial_refreshes=refreshes;
        auto expected_rng=system.Random();
        // The HP effect and three state checks each roll once. Each refresh
        // through the surviving group 41 skill adds the two 9100 rolls.
        for(unsigned n=0;n<(matched?8u:4u);++n)(void)expected_rng.Next();
        if(!collection.Trigger(medicine))throw std::logic_error("Cannot execute original cleansing");
        if(state.current[group]!=(matched?0u:condition) || state.current[other]!=1u ||
            (condition && state.timed.front().skill_id!=(matched?0:7311+static_cast<std::int32_t>(condition))) ||
            state.timed.back().skill_id!=7318 ||
            state.permanent.size()!=1u || state.permanent.front().skill_id!=7344 ||
            refreshes-initial_refreshes!=(matched?2u:0u) ||
            expected_rng.Index()!=system.Random().Index() ||
            state.current[58]!=std::min(1u+(medicine==7234?200u:1000u),progress.effective.core[0]))
            throw std::logic_error("Original cleansing did not match HP, state, or refresh/RNG contract");
    };
    for(unsigned condition=1;condition<=6;++condition){
        test(condition,7234,condition>=4);
        test(condition,7235,condition<=3);
    }
    test(0,7234,false);
    test(0,7235,false);
}
}

int main(int argc, char** argv) try {
    if (argc != 3)
        throw std::invalid_argument("usage: scene_player_skill_outcome_tests <original gamedata> <private output directory>");

    const auto database = ReadOriginalDatabasePackage(argv[1]);
    const auto data = ReadOriginalCombatData(database);
    std::filesystem::create_directories(argv[2]);
    pal4::RandomNumberGenerator random;
    CombatSkillSystemOwner system(data, random, argv[2], [] { return 123u; });
    VerifyRecoveries(database,system);
    VerifyMagic(database,system);
    VerifyStunt(database,system);
    VerifyCleansing(database,system);
    ValueHost host;
    TestOriginalSceneOutcome7029(system, host);
    system.Destroy();
    std::cout << "original Scene Skill7029, recovery, and all six cleansing states and RNG verified\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
