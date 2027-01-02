#include "core/scene/scene_objects.h"
#include "core/objects/object_collision.h"
#include "ui/game/minimap.h"
#include "core/resources/package.h"
#include "core/scene/scene_data.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include "media/audio/sound_3d.h"
#include "core/session/gameplay_crt_random.h"
#include "core/scene/scene_interaction.h"
#include "core/scene/scene_climb.h"
#include "core/characters/animation_table.h"
#include "core/effects/atomic_distance.h"
#include "core/scene/scene_events.h"
#include "core/session/game_services.h"
#include "core/characters/player.h"
#include "core/characters/controller.h"
#include "core/characters/pal_actor_control.h"
#include "core/scene/gob_machine_inventory.h"
#include "core/scene/gob_obstacle.h"
#include "core/inventory/inventory.h"
#include "core/inventory/equipment_inventory.h"
#include "core/characters/player_equipment.h"
#include <bit>
#include <source_location>
#include <cmath>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
using namespace pal4::portable;
namespace {
struct PickupConditions final:pal4::IGobMachineInventoryRuntime {
    std::uint32_t MachineConfigNode(std::uint32_t)override{return 0;}
    std::uint32_t FindCondition(std::uint32_t,std::uint32_t)override{return 0;}
    std::int32_t ReadConditionInt(std::uint32_t,std::string_view,std::int32_t v)override{return v;}
    std::uint32_t FindInventoryItem(std::int32_t,std::uint32_t)override{return 0;}
    std::int32_t ItemCount(std::uint32_t)override{return 0;}
    bool CreateHintWindow()override{return false;}
    std::string PropertyName(std::int32_t)override{return {};}
    std::string InventoryItemName(std::uint32_t)override{return {};}
    std::string FormatGameHint(std::uint32_t,std::string_view,std::int32_t)override{return {};}
    void RemoveInventoryItem(std::int32_t,std::int32_t)override{}
    void ShowHint(std::string_view,float,float,float,std::uint32_t,std::uint32_t)override{}
};
void Check(bool value,const std::source_location at=std::source_location::current()){if(!value)throw std::runtime_error("scene object contract failed at line "+std::to_string(at.line()));}
std::vector<std::uint8_t> Bytes(std::string_view text){return {text.begin(),text.end()};}
ArenaResources Fixture(int plays=0,bool hold=false,bool default_play=true) {
    ArenaResources arena;arena.description.world="Q01";arena.description.scene="N01";
    SceneGob gob;gob.name="entry";gob.type=6;gob.model="TEST";gob.resource_directory="gamedata\\PALObject\\TEST\\";gob.flags[0]=1;
    pal4::BinaryXmlNode root;root.name="PAL4-GameObject-Parameters";
    root.attributes.push_back({"PAL4-GameObject-object-scale",2,2.f});
    root.attributes.push_back({"PAL4-GameObject-object-research-num",2,3.9f});
    root.attributes.push_back({"PAL4-GameObject-object-camera-collide",1,std::int32_t{1}});
    pal4::BinaryXmlNode action;action.name="PAL4_GameObject-action";
    action.attributes={{"PAL4_GameObject-action-default-play",1,std::int32_t(default_play)},
        {"PAL4_GameObject-action-play-times",1,std::int32_t(plays)},
        {"PAL4_GameObject-action-holding-end",1,std::int32_t(hold)}};
    root.children.push_back(action);const auto xml=pal4::BinaryXmlConfig::Serialize(root);Check(xml && gob.config.Parse(*xml));arena.catalog.gobs.push_back(std::move(gob));
    ArenaActor model;model.name="entry";model.gob_type=6;
    const Matrix identity{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};model.actor.frames.push_back({-1,identity});model.actor.palettes.push_back({0,identity});
    model.actor.mesh.vertices.resize(1);model.actor.mesh.vertices[0].position[0]=1;model.actor.influences.push_back({{0,0,0,0},{1,0,0,0}});
    model.actor.clips.push_back({"A",2,{{0,{{0,{0,0,0,1},{10,0,0}},{2,{0,0,0,1},{12,0,0}}}}}});
    model.actor.clips.push_back({"Z",2,{{0,{{0,{0,0,0,1},{0,0,0}},{2,{0,0,0,1},{2,0,0}}}}}});
    arena.actors.push_back(std::move(model));return arena;
}
std::optional<std::vector<std::uint8_t>> Read(std::string_view directory,std::string_view member) {
    Check(directory=="gamedata\\PALObject\\TEST\\");if(member=="TEST.tab")return Bytes("// preserve original order\n{first$Z.anm}\n{second$A.anm}\n");return {};
}
ArenaResources CollisionFixture(unsigned mode=1){
    auto arena=Fixture(-1);arena.catalog.gobs[0].flags[1]=mode;
    auto& actor=arena.actors[0].actor;actor.atomic_spheres={{0,{0,0,0,1}},{0,{100,0,0,1}}};actor.mesh.draws.resize(1);
    auto& bindings=actor.render_bindings.emplace();bindings.materials={{255,255,255,255}};bindings.geometry_materials={{0},{0}};bindings.atomics={{0,1},{1,4}};bindings.draws={{1,0}};
    auto& geometry=arena.actors[0].collision.emplace();
    for(unsigned i=0;i<2;++i){const float x=i?100.f:0.f;ObjectCollisionAtomic atomic;atomic.frame=0;atomic.flags=i?4:1;
        atomic.triangles={{{Point3{x,-50,-50},Point3{x,50,-50},Point3{x,-50,50}},i,0,0},{{Point3{x,50,-50},Point3{x,50,50},Point3{x,-50,50}},i,0,1}};geometry.atomics.push_back(std::move(atomic));}
    return arena;
}
SceneMinimap Minimap(){return SceneMinimap("Q01","N01",[](auto)->std::optional<std::vector<std::uint8_t>>{return {};});}
void CollisionScratch(){
    auto arena=CollisionFixture();
    auto& atomics=arena.actors[0].collision->atomics;
    auto& first=atomics[0].triangles[0];
    first.points[0][0]=-0.f;
    first.attributes_known=true;
    first.rgba=std::array<std::uint32_t,3>{1,2,3};
    first.source=std::make_shared<CollisionAtomicSource>();
    atomics[1].triangles.resize(1);
    const Matrix frame{0,1,0,0,-1,0,0,0,0,0,1,0,4.5f,-0.f,0,1};
    const Matrix model{-2,0,0,0,0,2,0,0,0,0,2,0,0,1,3,1};
    const std::array<Matrix,1> frames{frame};
    std::vector<CollisionTriangle> scratch(4);
    const auto* storage=scratch.data();
    for(unsigned index:{0u,1u,0u}){
        const auto& atomic=atomics[index];
        auto expected=TransformObjectCollision(atomic,frames,model);
        TransformObjectCollisionInto(atomic,frames,model,scratch);
        Check(scratch.data()==storage && scratch.size()==expected.size());
        for(std::size_t j=0;j<scratch.size();++j){
            const auto& a=scratch[j];const auto& b=expected[j];
            Check(a.atomic==b.atomic && a.material==b.material && a.triangle==b.triangle &&
                  a.attributes_known==b.attributes_known && a.rgba==b.rgba && a.source==b.source);
            for(unsigned k=0;k<3;++k)for(unsigned p=0;p<3;++p)
                Check(std::bit_cast<std::uint32_t>(a.points[k][p])==std::bit_cast<std::uint32_t>(b.points[k][p]));
        }
        scratch.clear();
    }
    Check(first.source.use_count()==1);
    auto overflow=model;
    overflow[0]=std::numeric_limits<float>::max();
    bool failed=false;
    try{TransformObjectCollisionInto(atomics[0],frames,overflow,scratch);}
    catch(const std::runtime_error&){failed=true;}
    Check(failed);
    TransformObjectCollisionInto(atomics[1],frames,model,scratch);
    Check(scratch.size()==1 && scratch[0].atomic==1 && !scratch[0].source && first.source.use_count()==1);
    bool rejected=false;
    try{TransformObjectCollisionInto(atomics[0],frames,model,atomics[0].triangles);}
    catch(const std::runtime_error&){rejected=true;}
    Check(rejected && std::signbit(first.points[0][0]));
}
void ResourceEvents(){
    CollisionScratch();
    struct Resource final:SceneObjectResource,std::enable_shared_from_this<Resource> {
        std::vector<std::string> events;std::vector<bool> membership,frustum_bindings;Matrix model{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
        float clock{},scale{};unsigned roots{},entries{};bool entered{},fail_enter{};SceneWorldActorHandle handle{};
        std::uint32_t material_color{0xffffffffu};
        ActorPoseConsumer AnimationConsumer()override{return [self=shared_from_this()](const ActorPoseEvent& event){
            switch(event.operation){
            case ActorPoseOperation::select:self->events.push_back("select");if(event.interpolator==ActorPoseInterpolator::target)self->clock=0;break;
            case ActorPoseOperation::set_time:self->events.push_back("time");self->clock=event.value;break;
            case ActorPoseOperation::add_time:self->events.push_back("advance");self->clock+=event.value;break;
            case ActorPoseOperation::blend:break;
            case ActorPoseOperation::update_matrices:{self->events.push_back("pose");auto m=self->model;m[12]=42+self->clock;return ActorPoseResult{{m},self->clock};}
            }
            return ActorPoseResult{{},self->clock};
        };}
        void SetRoot(std::array<float,3>,std::array<float,3>,float value,bool)override{scale=value;++roots;events.push_back("root");}
        void SetMaterialColor(std::uint32_t value)override{material_color=value;}
        const Matrix& Model()const override{return model;}
        void EnterWorld()override{Check(!entered);if(fail_enter)throw std::logic_error("controlled world entry failure");entered=true;handle.value=++entries;membership.push_back(true);events.push_back("enter");}
        void LeaveWorld()override{entered=false;handle={};membership.push_back(false);events.push_back("leave");}
        SceneWorldActorHandle WorldHandle()const override{return handle;}
        void SetFrustumCallbacks(bool enabled)override{frustum_bindings.push_back(enabled);}
    };
    auto source=Fixture(-1);auto map=Minimap();auto resource=std::make_shared<Resource>();
    {
        SceneObjects objects(source,map,Read,nullptr,[&](std::size_t index,const SceneObjectState& state){Check(index==0&&state.actor==0&&state.type==6);return resource;});
        Check(resource->events==std::vector<std::string>{"select","time","pose","root","enter"});
        Check(resource->scale==2&&resource->roots==1&&resource->entered);
        std::vector<Vertex> vertices;std::vector<Matrix> frames;const auto events=resource->events.size();
        objects.Sample(0,vertices,&frames);objects.SampleFrames(0,frames);Check(resource->events.size()==events&&vertices[0].position[0]==43);
        objects.Advance(.5f);objects.Sample(0,vertices);Check(vertices[0].position[0]==43.5f&&resource->roots==1);
        const auto first=resource->handle;Check(objects.SetVisible("entry",true)&&resource->handle!=first);
        Check(objects.SetVisible("entry",false)&&objects.SetVisible("entry",true));
        Check(resource->membership==std::vector<bool>{true,false,true,false,false,true});
        Check(objects.IsVisible("entry")&&resource->clock==.5f&&resource->roots==1);
        Check(!objects.StartScriptObjectBlend({1,1},"entry",1.f,false,true));
        Check(objects.IsVisible("entry") && resource->material_color==0x00ffffffu);
        objects.Advance(.5f);
        Check(resource->material_color==0x7fffffffu);
        objects.Advance(.5f);
        Check(resource->material_color==0xffffffffu);
        Check(objects.StartScriptObjectBlend({1,2},"entry",1.f,true,false));
        objects.Advance(.5f);
        Check(objects.IsVisible("entry") && resource->material_color==0x7fffffffu);
        Check(objects.CancelScriptObjectBlend({1,2}));
        Check(!objects.IsVisible("entry") && resource->material_color==0xffffffffu);
    }
    Check(!resource->entered&&!resource->membership.back());
    // M07/6 bigBoom is a height-unrestricted normal GOB; M09/3 item103
    // is a height-limited machine. Neither requires the minimap skill.
    for(const auto type:{0u,5u}){
        auto hidden=Fixture(-1);auto& gob=hidden.catalog.gobs[0];
        gob.type=type;hidden.actors[0].gob_type=type;
        gob.flags[0]=0;gob.flags[2]=1;gob.flags[3]=std::bit_cast<std::uint32_t>(60.f);
        auto config=gob.config.Root();
        config.attributes.push_back({"PAL4-GameObject-object-hide",1,std::int32_t{1}});
        config.attributes.push_back({"PAL4_GameObject-object-height-limit",1,std::int32_t(type==5)});
        const auto bytes=pal4::BinaryXmlConfig::Serialize(config);
        Check(bytes && gob.config.Parse(*bytes));
        auto map_hidden=Minimap();auto model=std::make_shared<Resource>();
        SceneObjects owner(hidden,map_hidden,Read,nullptr,[&](auto,const auto&){return model;});
        pal4::PalActorControlState control;control.words[1]=1;
        owner.RevealHidden(control,{0,0,0},20);
        Check(!owner.IsVisible("entry") && !model->entered);
        control.words[1]=2;control.words[19]=1;
        owner.RevealHidden(control,{400,0,0},20);
        Check(!owner.IsVisible("entry"));
        Check(owner.SetResearch("entry",false));
        owner.RevealHidden(control,{0,0,0},20);
        Check(!owner.IsVisible("entry"));
        Check(owner.SetResearch("entry",true));
        owner.RevealHidden(control,{25,-85,27},20);
        Check(owner.IsVisible("entry")==(type==0));
        owner.RevealHidden(control,{39,0,27},20);
        Check(owner.Drawable(0) && owner.InteractionEnabled(0) && model->material_color==0u);
        owner.Advance(.75f);
        owner.RevealHidden(control,{0,0,0},20);
        Check(model->entries==1 && model->material_color==0x80808080u);
        owner.Advance(.8f);
        Check(model->material_color==0xffffffffu && owner.IsVisible("entry"));
        const auto saved=owner.CaptureSaveChildren();
        auto cold_map=Minimap();SceneObjects cold(hidden,cold_map,Read);
        Check(!cold.Drawable(0) && saved.size()==1);
        Check(cold.ApplySavedState("entry",type,saved.front().document));
        Check(cold.Drawable(0) && cold.InteractionEnabled(0));
    }
    {
        auto scene=CollisionFixture();auto sceneMap=Minimap();
        auto native=std::make_shared<Resource>();
        SceneCollision collision;
        SceneObjects objects(scene,sceneMap,Read,nullptr,[&](auto,const auto&){return native;});
        objects.BindMovement(collision,[](auto,auto){return true;});
        native->events.clear();
        objects.Advance(.5f);
        Check(native->events==std::vector<std::string>{"advance","pose"});
        std::array<float,4> upper{40.5f,2,0,1},lower{40.5f,0,0,1};Point3 delta{1.5f,0,0};
        collision.Resolve(upper,lower,delta);
        Check(std::abs(delta[0]-1)<.001f);
        std::vector<Vertex> vertices;std::vector<Matrix> frames;
        objects.Sample(0,vertices,&frames);
        Check(frames.at(0)[12]==42.5f && vertices.at(0).position[0]==43.5f);
        Check(native->events==std::vector<std::string>{"advance","pose"});
    }
    // A real Machine owns its own default playback. The creating scene factory
    // must supply the native consumer before any table/clip selection; a test
    // factory must not synthesize a second external Machine playback.
    {
        auto machine=Fixture(-1);machine.catalog.gobs[0].type=5;machine.actors[0].gob_type=5;
        auto machine_map=Minimap();auto binding=std::make_shared<Resource>();bool supplied=false;
        SceneObjects owner(machine,machine_map,[&](auto directory,auto member){Check(supplied);return Read(directory,member);},nullptr,
            [&](std::size_t index,const SceneObjectState& state){Check(index==0&&state.type==5);supplied=true;return binding;});
        Check(owner.Playback(0)&&owner.Playback(0)->Action()=="Z"&&owner.Playback(0)->Time()==0);
        Check(owner.Drawable(0));
        Check(binding->events==std::vector<std::string>{"select","time","pose","root","enter"});
        const auto before=binding->events;std::vector<Matrix> pose;owner.SampleFrames(0,pose);
        std::ostringstream report;owner.Playback(0)->WriteReport(report,false);Check(report.str().find("\"paused\":true")!=std::string::npos);
        owner.Advance(.25f);Check(owner.Playback(0)->Time()==0&&binding->events==before);
    }
    // A used Machine can save configured action metadata absent from its model's
    // TAB. Native restoration keeps the already selected default and seeks it
    // to its end, without changing the saved metadata or restocking the object.
    for(const auto* saved_action:{"OM08","A"}){
        auto machine=Fixture(-1);auto& gob=machine.catalog.gobs[0];
        gob.type=5;machine.actors[0].gob_type=5;
        auto config=gob.config.Root();
        config.attributes.push_back({"PAL4-GameObject-object-store",1,std::int32_t{1}});
        const auto config_bytes=pal4::BinaryXmlConfig::Serialize(config);
        Check(config_bytes && gob.config.Parse(*config_bytes));
        auto machine_map=Minimap();SceneObjects owner(machine,machine_map,Read);
        Check(owner.Playback(0)->Action()=="Z" && owner.Playback(0)->Time()==0);
        pal4::BinaryXmlNode saved;saved.name="soGOBMachine";
        saved.attributes={{"valName",3,std::string("entry")},{"valVisible",1,std::int32_t{1}},
            {"researchNum",1,std::int32_t{0}},{"valHasTouched",1,std::int32_t{1}},
            {"valHasDoAction",1,std::int32_t{1}},{"valNeedSetAction",1,std::int32_t{1}},
            {"valActionName",3,std::string(saved_action)}};
        const auto bytes=pal4::BinaryXmlConfig::Serialize(saved);
        pal4::BinaryXmlConfig snapshot;
        Check(bytes && snapshot.Parse(*bytes) && owner.ApplySavedState("entry",5,snapshot));
        const bool missing=std::string_view(saved_action)=="OM08";
        Check(owner.Playback(0)->Action()==(missing?"Z":"A"));
        Check(owner.Playback(0)->Time()==2 && owner.States()[0].uses==0);
        owner.Advance(.25f);
        Check(owner.Playback(0)->Time()==2);
        std::vector<Vertex> pose;owner.Sample(0,pose);
        Check(pose.at(0).position[0]==(missing?3:13));
        const auto restored=owner.CaptureSaveChildren();
        Check(restored.size()==1);
        const auto* action=restored[0].document.Root().FindAttribute("valActionName");
        Check(action && std::get<std::string>(action->value)==saved_action);
    }
    // Only the chest backed against the M20 sword wall keeps its initial
    // footprint. A second placement of the same model must follow its clip.
    for(const bool trapped:{false,true}){
        auto scene=CollisionFixture();
        scene.description.world="M20";scene.description.scene="1";
        auto& gob=scene.catalog.gobs[0];
        gob.type=5;gob.model="OM10";gob.name=trapped?"item101":"item102";
        scene.actors[0].gob_type=5;scene.actors[0].name=gob.name;
        auto local_map=Minimap();SceneCollision collision;
        SceneObjects owner(scene,local_map,[](auto,auto member)->std::optional<std::vector<std::uint8_t>>{
            if(member=="OM10.tab")return Bytes("{first$Z.anm}\n");
            return {};
        });
        const auto bind=[&]{owner.BindMovement(collision,[](auto,auto){return true;});};
        const auto blocked=[&]{
            std::array<float,4> upper{-1,2,-1,1},lower{-1,0,-1,1};
            Point3 delta{2,0,0};collision.Resolve(upper,lower,delta);
            return delta[0]==0;
        };
        bind();Check(blocked());
        pal4::BinaryXmlNode saved;saved.name="soGOBMachine";
        saved.attributes={{"valName",3,gob.name},{"valVisible",1,std::int32_t{1}},
            {"researchNum",1,std::int32_t{0}},{"valHasTouched",1,std::int32_t{1}},
            {"valHasDoAction",1,std::int32_t{1}},{"valNeedSetAction",1,std::int32_t{1}},
            {"valActionName",3,std::string("OM08")}};
        const auto bytes=pal4::BinaryXmlConfig::Serialize(saved);
        pal4::BinaryXmlConfig snapshot;
        Check(bytes && snapshot.Parse(*bytes) && owner.ApplySavedState(gob.name,5,snapshot));
        owner.Advance(.25f);
        Check(owner.Playback(0)->Time()==2 && owner.States()[0].uses==0);
        Check(blocked()==trapped);
        owner.UnbindMovement();bind();Check(blocked()==trapped);
    }
    auto second=source.catalog.gobs.front();second.name="second";source.catalog.gobs.push_back(second);
    auto actor=source.actors.front();actor.name="second";source.actors.push_back(actor);
    auto first=std::make_shared<Resource>(),failed=std::make_shared<Resource>();failed->fail_enter=true;
    bool rejected=false;try{SceneObjects interrupted(source,map,Read,nullptr,[&](std::size_t index,const SceneObjectState&){return index?failed:first;});}catch(const std::logic_error&){rejected=true;}
    Check(rejected&&!first->entered&&!failed->entered&&first->membership==std::vector<bool>{true,false});
    // The shared Action configuration owns its post-load pause flag even when
    // final visibility is hidden and does not dispatch another flag change.
    for(bool play:{false,true}){auto hidden=Fixture(-1,false,play);hidden.catalog.gobs[0].flags[0]=0;auto hidden_map=Minimap();SceneObjects object(hidden,hidden_map,Read);object.Advance(.5f);Check(object.Playback(0)->Time()==(play?.5f:0));}
}
void SceneSound(){
    ArenaResources arena;SceneGob gob;gob.name="sound";gob.type=3;gob.flags[2]=1;gob.flags[3]=std::bit_cast<unsigned>(100.f);
    pal4::BinaryXmlNode root;root.name="PAL4-GameObject-Parameters";pal4::BinaryXmlNode node;node.name="PAL4-GameObject-sound";
    node.attributes.push_back({"PAL4-GameObject-sound-name",3,std::string("wind")});root.children.push_back(node);
    const auto xml=pal4::BinaryXmlConfig::Serialize(root);Check(xml && gob.config.Parse(*xml));arena.catalog.gobs.push_back(std::move(gob));
    auto minimap=Minimap();SceneObjects scene(arena,minimap,[](auto,auto)->std::optional<std::vector<std::uint8_t>>{return {};});
    bool rejected=false;try{scene.SetSceneSoundActivity(true);}catch(const std::logic_error&){rejected=true;}Check(rejected);
    Sound3dServices sounds(7,[](std::string_view){return std::vector<std::uint8_t>{'R','I','F','F',38,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,1,0,1,0,0x40,0x1f,0,0,0x40,0x1f,0,0,1,0,8,0,'d','a','t','a',2,0,0,0,0,0};});
    unsigned moved{},updated{};GameplayCrtRandom random;
    scene.BindSceneSounds({sounds,random,[]{},[]{return Point3{0,0,0};},[]{return 100u;},[](Point3 p){return std::sqrt(p[0]*p[0]+p[1]*p[1]+p[2]*p[2]);},
        [&](std::size_t,Point3,std::uint32_t){++moved;},[&](std::size_t,float){++updated;return 1u;}});
    scene.SetSceneSoundActivity(true);scene.Advance(.1f);
    auto play=sounds.TakeCommand();Check(play && play->kind==Sound3dCommandKind::play && play->member=="wind.wav" && moved==1 && updated==1);
    Check(random.Snapshot().seeds==1 && random.Snapshot().draws==1 && random.Snapshot().seed==100);
    scene.SetSceneSoundActivity(false);auto paused=sounds.TakeCommand();Check(paused && paused->kind==Sound3dCommandKind::suspend && paused->handle==play->handle);
    scene.SetSceneSoundActivity(true);auto resumed=sounds.TakeCommand();Check(resumed && resumed->kind==Sound3dCommandKind::resume && resumed->handle==play->handle);
    scene.UnbindSceneSounds();auto stop=sounds.TakeCommand();Check(stop && stop->kind==Sound3dCommandKind::stop && stop->handle==play->handle);
    std::uint32_t owned_handle{};bool backend=true;
    {
        SceneObjects owned(arena,minimap,[](auto,auto)->std::optional<std::vector<std::uint8_t>>{return {};});
        owned.BindSceneSounds({sounds,random,[&]{if(!backend)throw std::logic_error("backend lost");},[]{return Point3{0,0,0};},[]{return 100u;},
            [](Point3 p){return std::sqrt(p[0]*p[0]+p[1]*p[1]+p[2]*p[2]);},
            [](std::size_t,Point3,std::uint32_t){},[](std::size_t,float){return 1u;}});
        owned.SetSceneSoundActivity(true);owned.Advance(.1f);
        const auto started=sounds.TakeCommand();Check(started && started->kind==Sound3dCommandKind::play);owned_handle=started->handle;
        backend=false;
    }
    stop=sounds.TakeCommand();Check(stop && stop->kind==Sound3dCommandKind::stop && stop->handle==owned_handle && !sounds.Exists(owned_handle));
}
void InteractionController() {
    auto arena=CollisionFixture();auto& gob=arena.catalog.gobs[0];gob.type=0;gob.flags[2]=1;
    gob.flags[3]=std::bit_cast<unsigned>(20.f);gob.script="TakeBow";arena.actors[0].gob_type=0;
    SceneNpc npc;npc.name="NPC";npc.resource="TEST";npc.script="Talk";npc.flags={1,1,std::bit_cast<unsigned>(20.f)};
    arena.catalog.npcs.push_back(npc);auto model=arena.actors[0];model.name="NPC";model.gob_type.reset();
    arena.actors.push_back(std::move(model));
    arena.collision.floor.push_back({{Point3{0,0,10},Point3{-10,0,-10},Point3{10,0,-10}},0,0,0});
    arena.description.event_collision_cache=true;SceneEvent event;event.name="machine";event.effect_type=5;event.script="Rest";event.clump={1};
    event.properties.push_back({});arena.catalog.events.push_back(event);arena.event_collisions.emplace_back(ObjectCollisionGeometry{});
    struct Scripts:ISceneEventScripts {
        std::vector<std::string> entries;
        bool Contains(std::string_view,std::string_view) override{return false;}
        void LoadWorld(std::string_view world) override{Check(world=="Q01");}
        std::int32_t Push(std::string_view world,std::string_view entry) override{Check(world=="Q01");entries.emplace_back(entry);return 0;}
    } scripts;
    struct Hints:pal4::IActorControlGameEventRuntime {
        unsigned windows{},shown{},sounds{};
        std::uint32_t CreateHintWindow() override{++windows;return 1;}
        std::optional<std::string> TriggerText(std::uint32_t key) override{Check(key==0x109);return "original hint";}
        void InitializeHintWindow(std::uint32_t window,std::string_view text,float x,float y,float opacity,std::uint32_t zero,std::uint32_t one) override{
            Check(window==1 && text=="original hint" && x==.5f && y==.15f && opacity==1 && zero==0 && one==1);++shown;
        }
        void PlayHintSound(std::string_view path,std::uint32_t repeat) override{Check(path==pal4::PalActorControlGameEvent::kSoundPath && repeat==1);++sounds;}
    } hints;
    auto map=Minimap();SceneObjects objects(arena,map,Read);
    SceneNpcs npcs(arena,[](auto)->std::optional<std::vector<std::uint8_t>>{return {};});
    SceneCollision collision;SceneEvents events(arena,collision,scripts);events.ActivateAll();
    ActorController controller;controller.Initialize(800,600,[&]{return arena.actors[0].actor;});controller.SelectActor(0,1);
    const auto& state=controller.OriginalState();
    SceneInteraction control(arena,npcs,objects,events,scripts,hints,controller,[](auto,auto){return true;});
    auto step=[&](bool pressed,bool blocked=false,unsigned actor=0){return control.Advance(pressed,blocked,{0,0,0},1,1,actor,PlayerRoster::ActorIdentityValue(actor));};
    // The prompt must not latch the action, advance a script or consume a pickup.
    Check(control.Preview({0,0,0},1,0)==InteractionHint::talk);
    Check(control.Preview({200,0,0},1,0)==InteractionHint::generic);
    Check(!state.words[20] && !state.words[21] && !state.words[22] && scripts.entries.empty());
    Check(step(true) && scripts.entries==std::vector<std::string>{"void Talk()"});
    Check(state.words[20]!=0 && step(true) && scripts.entries.size()==1);Check(step(false));Check(state.words[20]==0);
    Check(npcs.SetVisible("NPC",false));
    Check(control.Preview({0,0,0},1,0)==InteractionHint::generic);
    Check(step(true) && scripts.entries.back()=="void TakeBow()" && scripts.entries.size()==2);
    Check(step(false));
    Check(!step(true,true) && scripts.entries.size()==2);
    Check(!step(true) && scripts.entries.size()==2); // 模态关闭时仍按住，不产生新按下沿。
    (void)step(false);Check(objects.SetVisible("entry",false));
    const auto machine_handled=step(true);
    Check(machine_handled && scripts.entries.back()=="void Rest()" && scripts.entries.size()==3);
    Check(step(true) && scripts.entries.size()==3);Check(step(false));
    control.Reset();Check(!step(false));
    std::ostringstream report;control.WriteReport(report);Check(report.str().find("\"targets\":[0,0,0]")!=std::string::npos);
    // 错误角色只能显示原提示，不能绕过门控执行普通物件。
    pal4::BinaryXmlNode root;root.name="PAL4-GameObject-Parameters";
    root.attributes={{"PAL4-GameObject-object-validfor",1,std::int32_t{1}}};
    const auto config=pal4::BinaryXmlConfig::Serialize(root);Check(config && arena.catalog.gobs[0].config.Parse(*config));
    pal4::PalActorControlState gate_state{};gate_state.words[1]=1;
    SceneObjects restricted(arena,map,Read);SceneInteraction gate(arena,npcs,restricted,events,scripts,hints,gate_state,[](auto,auto){return true;});
    Check(gate.Advance(true,false,{0,0,0},1,1,0,PlayerRoster::ActorIdentityValue(0)) && hints.shown==1 && hints.sounds==1 && scripts.entries.size()==3);
    (void)gate.Advance(false,false,{0,0,0},1,1,0,PlayerRoster::ActorIdentityValue(0));gate_state.words[1]=2;
    Check(gate.Advance(true,false,{0,0,0},1,1,1,PlayerRoster::ActorIdentityValue(1)) && hints.shown==1 && scripts.entries.size()==4 && scripts.entries.back()=="void TakeBow()");
    bool mismatch=false;try{(void)gate.Advance(false,false,{0,0,0},1,1,1,PlayerRoster::ActorIdentityValue(0));}catch(const std::logic_error&){mismatch=true;}Check(mismatch);
}

void MarkerObject() {
    auto arena=CollisionFixture();auto& gob=arena.catalog.gobs[0];gob.type=9;gob.name="mark1";
    gob.flags[0]=1;gob.flags[2]=0;arena.actors[0].name=gob.name;arena.actors[0].gob_type=9;
    pal4::BinaryXmlNode root;root.name="PAL4-GameObject-Parameters";
    root.attributes.push_back({"PAL4-GameObject-object-marker",1,std::int32_t{7}});
    root.attributes.push_back({"PAL4-GameObject-object-hint",1,std::int32_t{4}});
    root.attributes.push_back({"PAL4-GameObject-object-store",2,1.f});
    const auto xml=pal4::BinaryXmlConfig::Serialize(root);Check(xml && gob.config.Parse(*xml));
    const auto layers=[] {std::vector<std::uint8_t> out;const auto word=[&](std::uint32_t v){for(int i=0;i<4;++i)out.push_back(std::uint8_t(v>>(8*i)));};
        word(1);word(2);for(float v:{0.f,0.f,0.f,10.f,0.f,-20.f})word(std::bit_cast<std::uint32_t>(v));return out;}();
    const std::string png="89504e470d0a1a0a0000000d4948445200000040000000400806000000aa6971de000000ac49444154789ce5ce210100000803b0272113711e9f181388f965b6f98c07341ed07840e3018d07341ed07840e3018d07341ed07840e3018d07341ed07840e3018d07341ed07840e3018d07341ed07840e3018d07341ed07840e3018d07341ed07840e3018d07341ed07840e3018d07341ed07840e3018d07341ed07840e3018d07341ed07840e3018d07341ed07840e3018d07341ed07840e3018d07341ed07840e3018d07341ed0a203da01e0d860d363ce320c0000000049454e44ae426082";
    std::vector<std::uint8_t> image;for(std::size_t i=0;i<png.size();i+=2)image.push_back(std::uint8_t(std::stoul(png.substr(i,2),nullptr,16)));
    SceneMinimap map("Q01","N01",[&](std::string_view name)->std::optional<std::vector<std::uint8_t>>{
        if(name=="Q01\\N01\\MiniMap.df")return layers;if(name=="Q01\\N01\\MiniMap_0.png")return image;return {};});
    SceneObjects objects(arena,map,Read);
    const auto& state=objects.States()[0];Check(state.type==9 && state.visible==1 && state.active==0 && state.marker==7);
    Check(GobUsesAtomicDistance(state.type));
    DistanceOptimization distance_engine;
    AtomicDistanceInstance marker_distance(arena.actors[*state.actor].actor,distance_engine);
    Check(!objects.Drawable(0) && !objects.FindInteraction({0,0,0},1));
    Check(map.Icons().size()==1 && map.Icons()[0].name=="mark1");
    SceneCollision collision;objects.BindMovement(collision,[&](std::size_t,std::size_t atomic){return marker_distance.CollisionAllowed(atomic);});
    Check(objects.States()[0].movement_shapes==0 && !objects.States()[0].world_attached);
    const auto saved=objects.CaptureSaveChildren();Check(saved.size()==1 && saved[0].id==9 && saved[0].document.Root().name=="soGOBMarker");
}

void LocalFloatSnapshot() {
    auto arena=CollisionFixture();auto& gob=arena.catalog.gobs[0];gob.type=2;arena.actors[0].gob_type=2;
    auto root=gob.config.Root();root.children.clear();
    root.attributes.push_back({"PAL4-GameObject-object-store",2,1.f});
    pal4::BinaryXmlNode config;config.name="PAL4_GAMEOBJECT_float";
    config.attributes.push_back({"PAL4_GAMEOBJECT_float_touch_type",1,std::int32_t{0}});
    root.children.push_back(config);const auto xml=pal4::BinaryXmlConfig::Serialize(root);
    Check(xml && gob.config.Parse(*xml));
    auto map=Minimap();SceneObjects objects(arena,map,Read);
    const auto saved=objects.CaptureSaveChildren();
    Check(saved.size()==1 && saved[0].id==2 && saved[0].document.Root().name=="soGOBLocalFloat");
    Check(objects.ApplySavedState("entry",2,saved[0].document));
    const auto replay=objects.CaptureSaveChildren();
    Check(replay.size()==1 && pal4::BinaryXmlConfig::Serialize(replay[0].document.Root())==pal4::BinaryXmlConfig::Serialize(saved[0].document.Root()));

    // M14/3 trans02 and trans08 are initially hidden in the map but visible
    // in a save made after the switches have been pressed.
    auto scene=arena;scene.catalog.gobs[0].flags[0]=0;
    auto reloadMap=Minimap();SceneCollision collision;SceneObjects reload(scene,reloadMap,Read);
    reload.BindMovement(collision,[](auto,auto){return true;});
    const auto off=reload.CaptureSaveChildren();
    Check(off.size()==1 && !reload.Drawable(0));
    const auto& platform=reload.States()[0];
    for(int repeat=0;repeat<2;++repeat){
        Check(reload.ApplySavedState("entry",2,saved[0].document));
        Check(reload.Drawable(0) && platform.world_attached && platform.movement_registered && platform.camera_registered);
    }
    Check(reload.ApplySavedState("entry",2,off[0].document));
    Check(!reload.Drawable(0) && !platform.world_attached && !platform.movement_registered && !platform.camera_registered);
}

void ObjectConfigurationReset() {
    auto arena=CollisionFixture();auto& gob=arena.catalog.gobs[0];
    gob.type=0;gob.flags[2]=1;gob.flags[3]=std::bit_cast<unsigned>(20.f);
    gob.script="TakeBow";arena.actors[0].gob_type=0;
    auto minimap=Minimap();SceneObjects objects(arena,minimap,Read);
    struct Scripts final:ISceneEventScripts {
        bool Contains(std::string_view,std::string_view) override{return false;}
        void LoadWorld(std::string_view) override{}
        std::int32_t Push(std::string_view,std::string_view) override{return 0;}
    } scripts;
    Check(objects.States()[0].uses==3);
    Check(objects.Interact(0,scripts) && objects.States()[0].uses==2);
    Check(objects.Interact(0,scripts) && objects.States()[0].uses==1);
    Check(objects.Interact(0,scripts) && objects.States()[0].uses==0);
    Check(objects.ResetConfiguration("entry") && objects.States()[0].uses==3);
    Check(!objects.ResetConfiguration("missing"));

    // The wine loop uses separate reset and show callbacks. Reset alone must
    // restock a used Obstacle without recreating its model or showing it.
    {
        auto obstacle_arena=CollisionFixture(0);auto& entry=obstacle_arena.catalog.gobs[0];
        entry.type=10;entry.flags[2]=1;entry.script="WinePicked";entry.position={7,2,5};
        obstacle_arena.actors[0].gob_type=10;
        auto parameters=entry.config.Root();parameters.children.clear();
        pal4::BinaryXmlNode obstacle;obstacle.name="PAL4_GameObject-obstacle";
        obstacle.attributes={{"CSTR_GAMEOBJECT_obstacle_launch_tMin",2,.5f},
                             {"CSTR_GAMEOBJECT_obstacle_launch_tMax",2,1.f}};
        parameters.children.push_back(std::move(obstacle));
        pal4::BinaryXmlNode root;root.name="PAL4-GameObject";root.children.push_back(std::move(parameters));
        const auto bytes=pal4::BinaryXmlConfig::Serialize(root);Check(bytes && entry.config.Parse(*bytes));
        PropertyCatalog properties;Inventory inventory(properties);
        EquipmentCatalog catalog;EquipmentInventory equipment(catalog);PickupConditions conditions;
        MachineRewardServices reward{[](auto){return false;},[](auto){return false;},[](auto)->std::string_view{return {};},
            [](auto)->std::string_view{return {};},[](auto)->std::string_view{return {};},[](auto){},
            []{return 1u;},[](auto,auto,float,float,float,bool,bool){},[](auto){return false;},{}};
        SceneMachineBindings bindings{inventory,equipment,conditions,reward,[](auto){}};
        unsigned draws{},picked{};
        bindings.random_wait=[&](float lo,float hi){Check(lo==.5f && hi==1.f);++draws;return lo;};
        bindings.obstacle_damage=[](float){throw std::logic_error("unexpected test Obstacle damage");};
        bindings.script.contains=[](std::string_view){return false;};
        bindings.script.push=[&](std::string_view event){Check(event=="WinePicked");++picked;return true;};
        auto map=Minimap();
        constexpr auto callback=0x100000u+pal4::GobObstacle::kHelperOffset;
        SceneObjects* owner{};
        SceneCollision collision([&](auto resource,bool entering,auto){
            Check(owner && resource==callback && owner->DispatchObstacleCollision(resource,entering));
        });
        SceneObjects wine(obstacle_arena,map,Read,nullptr,{},bindings);owner=&wine;
        wine.BindMovement(collision,[](auto,auto){return true;});
        const auto original=wine.States()[0];
        const auto move_into_wine=[&]{
            // Atomic 0 is the x=7 plane after the retained object transform.
            // Query mode 0 reaches the original event branch instead of the
            // hard-block early return. The query ends inside the proxy radius.
            std::array<float,4> upper{5,4,5,1},lower{5,2,5,1};
            Point3 movement{1.5f,0,0};collision.Resolve(upper,lower,movement);
        };
        Check(draws==1 && original.uses==3 && original.movement_shapes==2);
        move_into_wine();
        Check(picked==1 && wine.States()[0].uses<3);
        Check(wine.ResetConfiguration("entry") && draws==2 && wine.States()[0].uses==3);
        Check(wine.States()[0].position==original.position && wine.States()[0].movement_shapes==2 &&
              wine.States()[0].world_attached && wine.States()[0].render_bound);
        Check(wine.SetVisible("entry",false) && wine.ResetConfiguration("entry"));
        Check(!wine.IsVisible("entry") && wine.States()[0].movement_shapes==0);
        std::ostringstream position_trace;GameServices position_services(position_trace);
        position_services.set_object_position=[&](std::string_view name,Point3 position){
            Check(wine.SetScriptObjectPosition(name,position));
        };
        const ScriptCall place_hidden{176,61005,{std::string("entry"),7.f,12.f,5.f}};
        Check(!position_services.Invoke({{},place_hidden}).suspend);
        Check(wine.States()[0].position==Point3{7,12,5} && !wine.IsVisible("entry") && wine.States()[0].movement_shapes==0);
        Check(!wine.SetScriptObjectPosition("missing",{1,2,3}));
        Check(!wine.StartScriptObjectMovement({3,1},"entry",5.f,{7,2,5},true));
        Check(wine.SetVisible("entry",true) && wine.States()[0].movement_shapes==2);
        move_into_wine();
        Check(picked==2 && wine.States()[0].uses<3);
        Check(!wine.StartScriptObjectMovement({3,2},"entry",2.f,{7,2,5},false));
        wine.Advance(1.f);
        const auto caught=wine.States()[0].position;
        Check(caught==Point3{7,7,5});
        Check(wine.SetVisible("entry",false));
        wine.Advance(1.f);Check(wine.States()[0].position==caught);
        Check(wine.SetVisible("entry",true));
        wine.Advance(1.f);Check(wine.States()[0].position==caught);
    }

    auto sound_arena=CollisionFixture();
    sound_arena.catalog.gobs[0].type=3;
    sound_arena.actors[0].gob_type=3;
    auto sound_map=Minimap();SceneObjects sound(sound_arena,sound_map,Read);
    Check(sound.ResetConfiguration("entry"));

    auto action_arena=Fixture();auto action_map=Minimap();
    SceneObjects action(action_arena,action_map,Read);
    bool unsupported=false;
    try{(void)action.ResetConfiguration("entry");}
    catch(const std::logic_error&){unsupported=true;}
    Check(unsupported);

    std::ostringstream trace;GameServices game(trace);
    game.reset_object=[&](std::string_view name){(void)objects.ResetConfiguration(name);};
    ScriptGlobals globals{};ScriptStack stack(globals);
    stack.Compile("gob_reset","void Reset(){giGOBReset(\"entry\");}");
    Check(objects.Interact(0,scripts) && objects.States()[0].uses==2);
    Check(stack.Push("gob_reset","void Reset()",game).has_value());
    Check(stack.Tick(0)==ScriptState::finished && objects.States()[0].uses==3);
    ScriptStack missing_stack(globals);
    missing_stack.Compile("gob_reset_missing","void Reset(){giGOBReset(\"missing\");}");
    Check(missing_stack.Push("gob_reset_missing","void Reset()",game).has_value());
    Check(missing_stack.Tick(0)==ScriptState::finished);
}

void ObstacleNamedLaunch(){
    auto arena=CollisionFixture(0);
    auto source=arena.catalog.gobs.front();
    source.type=10;
    source.name="launcher";
    source.position={7,2,5};
    source.flags[3]=std::bit_cast<unsigned>(30.f);
    auto projectile=source;
    projectile.name="projectile";
    projectile.position={-100,2,5};
    projectile.flags[0]=0;
    const auto configure=[](SceneGob& gob,std::vector<pal4::BinaryXmlAttribute> attributes){
        auto parameters=gob.config.Root();
        parameters.children.clear();
        pal4::BinaryXmlNode section{"PAL4_GameObject-obstacle",std::move(attributes),{}};
        parameters.children.push_back(std::move(section));
        pal4::BinaryXmlNode root;
        root.name="PAL4-GameObject";
        root.children.push_back(std::move(parameters));
        const auto bytes=pal4::BinaryXmlConfig::Serialize(root);
        Check(bytes && gob.config.Parse(*bytes));
    };
    configure(source,{{"CSTR_GAMEOBJECT_obstacle_launch_name",3,std::string("projectile")},
        {"CSTR_GAMEOBJECT_obstacle_launch_tMin",2,1.f},{"CSTR_GAMEOBJECT_obstacle_launch_tMax",2,1.f}});
    configure(projectile,{{"PAL4_GameObject-obstacle_thrust",2,30.f},
        {"PAL4_GAMEOBJECT_obstacle_applyDirect",1,std::int32_t{1}},
        {"PAL4_GameObject-obstacle_selfvisible",1,std::int32_t{0}},
        {"PAL4_GameObject-obstacle_effType",1,std::int32_t{1}},
        {"PAL4_GameObject-obstacle_effHurt",2,2.f}});
    arena.catalog.gobs={source,projectile};
    auto actor=arena.actors.front();
    actor.name=source.name;
    actor.gob_type=10;
    arena.actors={actor,actor};
    arena.actors.back().name=projectile.name;
    PropertyCatalog properties;
    Inventory inventory(properties);
    EquipmentCatalog catalog;
    EquipmentInventory equipment(catalog);
    PickupConditions conditions;
    MachineRewardServices rewards{[](auto){return false;},[](auto){return false;},[](auto)->std::string_view{return {};},
        [](auto)->std::string_view{return {};},[](auto)->std::string_view{return {};},[](auto){},
        []{return 1u;},[](auto,auto,float,float,float,bool,bool){},[](auto){return false;},{}};
    SceneMachineBindings bindings{inventory,equipment,conditions,rewards,[](auto){}};
    unsigned forces{};
    float damage{};
    bindings.random_wait=[](float low,float){return low;};
    bindings.obstacle_damage=[&](float value){damage+=value;};
    bindings.obstacle_actor=[] {return SceneObstacleActor{{13,2,5},20.f,2.f};};
    bindings.obstacle_force=[&](Point3 displacement,float elapsed){
        Check(displacement[2]>0.f && elapsed>0.f);
        ++forces;
    };
    auto map=Minimap();
    SceneObjects objects(arena,map,Read,nullptr,{},bindings);
    Check(!objects.IsVisible("projectile"));
    objects.Advance(.25f);
    Check(!objects.IsVisible("projectile") && !forces);
    objects.Advance(.75f);
    Check(objects.IsVisible("projectile") && objects.States()[1].position==source.position);
    Check(forces==1 && damage==2.f);
    objects.Advance(.125f);
    Check(forces==2 && damage==2.f);
}

void ObjectTimedScale(){
    auto arena=CollisionFixture();
    arena.catalog.gobs[0].type=0;arena.actors[0].gob_type=0;
    auto map=Minimap();SceneCollision collision;SceneObjects objects(arena,map,Read);
    objects.BindMovement(collision,[](auto,auto){return true;});
    Check(!objects.Playback(0) && objects.States()[0].scale==2);
    Check(!objects.StartScriptObjectScale({1,1},"missing",4,2,true));
    Check(!objects.StartScriptObjectScale({1,2},"entry",4,0,true));
    // Static visible objects are valid; the positive-duration request owns
    // an external wait and a cancelled token must stop future interpolation.
    Check(objects.StartScriptObjectScale({1,3},"entry",4,2,true));
    objects.Advance(1);
    Check(objects.States()[0].scale==3 && objects.States()[0].movement_shapes==2);
    Check(objects.CancelScriptObjectScale({1,3}));
    objects.Advance(1);Check(objects.States()[0].scale==3);
    Check(!objects.StartScriptObjectScale({1,4},"entry",1,1,false));
    objects.Advance(2);Check(objects.States()[0].scale==1);
    Check(objects.SetVisible("entry",false));
    Check(!objects.StartScriptObjectScale({1,5},"entry",5,1,true));
    objects.Advance(2);Check(objects.States()[0].scale==1);
}

void ClimbInteraction(){
    auto arena=CollisionFixture();auto& gob=arena.catalog.gobs[0];gob.type=4;gob.flags[2]=1;gob.flags[3]=std::bit_cast<unsigned>(20.f);arena.actors[0].gob_type=4;
    arena.description.event_collision_cache=true;
    pal4::BinaryXmlNode root;root.name="PAL4-GameObject-Parameters";pal4::BinaryXmlNode climb;climb.name="PAL4_GameObject-climb";
    climb.attributes={{"PAL4_GameObject-climb-posXA",2,0.f},{"PAL4_GameObject-climb-posYA",2,0.f},{"PAL4_GameObject-climb-posZA",2,0.f},
        {"PAL4_GameObject-climb-posXB",2,0.f},{"PAL4_GameObject-climb-posYB",2,10.f},{"PAL4_GameObject-climb-posZB",2,10.f}};
    root.children.push_back(climb);const auto xml=pal4::BinaryXmlConfig::Serialize(root);Check(xml && gob.config.Parse(*xml));
    struct Scripts final:ISceneEventScripts {bool Contains(std::string_view,std::string_view) override{return false;}
        void LoadWorld(std::string_view) override{} std::int32_t Push(std::string_view,std::string_view) override{throw std::logic_error("unexpected climb script");}} scripts;
    struct Motion final:ISceneClimbMotion {unsigned calls{};Point3 from{},to{};std::uint32_t side{};
        void BeginClimb(Point3 a,Point3 b,float,std::uint32_t s) override{++calls;from=a;to=b;side=s;}} motion;
    struct Hints final:pal4::IActorControlGameEventRuntime {} hints;
    auto map=Minimap();SceneObjects objects(arena,map,Read);objects.BindClimbMotion(motion);
    SceneNpcs npcs(arena,[](auto)->std::optional<std::vector<std::uint8_t>>{return {};});SceneCollision collision;
    pal4::PalActorControlState state{};state.words[1]=1;
    SceneEvents events(arena,collision,scripts);SceneInteraction interaction(arena,npcs,objects,events,scripts,hints,state,[](auto,auto){return true;});
    Check(interaction.Advance(true,false,{0,0,0},1,1,0,PlayerRoster::ActorIdentityValue(0)));
    Check(motion.calls==1 && motion.from==Point3{0,0,0} && motion.to==Point3{0,10,10} && motion.side==1);
    objects.UnbindClimbMotion();
}

}
void SavePointInteraction(){
    auto arena=CollisionFixture();
    auto& gob=arena.catalog.gobs[0];
    gob.type=8;gob.name="save1";gob.position={-285,-195,2050};
    gob.flags={1,0,1,std::bit_cast<std::uint32_t>(60.f)};
    arena.actors[0].gob_type=8;arena.actors[0].name=gob.name;
    pal4::BinaryXmlNode root;root.name="PAL4-GameObject";
    root.attributes={{"PAL4-GameObject-object-hint",1,std::int32_t(6)},
        {"PAL4_GameObject-object-height-limit",1,std::int32_t(1)}};
    pal4::BinaryXmlNode effect;effect.name="PAL4_GameObject-effect";
    effect.attributes={{"PAL4_GameObject-effect-saver",1,std::int32_t(1)}};
    pal4::BinaryXmlNode parameters;parameters.name="PAL4-GameObject-Parameters";
    parameters.children={effect};root.children={parameters};
    const auto xml=pal4::BinaryXmlConfig::Serialize(root);
    Check(xml && gob.config.Parse(*xml));
    auto map=Minimap();SceneObjects objects(arena,map,Read);
    DistanceOptimization engine;
    AtomicDistanceInstance distance(arena.actors[0].actor,engine);
    SceneCollision collision;
    unsigned atomic_queries{};
    objects.BindMovement(collision,[&](std::size_t object,std::size_t atomic){
        Check(object==0);++atomic_queries;
        return distance.CollisionAllowed(atomic);
    });
    Check(objects.PreviewInteraction({-255,-195,2050},30,0)==InteractionHint::save);
    Check(objects.PreviewInteraction({-285,-155,2050},30,0)==InteractionHint::generic);
    Check(!objects.TakeSavePointRequest());
    Check(!objects.FindInteraction({-215,-195,2050},30));
    Check(!objects.FindInteraction({-285,-155,2050},30));
    Check(objects.FindInteraction({-255,-195,2050},30)==0);
    Check(atomic_queries!=0 && objects.States()[0].movement_shapes==0);
    Check(objects.InteractionEvent(0)==-1); // validfor; hint 6 is a separate field.
    struct Scripts final:ISceneEventScripts {
        bool Contains(std::string_view,std::string_view) override{throw std::logic_error("saver queued a script");}
        void LoadWorld(std::string_view) override{throw std::logic_error("saver loaded a script");}
        std::int32_t Push(std::string_view,std::string_view) override{throw std::logic_error("saver ran a script");}
    } scripts;
    Check(objects.InteractAt(0,scripts,{-255,-195,2050}));
    Check(objects.TakeSavePointRequest() && !objects.TakeSavePointRequest());
    Check(objects.SetResearch("save1",false));
    Check(objects.PreviewInteraction({-255,-195,2050},30,0)==InteractionHint::generic);
    Check(!objects.FindInteraction({-255,-195,2050},30));
    Check(!objects.InteractAt(0,scripts,{-255,-195,2050}) && !objects.TakeSavePointRequest());
    objects.UnbindMovement();
}
void OriginalM01CacheRoundTrip(const std::filesystem::path& gameData) {
    std::ifstream stream(gameData/"scenedata.cpk",std::ios::binary);
    if(!stream)throw std::runtime_error("original scenedata.cpk unavailable");
    PackageReader package(stream);
    const auto bytes=package.Read("M01\\1\\GameObjs.gob");
    std::istringstream input(std::string(bytes.begin(),bytes.end()));
    const auto gobs=ReadSceneGobs(input);
    const auto found=std::find_if(gobs.begin(),gobs.end(),[](const auto& gob){return gob.name=="item001";});
    Check(found!=gobs.end() && found->type==7);
    const auto* store=found->config.Root().FindAttribute("PAL4-GameObject-object-store");
    const float storage=store?store->ToFloat(1.f):1.f;
    std::cout<<"M01/1 item001 original store="<<storage<<(store?" explicit":" default")<<'\n';
    Check(storage==1.f);
    auto arena=Fixture();
    auto gob=*found;
    // Preserve original object identity, flags, placement and config. The model
    // here is a CPU fixture: this contract exercises game state, not rendering.
    gob.model="TEST";gob.resource_directory="gamedata\\PALObject\\TEST\\";
    arena.description.world="M01";arena.description.scene="1";arena.catalog.gobs[0]=std::move(gob);
    arena.actors[0].name="item001";arena.actors[0].gob_type=7;
    const auto readScene=[&](std::string_view name)->std::optional<std::vector<std::uint8_t>>{
        if(!package.Find(name))return {};
        return package.Read(name);
    };
    PropertyCatalog properties;properties.emplace(3000,PropertyDefinition{3000,0,"herb"});Inventory inventory(properties);
    EquipmentCatalog catalog;EquipmentInventory equipment(catalog);PickupConditions conditions;unsigned hints=0;
    MachineRewardServices reward{[](auto id){return id==3000;},[](auto){return false;},[](auto)->std::string_view{return "herb";},
        [](auto)->std::string_view{return {};},[](auto)->std::string_view{return "%s %d";},[](auto){},
        []{return 1u;},[&](auto,auto,float,float,float,bool,bool){++hints;},[](auto){return false;},{}};
    SceneMachineBindings bindings{inventory,equipment,conditions,reward,[](auto){}};
    struct Scripts final:ISceneEventScripts {bool Contains(std::string_view,std::string_view)override{return false;}void LoadWorld(std::string_view)override{}std::int32_t Push(std::string_view,std::string_view)override{return 0;}} scripts;
    SceneMinimap map("M01","1",readScene);map.SetSceneType(2);
    SceneObjects objects(arena,map,Read,nullptr,{},bindings);
    Check(objects.States()[0].uses==1 && objects.InteractionEnabled(0));
    Check(objects.Interact(0,scripts) && inventory.Count(3000)==1 && hints==1 && objects.States()[0].uses==0);
    const auto saved=objects.CaptureSaveChildren();Check(saved.size()==1 && saved[0].id==7);
    const auto before=map.CaptureSaveMasks();
    Check(map.RevealAt(objects.States()[0].position));
    const auto explored=map.CaptureSaveMasks();Check(explored.elements!=before.elements);
    SceneMinimap reenteredMap("M01","1",readScene);reenteredMap.SetSceneType(2);
    SceneObjects reentered(arena,reenteredMap,Read,nullptr,{},bindings);
    Check(reentered.ApplySavedState("item001",7,saved[0].document));
    reenteredMap.RestoreSaveSnapshot(explored.header,explored.elements);
    Check(!reentered.InteractionEnabled(0) && reentered.States()[0].uses==0);
    Check(reenteredMap.CaptureSaveMasks().elements==explored.elements);
    Check(!reentered.Interact(0,scripts) && inventory.Count(3000)==1);
    // The timer can reset a collected type-7 pickup after a save is loaded.
    // Base parameters restore uses, while visibility and rewards stay separate.
    std::ostringstream reset_trace;GameServices reset_game(reset_trace);
    reset_game.reset_object=[&](std::string_view name){Check(reentered.ResetConfiguration(name));};
    ScriptGlobals reset_globals{};ScriptStack reset_stack(reset_globals);
    reset_stack.Compile("pickup_reset","void Reset(){giGOBReset(\"item001\");}");
    Check(reset_stack.Push("pickup_reset","void Reset()",reset_game).has_value());
    Check(reset_stack.Tick(0)==ScriptState::finished);
    Check(reentered.States()[0].uses==1 && !reentered.IsVisible("item001") && !reentered.InteractionEnabled(0));
    Check(inventory.Count(3000)==1 && hints==1);
    std::cout<<"original M01 item001 and explored mask owner recreation passed\n";
}

int main(int argc,char** argv){try{if(argc==3 && std::string_view(argv[1])=="--m01-cache-original"){OriginalM01CacheRoundTrip(argv[2]);return 0;}if(argc!=1)throw std::invalid_argument("usage: scene_objects_tests [--m01-cache-original GAME_DATA]");ResourceEvents();SceneSound();InteractionController();MarkerObject();LocalFloatSnapshot();ObjectConfigurationReset();ObstacleNamedLaunch();ObjectTimedScale();ClimbInteraction();SavePointInteraction();
    {
        auto arena=Fixture();auto& gob=arena.catalog.gobs[0];gob.type=7;gob.flags[2]=1;arena.actors[0].gob_type=7;
        arena.description.event_collision_cache=true;
        gob.flags[3]=std::bit_cast<unsigned>(20.f);
        arena.actors[0].actor.render_bindings=CollisionFixture().actors[0].actor.render_bindings;
        pal4::BinaryXmlNode root;root.name="PAL4-GameObject-Parameters";
        root.attributes.push_back({"PAL4-GameObject-object-research-num",2,1.f});
        pal4::BinaryXmlNode item;item.name="PAL4_GameObject-getItem";
        item.attributes={{"PAL4_GameObject-getItem-PropID",1,std::int32_t(3000)}, {"PAL4_GameObject-getItem-EquipID",1,std::int32_t(3500)}, {"PAL4_GameObject-getItem-num",1,std::int32_t(2)}};
        root.children.push_back(item);const auto xml=pal4::BinaryXmlConfig::Serialize(root);Check(xml && gob.config.Parse(*xml));
        PropertyCatalog properties;properties.emplace(3000,PropertyDefinition{3000,0,"herb"});Inventory inventory(properties);
        EquipmentCatalog catalog;EquipmentInventory equipment(catalog);PickupConditions conditions;unsigned hints=0,sounds=0,equipmentQueries=0;
        MachineRewardServices reward{[](auto id){return id==3000;},[&](auto){++equipmentQueries;return false;},[](auto)->std::string_view{return "herb";},
            [](auto)->std::string_view{return {};},[](auto)->std::string_view{return "%s %d";},[&](auto name){Check(name=="gamedata\\PALSound\\WA06.wav");++sounds;},
            []{return 1u;},[&](auto,auto,float,float,float,bool,bool){++hints;},[](auto){return false;},{}};
        SceneMachineBindings bindings{inventory,equipment,conditions,reward,[](auto){}};
        struct PickupResource final:SceneObjectResource {
            Matrix model{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};std::vector<std::uint32_t> colors;bool attached{};
            ActorPoseConsumer AnimationConsumer()override{return {};}
            void SetRoot(std::array<float,3>,std::array<float,3>,float,bool)override{}
            const Matrix& Model()const override{return model;}
            void EnterWorld()override{attached=true;}void LeaveWorld()override{attached=false;}
            SceneWorldActorHandle WorldHandle()const override{return {1};}
            void SetFrustumCallbacks(bool)override{}
            void SetMaterialColor(std::uint32_t color)override{colors.push_back(color);}
        };
        auto resource=std::make_shared<PickupResource>();
        auto map=Minimap();SceneObjects objects(arena,map,Read,nullptr,[&](auto,const auto&){return resource;},bindings);
        struct Scripts final:ISceneEventScripts {bool Contains(std::string_view,std::string_view)override{return false;}void LoadWorld(std::string_view)override{}std::int32_t Push(std::string_view,std::string_view)override{return 0;}} scripts;
        Check(objects.PreviewInteraction({0,0,0},1,0)==InteractionHint::gather);
        Check(!inventory.Count(3000) && !hints && !sounds && objects.States()[0].uses==1);
        SceneNpcs pickupNpcs(arena,[](auto)->std::optional<std::vector<std::uint8_t>>{return {};});
        SceneCollision pickupCollision;SceneEvents pickupEvents(arena,pickupCollision,scripts);
        pal4::PalActorControlState pickupControl{};pickupControl.words[1]=1;
        pal4::IActorControlGameEventRuntime pickupHints;
        SceneInteraction pickup(arena,pickupNpcs,objects,pickupEvents,scripts,pickupHints,pickupControl,[](auto,auto){return true;});
        const auto pickupStep=[&](bool held){return pickup.Advance(held,false,{0,0,0},1,1,0,PlayerRoster::ActorIdentityValue(0));};
        Check(objects.InteractionEnabled(0));Check(pickupStep(true));
        Check(inventory.Count(3000)==2 && hints==1 && sounds==1 && equipmentQueries==0 && objects.States()[0].uses==0);
        Check(pickupControl.words[21]!=0 && pickupStep(true) && inventory.Count(3000)==2);
        Check(pickupStep(false) && pickupControl.words[21]==0);
        Check(!pickupStep(false)); // The following frame must allow free movement.
        Check(objects.PreviewInteraction({0,0,0},1,0)==InteractionHint::generic);
        Check(!objects.Interact(0,scripts));objects.TouchFromScript("entry",0,scripts);Check(inventory.Count(3000)==2 && hints==1 && sounds==1);
        Check(objects.States()[0].disappearance_requested && objects.States()[0].visible);
        // Original GobGetItem snapshot hides an exhausted disappearing pickup
        // even when the fade has not completed at the moment of scene exit.
        const auto duringFade=objects.CaptureSaveChildren();
        Check(duringFade.size()==1 && duringFade[0].id==7);
        auto reloadedResource=std::make_shared<PickupResource>();
        auto fadeMap=Minimap();SceneObjects fadeRestored(arena,fadeMap,Read,nullptr,
            [&](auto,const auto&){return reloadedResource;},bindings);
        Check(reloadedResource->attached);
        Check(fadeRestored.ApplySavedState("entry",7,duringFade[0].document));
        Check(!fadeRestored.States()[0].visible && !fadeRestored.InteractionEnabled(0));
        Check(!reloadedResource->attached && !fadeRestored.States()[0].world_attached &&
              !fadeRestored.States()[0].movement_registered && !fadeRestored.States()[0].render_bound);
        objects.Advance(.5f);Check(objects.States()[0].visible && !resource->colors.empty() && resource->colors.back()==0x80808080u);
        objects.Advance(.5f);Check(objects.States()[0].visible && resource->colors.back()==0u);
        objects.Advance(.001f);Check(!objects.States()[0].visible && !objects.States()[0].disappearance_requested && !resource->attached);
        const auto saved=objects.CaptureSaveChildren();Check(saved.size()==1 && saved[0].id==7);
        auto restoredMap=Minimap();SceneObjects restored(arena,restoredMap,Read,nullptr,{},bindings);
        Check(restored.ApplySavedState("entry",7,saved[0].document) && !restored.InteractionEnabled(0));
        Check(!restored.States()[0].world_attached && !restored.States()[0].movement_registered);
        restored.TouchFromScript("entry",0,scripts);Check(inventory.Count(3000)==2);
    }
    {
        // M17 sockets are initially hidden normal objects, not pickup GOBs.
        auto scene=CollisionFixture();auto& socket=scene.catalog.gobs[0];
        socket.type=0;socket.flags[0]=0;scene.actors[0].gob_type=0;
        auto map=Minimap();SceneObjects live(scene,map,Read);
        const auto off=live.CaptureSaveChildren();
        Check(off.size()==1 && !live.Drawable(0) && live.SetVisible("entry",true));
        const auto on=live.CaptureSaveChildren();
        Check(on.size()==1 && live.Drawable(0));
        auto reloadMap=Minimap();SceneCollision collision;SceneObjects reload(scene,reloadMap,Read);
        reload.BindMovement(collision,[](auto,auto){return true;});
        for(int repeat=0;repeat<2;++repeat){
            Check(reload.ApplySavedState("entry",0,on[0].document));
            Check(reload.Drawable(0) && reload.States()[0].movement_registered && reload.States()[0].camera_registered);
        }
        Check(reload.ApplySavedState("entry",0,off[0].document));
        Check(!reload.Drawable(0) && !reload.States()[0].world_attached &&
              !reload.States()[0].movement_registered && !reload.States()[0].camera_registered);
    }
    const auto table=ReadAnimationTable(Bytes("// comment\n{first$Z.anm}\n{se/*ignored*/cond$A.anm}\n"));
    Check(table.size()==2 && table[0].first=="first" && table[0].second=="Z.anm" && table[1].first=="second");
    auto arena=Fixture();auto map=Minimap();SceneObjects objects(arena,map,Read);
    Check(objects.States().size()==1 && objects.States()[0].scale==2 && objects.States()[0].uses==3 && objects.Drawable(0));
    Check(objects.IsVisible("entry") && !objects.IsVisible("missing"));
    Check(objects.States()[0].movement_registered && objects.States()[0].camera_registered);
    Check(objects.Playback(0)->Action()=="Z" && objects.Playback(0)->Time()==0);objects.Advance(1);Check(objects.Playback(0)->Time()==0);
    Check(!objects.SetVisible("missing",true));Check(objects.SetVisible("entry",false) && !objects.IsVisible("entry"));
    Check(!objects.Drawable(0) && !objects.States()[0].world_attached && !objects.States()[0].movement_registered && !objects.States()[0].camera_registered);
    Check(objects.SetVisible("entry",true) && objects.IsVisible("entry") && objects.Drawable(0) && objects.States()[0].camera_registered);
    std::vector<Vertex> pose;objects.Sample(0,pose);Check(pose[0].position[0]==1);
    {auto end_arena=Fixture(0,true);auto end_map=Minimap();SceneObjects end(end_arena,end_map,Read);Check(end.Playback(0)->Time()==2);end.Sample(0,pose);Check(pose[0].position[0]==3);}
    {auto finite_arena=Fixture(2);auto finite_map=Minimap();SceneObjects finite(finite_arena,finite_map,Read);
        finite.Advance(2);Check(finite.Playback(0)->Completed());finite.Advance(2);finite.Advance(.5f);Check(finite.Playback(0)->Time()==0);
        std::ostringstream output;finite.WriteReport(output);Check(output.str().find("\"paused\":true")!=std::string::npos);}
    {auto infinite_arena=Fixture(-1);auto infinite_map=Minimap();SceneObjects infinite(infinite_arena,infinite_map,Read);infinite.Advance(.5f);Check(infinite.Playback(0)->Time()==.5f);
        Check(infinite.SetVisible("entry",true));Check(infinite.Playback(0)->Time()==.5f);}
    {auto paused_arena=Fixture(-1,false,false);auto paused_map=Minimap();SceneObjects paused(paused_arena,paused_map,Read);paused.Advance(.5f);Check(paused.Playback(0)->Time()==0);}
    {
        auto source=CollisionFixture();auto minimap=Minimap();DistanceOptimization engine;AtomicDistanceInstance distance(source.actors[0].actor,engine);
        SceneCollision collision;SceneObjects bound(source,minimap,Read);bool eligible=true;
        bound.BindMovement(collision,[&](std::size_t object,std::size_t atomic){Check(object==0);return eligible && distance.CollisionAllowed(atomic);});
        Check(bound.States()[0].movement_backend_bound && bound.States()[0].movement_shapes==2);
        Check(source.actors[0].actor.mesh.draws.size()==1); // 不可见原子的完整碰撞仍已登记。
        std::array<float,4> upper{-2,2,0,1},lower{-2,0,0,1};Point3 delta{1.5f,0,0};collision.Resolve(upper,lower,delta,0x10000);
        Check(std::abs(delta[0]-1)<.001f); // 玩家owner不能与第一个GOB的owner混淆。
        eligible=false;delta={1.5f,0,0};collision.Resolve(upper,lower,delta);Check(delta[0]==1.5f);eligible=true;
        Check(bound.SetVisible("entry",false));Check(bound.States()[0].movement_shapes==0);
        delta={1.5f,0,0};collision.Resolve(upper,lower,delta);Check(delta[0]==1.5f);
        Check(bound.SetVisible("entry",true));Check(bound.States()[0].movement_shapes==2);
        bound.Advance(1);delta={1.5f,0,0};collision.Resolve(upper,lower,delta);Check(delta[0]==1.5f); // 动画使碰撞面从x0移到x2。
        upper[0]=lower[0]=0;delta={1.5f,0,0};collision.Resolve(upper,lower,delta);Check(std::abs(delta[0]-1)<.001f);
        bound.UnbindMovement();Check(!bound.States()[0].movement_backend_bound && bound.States()[0].movement_registered && bound.States()[0].movement_shapes==0);
        delta={1.5f,0,0};collision.Resolve(upper,lower,delta);Check(delta[0]==1.5f);
    }
    {
        auto source=CollisionFixture(0);auto minimap=Minimap();SceneCollision collision;SceneObjects detection(source,minimap,Read);
        detection.BindMovement(collision,[](auto,auto){return true;});std::array<float,4> upper{-2,2,0,1},lower{-2,0,0,1};Point3 delta{1.5f,0,0};collision.Resolve(upper,lower,delta);Check(delta[0]==1.5f);
    }
    {
        auto source=Fixture();auto minimap=Minimap();SceneCollision collision;SceneObjects old_cache(source,minimap,Read);bool rejected=false;
        try{old_cache.BindMovement(collision,[](auto,auto){return true;});}catch(const std::logic_error&){rejected=true;}Check(rejected && !old_cache.States()[0].movement_backend_bound);
    }
    {
        auto normal=CollisionFixture();auto& source=normal.catalog.gobs[0];source.type=0;source.flags[2]=1;source.flags[3]=std::bit_cast<unsigned>(20.f);source.script="TakeBow";normal.actors[0].gob_type=0;
        auto minimap=Minimap();SceneObjects items(normal,minimap,Read);
        {bool allowed=false;SceneCollision collision;SceneObjects filtered(normal,minimap,Read);
         filtered.BindMovement(collision,[&](auto,auto){return allowed;});Check(!filtered.FindInteraction({0,0,0},1));
         allowed=true;Check(filtered.FindInteraction({0,0,0},1)==0);}

        struct Scripts:ISceneEventScripts {
            bool active{};unsigned loads{},pushes{};std::string declaration;
            bool Contains(std::string_view world,std::string_view entry) override{Check(world=="Q01" && entry=="void TakeBow()");return active;}
            void LoadWorld(std::string_view world) override{Check(world=="Q01");++loads;}
            std::int32_t Push(std::string_view world,std::string_view entry) override{Check(world=="Q01");declaration=entry;active=true;++pushes;return 0;}
        } scripts;
        Check(items.SetResearch("entry",false) && !items.FindInteraction({0,0,0},1));
        Check(items.SetResearch("entry",true) && !items.SetResearch("missing",true));
        {ScriptGlobals globals{};std::ostringstream trace;GameServices services(trace);services.object_research=[&](auto name,bool enabled){Check(items.SetResearch(name,enabled));};
         ScriptStack stack(globals);stack.Compile("research","void Enable(){giGameObjectSetResearch(\"entry\",false);}");
         Check(stack.Push("research","void Enable()",services).has_value() && stack.Tick(0)==ScriptState::finished && !items.InteractionEnabled(0));
         Check(items.SetResearch("entry",true));}

        Check(items.FindInteraction({0,0,0},1)==0 && !items.FindInteraction({100,0,0},1));
        Check(!items.InteractionInRange(0,{0,1,0},1) && items.InteractionInRange(0,{0,.9f,0},1));
        Check(items.Interact(0,scripts) && scripts.pushes==1 && items.States()[0].uses==2);
        Check(items.Interact(0,scripts) && scripts.pushes==1 && items.States()[0].uses==2); // 活动缓存不重复消耗。
        scripts.active=false;Check(items.Interact(0,scripts) && items.States()[0].uses==1);
        scripts.active=false;Check(items.Interact(0,scripts) && items.States()[0].uses==0 && items.States()[0].disappearance_requested);
        Check(!items.Interact(0,scripts) && !items.FindInteraction({0,0,0},1));
        {
            auto direct_map=Minimap();
            SceneObjects direct(normal,direct_map,Read);
            Check(direct.SetResearch("entry",false) && !direct.InteractionEnabled(0));
            Scripts touch_scripts;
            std::ostringstream trace;GameServices services(trace);
            services.touch_object=[&](auto name){direct.TouchFromScript(name,2u,touch_scripts);};
            Check(!services.Invoke({{17,1},{102,0,{std::string("missing")}}}).suspend);
            Check(touch_scripts.pushes==0 && direct.States()[0].uses==3);
            Check(!services.Invoke({{17,2},{102,0,{std::string("entry")}}}).suspend);
            Check(touch_scripts.pushes==1 && direct.States()[0].uses==2);
        }
        normal.catalog.gobs[0].name="z";normal.actors[0].name="z";
        normal.catalog.gobs.push_back(normal.catalog.gobs[0]);normal.catalog.gobs.back().name="a";
        normal.actors.push_back(normal.actors[0]);normal.actors.back().name="a";
        SceneObjects ties(normal,minimap,Read);Check(ties.FindInteraction({0,0,0},1)==1);
        Check(ties.SetVisible("a",false) && ties.FindInteraction({0,0,0},1)==0);
    }
    bool failed=false;try{objects.Advance(std::numeric_limits<float>::quiet_NaN());}catch(const std::logic_error&){failed=true;}Check(failed);
    // Original M03/1Y ornament01 has a model but no animation table. The
    // original loader leaves an empty animation state and retains the clump.
    {auto empty_map=Minimap();SceneObjects missing(arena,empty_map,[](auto,auto)->std::optional<std::vector<std::uint8_t>>{return {};});
     missing.Advance(0.1f);Check(missing.SetVisible("entry",false));Check(missing.SetVisible("entry",true));missing.Advance(0.1f);}
    std::cout<<"scene object visibility, original tab order and action contracts passed\n";
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
