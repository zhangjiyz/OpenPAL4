#include "core/session/game_session.h"
#include "core/effects/frame_deferred.h"
#include "core/session/controller_frame.h"
#include "core/characters/pal_actor_control.h"
#include "core/characters/original_player_data.h"
#include "core/scene/gob_effect_instance.h"
#include "core/resources/game_path.h"

#include <iostream>
#include <sstream>
#include <stdexcept>
#include <chrono>
#include <filesystem>
#include <bit>

using namespace pal4::portable;

namespace {
class PassThrough final:public IScriptContextServices {
public:
    ScriptResponse Invoke(const ScriptRequest&) override{return {};}
};

void Check(bool value,const char* message) {
    if(!value)throw std::runtime_error(message);
}

void StopGameReleasesControllerInvincibility() {
    ChapterHost host;
    const Matrix identity{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    host.controller.Initialize(1280,720,[&]{
        Actor actor;actor.frames.push_back({-1,identity});actor.palettes.push_back({0,identity});
        actor.mesh.vertices.resize(3);actor.influences.resize(3,{{0,0,0,0},{1,0,0,0}});return actor;
    });
    host.controller.SelectActor(0,1);
    EnableChapterStatus(host,0);EnableChapterStatus(host,4);
    Check(host.controller.OriginalState().words[202]==0,"invalid STS modes do not mutate controller");
    bool status_missing=false;try{EnableChapterStatus(host,2);}catch(const std::logic_error&){status_missing=true;}
    Check(status_missing && host.controller.OriginalState().words[202]==0,"STS activation requires actual scene owners before mutation");
    bool foreign=false;try{(void)AdvanceChapterControllerInput(host,nullptr,1,.017f);}catch(const std::invalid_argument&){foreign=true;}
    Check(foreign,"controller input rejects foreign component identity");
    foreign=false;try{(void)AdvanceChapterControllerInput(host,host.controller.OriginalState().words.data()+23,2,.017f);}catch(const std::invalid_argument&){foreign=true;}
    Check(foreign,"controller input rejects foreign actor identity");
    bool unbound=false;try{(void)AdvanceChapterControllerInput(host,host.controller.OriginalState().words.data()+23,1,.017f);}catch(const std::logic_error&){unbound=true;}
    Check(unbound,"controller input rejects unavailable real scene owners");
    pal4::PalActorControlState foreign_state{};
    foreign=false;try{(void)HandleChapterControllerInteraction(host,foreign_state,1,false);}catch(const std::invalid_argument&){foreign=true;}
    Check(foreign,"controller interaction rejects foreign state identity");
    foreign=false;try{(void)HandleChapterControllerInteraction(host,host.controller.OriginalState(),2,false);}catch(const std::invalid_argument&){foreign=true;}
    Check(foreign,"controller interaction rejects foreign actor identity");
    unbound=false;try{(void)HandleChapterControllerInteraction(host,host.controller.OriginalState(),1,false);}catch(const std::logic_error&){unbound=true;}
    Check(unbound,"controller interaction rejects unavailable real scene owners");
    // Synthetic cylinder and PNG exercise ownership, not the retail effect asset.
    host.effect_preview_textures=std::make_unique<EffectTextures>([](std::string_view name)->std::optional<std::vector<std::uint8_t>> {
        if(name.ends_with(".dds"))return {};
        const std::string hex="89504e470d0a1a0a0000000d49484452000000010000000108060000001f15c4890000000d49444154789c63f8ffffff7f0009fb03fd2a86e38a0000000049454e44ae426082";
        std::vector<std::uint8_t> bytes;for(std::size_t i=0;i<hex.size();i+=2)bytes.push_back(static_cast<std::uint8_t>(std::stoul(hex.substr(i,2),nullptr,16)));
        return bytes;
    });
    host.effect_playback=std::make_unique<EffectPlayback>([](std::string_view name){
        Check(name=="INVINCIBLE","invincibility requests the original effect name");
        EffectPlan plan;plan.camera_start=1;plan.object_ids={"cylinder"};pal4::BinaryXmlNode cylinder;
        cylinder.name="CylinderObject";cylinder.attributes={{"Attr_Class_Name",3,cylinder.name},{"Attr_Cylinder_Texture",3,std::string("test.png")},
            {"Attr_Cylinder_BorderNumb",1,std::int32_t(8)},{"Attr_Cylinder_Asterialize",1,std::int32_t(0)}};
        plan.templates.emplace("cylinder",cylinder);plan.task_ids={0,0};
        for(const auto* task_name:{"ShowobjTask","HideobjTask"}) {pal4::BinaryXmlNode task;task.name=task_name;
            task.attributes={{"Attr_Class_Name",3,task.name},{"Attr_Task_Wait_Mode",1,std::int32_t(1)},
                {"Attr_Task_Wait_Time",2,0.f},{"Attr_Task_Expect_Time",2,.1f}};plan.task_parameters.push_back(task);}
        return plan;
    },*host.effect_preview_textures,host.crt_random,host.particle_counts,host.effect_preview_counts);
    host.controller_invincibility=std::make_unique<ControllerInvincibility>(host.controller,*host.effect_playback);
    host.controller_invincibility->Enable(2.f,{1,2,3});
    Check(host.effect_playback->ActiveCount()==1 && host.effect_preview_counts.cylinders==1,"synthetic invincibility is active");
    StopGame(host);
    Check(!host.controller_invincibility && !host.effect_playback && !host.controller.Initialized(),"StopGame retires effect owner before its dependencies");
    Check(host.effect_preview_counts.cylinders==0,"StopGame releases the active synthetic effect");
}
void SceneHudMovementOwnerLifecycle() {
    SceneHudMovementBinding binding;int owner=0,other=0,calls=0;
    bool missing=false;try{binding.Update();}catch(const std::logic_error&){missing=true;}
    Check(missing,"unbound HUD movement fails explicitly");
    binding.Bind(&owner,[&]{++calls;});binding.Update();
    Check(calls==1,"bound HUD movement invokes its owner");
    bool missing_pointer=false;try{(void)binding.PointerInputFlag();}catch(const std::logic_error&){missing_pointer=true;}
    Check(missing_pointer,"movement-only owner must not fabricate a HUD pointer gate");
    bool duplicate=false;try{binding.Bind(&other,[]{});}catch(const std::logic_error&){duplicate=true;}
    Check(duplicate,"duplicate HUD owner rejected");
    binding.Unbind(&other);binding.Update();Check(calls==2,"foreign owner cannot unregister HUD");
    binding.Unbind(&owner);missing=false;try{binding.Update();}catch(const std::logic_error&){missing=true;}
    Check(missing,"HUD destructor can unregister its owner");
    binding.Bind(&owner,[&]{binding.Unbind(&owner);throw std::runtime_error("callback failure");});
    bool threw=false;try{binding.Update();}catch(const std::runtime_error&){threw=true;}
    Check(threw,"HUD callback propagates failures after unregistering");
    missing=false;try{binding.Update();}catch(const std::logic_error&){missing=true;}
    Check(missing,"self-unregistered HUD cannot be invoked again");
    binding.Bind(&owner,[]{},[]{return std::uint8_t{0xabu};});
    Check(binding.PointerInputFlag()==0xabu,"HUD pointer gate retains the original full byte");
    binding.Unbind(&owner);
    binding.Bind(&owner,[]{},[&]{binding.Unbind(&owner);return std::uint8_t{1};});
    Check(binding.PointerInputFlag()==1,"pointer getter can revoke its own owner safely");
    missing_pointer=false;try{(void)binding.PointerInputFlag();}catch(const std::logic_error&){missing_pointer=true;}
    Check(missing_pointer,"revoked HUD pointer owner must not be queried again");
}
void GameConsoleOwnerIsSharedAcrossSceneUi() {
    ChapterHost host;
    Check(!host.console.Active(),"shared original console construction starts hidden");
    host.console.SetVisibilityWord(0x80000000u);host.scene_ui={};
    Check(host.console.VisibilityWord()==0x80000000u,"scene UI reset must not clear a different singleton owner");
    StopGame(host);
    Check(host.console.Active(),"game cleanup must not silently replace the console owner");
    host.console.SetVisibilityWord(0);Check(!host.console.Active(),"actual console hide write");
}
void ChapterHostSamplesDirectionBeforeModalReturn() {
    ChapterHost host;host.scene_ui.game_state=10;
    host.input_y=1;
    (void)AdvanceChapterHost(host,.017f);
    auto sample=host.direction_input.Snapshot();
    Check(sample.forward.state==2 && sample.forward.count==0 && !host.direction_input.Buttons().forward,
          "first modal press has no semantic forward input");
    (void)AdvanceChapterHost(host,.017f);
    sample=host.direction_input.Snapshot();
    Check(sample.forward.state==3 && sample.forward.mode==1 && sample.forward.count==1 && host.direction_input.Buttons().forward,
          "modal frames sample held input before returning");
    host.input_y=0;
    (void)AdvanceChapterHost(host,.017f);
    Check(host.direction_input.Snapshot().forward.state==1 && host.direction_input.Buttons().forward,
          "release remains semantically active for its original state");
    (void)AdvanceChapterHost(host,.017f);
    Check(!host.direction_input.Buttons().forward && host.modal_render_frames==4 && host.scene_update_frames==0,
          "released input expires while modal scene updates stay blocked");
}
void Q01GroundStage(const std::string& data) {
    ArenaSource source(data);const auto mesh=source.ReadOriginalCollision("Q01","Q01");
    const Point3 input{std::bit_cast<float>(3289427118u),std::bit_cast<float>(1113587712u),std::bit_cast<float>(3285446573u)};
    constexpr float above=27.4738159f,below=41.6032066f;
    const auto raw=FindFloorFromAbove(mesh.floor,input,above,below);
    Check(raw.has_value(),"Q01 stage point hits original floor geometry");
    SceneMovement movement(mesh.floor);auto output=input;
    Check(movement.SelectAndUpdate(input,above,below) && movement.CheckAndAdjust(output,above,below),"Q01 active floor accepts movement");
    Check(std::bit_cast<std::uint32_t>(output[0])==3289427118u && std::bit_cast<std::uint32_t>(output[2])==3285446573u,
          "primary ground adjustment preserves actual horizontal float bits");
    Check(output[1]==raw->position[1],"primary ground adjustment uses actual floor hit Y");
    const auto& triangle=mesh.floor.at(raw->triangle);
    // Controlled elevated copies preserve the retail triangle's X/Z rounding case.
    auto lower=triangle,upper=triangle;
    for(auto& vertex:lower.points)vertex[1]+=2.f;
    for(auto& vertex:upper.points)vertex[1]+=4.f;
    const std::array secondary{lower,upper};SceneMovement layered(mesh.floor,secondary);
    Check(layered.SelectAndUpdate(input,2.f,below) && layered.ActiveChild()==0,"narrow range selects original primary floor");
    auto primary=input;Check(layered.CheckAndAdjust(primary,2.f,below) && primary==output,"primary floor preserves coordinates");
    Check(layered.SelectAndUpdate(input,10.f,below) && layered.ActiveChild()==1,"higher secondary floor becomes active");
    const auto expected=FindFloorFromAbove(secondary,input,10.f,below);
    Check(expected && expected->triangle==1,"highest of two secondary triangles is selected");
    Check(expected->position[0]!=input[0] && expected->position[2]!=input[2],"fixture exposes barycentric horizontal rounding");
    auto elevated=input;Check(layered.CheckAndAdjust(elevated,10.f,below),"active secondary floor accepts point");
    Check(std::bit_cast<std::uint32_t>(elevated[0])==3289427118u && std::bit_cast<std::uint32_t>(elevated[2])==3285446573u && elevated[1]==expected->position[1],
          "secondary floor replaces only Y");
    Check(layered.LastHit() && layered.LastHit()->triangle==1,"last hit belongs to selected secondary triangle");
    auto missed=Point3{100000.f,56.f,100000.f};const auto before_miss=missed;
    Check(!layered.CheckAndAdjust(missed,10.f,below) && missed==before_miss && layered.ActiveChild()==1 && !layered.LastHit(),
          "secondary miss preserves input and active child");
    Check(layered.SelectAndUpdate(input,2.f,below) && layered.ActiveChild()==0,"primary floor becomes active again");
    Check(!layered.CheckAndAdjust(missed,10.f,below) && missed==before_miss && !layered.LastHit(),"miss leaves input unchanged and clears active hit");
    SceneMovement tied(mesh.floor,std::span<const CollisionTriangle>(&triangle,1));
    Check(tied.SelectAndUpdate(input,2.f,below) && tied.ActiveChild()==0,"equal floor scores retain first primary child");
    std::cout<<"{\"floor_triangle\":"<<raw->triangle<<",\"atomic\":"<<triangle.atomic<<",\"source_triangle\":"<<triangle.triangle<<",\"vertices_bits\":[";
    for(unsigned v=0;v<3;++v){if(v)std::cout<<',';std::cout<<'[';for(unsigned axis=0;axis<3;++axis){if(axis)std::cout<<',';std::cout<<std::bit_cast<std::uint32_t>(triangle.points[v][axis]);}std::cout<<']';}
    std::cout<<"],\"raw_hit_bits\":["<<std::bit_cast<std::uint32_t>(raw->position[0])<<','<<std::bit_cast<std::uint32_t>(raw->position[1])<<','<<std::bit_cast<std::uint32_t>(raw->position[2])<<"],\"adjusted_bits\":["<<std::bit_cast<std::uint32_t>(output[0])<<','<<std::bit_cast<std::uint32_t>(output[1])<<','<<std::bit_cast<std::uint32_t>(output[2])<<"]}\n";
}

std::vector<SceneMonster> ReadMonsters(ArenaSource& source) {
    const auto bytes=source.ReadSceneMember("M01\\1\\mstInfo.mst");
    Check(bytes.has_value(),"original M01/1 mstInfo.mst is available");
    std::istringstream input(std::string(bytes->begin(),bytes->end()));
    return ReadSceneMonsters(input);
}

std::vector<ScenePath> ReadPaths(ArenaSource& source) {
    const auto bytes=source.ReadSceneMember("M01\\1\\pathway.pwy");
    Check(bytes.has_value(),"original M01/1 pathway.pwy is available");
    std::istringstream input(std::string(bytes->begin(),bytes->end()));
    return ReadScenePaths(input);
}

void ArenaRequestsReceiveMonotonicSceneGenerations() {
    PassThrough next;
    ArenaServices services(next);
    const ScriptCall load{65,0,{std::string("M01"),std::string("1"),std::string(""),false}};
    const auto request=[&](std::uint64_t sequence) {
        Check(services.Invoke({{1,sequence},load}).suspend,"arena request suspends for host loading");
        const auto command=services.TakeCommand();
        Check(command.has_value(),"arena command is dispatched once");
        Check(services.Finish(command->token),"arena command completes");
        return command->generation;
    };
    Check(request(1)==1 && request(2)==2,"scene generations advance across completed arena requests");
}

void ChapterHostSharesCrtAcrossStagedScenesAndParticles() {
    ChapterHost host;host.arena_source=std::make_shared<ArenaSource>("unread-rng-binding-fixture");
    GameplayCrtRandom expected;expected.Seed(1234,CrtRandomSite::game);host.crt_random.Seed(1234,CrtRandomSite::game);
    StageMonsterSceneRuntime(host,1,{},{});
    Check(host.crt_random.Snapshot().draws==0,"resource staging does not add a synthetic RNG draw");
    Check(host.staged_monster_scene_runtime->World().Rand()==static_cast<std::uint32_t>(expected.Next15()),
          "staged monster world consumes the actual chapter CRT stream");
    ParticleRandom& particles=host.crt_random;
    Check(particles.Next15()==expected.Next15(),"particle consumer continues the same stream");
    host.staged_monster_scene_runtime->Close();host.staged_monster_scene_runtime.reset();
    StageMonsterSceneRuntime(host,2,{},{});
    Check(host.staged_monster_scene_runtime->World().Rand()==static_cast<std::uint32_t>(expected.Next15()),
          "scene reload retains process CRT sequence without implicit reseeding");
    host.staged_monster_scene_runtime->Close();host.staged_monster_scene_runtime.reset();
}

void ChapterHostStagesSupportedEmptyArenaOwner() {
    ChapterHost host;
    host.game_data="integration-test-data";
    host.arena_source=std::make_shared<ArenaSource>(host.game_data);
    ArenaResources arena;
    arena.monsters_verified_empty=true;
    PrepareArenaGameplayOwners(host,arena,1);
    Check(host.staged_monster_scene_runtime!=nullptr,"ChapterHost stages the owner after arena resources load");
    Check(!host.staged_monster_scene_runtime->Closed(),"staged runtime is live");
    Check(host.staged_monster_scene_runtime->Monsters().Size()==0,"empty arena remains empty");
    Check(host.staged_monster_scene_runtime->ActorsBound(),"empty arena binds the shared scene actor owner");
    Check(host.staged_monster_scene_runtime->Resources().Paths()->Size()==0,"empty arena has no fabricated pathways");
    host.monster_scene_runtime=std::move(host.staged_monster_scene_runtime);
    host.arena=std::make_unique<ArenaResources>(std::move(arena));
    AdvanceChapterMonsters(host,.016f);
    host.arena->monsters_verified_empty=false;
    bool missing_owner_rejected=false;
    try{AdvanceChapterMonsters(host,.016f);}catch(const std::logic_error&){missing_owner_rejected=true;}
    Check(missing_owner_rejected && !host.monster_scene_runtime->Failed(),"unverified scene without world owner must fail before the frame");
    host.arena->monsters_verified_empty=true;
    host.arena->catalog.monsters.emplace_back();
    missing_owner_rejected=false;
    try{AdvanceChapterMonsters(host,.016f);}catch(const std::logic_error&){missing_owner_rejected=true;}
    Check(missing_owner_rejected && !host.monster_scene_runtime->Failed(),"populated scene without world owner must fail before the frame");
    host.arena->catalog.monsters.clear();
    SetChapterMonsterPursuitStopped(host,true);
    (void)AdvanceChapterHost(host,.016f);
    Check(host.monster_scene_runtime->ActorsBound() && !host.monster_scene_runtime->Failed(),
          "empty actor owner participates in chapter control and frame updates");
    Check(host.monster_scene_runtime->World().Stats().helpers==0,"no gameplay helper was fabricated");
    host.distance=std::make_unique<DistanceOptimization>();
    UploadMonsterGraphics(host);
    Check(host.monster_graphics && host.monster_graphics->Uploaded(),"committed empty scene owns its graphics lifecycle");
    host.monster_graphics->Abandon();
    UploadMonsterGraphics(host);
    Check(host.monster_graphics->Uploaded(),"empty scene restores graphics without fabricating a render instance");
    ReleaseMonsterGraphics(host);
    Check(!host.monster_graphics,"graphics retire before their borrowed scene resources");
    host.monster_scene_runtime->Close();
    host.monster_scene_runtime.reset();
}
void ChapterHostMonsterControlRequiresTheActualOwner() {
    ChapterHost host;host.arena=std::make_unique<ArenaResources>();
    host.arena->monsters_verified_empty=true;
    SetChapterMonsterPursuitStopped(host,true);
    Check(host.arena->monster_pursuit_stopped,"empty original arena records lock state");
    SetChapterMonsterPursuitStopped(host,false);
    Check(!host.arena->monster_pursuit_stopped,"empty original arena records unlock state");
    host.arena->monsters_verified_empty=false;
    bool rejected=false;
    try{SetChapterMonsterPursuitStopped(host,true);}catch(const std::logic_error&){rejected=true;}
    Check(rejected && !host.arena->monster_pursuit_stopped,"missing populated owner cannot report a successful lock");
}
void GameServicesRoutesMonsterPursuitStopToChapterOwner() {
    ChapterHost host;
    host.arena_source=std::make_shared<ArenaSource>("unread-monster-stop-fixture");
    ArenaResources arena;arena.monsters_verified_empty=true;
    PrepareArenaGameplayOwners(host,arena,1);
    host.monster_scene_runtime=std::move(host.staged_monster_scene_runtime);
    host.arena=std::make_unique<ArenaResources>(std::move(arena));
    std::ostringstream trace;
    host.game_services=std::make_unique<GameServices>(trace);
    BindChapterMonsterPursuitService(host);

    host.game_services->Invoke({{1,1},{80,0,{}}});
    Check(host.arena->monster_pursuit_stopped && !host.monster_scene_runtime->Failed(),
          "GameServices service 80 stops pursuit through the actual ChapterHost owner");

    host.game_services->unlock_player=[&host]{SetChapterMonsterPursuitStopped(host,false);};
    host.game_services->Invoke({{1,2},{75,0,{}}});
    Check(!host.arena->monster_pursuit_stopped && !host.monster_scene_runtime->Failed(),
          "existing service 75 unlock route restores pursuit through the same owner");

    GameServices unbound(trace);
    bool rejected=false;
    try{unbound.Invoke({{2,1},{80,0,{}}});}catch(const std::runtime_error&){rejected=true;}
    Check(rejected,"service 80 cannot silently succeed without a bound pursuit owner");
    host.monster_scene_runtime->Close();
    host.monster_scene_runtime.reset();
}
void ChapterHostPushesOriginalMonsterCsb(const std::string& data) {
    ChapterHost host;host.game_data=data;host.arena=std::make_unique<ArenaResources>();
    host.arena->description.world="M01";host.arena->description.scene="1";
    PassThrough services;host.game=std::make_unique<ScriptStack>(host.game_globals);
    host.game_effect=std::make_unique<ScreenEffectServices>(services);
    host.monster_scripts=std::make_unique<MonsterSceneScripts>(*host.game,*host.game_effect);
    Check(!StartChapterMonsterScript(host,"MissingPortableTestFunction") && host.game->Depth()==0,
          "missing original function leaves the stack unchanged");
    Check(StartChapterMonsterScript(host,"func1001") && host.game->Depth()==1,
          "monster host entry loads the original M01 CSB and pushes its actual function");
    Check(host.game->ContainsActive("PAL4-script:[M01_1][func1001]","void func1001()"),
          "monster function uses the original independent module cache key");
    Check(!StartChapterMonsterScript(host,"func1001") && host.game->Depth()==1,
          "already-active original function is not pushed twice");
    host.game->Clear();host.monster_scripts.reset();

    host.arena->monsters_verified_empty=true;
    host.game_services=std::make_unique<GameServices>(host.trace);
    BindChapterMonsterPursuitService(host);
    host.game_services->terminate_time_script=[]{};
    host.game_effect=std::make_unique<ScreenEffectServices>(*host.game_services);
    host.monster_scripts=std::make_unique<MonsterSceneScripts>(*host.game,*host.game_effect);
    host.game_globals[0]=10600;
    Check(StartChapterMonsterScript(host,"func2003"),"original M01 func2003 loads from script.cpk");
    const auto state=host.game->Tick(0.0,100000u);
    Check(state==ScriptState::failed && host.game_services->last_service==74 &&
              host.arena->monster_pursuit_stopped,
          "original func2003 reaches service 80 and stops pursuit before its later unbound PlayerLock");
    host.game->Clear();host.monster_scripts.reset();host.game_effect.reset();host.game_services.reset();
}
void NewGameBuildsScriptBorrowersAfterTheStack(const std::string& data) {
    namespace fs=std::filesystem;
    const auto directory=fs::temp_directory_path()/("pal4-newgame-owner-"+
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(directory);
    struct Cleanup{fs::path directory;~Cleanup(){std::error_code error;for(const auto& entry:fs::directory_iterator(directory,error))fs::remove(entry.path(),error);fs::remove(directory,error);}} cleanup{directory};
    ChapterHost host;host.directory=directory.string();host.game_data=data;
    host.trace.open(directory/"runtime.log");InitializeChapterHost(host);BeginNewGame(host);
    Check(host.game && host.monster_scripts,"new-game creates both script owners");
    // Exercise the same generic-child retirement query that first occurs on
    // leaving the opening room. No graphics context or gameplay bypass needed.
    host.game->Compile("StartupOwnerProbe","void Child() {}");
    Check(host.game->Push("StartupOwnerProbe","void Child()",*host.game_effect).has_value(),"startup child prepares");
    Check(host.game->Tick(0)==ScriptState::finished,"startup child finishes");
    Check(!host.monster_scripts->RetireFinished(),"monster borrower reads the actual stack and leaves unrelated children alone");
    Check(host.game->PopFinished() && host.game->Depth()==1,"generic child can retire normally");
    StopGame(host);
}

void LoadingPresentationClosesOnLoadOrPresenterFailure() {
    enum class Display { ready, failed, deferred };
    for(const auto display:{Display::ready,Display::failed,Display::deferred}) {
        ChapterHost host;PassThrough next;
        host.arena_source=std::make_shared<ArenaSource>("unread-loading-test-data");
        host.game_arena=std::make_unique<ArenaServices>(next);
        host.game=std::make_unique<ScriptStack>(host.game_globals);
        // Source compilation is a test fixture only. Production keeps reading CSB.
        host.game->Compile("loading_test",R"(
            void Run(){global_mvar=7;giArenaLoad("Q01","N01","unsupported_variant",true);global_mvar=99;}
        )");
        Check(host.game->Push("loading_test","void Run()",*host.game_arena).has_value(),"loading fixture starts");
        Check(host.game->Tick(0)==ScriptState::suspended,"loading fixture waits at original service");
        const auto wait=host.game->Pending();
        std::vector<std::optional<float>> presentations;
        host.present_loading=[&](std::optional<float> progress){
            presentations.push_back(progress);
            Check(host.game_globals[0]==7 && host.game->Pending()==wait,"presentation advanced or replaced the script wait");
            if(progress && display==Display::failed)throw std::runtime_error("injected loading presenter failure");
            if(progress && display==Display::deferred)throw FrameDeferred{};
        };
        AdvanceArenaLoad(host);
        Check(presentations.size()==2 && presentations.front()==0.f && !presentations.back(),
              "loading presents before resource work and closes on every failure path without fake completion");
        Check(!host.loading_visible && host.loading_progress==0.f && host.loading_presentations==(display==Display::ready?1u:0u),
              "loading diagnostics count only successful presentations");
        Check(!host.arena && !host.game_arena->Waiting(),"loading failure does not commit a scene or leave its command pending");
        Check(host.game->State()==ScriptState::failed && host.game_globals[0]==7,
              "loading failure completes the existing wait with an error without running the next statement");
        if(host.game->Error().find("display frame deferred")!=std::string::npos)
            throw std::runtime_error(host.game->Error());
        Check((host.game->Error().find("injected loading presenter failure")!=std::string::npos)==(display==Display::failed),
              "only a real presenter failure can replace the fixture's missing resource error");
    }
}

void ChapterHostStagesRealM01OwnerAndKeepsGameplayGate(const std::string& game_data) {
    ChapterHost host;
    host.game_data=game_data;
    host.arena_source=std::make_shared<ArenaSource>(host.game_data);
    ArenaResources arena;
    arena.catalog.monsters=ReadMonsters(*host.arena_source);
    arena.catalog.paths=ReadPaths(*host.arena_source);
    arena.monsters_verified_empty=arena.catalog.monsters.empty();
    Check(arena.catalog.monsters.size()==8,"M01/1 has its original eight monster records");
    Check(arena.catalog.paths.size()==8,"M01/1 has its original eight pathways");

    StageMonsterSceneRuntime(host,1,arena.catalog.monsters,arena.catalog.paths);
    Check(host.staged_monster_scene_runtime!=nullptr,"ChapterHost owns a staged monster scene runtime");
    Check(host.staged_monster_scene_runtime->Monsters().Size()==arena.catalog.monsters.size(),
          "runtime owns all original MST instances");
    Check(host.staged_monster_scene_runtime->Monsters().ModelCount()!=0,
          "runtime loads original monster models from palactor.cpk");
    Check(host.staged_monster_scene_runtime->Resources().Paths()->Size()==arena.catalog.paths.size(),
          "runtime owns all original scene pathways");
    host.staged_monster_scene_runtime->Close();
    host.staged_monster_scene_runtime.reset();

    const std::vector<SceneMonster> no_monsters;
    const std::vector<ScenePath> no_paths;
    StageMonsterSceneRuntime(host,1,no_monsters,no_paths);
    host.monster_scene_runtime=std::move(host.staged_monster_scene_runtime);
    Check(host.monster_scene_runtime->World().Stats().helpers==0,
          "previous test owner has not fabricated gameplay helpers");

    std::string rejection;
    try {
        PrepareArenaGameplayOwners(host,arena,2);
    } catch(const std::exception& error) {
        rejection=error.what();
    }
    Check(rejection=="populated monster scene requires the registered Combat state host",
          "original arena gameplay gate rejects the populated scene after staging");
    Check(!host.staged_monster_scene_runtime,
          "rejected staged monster runtime is closed and released");
    Check(host.monster_scene_runtime && !host.monster_scene_runtime->Closed(),
          "pre-commit rejection preserves the previous active runtime");
    Check(host.monster_scene_runtime->Monsters().Size()==0,
          "previous test owner remains usable after pre-commit rejection");
    host.monster_scene_runtime->Close();
    host.monster_scene_runtime.reset();
}

void ChapterHostKeepsOriginalEffectsStoppedUntilActualReady(const std::string& data) {
    struct ReadyInput final:IControllerResetServices {
        SceneUi ui;unsigned clears{};
        void SetDefaultCursor() override{ui.cursor="default.cur";}
        void ClearPlatformInput() override{++clears;}
        void HideInteractionUi() override{ui.HideInteraction();}
        void SetMonsterPursuitStopped(bool) override{}
        void UpdateFlashEffect(std::uint32_t,std::uint32_t) override{throw std::logic_error("unexpected fixture flash");}
        bool FlashEffectActive() const override{return false;}
        void StopFlashEffect() override{throw std::logic_error("unexpected fixture flash stop");}
        std::uint32_t PetIdentity() const override{return 1;}
        bool PetEnabled(std::uint32_t pet) const override{Check(pet==1,"ready pet identity");return false;}
    } input;
    struct ReadyServices final:IArenaReadyServices {
        void SetMinimapLevel(std::int32_t) override{throw std::logic_error("layer selection is outside this fixture");}
        unsigned pets{},grids{};
        void InitializePetStoredData() override{++pets;}
        void UpdateGrid(Point3,Point3) override{++grids;}
        std::span<const pal4::ArenaReadyHintRecord> HintRecords() override{return {};}
        std::uint32_t CreateHintWindow() override{throw std::logic_error("unexpected fixture hint");}
        void ShowHint(std::uint32_t,std::string_view,float,float,float,std::uint32_t,std::uint32_t) override{throw std::logic_error("unexpected fixture hint");}
        std::uint32_t Milliseconds() override{return 123456;}
    } ready_services;
    std::ifstream effect_file(ResolveOriginalPath(std::filesystem::path(data)/"Effect.cpk"),std::ios::binary);
    std::ifstream scene_file(ResolveOriginalPath(std::filesystem::path(data)/"scenedata.cpk"),std::ios::binary);
    std::ifstream script_file(ResolveOriginalPath(std::filesystem::path(data)/"script.cpk"),std::ios::binary);
    PackageReader effects(effect_file),scenes(scene_file),scripts(script_file);
    ChapterHost host([]{return 1700000000u;});
    auto player_data=ReadOriginalPlayerData(ReadOriginalDatabasePackage(data));
    const auto actor=[] {
        const Matrix identity{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
        Actor value;value.frames.push_back({-1,identity});value.palettes.push_back({0,identity});
        value.mesh.vertices.resize(3);value.influences.resize(3,{{0,0,0,0},{1,0,0,0}});return value;
    };
    host.players.Prepare(player_data.roles,player_data.upgrades,[&](std::string_view){return actor();});
    host.controller.Initialize(800,600,actor);host.controller.SelectActor(host.players.Leader(),1);
    host.arena=std::make_unique<ArenaResources>();host.arena->description.world="Q01";host.arena->description.scene="N01";
    host.arena->monsters_verified_empty=true;
    host.arena_ready=std::make_unique<ArenaReady>("Q01","N01",host.players,host.controller,input,ready_services);
    Check(!ChapterWorldReady(host),"a loaded arena is not ready before its actual owner runs");
    const EffectMemberReader read=[&](std::string_view member){return effects.ReadIfPresent(member);};
    host.effect_preview_documents=std::make_unique<EffectDocuments>(read);host.effect_preview_textures=std::make_unique<EffectTextures>(read);
    host.effect_playback=std::make_unique<EffectPlayback>([&](std::string_view name){return ReadEffectPlan(*host.effect_preview_documents->Load(name));},
        *host.effect_preview_textures,host.crt_random,host.particle_counts,host.effect_preview_counts);
    host.effect_playback->BindArenaMessages();
    GobEffectInstance gob({"H_076",0xffffffffu,0,0},IdentityEffectMatrix(),*host.effect_playback);gob.SetVisible(true);
    std::ostringstream before;host.effect_playback->WriteReport(before,true);const auto crt_before=host.crt_random.Snapshot();
    host.game_camera=std::make_unique<GameCameraSystem>();host.game_camera->SetCollision(false);
    host.camera_tracks=std::make_unique<CameraTracks>(*host.game_camera,[&](std::string_view member){return scenes.ReadIfPresent(member);});
    (void)host.camera_tracks->Prepare("Q01","N01","MC001");
    // Nonblocking playback has no fabricated pending script token. It must
    // advance while the real initializer is still reaching giArenaReady.
    Check(!host.camera_tracks->RunSingle({},"001",false).suspend,"fixture camera is nonblocking");
    std::ostringstream camera_before;host.camera_tracks->WriteReport(camera_before,false);
    class InitializerServices final:public IScriptContextServices {
        ChapterHost& host_;
    public:
        unsigned ready_calls{},calls{};
        explicit InitializerServices(ChapterHost& host):host_(host){}
        ScriptResponse Invoke(const ScriptRequest& request) override {
            ++calls;
            if(request.call.system_id==66){++ready_calls;host_.arena_ready->Run();}
            else Check(request.call.system_id==127 || request.call.system_id==103 || request.call.system_id==70 ||
                       request.call.system_id==105 || request.call.system_id==74 || request.call.system_id==250 || request.call.system_id==253,
                       "original opening initializer stays in its expected pre-ready services");
            return {};
        }
    } services(host);
    host.game_globals[0]=10100;host.game=std::make_unique<ScriptStack>(host.game_globals);
    host.game_effect=std::make_unique<ScreenEffectServices>(services);
    host.game->LoadCsb("Q01",scripts.Read("Q01.csb"));
    Check(host.game->Push("Q01","void Q01_N01_init()",*host.game_effect).has_value(),"original N01 initializer starts");
    const auto check_particle_updates=[&](unsigned expected) {
        const auto* dialog=host.effect_playback->Dialog(gob.Handle());Check(dialog!=nullptr,"H076 actual Dialog owner remains live");
        unsigned checked{};
        for(std::size_t i=0;i<dialog->Sequence().ObjectCount();++i)if(const auto* particle=dialog->Sequence().Particle(i)){
            std::ostringstream report;particle->WriteReport(report,false);const auto text=report.str();
            const auto key=text.find("\"updates\":");Check(key!=std::string::npos && std::stoul(text.substr(key+10))==expected,
                "each actual H076 particle receives exactly the allowed production updates");++checked;
        }
        Check(checked==3,"H076 has the original three particle owners");
    };
    check_particle_updates(500);
    unsigned pre_ready_frames{};
    for(;pre_ready_frames<128 && !ChapterWorldReady(host);++pre_ready_frames){
        (void)AdvanceChapterScene(host,.017f);
        Check(host.game->State()!=ScriptState::failed,"original initializer can progress before world readiness");
        std::ostringstream report;host.effect_playback->WriteReport(report,true);
        const auto state=host.crt_random.Snapshot();
        if(!ChapterWorldReady(host)){
            Check(report.str()==before.str() && state.state==crt_before.state && state.draws==crt_before.draws && state.seeds==crt_before.seeds,
                  "pre-ready frames preserve actual H076 tasks, particles and CRT after natural prewarm");
            Check(host.scene_update_frames==0 && host.render_scene_seconds==0,"pre-ready frames do not consume the world clock");
            check_particle_updates(500);
        }else{
            Check(host.scene_update_frames==1 && state.draws>crt_before.draws,
                  "script Ready enables this same frame's natural world update");
            check_particle_updates(501);
        }
    }
    Check(ChapterWorldReady(host) && services.ready_calls==1 && ready_services.pets==1 && ready_services.grids==1,
          "original script reaches the actual ArenaReady lifecycle without pre-ready world updates");
    std::ostringstream camera_after;host.camera_tracks->WriteReport(camera_after,false);
    Check(camera_after.str()!=camera_before.str(),"actual camera tasks continue outside the world readiness gate");
    host.game->Clear();
    (void)AdvanceChapterScene(host,.017f);
    std::ostringstream after;host.effect_playback->WriteReport(after,true);
    Check(after.str()!=before.str() && host.crt_random.Snapshot().draws>crt_before.draws && host.scene_update_frames==2,
          "the following ready frame naturally advances H076 for the second time");
    check_particle_updates(502);
    std::cout<<"{\"ready_gate_original_h076\":true,\"script_frames_to_ready\":"<<pre_ready_frames<<",\"pre_ready_world_updates\":0,\"first_ready_world_updates\":1,\"ready_world_updates\":"<<host.scene_update_frames
             <<",\"script_calls\":"<<services.calls<<",\"camera_progressed\":true,\"crt_before\":"<<crt_before.draws<<",\"crt_after\":"<<host.crt_random.Snapshot().draws<<"}\n";
}
}

int main(int argc,char** argv) {
    try {
        if(argc==1) {
            SceneHudMovementOwnerLifecycle();
            GameConsoleOwnerIsSharedAcrossSceneUi();
            ChapterHostSamplesDirectionBeforeModalReturn();
            StopGameReleasesControllerInvincibility();
            ArenaRequestsReceiveMonotonicSceneGenerations();
            ChapterHostSharesCrtAcrossStagedScenesAndParticles();
            ChapterHostStagesSupportedEmptyArenaOwner();
            ChapterHostMonsterControlRequiresTheActualOwner();
            GameServicesRoutesMonsterPursuitStopToChapterOwner();
            LoadingPresentationClosesOnLoadOrPresenterFailure();
        }
        else if(argc==3 && std::string_view(argv[1])=="--q01-floor") Q01GroundStage(argv[2]);
        else if(argc==3 && std::string_view(argv[1])=="--ready-gate") ChapterHostKeepsOriginalEffectsStoppedUntilActualReady(argv[2]);
        else if(argc==3 && std::string_view(argv[1])=="--original-gamedata"){
            ChapterHostStagesRealM01OwnerAndKeepsGameplayGate(argv[2]);
            ChapterHostPushesOriginalMonsterCsb(argv[2]);
            NewGameBuildsScriptBorrowersAfterTheStack(argv[2]);
        }
        else throw std::invalid_argument("expected no arguments or --original-gamedata <path>");
        return 0;
    } catch(const std::exception& error) {
        std::cerr<<error.what()<<'\n';
        return 1;
    }
}
