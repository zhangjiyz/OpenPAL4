#include "core/scene/scene_player_equipment_refresh.h"
#include "core/combat/combat_skill_system_owner.h"
#include "core/combat/original_combat_data.h"
#include "core/characters/original_player_data.h"
#include "core/inventory/equipment_inventory.h"
#include "core/base/random_number_generator.h"
#include <bit>
#include <filesystem>
#include <iostream>
#include <stdexcept>

using namespace pal4::portable;
namespace {void Check(bool value,const char* why){if(!value)throw std::logic_error(why);}}
int main(int argc,char** argv)try{
    if(argc!=3)throw std::invalid_argument("usage: scene_player_equipment_refresh_tests <original gamedata> <private output>");
    const auto database=ReadOriginalDatabasePackage(argv[1]);const auto data=ReadOriginalCombatData(database);
    const auto players=ReadOriginalPlayerData(database);std::filesystem::create_directories(argv[2]);
    pal4::RandomNumberGenerator random;CombatSkillSystemOwner skills(data,random,argv[2],[]{return 123u;});
    auto progress=InitialPlayerProgress(players.roles[0],players.upgrades);ScenePlayerCombatSource source;
    source.Initialize(players.roles[0],progress);const auto actor=ScenePlayerSkillToken(PlayerRoster::ActorIdentityValue(0));
    EquipmentInventory inventory(players.equipment);
    const auto acquired=inventory.Acquire(3501);
    Check(acquired!=0,"original equipment missing");
    std::array<std::uint32_t,6> slots{};
    slots[0]=inventory.Instance(acquired).sequence;
    auto refresh=MakeScenePlayerEquipmentRefresh(skills);
    const auto empty_index=random.Index();
    refresh(0,source,progress,slots,inventory.Instances());
    Check(!skills.IsConstructed() && random.Index()==empty_index,"empty refresh initialized the SkillSystem");
    source.AdoptPermanent({7029,actor,0});const auto before=source.State();
    auto copied=source;auto projected=progress;
    MakeScenePlayerEquipmentRefresh(skills,true)(0,copied,projected,slots,inventory.Instances());
    Check(!skills.IsConstructed() && random.Index()==empty_index && source.State().current==before.current,
          "equipment preview consumed the shared random stream or changed live state");
    refresh(0,source,progress,slots,inventory.Instances());
    Check(skills.IsConstructed(),"permanent skill refresh did not initialize the shared SkillSystem");
    const auto first=source.State();
    Check(copied.State().current==first.current,"equipment preview differs from committed passive attributes");
    Check(first.permanent==before.permanent && first.timed==before.timed,"original Scene skill contexts changed");
    const auto base_fend=std::bit_cast<float>(first.base[10]);
    const auto item_fend=inventory.Instances().front().snapshot.stats.rates[1];
    Check(first.current[10]==std::bit_cast<std::uint32_t>(base_fend+item_fend+0.2f),"original Skill7029 fend-off refresh mismatch");
    Check(first.current[35]==before.base[35] + inventory.Instances().front().snapshot.stats.elements[4],"earth field was not rebuilt from original inputs");
    Check(first.current[58]==before.current[58] && first.current[59]==before.current[59] && first.current[60]==before.current[60],"vitals changed during equipment refresh");
    refresh(0,source,progress,slots,inventory.Instances());
    Check(source.State().current[10]==first.current[10],"Scene passive accumulated on repeated refresh");
    const auto snapshot=source.State();const auto random_before=random;
    auto invalid=slots;invalid[0]=0xfffffff0u;bool failed{};
    try{refresh(0,source,progress,invalid,inventory.Instances());}catch(const std::exception&){failed=true;}
    Check(failed && source.State().base==snapshot.base && source.State().current==snapshot.current && source.State().permanent==snapshot.permanent,"failed refresh changed source");
    Check(random.Index()==random_before.Index(),"failed refresh changed RNG index");
    for(std::uint32_t i=0;i<pal4::RandomNumberGenerator::kStateCount;++i)Check(random.StateAt(i)==random_before.StateAt(i),"failed refresh changed RNG state");
    skills.Destroy();std::cout<<"original Scene equipment refresh and rollback verified\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
