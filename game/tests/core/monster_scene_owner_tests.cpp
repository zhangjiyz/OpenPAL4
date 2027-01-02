#include "core/session/monster_scene_owner.h"
#include "core/resources/package.h"
#include "core/characters/monster_combat_collector.h"
#include "core/characters/monster_scene_skills.h"
#include "core/characters/monster_scene_gameplay.h"
#include "core/characters/monster_scene_interaction.h"
#include "core/characters/monster_interaction.h"
#include "core/characters/pal_actor_control.h"
#include "core/combat/handoff.h"
#include "core/characters/original_player_data.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>

using namespace pal4::portable;
namespace {
class Services final:public IMonsterPursuitSceneServices {
    [[noreturn]] static void Missing(){throw std::logic_error("gameplay services unavailable in ownership test");}
public:
    MonsterSceneGameplay* gameplay{};
    MonsterSceneGameplay& Live(){if(!gameplay)Missing();return *gameplay;}
    pal4::MonsterProximityActor ControlledActor() override{return Live().ControlledActor();}
    pal4::MonsterPursuitTarget Target(std::uint32_t token) override{return Live().Target(token);}
    bool PlayerControlBusy() override{return Live().PlayerControlBusy();}
    bool ProcessObjectInteraction(pal4::MonsterBehaviorManagerState& state,std::uint32_t m,std::uint32_t t,float dt) override{return Live().ProcessObjectInteraction(state,m,t,dt);}
    void DispatchCombatPositions(std::uint32_t m,float dt) override{Live().DispatchCombatPositions(m,dt);}
    void InitializeCombat(std::uint32_t m,std::int32_t mode) override{Live().InitializeCombat(m,mode);}
    void ClearHistoryRecord(std::uint32_t m,std::uint32_t r) override{Live().ClearHistoryRecord(m,r);}
    void ProcessActionWithScript(std::uint32_t m,float dt) override{Live().ProcessActionWithScript(m,dt);}
    void VisitArenaObjects(std::uint32_t m) override{Live().VisitArenaObjects(m);}
};
class CombatBoundary final:public IChapterCombatHost {
public:
    std::optional<std::int32_t> CurrentStateId() override{return 1;}
    std::string ResolveArenaPath(std::string_view) override{throw std::logic_error("combat path outside scene composition test");}
    void SetCombatProperty110(std::uint32_t) override{throw std::logic_error("combat entry outside scene composition test");}
    void DispatchCombat(std::uint32_t,const TiXmlElement&) override{throw std::logic_error("battle outside scene composition test");}
};
void Check(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
void SharedMemoryViews(){
    ObjectMemory root;ObjectMemory first(root,SharedObjectMemoryTag{}),second(root,SharedObjectMemoryTag{});std::array<std::uint32_t,2> image{1,2};
    const auto view=root.MapBorrowed(image);const auto a=first.Allocate(4);const auto b=second.Path().Allocate(4);
    Check(view!=a && a!=b && root.AllocationCount()==3,"shared address space aliases allocations");
    Check(first.OwnedAllocationCount()==1 && second.OwnedAllocationCount()==1,"shared owner accounting differs");
    first.WriteByte(view+5,0x7f);Check(image[1]==0x7f02,"borrowed byte write differs");
    bool rejected=false;try{root.Free(view);}catch(const std::invalid_argument&){rejected=true;}
    Check(rejected,"borrowed image accepted owned free");
    rejected=false;try{second.Free(a);}catch(const std::invalid_argument&){rejected=true;}
    Check(rejected,"shared facade freed another owner's allocation");
    first.Free(a);second.Path().Free(b);root.UnmapBorrowed(view);
    Check(root.AllocationCount()==0 && first.OwnedAllocationCount()==0 && second.OwnedAllocationCount()==0,"shared memory cleanup failed");
}
std::string Member(ArenaSource& source,const char* path){
    const auto bytes=source.ReadSceneMember(path);
    Check(bytes.has_value(),"missing original scene member");
    return {bytes->begin(),bytes->end()};
}
void OriginalScene(const std::filesystem::path& data,bool permute_records,ChapterGridIdentifiers& identifiers){
    auto source=std::make_shared<ArenaSource>(data);
    auto mesh=source->ReadOriginalCollision("M01","1");
    const auto world=source->ReadOriginalWorld("M01","1");
    std::istringstream monster_input(Member(*source,"M01\\1\\mstInfo.mst"));
    std::istringstream path_input(Member(*source,"M01\\1\\pathway.pwy"));
    auto monsters=ReadSceneMonsters(monster_input);
    if(permute_records)std::reverse(monsters.begin(),monsters.end());
    auto paths=ReadScenePaths(path_input);
    std::ifstream stream(data/"palactor.cpk",std::ios::binary);
    PackageReader package(stream);Services services;
    MonsterSceneRuntime runtime(71,source,monsters,paths,[]{return 16384u;});
    ObjectMemoryLimits limited;limited.allocations=64;
    ChapterMonsterIdentities failing_identities(runtime.Monsters(),limited);
    ChapterMonsterSceneBindings bindings{package,mesh,services,{},identifiers,world,&failing_identities,2};
    bindings.scene_generation=0;
    bool invalid_world=false;
    try{ChapterMonsterSceneOwner owner(runtime,bindings);}catch(const std::invalid_argument&){invalid_world=true;}
    Check(invalid_world && !runtime.ActorsBound(),"missing scene world generation accepted");
    bindings.scene_generation=2;
    bool failed=false;
    try{ChapterMonsterSceneOwner owner(runtime,bindings);}catch(const std::length_error&){failed=true;}
    Check(failed && !runtime.ActorsBound() && runtime.World().Stats().helpers==0,"partial construction leaked actors");
    Check(failing_identities.BindCount()>1,"fixture did not exercise partial actor-group construction");
    Check(failing_identities.Size()==0 && failing_identities.Memory().AllocationCount()==0,"failed actor group leaked identity or storage");
    ChapterMonsterIdentities identities(runtime.Monsters());bindings.identity_domain=&identities;
    ChapterMonsterSceneOwner owner(runtime,bindings);
    Check(owner.WorldToken()==2,"world token must identify the bound scene generation");
    Check(runtime.ActorCount()==8,"M01 actor count differs");
    std::size_t active=0;std::set<std::uint32_t> manager_ids,clump_ids,frame_ids;
    for(std::size_t i=0;i<runtime.ActorCount();++i){
        auto& actor=runtime.Actor(i);
        const auto manager=actor.ManagerToken();const auto clump=actor.State().words[5];
        Check(actor.State().words[6]==1 && actor.State().words[8]==0,"MST resource mode/extra differ from original caller");
        Check(manager_ids.insert(manager).second && clump_ids.insert(clump).second,"instance identities alias");
        Check(&identities.Manager(manager)==&actor.State(),"manager identity does not map actual state");
        Check(identities.Clump(clump)==actor.Handle(),"clump identity does not map actual instance");
        const auto frame=identities.Memory().ReadDword(clump+4);
        Check(frame_ids.insert(frame).second,"frame identities alias");
        Check(identities.FrameOwner(frame)==actor.Handle(),"frame identity does not map actual instance");
        Check(&identities.Playback(clump)==&runtime.Monsters().Playback(actor.Handle()),"clump view does not borrow actual playback");
        Check(identities.Transform(frame)==runtime.Monsters().InstanceTransform(actor.Handle()),"frame view does not resolve actual transform");
        Check(identities.Memory().ReadDword(manager+0xdc)==actor.State().words[0xdc/4],"manager image mapping differs");
        const auto saved=actor.State().words[0x724/4];
        identities.Memory().WriteDword(manager+0x724,0x12345678);
        Check(actor.State().words[0x724/4]==0x12345678,"mapped write did not reach borrowed manager");
        actor.State().words[0x724/4]=saved;
        Check(actor.State().words[0x564/4+28]==actor.State().words[0xdc/4],
              "M01 collision placement must retain the loaded per-actor property bits");
        const auto expected=runtime.Monsters().Source(actor.Handle()).fields[0];
        Check(actor.State().words[0x1f0/4]==expected,"M01 activity differs from MST");
        Check(actor.Behavior().SchedulingEnabled(),"M01 component did not enable its event processor");
        Check((actor.State().words[0x670/4]&0xffu)==1u,"M01 processor image is not enabled");
        active+=expected!=0;
    }
    Check(active!=0,"M01 fixture has no initially active monsters");
    ArenaSkillState skill_state;
    MonsterSceneSkills skills(runtime,skill_state);
    for(std::size_t i=0;i<runtime.ActorCount();++i){
        auto& actor=runtime.Actor(i);
        const auto before=actor.State().words;
        const auto moving=actor.Motion().MovementActive();
        skills.Visit(actor.ManagerToken());
        Check(actor.State().words==before && actor.Motion().MovementActive()==moving,
              "empty skill visit changed monster state or motion");
    }
    bool rejected=false;
    try{skills.Visit(0);}catch(const std::invalid_argument&){rejected=true;}
    Check(rejected,"unknown skill visit manager accepted");
    skill_state.Close();rejected=false;
    try{skills.Visit(runtime.Actor(0).ManagerToken());}catch(const std::logic_error&){rejected=true;}
    Check(rejected,"closed skill owner accepted visit");
    const auto order=runtime.Monsters().OriginalTraversalOrder();
    bool reordered=false;
    for(std::size_t i=0;i<order.size();++i)reordered|=order[i]!=i;
    if(permute_records)Check(reordered,"permuted M01 records must exercise non-source actor order");
    PlayerRoster players;ActorController controller;
    const auto data_records=ReadOriginalPlayerData(ReadOriginalDatabasePackage(data));
    players.Prepare(data_records.roles,data_records.upgrades,[&](std::string_view model){
        return source->ReadOriginalActorResource("gamedata\\PALActor\\"+std::string(model)+"\\",model,{},true);
    });
    players.EnterScene("M01","1");
    controller.Initialize(1280,720,[&]{return source->ReadOriginalActorResource("gamedata\\PALObject\\JDumy\\","JDumy");});
    controller.SelectActor(0,1);
    std::array<std::uint32_t,4> player_ids{0x30000000u,0x30001000u,0x30002000u,0x30003000u};
    MonsterPlayerView player_view(players,controller,[&](std::uint32_t index){return player_ids.at(index);});
    ScriptGlobals globals{};ScriptStack scripts(globals);
    MonsterChapterInteraction script_services({controller,scripts,[]{return "gamedata\\Script\\M01.csb";},
        [](std::string_view)->bool{throw std::logic_error("script contact outside composition test");},
        [](std::string_view){throw std::logic_error("missing script outside composition test");},
        [](std::uint32_t,std::uint32_t){throw std::logic_error("fade outside composition test");},
        [](std::uint32_t){throw std::logic_error("unregister outside composition test");}});
    ArenaSkillState live_skills;CombatBoundary combat;ChapterCombatHandoff handoff(combat);
    MonsterSceneGameplay gameplay(runtime,player_view,mesh,script_services,live_skills,handoff,[]{return "M01";});
    const auto saved_id=player_ids[0];player_ids[0]=runtime.Actor(0).ManagerToken();
    bool aliased=false;try{gameplay.Bind();}catch(const std::invalid_argument&){aliased=true;}
    Check(aliased,"gameplay accepted player and monster identity alias");player_ids[0]=saved_id;
    gameplay.Bind();services.gameplay=&gameplay;
    player_ids[0]=runtime.Actor(0).ManagerToken();
    aliased=false;try{(void)gameplay.ControlledActor();}catch(const std::logic_error&){aliased=true;}
    Check(aliased,"gameplay accepted identity alias after binding");player_ids[0]=saved_id;
    Check(gameplay.ControlledActor().address==player_ids[0],"gameplay does not use live player identity");
    Check(gameplay.Target(player_ids[0]).active,"gameplay target is not active");
    // Native 433EA0 may keep a Player pointer after script visibility removes
    // it from active acquisition. Its real nonzero position must still be read.
    {
        auto& monster=runtime.Actor(0);
        MonsterInteraction retained(runtime.Monsters(),monster.Handle(),monster.State(),monster.ManagerToken(),
            monster.Behavior().SourceToken(),player_view,script_services);
        const auto saved_position=players.Slots()[0].position;
        const auto active_forward=player_view.TargetForward(player_ids[0]);
        players.SetPosition(0,{100000.f,500.f,100000.f});
        players.EnterScene("M01","1",1); // old actor 0 survives but is no longer visible
        Check(!player_view.Target(player_ids[0]).active,"hidden actor leaked into new pursuit acquisition");
        Check(player_view.InteractionPosition(player_ids[0])==std::array<float,3>{100000.f,500.f,100000.f},"retained hidden target lost its real coordinates");
        Check(player_view.InteractionForward(player_ids[0])==active_forward,"retained hidden target lost its real facing");
        Check(!retained.Process(player_ids[0]),"far hidden player caused a spurious monster encounter");
        players.SetPosition(0,runtime.Monsters().MotionTransform(monster.Handle()).position);
        auto& control=const_cast<pal4::PalActorControlState&>(controller.OriginalState());
        const auto prior_busy=control.words[0x2dc/4];control.words[0x2dc/4]=1u;
        const bool blocked=!retained.Process(player_ids[0]);control.words[0x2dc/4]=prior_busy;
        Check(blocked,"busy original control gate triggered an encounter");
        bool foreign=false;try{(void)player_view.InteractionPosition(0x7fffffffu);}catch(const std::invalid_argument&){foreign=true;}
        Check(foreign,"foreign retained target identity was accepted");
        players.SetPosition(0,saved_position);players.EnterScene("M01","1",0);
        Check(player_view.Target(player_ids[0]).active,"visible target was not restored after hide");
    }

    for(std::size_t i=0;i<runtime.ActorCount();++i)gameplay.VisitArenaObjects(runtime.Actor(i).ManagerToken());
    for(unsigned frame=0;frame<120;++frame)runtime.Advance(1.f/60.f,owner.WorldToken());
    Check(!runtime.Failed(),"composed M01 update failed");
    auto& encounter=runtime.Actor(0);
    for(std::size_t i=1;i<runtime.ActorCount();++i)runtime.Actor(i).State().words[0x1f0/4]=0;
    encounter.State().words[0x6e4/4]=player_ids[0];
    gameplay.DispatchCombatPositions(encounter.ManagerToken(),.01f);
    const auto& record=runtime.Monsters().Source(encounter.Handle());
    const auto collected=encounter.Encounter().Records();
    Check(collected.size()==record.values.size(),"M01 encounter record count differs");
    for(std::size_t i=0;i<collected.size();++i)
        Check(collected[i][0]==record.values[i],"M01 encounter source handle differs");
    Check(encounter.Encounter().Names()==std::vector<std::string>{encounter.Label()},"M01 encounter name differs");
    gameplay.Unbind();services.gameplay=nullptr;
    bool unbound=false;
    try{gameplay.ControlledActor();}catch(const std::logic_error&){unbound=true;}
    Check(unbound,"unbound gameplay accepted a callback");
    MonsterPlayerView roster_view(players,controller);
    MonsterSceneGameplay roster_gameplay(runtime,roster_view,mesh,script_services,live_skills,handoff,[]{return "M01";});
    roster_gameplay.Bind();
    Check(roster_gameplay.ControlledActor().address==players.ActorIdentity(0),"gameplay did not use roster player identity");
    Check(roster_gameplay.Target(players.ActorIdentity(0)).active,"roster gameplay target is not live");
    // 434810 reads the initiator's retained +0x6e4 target even after a
    // leader switch. A second pursuing monster must pass the height gate;
    // a solo encounter never reaches the old "invalid combat target" check.
    auto& initiator=runtime.Actor(1);
    auto& peer=runtime.Actor(2);
    encounter.State().words[0x1f0/4]=0;
    for(auto* actor:{&initiator,&peer}){
        auto& words=actor->State().words;
        words[0x1f0/4]=1;
        words[0x6e0/4]=1;
        words[0x6e4/4]=players.ActorIdentity(0);
    }
    for(auto offset:{0xacu,0xe0u})
        std::copy_n(initiator.State().words.begin()+offset/4,3,peer.State().words.begin()+offset/4);
    players.EnterScene("M01","1",1);
    controller.SelectActor(1,1);
    Check(roster_gameplay.ControlledActor().address==players.ActorIdentity(1) &&
          !roster_gameplay.Target(players.ActorIdentity(0)).active,"old leader is still an acquisition target");
    roster_gameplay.DispatchCombatPositions(initiator.ManagerToken(),.01f);
    Check(initiator.Encounter().Names()==std::vector<std::string>{initiator.Label(),peer.Label()},
          "group encounter lost its pursuing peer after a leader switch");
    roster_gameplay.Unbind();
    const auto retired_clump=runtime.Actor(0).State().words[5];
    owner.Close();
    rejected=false;try{(void)owner.WorldToken();}catch(const std::logic_error&){rejected=true;}
    Check(rejected,"closed world owner exposed a stale token");
    Check(!runtime.ActorsBound() && runtime.World().Stats().helpers==0,"actor teardown leaked helpers");
    Check(identities.Size()==0 && identities.Memory().AllocationCount()==0,"actor teardown leaked identity or shared storage");
    bool stale=false;try{(void)identities.Clump(retired_clump);}catch(const std::logic_error&){stale=true;}
    Check(stale,"closed scene retained a resolvable clump view");
    owner.Close();runtime.Close();
    Check(runtime.Closed(),"runtime close failed");
}
}
int main(int argc,char** argv){
    try{
        if(argc!=2)throw std::invalid_argument("expected original game-data directory");
        SharedMemoryViews();
        ChapterGridIdentifiers identifiers;
        Check(identifiers.NextValue()==0,"original counter starts at zero");
        OriginalScene(argv[1],false,identifiers);
        const auto next=identifiers.NextValue();
        Check(next>0,"first M01 scene consumed shared grid identifiers");
        OriginalScene(argv[1],true,identifiers);
        Check(identifiers.NextValue()>next,"scene reload continues the shared identifier stream");
        std::cout<<"original and permuted M01 production owner collection passed\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
