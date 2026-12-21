#include "core/scene/scene_npcs.h"
#include "core/scene/scene_object_resource.h"
#include "core/characters/npc_action.h"
#include "core/characters/npc_blend.h"
#include "core/characters/npc_walk.h"
#include "core/characters/npc_flight.h"
#include "core/session/game_services.h"
#include <algorithm>
#include <cmath>
#include <bit>
#include "core/scene/arena_source.h"
#include "core/resources/package.h"
#include "core/scene/collision_surface.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
using namespace pal4::portable;
namespace {
void Check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
ArenaResources Fixture(){
    ArenaResources arena;SceneNpc npc;npc.name="NPC";npc.resource="TEST";npc.position={0,4,0};npc.flags[0]=1;arena.catalog.npcs.push_back(std::move(npc));
    ArenaActor model;model.name="NPC";model.animation="C01";
    const Matrix identity{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};model.actor.frames.push_back({-1,identity});model.actor.palettes.push_back({0,identity});
    model.actor.mesh.vertices.resize(3);model.actor.mesh.vertices[0].position[0]=1;model.actor.influences.resize(3,{{0,0,0,0},{1,0,0,0}});
    model.actor.atomic_spheres.push_back({0,{0,0,0,1}});
    model.actor.clips.push_back({"C01",2,{{0,{{0,{0,0,0,1},{0,0,0}},{2,{0,0,0,1},{2,0,0}}}}}});
    auto action=model.actor.clips.front();action.name="J01";action.duration=.5f;action.tracks[0].keys.back().time=.5f;model.actor.clips.push_back(std::move(action));
    auto run=model.actor.clips.front();run.name="Z02";model.actor.clips.push_back(std::move(run));
    arena.actors.push_back(std::move(model));
    arena.collision.floor.push_back({{Point3{0,0,10},Point3{-10,0,-10},Point3{10,0,-10}},0,0,0});return arena;
}
std::optional<std::vector<std::uint8_t>> HoldMessage(std::string_view member){
    if(!member.ends_with("J01.amf"))return {};
    constexpr std::string_view signature="_pal4__Actor__Action_Message_File__(__SoftStar_sh__)__v_0_1_";
    std::vector<std::uint8_t> bytes;
    const auto word=[&](std::uint32_t value){for(unsigned shift=0;shift<32;shift+=8)bytes.push_back(static_cast<std::uint8_t>(value>>shift));};
    word(static_cast<std::uint32_t>(signature.size()));bytes.insert(bytes.end(),signature.begin(),signature.end());word(1);
    const auto offset=bytes.size();bytes.resize(offset+332);
    const auto text=[&](unsigned at,std::string_view value){std::copy(value.begin(),value.end(),bytes.begin()+offset+at);};
    text(0,"TEST");text(64,"J01");text(128,"HOLD");
    const auto trigger=std::bit_cast<std::uint32_t>(.2f);for(unsigned n=0;n<4;++n)bytes[offset+192+n]=static_cast<std::uint8_t>(trigger>>(8*n));
    return bytes;
}
void ScriptNpcLifecycle(){
    struct Resource final:SceneObjectResource {
        Matrix model{};bool entered{};unsigned leaves{};
        ActorPoseConsumer AnimationConsumer()override{return {};}
        void InitializeActorResource(std::span<std::uint32_t>)override{}
        void SetActorPosition(Point3 p)override{model=InstanceMatrix(p,{0,0,0});}
        void SetActorRotation(Point3)override{}
        void SetRoot(Point3 p,Point3 r,float,bool)override{model=InstanceMatrix(p,r);}
        const Matrix& Model()const override{return model;}
        void EnterWorld()override{entered=true;}
        void LeaveWorld()override{entered=false;++leaves;}
        SceneWorldActorHandle WorldHandle()const override{return {entered?1u:0u};}
        void SetFrustumCallbacks(bool)override{}
    };
    auto arena=Fixture();SceneNpcs npcs(arena,HoldMessage);
    NpcWalks walks(npcs,arena.collision,arena.world);
    auto actor=arena.actors[0].actor;actor.clips.clear();
    std::weak_ptr<Resource> observed;std::size_t actorIndex{};unsigned calls{};
    const auto factory=[&](std::size_t index,const SceneNpcState& state,const Actor&){
        Check(index==1 && state.name=="MN012" && state.resource=="231" && state.actor==arena.actors.size(),"dynamic NPC identity differs");
        actorIndex=state.actor;++calls;auto resource=std::make_shared<Resource>();observed=resource;return resource;
    };
    std::ostringstream trace;GameServices services(trace);
    services.npc_create=[&](std::string_view name,std::string_view model,float x,float y,float z){
        (void)npcs.CreateScriptNpc(name,model,{x,y,z},actor,factory);walks.SynchronizeNpcCount();
    };
    services.npc_delete=[&](std::string_view name){
        const auto handle=npcs.FindPlacementNpc(name);if(!handle)return;walks.RetireNpc(handle);
        Check(npcs.DeleteScriptNpc(name)==actorIndex,"dynamic NPC delete identity differs");
    };
    (void)services.Invoke({{1,1},{77,0,{std::string("MN012"),std::string("231"),0.f,1.f,0.f}}});
    Check(calls==1 && npcs.FindPlacementNpc("MN012") && npcs.States().back().active==1,"script NPC create did not enter");
    (void)services.Invoke({{1,2},{77,0,{std::string("MN012"),std::string("231"),0.f,1.f,0.f}}});
    Check(calls==1,"duplicate dynamic NPC was reconstructed");
    (void)services.Invoke({{1,3},{78,0,{std::string("MN012")}}});
    Check(!npcs.FindPlacementNpc("MN012") && observed.expired() && npcs.FindPlacementNpc("NPC"),"script NPC deletion retained resource or removed other NPC");
    (void)services.Invoke({{1,4},{78,0,{std::string("missing")}}});
}
void NpcFlight(){
    auto arena=Fixture();
    auto flying=arena.actors[0].actor.clips.front();
    flying.name="C02";
    arena.actors[0].actor.clips.push_back(std::move(flying));
    SceneNpcs owners(arena,HoldMessage);
    NpcFlights flights(owners);
    std::ostringstream trace;
    GameServices services(trace);
    services.npc_fly=[&](const ScriptRequest& request){
        const auto& a=request.call.arguments;
        return flights.Start(request.token,std::get<std::string>(a[0]),
            {std::get<float>(a[1]),std::get<float>(a[2]),std::get<float>(a[3])},std::get<bool>(a[4]));
    };
    ScriptGlobals globals{};
    ScriptStack stack(globals);
    stack.Compile("npc-flight", R"(
        void Run() {
            giNPCFlyTo("missing", 0.0, 0.0, 0.0, true);
            giNPCFlyTo("NPC", 0.0, 73.0, 0.0, true);
            global_mvar = 1;
        }
    )");
    Check(stack.Push("npc-flight","void Run()",services).has_value(),"NPC flight script unavailable");
    Check(stack.Tick(0)==ScriptState::suspended && globals[0]==0,"blocking NPC flight advanced its script");
    Check(owners.Playback(0)->Action()=="C02","NPC flight did not select C02");
    const auto pending=stack.Pending();
    Check(pending && flights.Advance(.5).empty(),"NPC flight completed before its 3D duration");
    Check(std::abs(owners.States()[0].position[1]-38.5f)<1.f,"NPC flight snapped to the ground or ignored Y");
    const auto done=flights.Advance(1.);
    Check(done==std::vector<ScriptToken>{*pending} && owners.States()[0].position==Point3{0,73,0},
          "NPC flight did not reach the exact 3D endpoint or release its token");
    Check(stack.Complete(*pending) && stack.Tick(0)==ScriptState::finished && globals[0]==1 &&
          owners.Playback(0)->Action()=="C02","NPC flight natural completion changed original animation or wait");

    Check(!flights.Start({2,1},"NPC",{0,4,0},false).suspend && flights.Advance(2.).empty() &&
          owners.States()[0].position==Point3{0,4,0},"nonblocking NPC flight emitted an external completion");
    Check(flights.Start({2,2},"NPC",{69,4,0},true).suspend && flights.Cancel({2,2}) &&
          owners.Playback(0)->Action()=="C01" && flights.Advance(2.).empty() &&
          owners.States()[0].position==Point3{0,4,0},"NPC flight cancel did not restore C01 without snapping");
}
void NpcUnhold(){
    auto arena=Fixture();SceneNpcs owners(arena,HoldMessage);NpcActions actions(owners);
    auto* playback=owners.Playback(0);Check(playback&&playback->Select("J01"),"unhold fixture action unavailable");
    playback->AttachHoldListener();playback->SetPause(true);
    std::ostringstream trace;GameServices services(trace);
    services.npc_action=[&](const ScriptRequest& request){actions.Unhold(std::get<std::string>(request.call.arguments[0]));return ScriptResponse{};};
    ScriptGlobals globals{};ScriptStack scripts(globals);
    scripts.Compile("npc-unhold","void Run(){giNpcUnHoldAct(\"missing\");giNpcUnHoldAct(\"NPC\");global_mvar=1;}");
    Check(scripts.Push("npc-unhold","void Run()",services).has_value()&&scripts.Tick(0)==ScriptState::finished&&globals[0]==1,"NPC unhold should finish synchronously");
    Check(playback->Time()==0&&!playback->Completed(),"unhold advanced or completed NPC animation");
    owners.Advance(.25f);const auto elapsed=playback->Time();
    owners.Advance(.1f);Check(elapsed>.2f&&playback->Time()>elapsed,"unhold retained the HOLD listener or pause flag");
    bool missing_owner=false;GameServices unbound(trace);try{(void)unbound.Invoke({{90,1},{119,0,{std::string("NPC")}}});}catch(const std::runtime_error&){missing_owner=true;}Check(missing_owner,"unbound NPC unhold silently succeeded");
    bool bad_name=false;try{actions.Unhold(std::string("NPC\0x",5));}catch(const std::logic_error&){bad_name=true;}Check(bad_name,"embedded NUL unhold name accepted");
}
void InteractionSelection() {
    auto arena=Fixture();
    auto& first=arena.catalog.npcs[0];
    first.name="Z_NPC";first.script="func2002";first.flags[1]=1;
    first.flags[2]=std::bit_cast<std::uint32_t>(5.f);
    arena.actors[0].name=first.name;
    auto& bindings=arena.actors[0].actor.render_bindings.emplace();
    bindings.atomics={{0,1}};
    auto second=first;second.name="A_NPC";
    arena.catalog.npcs.push_back(second);
    auto model=arena.actors[0];model.name=second.name;
    arena.actors.push_back(std::move(model));
    SceneNpcs npcs(arena,[](auto)->std::optional<std::vector<std::uint8_t>>{return {};});
    Check(npcs.EffectPosition("Z_NPC")==std::optional<Point3>(Point3{0,4,0}),
          "NPC effect lookup did not return its named position snapshot");
    Check(!npcs.EffectPosition("z_npc"),"NPC effect lookup must preserve case-sensitive names");
    Check(npcs.InteractionScript(0)=="func2002" && npcs.InteractionRadius(0)==5.f,
          "NPC interaction record fields lost");
    Check(npcs.FindInteraction({0,0,0})==1,"equal distance must preserve name order");
    Check(npcs.FindInteraction({0,0,0},[](auto i,auto){return i==0;})==0,
          "original Atomic eligibility was ignored");
    Check(!npcs.FindInteraction({0,0,0},[](auto,auto){return false;}),
          "ineligible models remained selectable");
    npcs.SetVisible("A_NPC",false);
    Check(!npcs.InteractionEnabled(1) && npcs.FindInteraction({0,0,0})==0,
          "hidden NPC remained selectable");
    arena.catalog.npcs[0].flags[1]=0;
    Check(!npcs.InteractionEnabled(0) && !npcs.FindInteraction({0,0,0}),
          "record interaction gate ignored");
    arena.catalog.npcs[0].flags[1]=1;
    npcs.SetMotionPosition(0,{3,0,4});
    Check(npcs.EffectPosition("Z_NPC")==std::optional<Point3>(Point3{3,0,4}),
          "NPC effect lookup did not observe the current moved position");
    Check(npcs.FindInteraction({0,0,0})==0,"inclusive 3D radius rejected");
    npcs.SetMotionPosition(0,{0,6,0});
    Check(!npcs.FindInteraction({0,0,0}),"vertical distance was ignored");
}

void InterruptedWorldRetirement(){
    struct Resource final:SceneObjectResource {
        Matrix model{};Point3 position{},rotation{};bool initialized{},entered{},retired{},frustum{};unsigned retire_calls{},frustum_calls{};
        ActorPoseConsumer AnimationConsumer()override{throw std::logic_error("static fixture has no animation");}
        void InitializeActorResource(std::span<std::uint32_t> words)override{if(words.size()!=92)throw std::logic_error("fixture canonical actor resource size");initialized=true;}
        void SetActorPosition(Point3 value)override{if(!initialized)throw std::logic_error("fixture actor position before initialization");position=value;model=InstanceMatrix(position,rotation);}
        void SetActorRotation(Point3 value)override{if(!initialized)throw std::logic_error("fixture actor rotation before initialization");rotation=value;model=InstanceMatrix(position,rotation);}
        void SetRoot(Point3 p,Point3 r,float,bool)override{model=InstanceMatrix(p,r);}
        const Matrix& Model()const override{return model;}
        void EnterWorld()override{entered=true;}
        void LeaveWorld()override{entered=false;}
        SceneWorldActorHandle WorldHandle()const override{return {entered?1u:0u};}
        void SetFrustumCallbacks(bool enabled)override{frustum=enabled;++frustum_calls;}
        bool CanRetireGraphics(std::size_t borrowers)const override{return !borrowers&&!retired;}
        ActorRuntimeState CaptureGraphicsState()const override{return {};}
        bool GraphicsRetired()const noexcept override{return retired;}
        void RetireGraphics()override{if(++retire_calls==1)throw std::bad_alloc();LeaveWorld();retired=true;}
    };
    auto arena=Fixture();arena.actors[0].actor.clips.clear();arena.actors[0].animation.clear();
    auto resource=std::make_shared<Resource>();SceneNpcs npcs(arena,[](auto)->std::optional<std::vector<std::uint8_t>>{return {};},{},
        [&](auto,const auto&,const auto&){return resource;},0);
    Check(resource->initialized&&resource->position==Point3{0,4,0}&&resource->frustum&&resource->frustum_calls==1,
          "NPC entry did not initialize, position and forward8452 to its actual resource");
    bool failed{};try{npcs.SuspendGraphics();}catch(const std::bad_alloc&){failed=true;}
    Check(failed&&npcs.GraphicsSuspended()&&!resource->retired&&resource->entered,"interrupted NPC retirement was not frozen and retryable");
    bool mutationRejected{};try{npcs.SetVisible("NPC",false);}catch(const std::logic_error&){mutationRejected=true;}
    Check(mutationRejected,"partially retired NPC accepted gameplay input");
    npcs.SuspendGraphics();Check(resource->retired&&resource->retire_calls==2&&!resource->entered,"retry did not finish original world retirement");
}

void NpcBlendLifecycle(){
    struct Resource final:SceneObjectResource {
        Matrix model{};bool entered{};std::vector<std::uint32_t> colors;
        ActorPoseConsumer AnimationConsumer()override{throw std::logic_error("unexpected animation");}
        void InitializeActorResource(std::span<std::uint32_t>)override{}
        void SetActorPosition(Point3)override{}
        void SetActorRotation(Point3)override{}
        void SetMaterialColor(std::uint32_t value)override{colors.push_back(value);}
        void SetRoot(Point3,Point3,float,bool)override{}
        const Matrix& Model()const override{return model;}
        void EnterWorld()override{entered=true;}
        void LeaveWorld()override{entered=false;}
        SceneWorldActorHandle WorldHandle()const override{return {entered?1u:0u};}
        void SetFrustumCallbacks(bool)override{}
    };
    auto arena=Fixture();arena.actors[0].actor.clips.clear();arena.actors[0].animation.clear();
    auto resource=std::make_shared<Resource>();SceneNpcs npcs(arena,[](auto)->std::optional<std::vector<std::uint8_t>>{return {};},{},[&](auto,const auto&,const auto&){return resource;},0);
    NpcBlends blends(npcs);const ScriptToken token{7,9};
    Check(!blends.Start(token,"missing",1,true).suspend,"missing NPC must not wait");
    Check(blends.Start(token,"NPC",1,true).suspend,"NPC blend must wait");
    Check(blends.Advance(.5f).empty() && resource->colors.back()==0x7fffffff && resource->entered,"NPC blend intermediate material");
    const auto done=blends.Advance(.5f);Check(done.size()==1&&done[0].token==token&&resource->colors.back()==0xffffffff&&!resource->entered,"NPC blend finalization");
    Check(!blends.StartIn(token,"missing",2,true).suspend,"missing NPC fade-in must not wait");
    Check(blends.StartIn(token,"NPC",2,true).suspend && resource->entered && resource->colors.back()==0x00ffffff,"NPC fade-in starts transparent and enters");
    Check(blends.Advance(1).empty() && resource->colors.back()==0x7fffffff,"NPC fade-in uses requested duration");
    const auto in_done=blends.Advance(1);Check(in_done.size()==1&&in_done[0].token==token&&resource->entered&&resource->colors.back()==0xffffffff,"NPC fade-in returns control without removal");
}

}
int main(int argc,char** argv){try{
    ScriptNpcLifecycle();
    NpcFlight();
    NpcUnhold();
    NpcBlendLifecycle();
    if(argc==11 && std::string_view(argv[1])=="--replay-npc-walk"){
        ArenaSource source(argv[2],argv[3]);const auto arena=LoadArenaResources("Q01","Q01",[&](auto member){return source.Read(member);});
        std::ifstream input(std::filesystem::path(argv[2])/"palactor.cpk",std::ios::binary);PackageReader package(input);
        SceneNpcs npcs(arena,[&](auto member)->std::optional<std::vector<std::uint8_t>>{if(!package.Find(member))return {};return package.Read(member);});
        const std::string name=argv[4];Check(npcs.SetVisible(name,true),"original replay NPC is missing");
        NpcWalks walk(npcs,arena.collision,arena.world);Check(!walk.Start({1,1},name,{std::stof(argv[5]),std::stof(argv[6]),std::stof(argv[7])},std::string_view(argv[8])=="1",false).suspend,"nonblocking replay suspended");
        std::ifstream times(argv[9]);std::ofstream report(argv[10]);Check(bool(times) && bool(report),"replay files unavailable");
        float delta{};unsigned visible{};
        while(times>>delta>>visible){Check(visible<=1,"invalid replay visibility");const auto i=std::find_if(npcs.States().begin(),npcs.States().end(),[&](const auto& n){return n.name==name;});Check(i!=npcs.States().end(),"replay NPC lost");
            if(bool(i->active)!=(visible!=0))Check(npcs.SetVisible(name,visible!=0),"replay visibility lost");
            npcs.Advance(delta);Check(walk.Advance(delta).empty(),"nonblocking replay emitted a script completion");walk.WriteReport(report);report<<'\n';
        }
        Check(times.eof() && bool(report),"replay input/output failure");return 0;
    }
    if(argc>=5 && argc<=8){
        const std::string scene=argc>=7?argv[6]:"Q01";
        ArenaSource source(argv[1],argv[2]);const auto arena=LoadArenaResources("Q01",scene,[&](auto name){return source.Read(name);});
        std::ifstream input(std::filesystem::path(argv[1])/"palactor.cpk",std::ios::binary);PackageReader package(input);
        SceneNpcs npcs(arena,[&](auto member)->std::optional<std::vector<std::uint8_t>>{if(!package.Find(member))return {};return package.Read(member);});
        if(scene=="Q01"){
            Check(npcs.States().size()==4,"original Q01 NPC count");for(std::size_t i=0;i<4;++i)Check(!npcs.Drawable(i),"original hidden NPC drawn");
            Check(npcs.SetVisible("MN001",true) && npcs.Drawable(0),"original show callback failed");
        }else{Check(scene=="N01" && npcs.States().size()==1 && npcs.Drawable(0),"original N01 NPC initial entry failed");}
        if(argc==8){Check(npcs.HasAction(0,argv[7]),"original NPC requested action missing");Check(npcs.Playback(0)->Select(argv[7]),"original NPC selection failed");npcs.Playback(0)->SetRestart(false);}
        npcs.Advance(argc>=6?std::stof(argv[5]):.25f);
        std::vector<Vertex> pose;npcs.Sample(0,pose);std::ofstream vertices(argv[4]);vertices<<pose.size()<<'\n';
        double sum{};for(const auto& v:pose)sum+=v.position[0]+2.0*v.position[1]+3.0*v.position[2];vertices.precision(17);vertices<<sum<<'\n';
        std::ofstream report(argv[3]);npcs.WriteReport(report);return 0;
    }
    InteractionSelection();InterruptedWorldRetirement();
    auto arena=Fixture();CollisionSurface surface(arena.collision.floor);
    const auto face=surface.Select({0,5,0});Check(face==1 && surface.Project(face,{0,5,0})==Point3{0,0,0},"original select/project failed");
    Check(surface.Select({30,0,0})==1,"nearest edge face not found");const auto clamp=surface.Project(1,{30,5,0});Check(clamp[0]<30 && clamp[1]==0,"outside point not clamped");
    auto upper=arena.collision.floor.front();for(auto& p:upper.points)p[1]=20;arena.collision.floor.push_back(upper);CollisionSurface stacked(arena.collision.floor);
    Check(stacked.Select({0,18,0})==2 && stacked.Select({0,2,0})==1,"stacked floor height selection failed");
    SceneNpcs npcs(arena,[](auto)->std::optional<std::vector<std::uint8_t>>{return {};});Check(npcs.Drawable(0) && npcs.States()[0].collision_bound,"initial NPC entry failed");
    Check(npcs.States()[0].resource_mode==1&&!npcs.States()[0].world_attached,"original direct NPC mode incorrectly entered the world");
    {
        SceneNpcs worldNpcs(arena,[](auto)->std::optional<std::vector<std::uint8_t>>{return {};},{},{},0);
        Check(worldNpcs.States()[0].resource_mode==0&&worldNpcs.States()[0].world_attached&&worldNpcs.Drawable(0),"explicit mode0 fixture did not enter the world");
        Check(worldNpcs.SetVisible("NPC",false)&&!worldNpcs.States()[0].world_attached&&!worldNpcs.Drawable(0),"mode0 leave retained membership");
        Check(worldNpcs.SetVisible("NPC",true)&&worldNpcs.States()[0].world_attached&&worldNpcs.Drawable(0),"mode0 reentry failed");
    }
    std::vector<Vertex> before,after;npcs.Sample(0,before);npcs.Advance(.5f);npcs.Sample(0,after);Check(after[0].position[0]>before[0].position[0],"NPC animation did not advance");
    Check(!npcs.SetVisible("missing",true),"missing NPC matched");Check(npcs.SetVisible("NPC",false),"hide failed");const auto hidden=npcs.States()[0];
    Check(!npcs.Drawable(0) && hidden.active==0 && !hidden.world_attached && !hidden.movement_registered && !hidden.camera_registered && !hidden.collision_bound,"hide left registration");
    npcs.Advance(.5f);std::vector<Vertex> frozen;npcs.Sample(0,frozen);Check(frozen[0].position[0]==after[0].position[0],"hidden NPC advanced");
    Check(npcs.SetVisible("NPC",true) && npcs.Drawable(0) && npcs.States()[0].position==Point3{0,4,0},"show changed source position");
    Check(npcs.SetVisible("NPC",true) && npcs.Drawable(0),"repeated show failed");
    Check(!npcs.States()[0].world_attached,"repeated mode1 show introduced a world entry");
    std::ostringstream report;npcs.WriteReport(report);Check(report.str().find("\"enters\":2,\"leaves\":3")!=std::string::npos,"show did not leave before enter");
    bool failed=false;try{npcs.SetVisible(std::string("NPC\0x",5),true);}catch(const std::logic_error&){failed=true;}Check(failed,"NUL NPC name accepted");
    CollisionSurface empty({});Check(empty.Select({0,0,0})==0,"empty collision surface selected a face");
    {
        NpcActions tasks(npcs);auto* playback=npcs.Playback(0);Check(playback!=nullptr,"NPC playback owner missing");
        Check(!tasks.Start({1,1},"missing","J01",1,true).suspend,"missing NPC suspended script");
        Check(tasks.Start({1,2},"NPC","J01",1,true).suspend && playback->Action()=="J01","NPC blocking action not selected");
        tasks.Advance(.1f);Check(playback->Time()==0,"NPC task advanced animation twice");
        npcs.Advance(.2f);Check(tasks.Advance(.2f).empty() && playback->Action()=="J01","NPC action completed too early");
        std::vector<Vertex> moving;npcs.Sample(0,moving);Check(moving[0].position[0]>1,"NPC action not used for geometry");
        npcs.SetVisible("NPC",false);const float hiddenTime=playback->Time();npcs.Advance(.2f);Check(tasks.Advance(.2f).empty() && playback->Time()==hiddenTime,"hidden NPC action advanced");npcs.SetVisible("NPC",true);
        std::vector<NpcActionCompletion> done;for(unsigned i=0;i<20 && done.empty();++i){npcs.Advance(.05f);done=tasks.Advance(.05f);}
        Check(done.size()==1 && done[0].token==ScriptToken{1,2} && done[0].error.empty() && playback->Action()=="C01","NPC completion or idle restore wrong");
        Check(tasks.Advance(.1f).empty(),"NPC completed twice");
        Check(!tasks.Start({1,3},"NPC","J01",1,false).suspend,"nonblocking NPC action suspended");
        for(unsigned i=0;i<20;++i){npcs.Advance(.05f);Check(tasks.Advance(.05f).empty(),"nonblocking NPC emitted script completion");}Check(playback->Action()=="C01","nonblocking NPC action never closed");
        tasks.Start({1,4},"NPC","J01",1,true);tasks.Start({1,5},"NPC","J01",1,true);auto replaced=tasks.Advance(0);
        Check(replaced.size()==1 && replaced[0].token==ScriptToken{1,4} && !replaced[0].error.empty(),"replaced NPC wait was lost");
        Check(tasks.Start({1,6},"NPC","missing",1,true).suspend && playback->Action()=="J01",
              "missing NPC clip did not retain the active animation");
        replaced=tasks.Advance(0);
        Check(replaced.size()==1 && replaced[0].token==ScriptToken{1,5} && !replaced[0].error.empty(),
              "fallback NPC wait lost the replaced wait result");
        done.clear();
        for(unsigned i=0;i<20 && done.empty();++i){npcs.Advance(.05f);done=tasks.Advance(.05f);}
        Check(done.size()==1 && done[0].token==ScriptToken{1,6} && done[0].error.empty(),
              "fallback NPC wait did not complete with the retained clip");
    }
    {
        auto isolated=Fixture();SceneNpcs owners(isolated,[](auto)->std::optional<std::vector<std::uint8_t>>{return {};});
        NpcActions tasks(owners);auto* playback=owners.Playback(0);
        Check(!tasks.End({9,1},"missing").suspend,"missing NPC end suspended");
        tasks.Start({9,2},"NPC","J01",1,false);owners.Advance(.2f);tasks.Advance(.2f);
        playback->SetPause(true);Check(tasks.End({9,3},"NPC").suspend,"NPC end did not register wait");
        Check(tasks.Advance(.1f).empty() && playback->Time()==.2f,"NPC end advanced animation or completed early");
        owners.Advance(.1f);Check(playback->Time()>.2f && tasks.Advance(.1f).empty(),"NPC end failed to release hold or completed early");
        std::vector<NpcActionCompletion> done;
        for(unsigned i=0;i<20 && done.empty();++i){owners.Advance(.05f);done=tasks.Advance(.05f);}
        Check(done.size()==1 && done[0].token==ScriptToken{9,3} && done[0].error.empty() && playback->Action()=="C01","NPC end did not complete and restore idle");
        Check(tasks.Advance(0).empty(),"NPC end completed twice");
        Check(tasks.End({9,4},"NPC").suspend,"idle-cycle end did not wait");
        Check(tasks.Advance(0).empty(),"idle-cycle end completed before boundary");
        done.clear();for(unsigned i=0;i<60 && done.empty();++i){owners.Advance(.05f);done=tasks.Advance(.05f);}
        Check(done.size()==1 && done[0].token==ScriptToken{9,4} && playback->Action()=="C01" && playback->Time()==0,"idle-cycle end did not observe wrap and restore idle");
        std::ostringstream result;tasks.WriteReport(result);
        Check(result.str().find("\"end_observed_complete\":true")!=std::string::npos,"NPC end did not observe actual completion");
    }
    {
        // Q03/XN03 func2013: a looping action, then End and hide before the
        // same IMM batch waits. The hidden actor will never reach a wrap.
        auto isolated=Fixture();SceneNpcs owners(isolated,[](auto)->std::optional<std::vector<std::uint8_t>>{return {};});
        NpcActions tasks(owners);auto* playback=owners.Playback(0);
        Check(!tasks.Start({9,5},"NPC","J01",0,false).suspend,"loop unexpectedly suspended");
        owners.Advance(.2f);tasks.Advance(.2f);
        Check(playback->Action()=="J01" && !playback->Completed(),"expected mid-clip NPC");
        Check(tasks.End({9,6},"NPC").suspend && owners.SetVisible("NPC",false),"end and hide failed");
        const auto done=tasks.Advance(0);
        Check(done.size()==1 && done[0].token==ScriptToken{9,6} && done[0].error.empty(),"hidden NPC blocked pending end");
        Check(!owners.States()[0].active && playback->Action()=="C01" && playback->RestartFlag()==1,"hidden end failed to restore idle");
        owners.Advance(.2f);
        Check(playback->Time()==0 && tasks.Advance(.2f).empty(),"hidden idle advanced or end completed twice");
        Check(owners.SetVisible("NPC",true) && playback->Action()=="C01","reshown NPC retained stale action");
    }
    {
        auto isolated=Fixture();isolated.catalog.npcs[0].position[1]=0;
        SceneNpcs owners(isolated,[](auto)->std::optional<std::vector<std::uint8_t>>{return {};});
        {
            NpcWalks walk(owners,isolated.collision,isolated.world);const auto start=owners.States()[0].position;
            Check(!walk.Start({10,1},"missing",{4,0,0},true,true).suspend,"missing NPC walk suspended");
            Check(walk.Start({10,2},"NPC",{4,0,0},true,true).suspend && owners.Playback(0)->Action()=="Z02","NPC run did not use fallback animation");
            Check(owners.States()[0].position==start,"NPC moved during route setup");
            const auto first_step=walk.Advance(.01f);
            Check(first_step.empty() && owners.States()[0].position==start,"NPC start node was not consumed separately");
            Check(walk.Advance(.01f).empty() && owners.States()[0].position[0]>start[0] && owners.Playback(0)->Time()==0,"NPC run did not move or advanced animation twice");
            std::vector<NpcWalkCompletion> done;for(unsigned i=0;i<30 && done.empty();++i)done=walk.Advance(.05f);
            Check(done.size()==1 && done[0].token==ScriptToken{10,2} && done[0].error.empty() && std::abs(owners.States()[0].position[0]-4)<.001f && owners.Playback(0)->Action()=="C01","NPC run completion/idle/target failed");
            Check(walk.Advance(.1f).empty(),"NPC run completed twice");
            Check(!walk.Start({10,3},"NPC",{-4,0,0},false,false).suspend,"nonblocking NPC walk suspended");
            owners.SetVisible("NPC",false);const auto hidden=owners.States()[0].position;
            std::ostringstream trace;GameServices service(trace);
            service.npc_walk=[&](const ScriptRequest& request){
                Check(request.call.system_id==285,"wrong NPC movement service");
                return walk.End(request.token,std::get<std::string>(request.call.arguments[0]));
            };
            Check(!service.Invoke({{10,7},{285,0,{std::string("missing")}}}).suspend,"missing NPC end movement suspended");
            Check(service.Invoke({{10,8},{285,0,{std::string("NPC")}}}).suspend,"hidden NPC end did not register its original wait");
            done=walk.Advance(.05f);
            Check(done.size()==1 && done[0].token==ScriptToken{10,8} && done[0].error.empty() &&
                  owners.States()[0].position==hidden && owners.Playback(0)->Action()=="C01",
                  "hidden NPC end did not complete after its collision path was released");
            owners.SetVisible("NPC",true);
            Check(walk.Advance(1).empty() && owners.States()[0].position==hidden,"NPC resumed its old path on show");
            Check(!walk.Start({10,9},"NPC",{-4,0,0},false,false).suspend,"nonblocking NPC walk suspended after show");
            Check(service.Invoke({{10,4},{285,0,{std::string("NPC")}}}).suspend,"NPC end movement failed to wait");
            done.clear();
            for(unsigned i=0;i<50 && done.empty();++i)done=walk.Advance(.05f);
            Check(done.size()==1 && done[0].token==ScriptToken{10,4} && done[0].error.empty() &&
                  std::abs(owners.States()[0].position[0]+4)<.001f && owners.Playback(0)->Action()=="C01",
                  "NPC end movement must wait for destination and restore idle");
            walk.Start({10,5},"NPC",{4,0,0},true,true);walk.Start({10,6},"NPC",{0,0,3},true,true);done=walk.Advance(0);
            Check(done.size()==1 && done[0].token==ScriptToken{10,5} && !done[0].error.empty(),"replaced NPC movement wait lost");
            bool duplicate=false;try{NpcWalks other(owners,isolated.collision,isolated.world);}catch(const std::logic_error&){duplicate=true;}Check(duplicate,"NPC acquired two movement owners");
        }
        std::ostringstream report;owners.WriteReport(report);Check(report.str().find("\"motion_bound\":false")!=std::string::npos,"NPC movement owner was not detached");
    }
    std::cout<<"NPC scene enter/leave, animation, collision projection and hidden-state contracts passed\n";
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
