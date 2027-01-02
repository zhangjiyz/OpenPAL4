#include "core/characters/player.h"
#include "core/base/local_float_player_carrier.h"
#include "core/characters/movement_secondary_helpers.h"
#include "core/scene/floor_attributes.h"
#include "core/objects/object_memory.h"
#include "core/scene/scene_object_resource.h"
#include "core/characters/player_lock.h"
#include "core/characters/player_placement.h"
#include "core/characters/player_gob_attachment.h"
#include "core/scene/scene_npcs.h"
#include "core/scene/arena.h"
#include "core/session/game_services.h"
#include "core/characters/player_rotation.h"
#include "core/scene/arena_ready.h"
#include "core/characters/player_action.h"
#include "core/characters/player_turn.h"
#include "core/characters/player_walk.h"
#include "core/characters/player_scene_scripts.h"
#include "core/characters/player_free_movement.h"
#include "core/characters/monster_player_view.h"
#include "core/characters/pal_actor_control.h"
#include <algorithm>
#include <cmath>
#include "core/characters/player_equipment.h"
#include <bit>
#include <limits>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <source_location>
#include <stdexcept>

namespace {
using namespace pal4::portable;
void Check(bool value,const std::source_location location=std::source_location::current()) { if(!value)throw std::runtime_error("player contract failed at line "+std::to_string(location.line())); }
void Word(std::string& b,std::uint32_t value) { for(unsigned n=0;n<32;n+=8)b+=static_cast<char>(value>>n); }
void Text(std::string& b,std::string_view value) {Word(b,static_cast<std::uint32_t>(value.size()));b+=value;}
using Field=std::pair<std::string,unsigned>;
std::vector<Field> Fields() {
    std::vector<Field> fields{{"ID",1},{"ROLE_ID",1},{"CA_LEVEL",1},{"CA_EXPERIENCE",1}};
    for(const auto* n:{"CA_MAX_HP","CA_ADDITIONAL_RAGE","CA_MAX_MP","CA_PHYSICAL","CA_TOUGHNESS","CA_SPEED","CA_LUCKY","CA_WILL",
                      "EFE_WATER","EFE_FIRE","EFE_THUNDER","EFE_AIR","EFE_EARTH"})fields.emplace_back(n,1);
    for(const auto* suffix:{"ADDITIONAL","EXTRACT","REACT"})for(const auto* channel:{"PHYSICAL","WATER","FIRE","THUNDER","AIR","EARTH"})
        fields.emplace_back(std::string("CA_ATTACK_")+channel+"_"+suffix,std::string_view(suffix)=="ADDITIONAL"?1:3);
    for(const auto* n:{"CA_ADDITIONAL_CRITICAL","CA_FEND_OFF","CA_ADDITIONAL_HITTING","CA_PAY_FOR_SPARE"})fields.emplace_back(n,3);
    return fields;
}
std::string GrowthFixture() {
    const auto fields=Fields();Check(fields.size()==39);
    std::string b="P4UP";Word(b,1);Word(b,4);Word(b,39);
    for(const auto& [name,type]:fields){Text(b,name);Word(b,type);}
    for(unsigned i=0;i<4;++i)for(const auto& [name,type]:fields){
        const unsigned value=name=="ID"?i+1:name=="ROLE_ID"?1001+i:name=="CA_LEVEL"?1:name=="CA_EXPERIENCE"?54:
            name=="CA_MAX_HP"?210+i:name=="CA_MAX_MP"?30+i:name=="EFE_WATER"?7:type==3?0x3e4ccccdu:0;
        Word(b,value);
    }
    return b;
}
std::string EquipmentFixture() {
    auto fields=Fields();fields[1]={"TYPE",1};fields[2]={"EA_SKILL_ID",1};fields[3]={"EA_NAME",2};
    for(const auto* name:{"EA_DESCRIPTION","EA_LING_INFO","EA_EF1","EA_MODEL","EA_TEXTURE",
                          "EA_EF2","EA_LING_NAME","EA_LHAND","EA_RHAND","EA_EF3"})fields.emplace_back(name,2);
    while(fields.size()<58)fields.emplace_back("extra_"+std::to_string(fields.size()),1);
    std::string b="P4EQ";Word(b,1);Word(b,3);Word(b,58);
    for(auto c:{0u,0u,0u,1u,2u,3u,4u})Word(b,c);
    for(const auto& [name,type]:fields){Text(b,name);Word(b,type);}
    for(unsigned i=0;i<3;++i)for(const auto& [name,type]:fields){
        if(type==2){Text(b,"equipment");continue;}
        Word(b,name=="ID"?3500+i:name=="TYPE"?(i==2?6:4):name=="CA_TOUGHNESS"?5:name=="CA_PHYSICAL"?10:type==3?0x3e800000:0);
    }
    return b;
}
RoleCatalog RolesFixture() {
    std::string b="P4RL";Word(b,1);Word(b,4);Word(b,50);
    for(unsigned i=0;i<4;++i){
        Word(b,i);Text(b,"ROLE_ID");Word(b,1);Word(b,1001+i);
        for(const auto* n:{"RA_NAME","RA_ICON","RA_MODEL","RA_TEXTURE","SOUND_WOUNDED1","SOUND_WOUNDED2","SOUND_WOUNDED3"}) {
            Text(b,n);Word(b,2);Text(b,"101");
        }
        const auto fields=Fields();
        for(std::size_t n=4;n<fields.size();++n){Text(b,fields[n].first);Word(b,fields[n].second);
            Word(b,fields[n].first=="EFE_WATER"?11:0);}
        for(const auto* n:{"RACE","ePT_TIANHE_FAVOR","ePT_LINSHA_FAVOR","ePT_MENGLI_FAVOR","ePT_ZIYING_FAVOR","PHYSICAL_ATK_TARGET","PHYSICAL_ATK_RANGE"})
            {Text(b,n);Word(b,1);Word(b,0);}
    }
    std::istringstream input(b);return ReadRoles(input);
}
std::vector<UpgradeRecord> Parse(const std::string& bytes) {std::istringstream input(bytes);return ReadUpgrades(input);}
void Reject(const std::string& bytes) {bool failed=false;try{(void)Parse(bytes);}catch(const std::exception&){failed=true;}Check(failed);}
Actor FixtureActor() {
    const Matrix identity{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    Actor result;result.frames.push_back({-1,identity});result.palettes.push_back({0,identity});
    result.mesh.vertices.resize(3);result.influences.resize(3,{{0,0,0,0},{1,0,0,0}});
    result.clips.push_back({"C01",1,{}});result.clips.push_back({"C02",1,{}});
    result.clips.push_back({"J08",2,{{0,{{0,{0,0,0,1},{0,0,0}},{2,{0,0,0,1},{2,0,0}}}}}});return result;
}
std::optional<std::vector<std::uint8_t>> ActionMessage(std::string_view path) {
    if(!path.ends_with("J08.amf"))return {};
    constexpr std::string_view signature="_pal4__Actor__Action_Message_File__(__SoftStar_sh__)__v_0_1_";
    std::string bytes;Word(bytes,static_cast<unsigned>(signature.size()));bytes+=signature;Word(bytes,1);
    const auto offset=bytes.size();bytes.resize(offset+332);bytes.replace(offset,3,"101");bytes.replace(offset+64,3,"J08");bytes.replace(offset+128,4,"HOLD");
    for(unsigned b=0;b<4;++b)bytes[offset+192+b]=static_cast<char>(std::bit_cast<unsigned>(1.f)>>(b*8));
    return std::vector<std::uint8_t>(bytes.begin(),bytes.end());
}
struct ActionHost final:IScriptContextServices {
    PlayerActions& actions;PlayerTurns* turns{};
    explicit ActionHost(PlayerActions& value):actions(value){}
    ScriptResponse Invoke(const ScriptRequest& request) override {
        if(request.call.system_id==255){Check(turns!=nullptr);return turns->Start(request.token,std::get<std::int32_t>(request.call.arguments[0]),std::get<float>(request.call.arguments[1]),std::get<bool>(request.call.arguments[2]));}
        if(request.call.system_id==118){actions.Unhold(std::get<std::int32_t>(request.call.arguments[0]));return {};}
        if(request.call.system_id==246)return actions.End(request.token,std::get<std::int32_t>(request.call.arguments[0]));
        Check(request.call.system_id==245);
        return actions.Start(request.token,std::get<std::int32_t>(request.call.arguments[0]),std::get<std::string>(request.call.arguments[1]),std::get<std::int32_t>(request.call.arguments[2]),std::get<bool>(request.call.arguments[3]));
    }
};
struct LockServices final:IControllerResetServices {
    std::uint32_t PetIdentity() const override{return 123;}
    bool PetEnabled(std::uint32_t pet) const override{Check(pet==123);return false;}
    SceneUi& ui;unsigned inputs{},stops{};bool allow_clear{};
    explicit LockServices(SceneUi& value):ui(value){}
    void SetDefaultCursor() override{ui.cursor="default.cur";}
    void ClearPlatformInput() override{++inputs;}
    void HideInteractionUi() override{ui.HideInteraction();}
    void SetMonsterPursuitStopped(bool value) override{Check(value || allow_clear);++stops;}
    void UpdateFlashEffect(std::uint32_t,std::uint32_t) override{throw std::logic_error("flash is outside this player fixture");}
    bool FlashEffectActive() const override{return false;}
    void StopFlashEffect() override{throw std::logic_error("flash is outside this player fixture");}
};
struct ReadyServices final:IArenaReadyServices {
        void SetMinimapLevel(std::int32_t) override{throw std::logic_error("layer selection is outside this fixture");}
    unsigned pets{},grids{},shown{};bool reject_pet{},window_available{true};std::string hint;
    std::vector<pal4::ArenaReadyHintRecord> records{{"Q01","N01","hut"},{"Q01","N01","second"}};
    void InitializePetStoredData() override{if(reject_pet)throw std::logic_error("active pet unavailable");++pets;}
    void UpdateGrid(Point3 position,Point3 rotation) override{Check(position==Point3{0,1,0} && rotation==Point3{12,0,34});++grids;}
    std::span<const pal4::ArenaReadyHintRecord> HintRecords() override{return records;}
    std::uint32_t CreateHintWindow() override{return window_available?1:0;}
    void ShowHint(std::uint32_t window,std::string_view text,float x,float y,float duration,std::uint32_t first,std::uint32_t second) override{
        Check(window==1 && x==.5f && y==.15f && duration==1 && first==0 && second==1);hint=text;++shown;
    }
    std::uint32_t Milliseconds() override{return 123456;}
};
struct FreeMovementServices final:IPlayerPlacementServices {
    PlayerRoster& players;std::string order;
    explicit FreeMovementServices(PlayerRoster& p):players(p){}
    void FollowPlayer(std::uint32_t index) override{Check(index==0 && players.Slots()[index].position[1]==0);order+='P';}
    void UpdateFloorAttributes(unsigned child,const FloorHit& hit) override{Check(child==0 && hit.position[1]==0);order+='F';}
    void UpdateGrid(Point3,Point3) override{order+='G';}
    void SelectAnimation(std::uint32_t index,std::string_view action) override{Check(index==0 && players.Slots()[index].animation==action);order+='A';}
};
struct PlacementServices final:IPlayerPlacementServices {
    unsigned followed{},floors{},grids{},animations{},expected_index{1};float expected_yaw{180};bool reject_floor{};
    void FollowPlayer(std::uint32_t index) override{Check(index==expected_index);++followed;}
    void UpdateFloorAttributes(unsigned child,const FloorHit& hit) override {
        Check(child==0 && hit.position[1]==0);if(reject_floor)throw std::runtime_error("unbound floor attributes");++floors;
    }
    void UpdateGrid(Point3 position,Point3 rotation) override{Check(position[0]==0 && rotation[1]==expected_yaw);++grids;}
    void SelectAnimation(std::uint32_t index,std::string_view action) override{Check(index==expected_index && action=="C01");++animations;}
};
void PlayerSceneShadowFailure(const RoleCatalog& roles,std::span<const UpgradeRecord> upgrades){
    struct Resource final:SceneObjectResource {
        Matrix model=InstanceMatrix({0,0,0},0.f);
        bool fail_entry{},fail_leave{};
        unsigned disables{};
        ActorPoseConsumer AnimationConsumer() override{return {};}
        void SetRoot(Point3,Point3,float,bool) override{}
        const Matrix& Model()const override{return model;}
        void EnterWorld() override{}
        void LeaveWorld() override{}
        SceneWorldActorHandle WorldHandle()const override{return {};}
        std::uint32_t SetShadowEnabled(bool enabled) override{
            if(enabled){
                if(fail_entry)throw std::runtime_error("injected shadow allocation failure");
                return 1;
            }
            ++disables;
            if(fail_entry)throw std::logic_error("failed shadow binding or pending root rebind");
            if(fail_leave)throw std::logic_error("shadow camera retirement during active work");
            return 0;
        }
    };
    PlayerRoster players;
    players.Prepare(roles,upgrades,[](auto){return FixtureActor();});
    auto resource=std::make_shared<Resource>();
    auto words=std::make_shared<ActorResourceStorage>();
    (*words)[0]=(*words)[9]=(*words)[6]=1u;
    (*words)[5]=players.ActorIdentity(0);
    (*words)[0xdc/4]=std::bit_cast<std::uint32_t>(1.f);
    players.BindResource(0,{words,resource});
    ArenaResources arena;
    arena.description.world="Q01";arena.description.scene="Q01";
    arena.collision.floor={{{Point3{0,0,100},Point3{-100,0,-100},Point3{100,0,-100}},0,0,0}};
    PlayerActions actions(players,ActionMessage);
    PlayerWalks walks(players,actions,arena.collision,arena.world,[](unsigned,Point3,Point3){});
    bool registered=false;
    PlayerSceneGeometry geometry{
        [&](unsigned index,bool enabled){Check(index==0);registered=enabled;},
        [&](unsigned index){Check(index==0);return registered;}};
    const auto detached=[&]{
        const auto& slot=players.Slots()[0];
        Check(!registered && !walks.ScenePropertiesBound(0) && !slot.active && slot.world.empty() && slot.scene.empty());
    };
    players.EnterScene("Q01","Q01");
    resource->fail_entry=true;
    bool original=false;
    try{PlayerSceneScripts scene(players,actions,walks,arena,geometry);}
    catch(const std::runtime_error& e){original=std::string_view(e.what())=="injected shadow allocation failure";}
    Check(original && !resource->disables);
    detached();

    players.EnterScene("Q01","Q01");
    resource->fail_entry=false;resource->fail_leave=true;
    original=false;
    try{
        PlayerSceneScripts scene(players,actions,walks,arena,geometry);
        Check(registered && walks.ScenePropertiesBound(0));
        throw std::runtime_error("injected frame failure");
    }catch(const std::runtime_error& e){original=std::string_view(e.what())=="injected frame failure";}
    Check(original && resource->disables==1);
    detached();

    // An ordinary, explicit close still reports an owner error and can be retried.
    players.EnterScene("Q01","Q01");
    PlayerSceneScripts scene(players,actions,walks,arena,geometry);
    bool rejected=false;
    try{scene.Close();}catch(const std::logic_error& e){rejected=std::string_view(e.what())=="shadow camera retirement during active work";}
    resource->fail_leave=false;
    Check(rejected && registered && walks.ScenePropertiesBound(0));
    scene.Close();scene.Close();
    Check(resource->disables==3);
    detached();

    // The SDL loop catches the primary error before destroying ChapterHost.
    // Terminal cleanup must work even with no active exception.
    players.EnterScene("Q01","Q01");
    resource->fail_leave=true;
    PlayerSceneScripts terminal(players,actions,walks,arena,geometry);
    terminal.Abandon();terminal.Abandon();
    Check(resource->disables==4);
    detached();
}
void LocalFloatCarry(const RoleCatalog& roles,std::span<const UpgradeRecord> upgrades){
    struct Resource final:SceneObjectResource {
        Matrix model=InstanceMatrix({0,0,0},0.f);
        std::vector<ActorRootOperation> operations;
        ActorPoseConsumer AnimationConsumer() override{return {};}
        void SetActorPosition(Point3 position) override{for(unsigned i=0;i<3;++i)model[12+i]=position[i];}
        void SetActorRotation(Point3) override{}
        rw_math::RotationQueryResult QueryRootRotation()const override{return {{0,1,0},45};}
        Matrix ApplyCarriedRootEvent(const ActorRootEvent& event) override{
            operations.push_back(event.operation);
            if(event.operation==ActorRootOperation::matrix_translate)
                for(unsigned i=0;i<3;++i)model[12+i]+=event.vector[i];
            return model;
        }
        void SetRoot(Point3,Point3,float,bool) override{throw std::logic_error("noncanonical LocalFloat root mutation");}
        const Matrix& Model()const override{return model;}
        void EnterWorld() override{}
        void LeaveWorld() override{}
        SceneWorldActorHandle WorldHandle()const override{return {};}
        bool FrustumCollisionAllowed()const override{return true;}
        std::optional<ClumpCollisionHit> IntersectLine(Point3 start,Point3 finish)const override{
            if(start[1]>=0 && finish[1]<0)return ClumpCollisionHit{1,0,.5f,{start[0],0,start[2]}};
            return {};
        }
    };
    struct Placement final:IPlayerPlacementServices {
        Point3 position{};unsigned updates{};
        void FollowPlayer(std::uint32_t) override{throw std::logic_error("LocalFloat must not initiate camera follow");}
        void UpdateGrid(Point3 value,Point3) override{position=value;++updates;}
        void UpdateFloorAttributes(unsigned,const FloorHit&) override{}
        void SelectAnimation(std::uint32_t,std::string_view) override{}
    } placement;
    PlayerRoster player;
    player.Prepare(roles,upgrades,[](auto){return FixtureActor();});
    player.SetRotation(0,{0,30,0});
    auto resource=std::make_shared<Resource>();
    auto words=std::make_shared<ActorResourceStorage>();
    (*words)[0]=(*words)[9]=(*words)[6]=1u;
    (*words)[5]=player.ActorIdentity(0);
    (*words)[41]=std::bit_cast<std::uint32_t>(30.f);
    player.BindResource(0,{words,resource});
    ActorController controller;
    controller.Initialize(800,600,[]{return FixtureActor();});
    controller.SelectActor(0,2);
    ObjectMemory memory;const auto machine=memory.Allocate(0x2e4u);
    unsigned floors{};
    LocalFloatPlayerCarrier carrier(controller,player,placement,[&]{++floors;return 7u;});
    LocalFloatFrame frame(memory,machine,carrier.Bind([&](float elapsed){
        const auto position=std::bit_cast<float>(memory.ReadDword(machine+0xacu));
        memory.WriteDword(machine+0xacu,std::bit_cast<std::uint32_t>(position+elapsed*2.f));
    }));
    Check(frame.Advance(.5f)==1u && floors==0 && player.Slots()[0].position==Point3{});
    memory.WriteDword(machine+0x2d0u,1);
    Check(frame.Advance(1.f)==7u && floors==1 && (player.Slots()[0].position==Point3{2,0,0}));
    Check(player.Slots()[0].rotation[1]==45.f);
    Check(placement.position==player.Slots()[0].position && placement.updates==1);
    Check(resource->operations==std::vector<ActorRootOperation>{ActorRootOperation::matrix_translate,
        ActorRootOperation::matrix_rotate,ActorRootOperation::matrix_translate,ActorRootOperation::update_objects});
    Check(frame.Advance(0.f)==0u && floors==1 && placement.updates==1);
    memory.Free(machine);

    MovementSecondaryHelpers helpers;
    Check(helpers.Add({1u,17u,resource.get(),[]{return 15.0;},[]{},[]{}}));
    ObjectCollisionGeometry geometry;
    geometry.atomics.resize(2);
    CollisionTriangle source{};
    source.atomic=1;source.material=4;source.attributes_known=true;
    source.rgba=std::array<std::uint32_t,3>{0x02112233u,0x02112233u,0x07123456u};
    geometry.atomics[1].triangles.push_back(source);
    const auto resolve=[&](std::uint32_t clump){Check(clump==17u);return &geometry;};
    Check(!helpers.StoredFloorTriangle(resolve));
    Check(helpers.FindHighest({0,0,0},5,5,nullptr));
    const auto secondary=helpers.StoredFloorTriangle(resolve);
    Check(secondary && secondary->material==4 && secondary->rgba==source.rgba);
    {
        SceneMovement movement({});
        movement.BindSecondaryHelpers(helpers);
        Check(movement.SelectAndUpdate({0,1,0},5,5) && movement.ActiveChild()==1u);
        const auto hit=movement.LastHit();
        Check(hit.has_value());
        const auto selected=movement.ResolveFloorTriangle(1,*hit,resolve);
        Check(selected && selected->material==4 && selected->rgba==source.rgba);
        geometry.atomics[1].triangles[0].rgba.reset();
        Point3 adjusted{0,1,0};
        Check(movement.CheckAndAdjust(adjusted,5,5));
        const auto checked=movement.LastHit();
        Check(checked && !movement.ResolveFloorTriangle(1,*checked,resolve));
        geometry.atomics[1].triangles[0].rgba=source.rgba;
        bool missing_triangle=false;
        try{(void)movement.ResolveFloorTriangle(1,*checked,resolve);}catch(const std::logic_error&){missing_triangle=true;}
        Check(missing_triangle);
        bool rejected=false;
        try{(void)movement.ResolveFloorTriangle(0,*hit,resolve);}catch(const std::invalid_argument&){rejected=true;}
        Check(rejected);
    }
    FloorAttributes attributes;
    attributes.Update(*secondary);
    Check(attributes.CurrentAlpha()==2u);
    geometry.atomics[1].triangles[0].rgba.reset();
    // The preceding non-storing probe deliberately reset the triangle token.
    Check(helpers.FindHighest({0,0,0},5,5,nullptr));
    const auto no_color=helpers.StoredFloorTriangle(resolve);
    Check(no_color && !no_color->rgba);
    attributes.Update(*no_color);
    Check(attributes.CurrentAlpha()==2u);
    Check(!helpers.FindHighest({0,8,0},2,2,nullptr));
    Check(!helpers.StoredFloorTriangle(resolve));
}
}
int main(int argc,char** argv) {
    try {
        {
            std::ostringstream trace;GameServices services(trace);
            const ScriptRequest hidden{{1,1},{113,0,{false}}};
            bool rejected=false;try{(void)services.Invoke(hidden);}catch(const std::runtime_error&){rejected=true;}Check(rejected);
            std::vector<bool> values;services.current_player_visible=[&](bool visible){values.push_back(visible);};
            (void)services.Invoke(hidden);(void)services.Invoke({{1,2},{113,0,{true}}});
            Check(values==std::vector<bool>({false,true}));
            rejected=false;try{(void)services.Invoke({{1,3},{113,0,{}}});}catch(const std::runtime_error&){rejected=true;}Check(rejected);
        }
        {
            std::ostringstream trace;GameServices game(trace);
            ScriptGlobals globals{};ScriptStack script(globals);
            std::string calls;
            game.player_emotion=[&](auto player,std::string_view emotion){Check(player==0 && emotion=="102_by");calls+='S';};
            game.reset_player_emotion=[&](auto player){Check(player==0);calls+='R';};
            script.Compile("player-emotion","void Run(){giPlayerSetEmotion(0,\"102_by\");giPlayerResetEmotion(0);}");
            Check(script.Push("player-emotion","void Run()",game).has_value());
            Check(script.Tick(0)==ScriptState::finished && calls=="SR");
        }
        {
            struct AttachmentServices final:IPlayerGobAttachmentServices {
                std::string events;bool HasPlayer(std::int32_t p)const override{return p==0;}
                std::uint32_t FindGob(std::string_view name)const override{return name=="MO003"?0x100000:0;}
                void RemoveAnimatedGob(std::int32_t player,std::uint32_t gob,bool left)override{Check(player==0 && gob==0x100000 && left);events+='R';}
                void AttachGob(std::int32_t player,std::uint32_t gob,std::string_view effect,bool left)override{Check(player==0 && gob==0x100000 && (effect=="H_080" || effect.empty()) && left);events+=effect.empty()?'B':'A';}
                void AttachUnit(std::int32_t,std::string_view,bool)override{events+='U';}
                void DetachGob(std::int32_t player)override{Check(player==0);events+='D';}
                void AttachEffect(std::int32_t player,std::string_view name,bool left)override{Check(player==0 && name=="H_TL03.2");events+=left?'L':'R';}
                void DetachEffects(std::int32_t player)override{Check(player==0);events+='E';}
            } host;
            PlayerGobAttachment attachment(host);attachment.Attach("MO003","H_080",0,true);Check(host.events=="RA");
            attachment.Attach("missing","H_080",0,true);attachment.Attach("MO003","H_080",9,true);Check(host.events=="RA");
            attachment.Attach("","H_080",0,false);attachment.Detach(0);attachment.Detach(9);Check(host.events=="RAUD");
            std::ostringstream trace;GameServices game(trace);
            game.attach_player_gob=[&](auto gob,auto effect,auto player,auto left){attachment.Attach(gob,effect,player,left);};
            game.detach_player_gob=[&](auto player){attachment.Detach(player);};
            ScriptGlobals globals{};ScriptStack script(globals);
            script.Compile("gob-hand","void Run(){giGOBAttachToPlayer(\"MO003\",\"H_080\",0,true);giGOBAttachToPlayer(\"MO003\",\"\",0,true);giGOBDetachFromPlayer(0);}");
            Check(script.Push("gob-hand","void Run()",game).has_value() && script.Tick(0)==ScriptState::finished && host.events=="RAUDRARBD");
            attachment.AttachEffect(0,"H_TL03.2",false);attachment.AttachEffect(0,"H_TL03.2",true);attachment.AttachEffect(9,"H_TL03.2",false);attachment.DetachEffects(0);attachment.DetachEffects(9);
            Check(host.events=="RAUDRARBDRLE");
        }
        if(argc==5 || argc==6){
            std::ifstream roles_file(argv[1],std::ios::binary),growth_file(argv[2],std::ios::binary);
            const auto roles=ReadRoles(roles_file);const auto growth=ReadUpgrades(growth_file);
            PlayerRoster roster;roster.Prepare(roles,growth,[&](std::string_view model){
                std::ifstream actor(std::filesystem::path(argv[3])/("actor_"+std::string(model)+".p4a"),std::ios::binary);return ReadActor(actor);
            });
            std::ofstream report(argv[4]);
            if(argc==6){std::ifstream equipment_file(argv[5],std::ios::binary);const auto catalog=ReadEquipment(equipment_file);
                PlayerEquipment equipment(roster,catalog);equipment.Add(0,3586);equipment.Add(0,3501);equipment.WriteReport(report);
            }else WritePlayerReport(report,roster);
            return 0;
        }
        const auto bytes=GrowthFixture();auto growth=Parse(bytes);const auto roles=RolesFixture();
        LocalFloatCarry(roles,growth);
        PlayerSceneShadowFailure(roles,growth);
        {
            PlayerRoster loading;loading.Prepare(roles,growth,[](auto){return FixtureActor();});loading.EnterScene("Q01","Q01");
            const_cast<PlayerSlot&>(loading.Slots()[1]).inventory_enabled=true;
            loading.SetPosition(0,{1,2,3});loading.SetLeader(1,[](auto){});loading.SetPosition(1,{13,17,19});loading.SetRotation(1,{0,210,0});
            ActorController controller;controller.Initialize(800,600,FixtureActor);controller.SelectActor(1,1);
            std::string order;
            const auto mode=[&](bool value){order+='M';controller.SetSceneMode(value);};
            const auto bind=[&](std::uint32_t index){
                order+='B';Check(index==0&&loading.Leader()==0&&loading.Slots()[0].active&&!loading.Slots()[1].active);
                Check(loading.Slots()[0].scene=="L01"&&loading.Slots()[0].position==std::array<float,3>{13,17,19});
                controller.SelectActor(index,1);
            };
            const auto action=[&](std::uint32_t index,std::string_view name){
                order+='A';Check(index==0&&name=="C01"&&controller.State().actor==1);
                Check(loading.Slots()[0].position==std::array<float,3>{1,2,3});loading.SelectAction(index,name);
            };
            loading.PrepareSceneTransition("Q01","L01",1,mode,bind,action);
            Check(order=="MAB"&&loading.Leader()==0&&controller.State().actor==0&&controller.OriginalState().words[28]==0);
            Check(loading.Slots()[0].rotation==std::array<float,3>{0,210,0}&&loading.Slots()[0].auto_seek&&!loading.Slots()[1].auto_seek);
            Check(loading.Slots()[0].script_index==0&&loading.Slots()[1].script_index==1);
            loading.EnterScene("Q01","L01",loading.Leader());Check(loading.Slots()[0].active&&loading.Slots()[0].animation=="C01");
            order.clear();loading.PrepareSceneTransition("Q01","L01",0,mode,bind,action);
            Check(order=="M"&&controller.OriginalState().words[28]==1&&loading.Leader()==0);
            loading.SetLeader(1,[](auto){});const_cast<PlayerSlot&>(loading.Slots()[0]).inventory_enabled=false;
            order.clear();loading.PrepareSceneTransition("Q01","Q03",1,mode,bind,action);
            Check(order=="M"&&loading.Leader()==1);loading.EnterScene("Q01","Q03");Check(loading.Slots()[1].active&&!loading.Slots()[0].active);
            const_cast<PlayerSlot&>(loading.Slots()[0]).inventory_enabled=true;
            order.clear();loading.PrepareSceneTransition("Q01","Q03",2,mode,bind,action);Check(order=="M"&&loading.Leader()==1&&controller.OriginalState().words[28]==1);
        }
        const auto p=InitialPlayerProgress(roles[0],growth);
        Check(p.level==1 && p.experience==0 && p.hp==210 && p.mp==30 && p.rage==0 && !p.dead);
        Check(p.base.elements[0]==11 && p.effective.elements[0]==11 && p.base.rates[0]==.2f);
        auto duplicate=growth;duplicate.insert(duplicate.begin(),growth[0]);duplicate[0].stats.core[0]=321;
        Check(InitialPlayerProgress(roles[0],duplicate).hp==321);
        bool failed=false;try{(void)InitialPlayerProgress(roles[0],{});}catch(const std::exception&){failed=true;}Check(failed);
        for(std::size_t size=0;size<bytes.size();++size)Reject(bytes.substr(0,size));
        Reject(bytes+"x");auto broken=bytes;broken[4]=2;Reject(broken);
        broken=bytes;broken[12]=38;Reject(broken);
        broken=bytes;const auto name=broken.find("CA_MAX_HP");broken.replace(name,9,"CA_MAX_MP");Reject(broken);
        broken=bytes;const auto f=broken.find("CA_ADDITIONAL_CRITICAL");broken[f+std::string_view("CA_ADDITIONAL_CRITICAL").size()]=1;Reject(broken);
        broken=bytes;const auto first_float=broken.size()-4*39*4+23*4;
        broken[first_float]=0;broken[first_float+1]=0;broken[first_float+2]=char(0xc0);broken[first_float+3]=char(0x7f);Reject(broken);
        PlayerRoster roster;unsigned loaded{};
        roster.Prepare(roles,growth,[&](std::string_view model){Check(model=="101");++loaded;return FixtureActor();});
        for(std::uint32_t player=0;player<4;++player)
            for(std::uint32_t offset=0xaeCu;offset<0xb08u;offset+=4u)
                Check(roster.MineSkillProperty(player,offset)==0u);
        Check(roster.Prepared() && loaded==4 && roster.Slots()[0].inventory_enabled && !roster.Slots()[1].inventory_enabled);
        {
            PlayerRoster changed;
            changed.Prepare(roles,growth,[](auto){return FixtureActor();});
            PlayerActions actions(changed,ActionMessage);
            Check(!actions.Start({400,1},1,"J08",-1,false).suspend);
            const auto identity=changed.ActorIdentity(1);
            actions.RetireModelPlayback(1);
            auto replacement=FixtureActor();
            replacement.clips.pop_back(); // The old model's J08 is absent.
            changed.ReplaceDetachedModel(1,"101",std::make_unique<Actor>(std::move(replacement)));
            Check(changed.ActorIdentity(1)==identity);
            Check(actions.SelectTaskAction(1,"C01"));
            Check(actions.Advance(0).empty());
            Check(actions.End({401,1},1).suspend);
            const auto completed=actions.Advance(2);
            Check(completed.size()==1 && completed[0].token.context==401 && completed[0].error.empty());
            Check(!actions.Start({402,1},1,"J08",1,false).suspend);
            Check(actions.Playback(1)->Action()=="C01"); // Original leaves current clip on lookup failure.
        }
        {
            PlayerRoster skills;
            skills.Prepare(roles,growth,[](auto){return FixtureActor();});
            auto expected=skills.Slots()[0].combat_source.Collections();
            const auto untouched=skills.Slots()[1].combat_source.Collections();
            const auto state=skills.Slots()[0].combat_source.State().current;
            std::ostringstream trace;
            GameServices services(trace);
            std::vector<bool> hints;
            services.add_player_stunt=[&](auto player,auto id,bool hint){
                Check(player==0);
                skills.LearnStunt(static_cast<std::uint32_t>(player),id);
                hints.push_back(hint);
            };
            services.set_skill_forbidden=[&](auto player,auto id,bool forbidden){
                skills.SetSkillForbidden(player,id,forbidden);
            };
            ScriptGlobals globals{};
            ScriptStack script(globals);
            script.Compile("stunt-reward","void Run(){giPlayerAddSkill(0,5505,false);giPlayerAddSkill(0,5504,true);giPlayerAddSkill(0,5504,true);}");
            Check(script.Push("stunt-reward","void Run()",services).has_value());
            Check(script.Tick(0)==ScriptState::finished);
            for(auto id:{5504u,5505u}){
                const auto place=std::lower_bound(expected.learned.begin(),expected.learned.end(),id);
                if(place==expected.learned.end() || *place!=id)expected.learned.insert(place,id);
            }
            Check(hints==std::vector<bool>({false,true,true}) &&
                  skills.Slots()[0].combat_source.Collections()==expected &&
                  CopyPlayerCollections(skills.Slots()[0].combat_source)==expected &&
                  skills.Slots()[0].combat_source.State().current==state &&
                  skills.Slots()[1].combat_source.Collections()==untouched);
            Check(script.PopFinished());
            script.Compile("forbid-stunt","void Run(){giPlayerForbidenSkill(0,5504,true);giPlayerForbidenSkill(0,5501,true);giPlayerForbidenSkill(0,5504,true);giPlayerForbidenSkill(4,5501,true);}");
            Check(script.Push("forbid-stunt","void Run()",services).has_value());
            Check(script.Tick(0)==ScriptState::finished);
            expected.forbidden={5504,5501};
            Check(CopyPlayerCollections(skills.Slots()[0].combat_source)==expected &&
                  skills.Slots()[1].combat_source.Collections()==untouched);
            Check(script.PopFinished());
            script.Compile("allow-stunt","void Run(){giPlayerForbidenSkill(0,5504,false);giPlayerForbidenSkill(0,5504,false);}");
            Check(script.Push("allow-stunt","void Run()",services).has_value());
            Check(script.Tick(0)==ScriptState::finished);
            expected.forbidden={5501};
            Check(skills.Slots()[0].combat_source.Collections()==expected);
        }
        {
            PlayerRoster favor;
            favor.Prepare(roles,growth,[](auto){return FixtureActor();});
            std::array<PlayerSavedOwnerState,4> saved{};
            for(std::size_t i=0;i<saved.size();++i){
                const auto& slot=favor.Slots()[i];
                saved[i].role=slot.combat_source.Role();
                saved[i].collections=slot.combat_source.Collections();
                saved[i].inventory_enabled=slot.inventory_enabled;
            }
            saved[1].role.words[4]=3;
            saved[0].role.words[3]=7;
            favor.RestoreSavedOwnerState(saved);
            std::ostringstream trace;
            GameServices service(trace);
            service.add_player_favor=[&](auto a,auto b,auto delta){favor.AdjustFavor(a,b,delta);};
            ScriptGlobals globals{};
            ScriptStack script(globals);
            script.Compile("favor","void Run(){giAddPlayerFavor(0,1,-10);giAddPlayerFavor(0,1,1000);giAddPlayerFavor(-1,0,20);}");
            Check(script.Push("favor","void Run()",service).has_value() && script.Tick(0)==ScriptState::finished);
            auto expected=saved[0].role;
            expected.words[3]=1000;
            Check(favor.Slots()[0].combat_source.Role()==expected);
            Check(favor.Slots()[1].combat_source.Role()==saved[1].role);
            favor.AdjustFavor(0,1,2147483647);
            expected.words[3]=0;
            Check(favor.Slots()[0].combat_source.Role()==expected);
        }
        Check(roster.Slots()[3].progress.hp==213 && roster.Slots()[3].script_index==3 && !roster.Slots()[3].active);
        for (const auto& slot:roster.Slots()) Check(slot.combat_source.State().base[82]==slot.script_index && slot.combat_source.State().current[82]==slot.script_index);
        roster.SetPartyOrder(3,1);Check(roster.Slots()[3].script_index==1 && roster.Slots()[3].progress.hp==213 && roster.Leader()==0);
        Check(roster.Slots()[3].combat_source.State().base[82]==1 && roster.Slots()[3].combat_source.State().current[82]==1);
        bool invalid_order=false;try{roster.SetPartyOrder(4,0);}catch(const std::exception&){invalid_order=true;}Check(invalid_order);
        invalid_order=false;try{roster.SetPartyOrder(3,4);}catch(const std::exception&){invalid_order=true;}Check(invalid_order && roster.Slots()[3].script_index==1);
        roster.SetPartyOrder(3,3);
        roster.EnterScene("Q01","N01");Check(roster.Slots()[0].active && roster.Slots()[0].world=="Q01" && roster.Slots()[0].animation=="C01");
        roster.EnterScene("Q01","Q01",1);Check(!roster.Slots()[0].active && roster.Slots()[1].active && roster.Slots()[1].scene=="Q01");
        roster.EnterScene("Q01","N01");
        unsigned bindings=0;
        const auto bind=[&](unsigned index){++bindings;Check(index==roster.Leader());};
        roster.SetLeader(0,{});Check(bindings==0 && roster.Leader()==0);
        roster.SetAutoSeek(false);for(const auto& slot:roster.Slots())Check(!slot.auto_seek);
        roster.SetAutoSeek(true);Check(roster.Slots()[0].auto_seek && !roster.Slots()[1].auto_seek);
        roster.SetLeader(1,bind);Check(roster.Leader()==1 && bindings==0 && roster.Slots()[0].active);
        roster.SetAutoSeek(true);Check(!roster.Slots()[0].auto_seek && roster.Slots()[1].auto_seek);
        roster.SetLeader(0,bind);Check(roster.Leader()==0 && bindings==1 && roster.Slots()[0].auto_seek);
        // Arrange a second party member with distinct transform/priorities.
        auto& first=const_cast<PlayerSlot&>(roster.Slots()[0]);
        auto& second=const_cast<PlayerSlot&>(roster.Slots()[1]);
        first.position={7,8,9};first.rotation={1,180,3};first.script_index=2;
        second.inventory_enabled=true;second.script_index=9;
        first.combat_source.SetPriority(2);second.combat_source.SetPriority(9);
        std::array<bool,4> geometry{true,false,false,false};
        const PlayerLeaderSceneCallbacks leader_scene{
            [&](auto slot){Check(!roster.Slots()[slot].active && geometry[slot]);geometry[slot]=false;},
            [&](auto slot){Check(roster.Slots()[slot].active && !geometry[slot]);geometry[slot]=true;}
        };
        const auto bind_scene=[&](auto slot){
            Check(geometry[slot] && std::count(geometry.begin(),geometry.end(),true)==1);
            bind(slot);
        };
        roster.SetLeader(1,bind_scene,{},leader_scene);
        Check(first.combat_source.State().base[82]==first.script_index && first.combat_source.State().current[82]==first.script_index);
        Check(second.combat_source.State().base[82]==second.script_index && second.combat_source.State().current[82]==second.script_index);
        Check(bindings==2 && !first.active && second.active && second.world=="Q01" && second.scene=="N01");
        Check(second.position==first.position && second.rotation==first.rotation && second.animation=="C01");
        Check(!first.auto_seek && second.auto_seek && first.script_index==9 && second.script_index==2);
        roster.SetLeader(1,{});Check(bindings==2 && second.script_index==2);
        failed=false;try{roster.SetLeader(-1,bind);}catch(const std::exception&){failed=true;}Check(failed && roster.Leader()==1);
        failed=false;try{roster.SetLeader(4,bind);}catch(const std::exception&){failed=true;}Check(failed && roster.Leader()==1);
        roster.SetLeader(0,bind_scene,{},leader_scene);
        Check(geometry[0] && !geometry[1]);
        roster.SetLeader(1,bind_scene,{},leader_scene);
        Check(!geometry[0] && geometry[1]);
        ActorController control;control.Initialize(1280,720,FixtureActor);control.SelectActor(1,1);
        SceneUi ui;ui.hud_visible=ui.jump_hint_visible=ui.progress_visible=true;ui.cursor="other.cur";
        LockServices lock_services(ui);unsigned selections{};
        LockPlayer(roster,control,ui,lock_services,[&](auto index,auto action){Check(index==1 && action=="C01");++selections;});
        Check(selections==1 && control.State().reset_count==1 && !control.State().enabled && lock_services.stops==1 && lock_services.inputs==1);
        Check(!ui.hud_visible && !ui.jump_hint_visible && !ui.progress_visible && ui.scene_events==1 && ui.cursor=="default.cur");
        Check(second.animation=="C01");
        LockPlayer(roster,control,ui,lock_services,[&](auto,auto){++selections;});Check(selections==2 && control.State().reset_count==2 && ui.scene_events==2);
        lock_services.allow_clear=true;unsigned unlock_grids{};
        UnlockPlayer(roster,control,ui,lock_services,[&](Point3 position,Point3 rotation){
            Check(control.State().enabled && ui.hud_visible && ui.scene_events==3);
            Check(position==second.position && rotation==second.rotation);++unlock_grids;
        });
        Check(unlock_grids==1 && control.State().reset_count==3 && selections==2);
        LockPlayer(roster,control,ui,lock_services,[&](auto,auto){++selections;});
        Check(!control.State().enabled && !ui.hud_visible);
        ActorController no_actor;no_actor.Initialize(1280,720,FixtureActor);
        SceneUi unbound_ui;LockServices unbound_services(unbound_ui);unbound_services.allow_clear=true;
        UnlockPlayer(roster,no_actor,unbound_ui,unbound_services,[&](auto,auto){++unlock_grids;});
        Check(no_actor.State().enabled && unbound_ui.hud_visible && unlock_grids==1);
        second.actor->atomic_spheres={{0,{0,0,0,5}}};
        CollisionTriangle plane{{Point3{-10,0,-10},Point3{10,0,-10},Point3{0,0,10}},0,0,0};
        SceneMovement scene_movement(std::span<const CollisionTriangle>(&plane,1));PlacementServices placement_services;
        PlayerNotifications notifications;PlayerPlacement placement(roster,scene_movement,placement_services,notifications);
        placement.SetCurrent({0,1,0});Check(second.position==Point3{0,1,0});
        Check(placement_services.followed==1 && placement_services.floors==1 && placement_services.grids==1 && placement_services.animations==1);
        std::ostringstream placement_report;placement.WriteReport(placement_report);
        Check(placement_report.str().find("\"completed\":true")!=std::string::npos && placement_report.str().find("\"waits\":1")!=std::string::npos);
        placement.SetCurrent({0,1,0});std::ostringstream replaced_report;placement.WriteReport(replaced_report);
        Check(replaced_report.str().find("\"waits\":1")!=std::string::npos);
        PlayerRotation rotation(roster,notifications);
        roster.SetRotation(1,{12,20,34});
        rotation.SetCurrentAngle(180);
        Check(second.rotation==Point3{12,180,34} && second.position==Point3{0,1,0});
        Check(notifications.Count(1)==1 && notifications.Count(2)==1);
        rotation.SetCurrentAngle(450);Check(second.rotation==Point3{12,90,34} && notifications.Count(2)==1);
        rotation.SetCurrentAngle(360);Check(second.rotation[1]==360);
        rotation.SetCurrentAngle(-360);Check(second.rotation[1]==360);
        rotation.SetCurrentAngle(-370);Check(second.rotation[1]==350);
        rotation.SetCurrentAngle(720);Check(second.rotation[1]==0);
        std::ostringstream notify_report;notifications.WriteReport(notify_report);
        Check(notify_report.str().find("Player-Movment")!=std::string::npos && notify_report.str().find("\"phase\":2,\"closed\":true,\"mode\":0")!=std::string::npos);
        failed=false;try{rotation.SetCurrentAngle(std::numeric_limits<float>::infinity());}catch(const std::invalid_argument&){failed=true;}
        Check(failed && second.rotation[1]==0);
        placement.ProcessWaitHandlers();std::ostringstream cleared_report;placement.WriteReport(cleared_report);
        Check(cleared_report.str().find("\"waits\":0")!=std::string::npos && notifications.Count(2)==0);
        {
            ArenaResources arena;
            for(const auto* name:{"C_NPC","Z_NPC"}) {
                SceneNpc npc;npc.name=name;npc.resource="TEST";npc.flags[0]=1;arena.catalog.npcs.push_back(npc);
                ArenaActor model;model.name=name;model.actor=FixtureActor();
                model.actor.atomic_spheres={{0,{0,0,0,1}}};
                if(model.name=="Z_NPC")model.actor.clips[0].name="Z01";
                model.animation="C02";arena.actors.push_back(std::move(model));
            }
            SceneNpcs npcs(arena,[](auto)->std::optional<std::vector<std::uint8_t>>{return {};});
            std::ostringstream trace;GameServices service(trace);
            service.set_npc_position=[&](std::string_view name,Point3 p){placement.SetNpc(npcs,name,p);};
            ScriptGlobals globals{};ScriptStack script(globals);
            script.Compile("npc-placement","void Run(){giNpcSetPos(\"C_NPC\",1,2,3);giNpcSetPos(\"Z_NPC\",4,5,6);giNpcSetPos(\"missing\",7,8,9);global_mvar=10400;}");
            Check(script.Push("npc-placement","void Run()",service).has_value() && script.Tick(0)==ScriptState::finished);
            Check(globals[0]==10400 && npcs.States()[0].position==Point3{1,2,3} && npcs.States()[1].position==Point3{4,5,6});
            Check(npcs.Playback(0)->Action()=="C01" && npcs.Playback(1)->Action()=="Z01" && notifications.Count(1)==2);
            placement.SetNpc(npcs,"C_NPC",{3,2,1});Check(notifications.Count(1)==2);
            std::ostringstream notice;notifications.WriteReport(notice);
            Check(notice.str().find("C_NPC-Player-Movment")!=std::string::npos && notice.str().find("Z_NPC-Player-Movment")!=std::string::npos);
            placement.ProcessWaitHandlers();Check(notifications.Count(1)==0);
            PlayerActions actions(roster,ActionMessage);PlayerTurns turns(roster,actions);turns.BindNpcs(&npcs);
            service.npc_turn=[&](const ScriptRequest& request){const auto& a=request.call.arguments;
                if(request.call.system_id==277)return turns.FaceNpcToNpc(request.token,std::get<std::string>(a[0]),std::get<std::string>(a[1]),std::get<bool>(a[2]));
                if(request.call.system_id==281)return turns.FaceNpcToCurrent(request.token,std::get<std::string>(a[0]),std::get<bool>(a[1]));
                return turns.StartNpc(request.token,std::get<std::string>(a[0]),std::get<float>(a[1]),std::get<bool>(a[2]));};
            ScriptGlobals turn_globals{};ScriptStack turn_script(turn_globals);
            turn_script.Compile("npc-turn","void Run(){giNpcSetDir(\"C_NPC\",90,false);global_mvar=1;giWait(.1);giNpcSetDir(\"Z_NPC\",180,true);global_mvar=2;}");
            Check(turn_script.Push("npc-turn","void Run()",service).has_value() && turn_script.Tick(0)==ScriptState::suspended && turn_globals[0]==1);
            Check(npcs.Playback(0)->Action()=="C02" && turns.Advance(.1f).empty() && npcs.States()[0].rotation[1]>0);
            Check(turns.Advance(1).empty() && npcs.States()[0].rotation[1]==90);
            Check(turn_script.Tick(.1)==ScriptState::suspended && turn_globals[0]==1);
            bool active_owner=false;try{turns.BindNpcs(nullptr);}catch(const std::logic_error&){active_owner=true;}Check(active_owner);
            Check(turns.Advance(.1f).empty() && npcs.States()[1].rotation[1]>0);
            auto done=turns.Advance(2);Check(done.size()==1 && npcs.States()[1].rotation[1]==180);
            Check(turn_script.Complete(done[0].token) && turn_script.Tick(0)==ScriptState::finished && turn_globals[0]==2);
            const auto face=service.Invoke({{84,1},{277,0,{std::string("C_NPC"),std::string("Z_NPC"),true}}});
            Check(face.suspend);auto faced=turns.Advance(10);Check(faced.size()==1 && faced[0].token==ScriptToken{84,1});
            Check(npcs.States()[0].rotation[1]>0 && npcs.States()[0].rotation[1]<45);
            Check(!service.Invoke({{84,2},{277,0,{std::string("missing"),std::string("Z_NPC"),true}}}).suspend);
            Check(!turns.StartNpc({81,1},"missing",45,true).suspend);
            bool bad_angle=false;try{(void)turns.StartNpc({81,2},"C_NPC",std::numeric_limits<float>::infinity(),true);}catch(const std::invalid_argument&){bad_angle=true;}Check(bad_angle);
            turns.BindNpcs(nullptr);bool unbound=false;try{(void)turns.StartNpc({81,3},"C_NPC",45,true);}catch(const std::logic_error&){unbound=true;}Check(unbound);
            service.set_npc_angle=[&](auto name,float angle){rotation.SetNpcAngle(npcs,name,angle);};
            const auto npc=npcs.FindPlacementNpc("C_NPC");
            npcs.SetPlacementNpcRotation(npc,{12.f,5.f,34.f});
            const auto angle=service.Invoke({{82,1},{286,0,{std::string("C_NPC"),25.f}}});
            Check(!angle.suspend && npcs.PlacementNpcRotation(npc)==Point3{12.f,25.f,34.f} &&
                  notifications.Count(2)==1);
            const auto missing=service.Invoke({{82,2},{286,0,{std::string("missing"),42.f}}});
            Check(!missing.suspend && notifications.Count(2)==1);
            std::ostringstream rotation_notice;notifications.WriteReport(rotation_notice);
            Check(rotation_notice.str().find("C_NPC-Player-Movment")!=std::string::npos &&
                  rotation_notice.str().find("\"phase\":2,\"closed\":true,\"mode\":0")!=std::string::npos);
            placement.ProcessWaitHandlers();
            Check(notifications.Count(2)==0);
            GameServices missing_service(trace);bool missing_binding=false;
            try{(void)missing_service.Invoke({{82,1},{276,0,{std::string("C_NPC"),45.f,true}}});}catch(const std::runtime_error&){missing_binding=true;}Check(missing_binding);
        }
        {
            const auto leader=roster.Leader();const auto leader_rotation=second.rotation,leader_position=second.position;
            const auto previous_rotation=roster.Slots()[0].rotation;
            roster.SetRotation(0,{17,5,29});const auto target_position=roster.Slots()[0].position;
            std::ostringstream trace;GameServices service(trace);service.set_player_angle=[&](auto index,float angle){rotation.SetAngle(index,angle);};
            ScriptGlobals globals{};ScriptStack script(globals);
            script.Compile("indexed-angle","void Run(){giPlayerSetAng(0,222);global_mvar=10400;}");
            Check(script.Push("indexed-angle","void Run()",service).has_value()&&script.Tick(0)==ScriptState::finished);
            Check(globals[0]==10400&&roster.Leader()==leader&&second.rotation==leader_rotation&&second.position==leader_position);
            Check(roster.Slots()[0].rotation==Point3{17,222,29}&&roster.Slots()[0].position==target_position&&notifications.Count(2)==1);
            std::ostringstream notice;notifications.WriteReport(notice);Check(notice.str().find("0-Player-Movment")!=std::string::npos);
            rotation.SetAngle(-1,33);rotation.SetAngle(4,44);
            Check(roster.Slots()[0].rotation==Point3{17,222,29}&&second.rotation==leader_rotation&&notifications.Count(2)==1);
            placement.ProcessWaitHandlers();Check(notifications.Count(2)==0);roster.SetRotation(0,previous_rotation);
        }
        {
            const auto leader_position=second.position,other_position=roster.Slots()[0].position;
            const auto floor_calls=placement_services.floors,grid_calls=placement_services.grids;
            placement_services.expected_index=0;
            std::ostringstream trace;GameServices service(trace);
            service.set_player_position=[&](std::int32_t index,Point3 position){placement.Set(index,position);};
            ScriptGlobals globals{};ScriptStack script(globals);
            script.Compile("indexed-placement","void Run(){giPlayerSetPos(0,9,8,7);global_mvar=10400;}");
            Check(script.Push("indexed-placement","void Run()",service).has_value()&&script.Tick(0)==ScriptState::finished);
            Check(globals[0]==10400 && roster.Slots()[0].position==Point3{9,8,7} && second.position==leader_position);
            Check(placement_services.floors==floor_calls && placement_services.grids==grid_calls && notifications.Count(1)==1);
            const auto animations=placement_services.animations;placement.Set(-1,{1,2,3});placement.Set(4,{1,2,3});
            Check(placement_services.animations==animations && notifications.Count(1)==1 && roster.Slots()[0].position==Point3{9,8,7});
            placement.ProcessWaitHandlers();roster.SetPosition(0,other_position);placement_services.expected_index=1;
            placement_services.expected_yaw=second.rotation[1];
            placement.Set(1,{0,1,0});
            Check(placement_services.floors==floor_calls+1 && placement_services.grids==grid_calls+1 && notifications.Count(1)==1);
            placement.ProcessWaitHandlers();
        }
        ReadyServices ready_services;ArenaReady ready("Q01","N01",roster,control,lock_services,ready_services);
        {
            PlayerRoster unloaded;ActorController unbound;
            ArenaReady not_restoring("Q01","Q01",unloaded,unbound,lock_services,ready_services);
            not_restoring.Restore(); // Original false branch needs no player/controller.
            ArenaReady restoring("Q01","Q01",unloaded,unbound,lock_services,ready_services,true);
            failed=false;try{restoring.Restore();}catch(const std::logic_error&){failed=true;}Check(failed);
            Check(ready_services.pets==0 && ready_services.grids==0);
        }
        {
            ReadyServices saved_services;
            ArenaReady no_initializer("M01","2",roster,control,lock_services,saved_services,true);
            no_initializer.RecordSavedSceneInitializer(false);
            Check(!no_initializer.Ready());
            no_initializer.CompleteSavedSceneLoad();
            Check(no_initializer.Ready() && saved_services.pets==0 && saved_services.grids==0);
            no_initializer.Restore();
            Check(saved_services.pets==0 && saved_services.grids==0);
            ArenaReady queued("M01","1",roster,control,lock_services,saved_services,true);
            queued.RecordSavedSceneInitializer(true);
            queued.CompleteSavedSceneLoad();
            Check(!queued.Ready());
            queued.Restore();
            Check(queued.Ready() && saved_services.pets==1 && saved_services.grids==1);
            queued.Restore();
            Check(saved_services.pets==1 && saved_services.grids==1);
        }
        const auto resets=control.State().reset_count;const auto hidden=ui.interaction_resets;const auto inputs=lock_services.inputs;
        ready.Restore();
        Check(ready_services.pets==0 && ready_services.grids==0 && ui.interaction_resets==hidden && lock_services.inputs==inputs);
        std::ostringstream untouched_report;ready.WriteReport(untouched_report);
        Check(untouched_report.str().find("\"calls\":0")!=std::string::npos && untouched_report.str().find("[0,0,0]")!=std::string::npos);
        ready.Run();Check(ready_services.pets==1 && ready_services.grids==1 && ui.interaction_resets==hidden+1 && lock_services.inputs==inputs+1);
        Check(!control.State().enabled && control.State().reset_count==resets && !ui.hud_visible);
        std::ostringstream ready_report;ready.WriteReport(ready_report);
        Check(ready_report.str().find("\"ready\":1")!=std::string::npos && ready_report.str().find("[123456,123456,123456]")!=std::string::npos);
        {
            ArenaReady restoring("Q01","N01",roster,control,lock_services,ready_services,true);
            restoring.Restore();
            Check(ready_services.pets==2 && ready_services.grids==2);
            std::ostringstream restored_report;restoring.WriteReport(restored_report);
            Check(restored_report.str().find("\"restoring\":0")!=std::string::npos && restored_report.str().find("\"ready\":1")!=std::string::npos);
            restoring.Restore();
            Check(ready_services.pets==2 && ready_services.grids==2);
        }
        ready_services.reject_pet=true;ArenaReady rejected_ready("Q01","N01",roster,control,lock_services,ready_services);
        failed=false;try{rejected_ready.Run();}catch(const std::logic_error&){failed=true;}Check(failed);
        std::ostringstream rejected_report;rejected_ready.WriteReport(rejected_report);
        Check(rejected_report.str().find("\"ready\":0")!=std::string::npos && rejected_report.str().find("[0,0,0]")!=std::string::npos);
        {
            ArenaReady restoring("Q01","N01",roster,control,lock_services,ready_services,true);
            failed=false;try{restoring.Restore();}catch(const std::logic_error&){failed=true;}Check(failed);
            std::ostringstream failed_restore;restoring.WriteReport(failed_restore);
            Check(failed_restore.str().find("\"restoring\":1")!=std::string::npos && failed_restore.str().find("[0,0,0]")!=std::string::npos);
            ready_services.reject_pet=false;restoring.Restore();
            Check(ready_services.pets==3 && ready_services.grids==3);
            ready_services.reject_pet=true;
        }
        lock_services.allow_clear=true;control.ResetAndSync(true,lock_services);
        ready_services.reject_pet=false;
        ArenaReady hint_ready("Q01","N01",roster,control,lock_services,ready_services);
        hint_ready.Run();Check(ready_services.shown==1 && ready_services.hint=="<dc0><df2>hut</df2></dc0><br/>");
        ArenaReady unmatched_ready("Q01","OTHER",roster,control,lock_services,ready_services);
        unmatched_ready.Run();Check(ready_services.shown==1);
        ready_services.window_available=false;const auto before_pets=ready_services.pets;
        ArenaReady unavailable_ready("Q01","N01",roster,control,lock_services,ready_services);
        unavailable_ready.Run();Check(ready_services.pets==before_pets && ready_services.shown==1);
        std::ostringstream unavailable_report;unavailable_ready.WriteReport(unavailable_report);Check(unavailable_report.str().find("\"completed\":false")!=std::string::npos);
        ready_services.window_available=true;
        control.ResetAndSync(false,lock_services);
        {
            PlayerActions actions(roster,ActionMessage);ActionHost host(actions);ScriptGlobals globals{};ScriptStack scripts(globals);
            scripts.Compile("action","void Run(){giPlayerDoAction(1,\"J08\",-1,true);global_mvar=7;}");
            Check(scripts.Push("action","void Run()",host).has_value() && scripts.Tick(0)==ScriptState::suspended && globals[0]==0);
            const auto token=*scripts.Pending();Check(actions.Advance(.75f).empty() && scripts.Tick(100)==ScriptState::suspended && globals[0]==0);
            const auto done=actions.Advance(.25f);Check(done.size()==1 && done[0].token==token && done[0].error.empty());
            Check(scripts.Complete(done[0].token) && scripts.Tick(0)==ScriptState::finished && globals[0]==7 && !scripts.Complete(done[0].token));
            Check(actions.Playback(1)->MessageName()=="hold" && actions.Playback(1)->Time()==1);
            Check(actions.Advance(5).empty() && actions.Playback(1)->Time()==1);
            Check(actions.Start({20,1},1,"J08",-1,true).suspend && actions.Start({21,1},1,"J08",-1,true).suspend);
            const auto replaced=actions.Advance(0);Check(replaced.size()==1 && replaced[0].token.context==20 && !replaced[0].error.empty());
            const auto second_done=actions.Advance(1);Check(second_done.size()==1 && second_done[0].token.context==21);
            Check(!actions.Start({22,1},1,"J08",-1,false).suspend && actions.Advance(1).empty());
            const auto prior_action=actions.Playback(1)->Action();
            Check(!actions.Start({23,1},1,"C14",1,false).suspend);
            Check(actions.Playback(1)->Action()==prior_action);
        }
        {
            PlayerActions actions(roster,ActionMessage);ActionHost host(actions);ScriptGlobals globals{};ScriptStack scripts(globals);
            scripts.Compile("ending","void Run(){giPlayerDoAction(1,\"J08\",-1,true);global_mvar=1;giPlayerUnHoldAct(1);giPlayerEndAction(1);global_mvar=2;}");
            Check(scripts.Push("ending","void Run()",host).has_value() && scripts.Tick(0)==ScriptState::suspended);
            const auto hold=actions.Advance(1);Check(hold.size()==1 && actions.Playback(1)->Time()==1);
            Check(scripts.Complete(hold[0].token) && scripts.Tick(0)==ScriptState::suspended && globals[0]==1);
            Check(actions.Playback(1)->Action()=="J08" && actions.Playback(1)->Time()==1);
            Check(actions.Advance(.5f).empty() && actions.Playback(1)->Time()==1.5f && scripts.Tick(20)==ScriptState::suspended);
            const auto end=actions.Advance(.5f);Check(end.size()==1 && end[0].token!=hold[0].token && end[0].error.empty());
            Check(actions.Playback(1)->Action()=="C01" && actions.Playback(1)->Time()==0);
            Check(scripts.Complete(end[0].token) && scripts.Tick(0)==ScriptState::finished && globals[0]==2 && !scripts.Complete(end[0].token));
            Check(actions.Advance(0).empty());
            std::ostringstream report;actions.WriteReport(report,false);
            Check(report.str().find("\"unhold_calls\":1")!=std::string::npos && report.str().find("\"completed_end_handlers\":1")!=std::string::npos && report.str().find("\"end_observed_complete\":true")!=std::string::npos);
            actions.Unhold(-1);Check(!actions.End({99,1},4).suspend);
            Check(!actions.Start({100,1},1,"J08",1,false).suspend);
            Check(actions.Advance(1).empty() && actions.Playback(1)->Time()==1 && actions.Playback(1)->MessageName().empty());
            Check(actions.Advance(1).empty() && actions.Playback(1)->Completed());
            Check(actions.Advance(0).empty() && actions.Playback(1)->Action()=="C01");
        }
        {
            PlayerActions actions(roster,ActionMessage);PlayerTurns turns(roster,actions);ActionHost host(actions);host.turns=&turns;
            ScriptGlobals globals{};ScriptStack scripts(globals);roster.SetRotation(1,{3,180,4});
            scripts.Compile("turn","void Run(){giPlayerSetDir(1,297,false);global_mvar=1;giWait(.1);giPlayerSetDir(1,186,true);global_mvar=2;}");
            Check(scripts.Push("turn","void Run()",host).has_value() && scripts.Tick(0)==ScriptState::suspended && globals[0]==1);
            Check(actions.Playback(1)->Action()=="C02" && roster.Slots()[1].rotation[1]==180);
            Check(turns.Advance(.1f).empty() && roster.Slots()[1].rotation[1]>180 && roster.Slots()[1].rotation[1]<297);
            Check(turns.Advance(1).empty() && roster.Slots()[1].rotation[1]==297);
            Check(actions.Playback(1)->Action()=="C02");actions.Advance(.25f);Check(actions.Playback(1)->Action()=="C01");
            Check(scripts.Tick(.1)==ScriptState::suspended && globals[0]==1);
            Check(turns.Advance(.05f).empty());actions.Advance(.05f);Check(globals[0]==1);
            auto done=turns.Advance(1);Check(done.size()==1 && roster.Slots()[1].rotation[1]==186);
            Check(scripts.Complete(done[0].token) && scripts.Tick(0)==ScriptState::finished && globals[0]==2 && !scripts.Complete(done[0].token));
            Check(turns.Advance(0).empty());actions.Advance(.25f);Check(actions.Playback(1)->Action()=="C01");
            Check(turns.Start({90,1},1,186,true).suspend);done=turns.Advance(0);Check(done.size()==1 && done[0].token==ScriptToken{90,1});
            Check(!turns.Start({91,1},-1,0,true).suspend && !turns.Start({92,1},4,0,true).suspend);
            const auto leader=roster.Leader();
            roster.SetRotation(leader,{3,180,4});
            auto object=roster.Slots()[leader].position;object[0]+=6;object[2]+=8;
            Check(!turns.FaceCurrentToObject({93,1},"missing",std::nullopt,true).suspend);
            Check(turns.FaceCurrentToObject({94,1},"surface01",object,true).suspend);
            Check(turns.Advance(.1f).empty());
            Check(turns.Cancel({94,1}) && !turns.Cancel({94,1}) && turns.Advance(10).empty());
            roster.SetRotation(leader,{3,180,4});
            Check(turns.FaceCurrentToObject({95,1},"surface01",object,true).suspend);
            done=turns.Advance(10);
            Check(done.size()==1 && done[0].token==ScriptToken{95,1});
            const auto rotation=roster.Slots()[leader].rotation;
            Check(rotation[0]==3 && rotation[2]==4 && rotation[1]!=180);
        }
        {
            const auto bytes=EquipmentFixture();std::istringstream input(bytes);auto catalog=ReadEquipment(input);
            Check(catalog.definitions.size()==3 && catalog.definitions.at(3500).fields.size()==58);
            for(std::size_t n=0;n<bytes.size();++n){bool rejected=false;try{std::istringstream cut(bytes.substr(0,n));(void)ReadEquipment(cut);}catch(const std::exception&){rejected=true;}Check(rejected);}
            auto bad=bytes+"x";bool rejected=false;try{std::istringstream trailing(bad);(void)ReadEquipment(trailing);}catch(const std::exception&){rejected=true;}Check(rejected);
            PlayerEquipment equipment(roster,catalog);const auto base=second.progress.base;
            equipment.Add(1,3500);Check(second.equipment[2]==1 && equipment.Instances()[0].definition==3500);
            Check(second.progress.effective.core[3]==base.core[3]+10 && second.progress.effective.core[4]==base.core[4]+5);
            Check(second.progress.effective.rates[0]==base.rates[0]+.25f && second.progress.hp==211 && second.progress.mp==31);
            equipment.Add(1,3500);Check(second.equipment[2]==2 && equipment.Instances().size()==2);
            Check(second.progress.effective.core[4]==base.core[4]+5);
            equipment.Add(1,3502);equipment.Add(1,3502);equipment.Add(1,3502);
            Check(second.equipment[4]==5 && second.equipment[5]==4 && second.progress.effective.core[4]==base.core[4]+15);
            equipment.Add(-1,3500);equipment.Add(4,3500);equipment.Add(1,9999);Check(equipment.Instances().size()==5);
            catalog.definitions.at(3501).skill=99;rejected=false;try{equipment.Add(1,3501);}catch(const std::exception&){rejected=true;}Check(rejected && equipment.Instances().size()==5);
            for(unsigned n=0;n<4;++n)equipment.Add(0,3500);
            std::ostringstream report;equipment.WriteReport(report);Check(report.str().find("\"recent\":[4,5,6,7,8,9]")!=std::string::npos);
            Check(roster.Slots()[0].equipment[2]==9 && second.equipment[2]==2);
            // 定义变化不能回写已创建的实例；新实例才使用新字段。
            catalog.definitions.at(3500).stats.core[0]=std::bit_cast<std::uint32_t>(-100);
            catalog.definitions.at(3500).stats.core[2]=std::bit_cast<std::uint32_t>(-10);
            first.progress.rage=150;equipment.Add(0,3500);
            Check(equipment.Instances()[1].snapshot.stats.core[0]==0 && equipment.Instances().back().snapshot.stats.core[0]==std::bit_cast<std::uint32_t>(-100));
            Check(first.progress.hp==110 && first.progress.mp==20 && first.progress.rage==100 && !first.progress.dead);
            // Rewards use the same owned collection without selecting an actor
            // or applying the equipped skill/stat refresh path.
            const auto slots=first.equipment;const auto hp=first.progress.hp;
            const auto attack=first.progress.effective.core[3];
            Check(equipment.Acquire(3501)==11 && equipment.Seen(3501));
            Check(first.equipment==slots && first.progress.hp==hp && first.progress.effective.core[3]==attack);
            Check(equipment.Instances().back().snapshot.skill==99);
            Check(equipment.Acquire(99999)==0 && equipment.Instances().size()==11);
            PlayerRoster unprepared;PlayerEquipment rewards(unprepared,catalog);
            Check(rewards.Acquire(3501)==1 && !unprepared.Prepared());
            Check(rewards.Recent().size()==1 && rewards.Recent().front()==1);

            PlayerRoster cabin;
            cabin.Prepare(roles,growth,[](auto){return FixtureActor();});
            cabin.EnterScene("Q01","N02");
            PlayerEquipment cabin_equipment(cabin,catalog);
            Check(cabin_equipment.ChangePartyMembership(2,true));
            cabin.SetLeader(2,[](auto selected){Check(selected==2u);});
            Check(cabin_equipment.ChangePartyMembership(0,false));
            const auto shared=cabin_equipment.Acquire(3500),valid=cabin_equipment.Acquire(3502);
            std::array<std::array<std::string,6>,4> equipment_text{};
            equipment_text[2][2]=std::to_string(shared);
            equipment_text[0][2]=std::to_string(shared);
            equipment_text[0][4]=std::to_string(valid);
            equipment_text[0][5]="999";
            cabin_equipment.RestoreSavedSlotTexts(equipment_text);
            std::ostringstream trace;
            GameServices services(trace);
            unsigned changes{},hints{};
            services.change_party_membership=[&](std::int32_t player,bool adding,bool hint){
                if(cabin_equipment.ChangePartyMembership(player,adding)){++changes;if(hint)++hints;}
            };
            (void)services.Invoke({{1,1},{100,0,{std::int32_t{0},false}}});
            const auto& member=cabin.Slots()[0];
            Check(changes==1 && hints==0 && cabin.Leader()==2 && cabin.Slots()[2].active && !member.active);
            Check(member.inventory_enabled && member.script_index==1 && member.combat_source.State().current[82]==1);
            Check(member.equipment[2]==0 && member.equipment[4]==valid && member.equipment[5]==0 && cabin.Slots()[2].equipment[2]==shared);
            const auto& nonmember=cabin.Slots()[3];
            Check(!nonmember.inventory_enabled);
            const auto nonmember_rage=nonmember.progress.rage;
            const auto nonmember_record=nonmember.combat_source.State().current;
            const auto member_hp=member.progress.hp,member_mp=member.progress.mp;
            services.fill_party_rage=[&]{cabin_equipment.FillPartyRage();};
            (void)services.Invoke({{1,2},{235,0,{}}});
            constexpr auto stored_rage_offset=136u+8u-85u;
            Check(member.progress.rage==100 && member.combat_source.State().current[stored_rage_offset]==100 &&
                  cabin.Slots()[2].progress.rage==100 && member.progress.hp==member_hp && member.progress.mp==member_mp);
            Check(nonmember.progress.rage==nonmember_rage && nonmember.combat_source.State().current==nonmember_record);
            (void)services.Invoke({{1,2},{100,0,{std::int32_t{0},true}}});
            (void)services.Invoke({{1,3},{100,0,{std::int32_t{-1},true}}});
            Check(changes==1 && hints==0);
            (void)services.Invoke({{1,4},{101,0,{std::int32_t{0},true}}});
            Check(changes==2 && hints==1 && !member.inventory_enabled && member.equipment[4]==valid && cabin.Slots()[2].script_index==0);
        }
        {
            PlayerRoster walking;walking.Prepare(roles,growth,[](auto){auto a=FixtureActor();a.atomic_spheres={{0,{0,0,0,1}}};return a;});
            walking.EnterScene("Q01","Q01");walking.SetPosition(0,{0,0,0});
            PlayerActions actions(walking,[](auto)->std::optional<std::vector<std::uint8_t>>{return {};});
            CollisionMesh collision;collision.floor={{{Point3{0,0,100},Point3{-100,0,-100},Point3{100,0,-100}},0,0,0}};Scene world;
            unsigned updates{};PlayerWalks walks(walking,actions,collision,world,[&](unsigned index,Point3 position,Point3 rotation){Check(index==0 && std::isfinite(position[0]) && std::isfinite(rotation[1]));++updates;});
            Check(!walks.Active());
            Check(!walks.Start({1,1},0,{20,0,0},false).suspend && actions.Playback(0)->Action()=="C02");
            Check(walks.Active());
            Check(walks.End({1,2},0).suspend);std::vector<PlayerWalkCompletion> done;
            for(unsigned i=0;i<100 && done.empty();++i){(void)actions.Advance(.05f);done=walks.Advance(.05f);}
            Check(done.size()==1 && done[0].token==ScriptToken{1,2} && done[0].error.empty() && updates>5 && !walks.Active() && walks.Requested());
            Check(std::abs(walking.Slots()[0].position[0]-20)<.01f && std::abs(walking.Slots()[0].rotation[1]-90)<.01f && actions.Playback(0)->Action()=="C01");
            Check(walks.Start({1,3},0,{0,0,0},true).suspend);done.clear();
            for(unsigned i=0;i<100 && done.empty();++i)done=walks.Advance(.05f);
            Check(done.size()==1 && done[0].token==ScriptToken{1,3} && std::abs(walking.Slots()[0].position[0])<.01f);
            std::ostringstream current_trace;GameServices current_service(current_trace);
            current_service.player_walk=[&](const ScriptRequest& r){const auto& a=r.call.arguments;return walks.StartCurrent(r.token,{std::get<float>(a[0]),std::get<float>(a[1]),std::get<float>(a[2])},std::get<bool>(a[3]));};
            const auto current=current_service.Invoke({{1,6},{259,0,{10.f,0.f,0.f,true}}});
            Check(current.suspend);done.clear();for(unsigned i=0;i<100 && done.empty();++i)done=walks.Advance(.05f);
            Check(done.size()==1 && done[0].token==ScriptToken{1,6} && std::abs(walking.Slots()[0].position[0]-10)<.01f);
            Check(!walks.Start({1,4},-1,{0,0,0},true).suspend);
            const auto inactive=walking.Slots()[1].position;
            Check(walks.Start({1,5},1,{20,0,0},true).suspend);
            for(unsigned i=0;i<5;++i)Check(walks.Advance(.05f).empty());
            Check(walking.Slots()[1].position==inactive);
            const auto start=walking.Slots()[0].position;const Point3 target{15,0,0};
            const auto face=walks.ControllerTargetFace(target);Check(face!=0);
            Check(walks.RequestControllerPath(0,start,target,face));
            walks.SetControllerPathSpeed(0,45);walks.AddControllerPathVelocity(0,{1,0,0});
            Check(walks.ControllerPathActive(0));
            for(unsigned i=0;i<100 && walks.ControllerPathActive(0);++i)(void)walks.Advance(.05f);
            Check(!walks.ControllerPathActive(0) && std::abs(walking.Slots()[0].position[0]-15)<.01f);
            current_service.player_walk=[&](const ScriptRequest& r){
                Check(r.call.system_id==260);const auto& a=r.call.arguments;
                return walks.Start(r.token,std::get<std::int32_t>(a[0]),
                    {std::get<float>(a[1]),std::get<float>(a[2]),std::get<float>(a[3])},std::get<bool>(a[4]),true);
            };
            Check(current_service.Invoke({{1,7},{260,0,{std::int32_t{0},25.f,0.f,0.f,true}}}).suspend);
            Check(actions.Playback(0)->Action()=="C02");
            // CollisionActor may consume the path's initial node (the
            // starting pose) in a tick with zero displacement.
            for(unsigned frame=0;frame<8 && walking.Slots()[0].position[0]<=15.f;++frame)
                Check(walks.Advance(.05f).empty());
            Check(walking.Slots()[0].position[0]>15.f && walking.Slots()[0].position[0]<25.f);
            Check(std::abs(walking.Slots()[0].rotation[1]-270.f)<.01f);
            done.clear();for(unsigned i=0;i<100 && done.empty();++i)done=walks.Advance(.05f);
            Check(done.size()==1 && done[0].token==ScriptToken{1,7} && !walks.ControllerPathActive(0) &&
                  std::abs(walking.Slots()[0].position[0]-25.f)<.01f);
        }
        {
            PlayerRoster players;ActorController controller;MonsterPlayerView view(players,controller);
            Check(!view.ControlledActor().address);
            Check(!players.FindActorIdentity(PlayerRoster::ActorIdentityValue(0)).has_value());
            players.Prepare(roles,growth,[](auto){auto actor=FixtureActor();actor.atomic_spheres={{0,{2,3,4,5}}};return actor;});
            players.EnterScene("Q01","N01");players.SetPosition(0,{10,20,30});players.SetRotation(0,{0,90,0});
            controller.Initialize(1280,720,FixtureActor);controller.SelectActor(0,1);
            Check(!view.UsesExternalIdentities() && players.ActorIdentity(0)==MonsterPlayerView::Token(0));
            Check(players.FindActorIdentity(players.ActorIdentity(0))==std::optional<std::uint32_t>{0});
            Check(!players.FindActorIdentity(players.ActorIdentity(0)+1).has_value());
            auto& original=const_cast<pal4::PalActorControlState&>(controller.OriginalState());
            original.words[1]=2;
            bool mismatch=false;try{(void)view.ControlledActor();}catch(const std::logic_error&){mismatch=true;}
            Check(mismatch);original.words[1]=1;
            std::array<std::uint32_t,4> identities{0x123400u,0x123800u,0,0};
            MonsterPlayerView live(players,controller,[&](std::uint32_t index){return identities.at(index);});
            Check(live.UsesExternalIdentities() && live.ControlledActor().address==identities[0]);
            Check(live.Target(identities[0]).position==Point3{10,20,30});
            identities[1]=identities[0];
            bool duplicate=false;try{(void)live.ControlledActor();}catch(const std::logic_error&){duplicate=true;}
            Check(duplicate);identities[1]=0x123800u;
            identities[0]=0;
            bool unregistered=false;try{(void)live.ControlledActor();}catch(const std::logic_error&){unregistered=true;}
            Check(unregistered);identities[0]=0x123400u;
            identities[0]=0x123c00u;
            bool stale=false;try{(void)live.Target(0x123400u);}catch(const std::invalid_argument&){stale=true;}
            Check(stale && live.ControlledActor().address==0x123c00u);identities[0]=0x123400u;
            const auto snapshot=view.ControlledActor();Check(snapshot.address==MonsterPlayerView::Token(0) && snapshot.active && snapshot.position==Point3{10,20,30});
            const auto sphere=ActorBindSphere(*players.Slots()[0].actor);Check(sphere && snapshot.half_height==(*sphere)[3]);
            const auto matrix=InstanceMatrix(players.Slots()[0].position,players.Slots()[0].rotation);
            for(unsigned axis=0;axis<3;++axis)Check(std::abs(snapshot.collision_position[axis]-(matrix[axis]*(*sphere)[0]+matrix[4+axis]*(*sphere)[1]+matrix[8+axis]*(*sphere)[2]+matrix[12+axis]))<.0001f);
            const auto target=view.Target(snapshot.address);Check(target.active && target.position==snapshot.position);
            Check(!view.Target(MonsterPlayerView::Token(1)).active);
            bool rejected=false;try{(void)view.Target(snapshot.address+1);}catch(const std::invalid_argument&){rejected=true;}Check(rejected);
            players.EnterScene("Q01","N01",1);controller.SelectActor(1,1);
            Check(live.ControlledActor().address==identities[1] && !live.Target(identities[0]).active);
            Check(view.ControlledActor().address==MonsterPlayerView::Token(1) && view.ControlledActor().active && !view.Target(snapshot.address).active);
            Check(view.RetainedTargetDoubleHeight(snapshot.address)==2.0*(*sphere)[3]);
            bool bad_retained=false;try{(void)view.RetainedTargetDoubleHeight(snapshot.address+1);}catch(const std::invalid_argument&){bad_retained=true;}
            Check(bad_retained);
            controller.Shutdown();Check(!view.ControlledActor().address);
        }
        {
            PlayerRoster free_players;free_players.Prepare(roles,growth,[](auto){auto actor=FixtureActor();actor.clips.push_back({"C03",1,{}});actor.atomic_spheres={{0,{0,0,0,5}}};return actor;});
            free_players.EnterScene("Q01","N01");free_players.SetPosition(0,{0,1,-30});
            ActorController free_control;free_control.Initialize(1280,720,FixtureActor);free_control.SelectActor(0,1);
            SceneUi free_ui;LockServices reset(free_ui);reset.allow_clear=true;free_control.ResetAndSync(true,reset);
            PlayerActions free_actions(free_players,ActionMessage);
            CollisionTriangle a{{Point3{-200,0,-200},Point3{200,0,-200},Point3{-200,0,200}},0,0,0};
            CollisionTriangle b{{Point3{200,0,-200},Point3{200,0,200},Point3{-200,0,200}},0,0,1};
            const std::array floor_geometry{a,b};SceneMovement floor(floor_geometry);
            CollisionTriangle wall_a{{Point3{-200,-100,0},Point3{200,-100,0},Point3{-200,100,0}},1,0,0};
            CollisionTriangle wall_b{{Point3{200,-100,0},Point3{200,100,0},Point3{-200,100,0}},1,0,1};
            const std::array wall_geometry{wall_a,wall_b};SceneCollision collision;collision.Add(CollisionGroup::wall,wall_geometry);
            FreeMovementServices services(free_players);
            bool fail_camera=false;
            PlayerFreeMovement movement(free_players,free_control,free_actions,floor,collision,services,[&]{if(fail_camera)throw std::runtime_error("camera fixture failure");services.order+='C';});
            FreeControlInput input;input.forward=true;ControlCameraBasis camera{{1,0,0},{0,0,1}};bool moved=false;
            const auto dispatch=[&](Point3 direction,float elapsed){moved=movement.Advance(direction,elapsed);};
            Check(free_control.UpdateFreeInput(input,camera,free_players.Slots()[0].position,.05f,dispatch) && moved);
            Check(services.order=="CAPF" && free_actions.Playback(0)->Action()=="C03");
            Check(std::abs(free_players.Slots()[0].position[2]+21.505f)<.001f && free_players.Slots()[0].position[1]==0);
            input={};Check(!free_control.UpdateFreeInput(input,camera,free_players.Slots()[0].position,.05f,dispatch));
            const auto approach_position=free_players.Slots()[0].position;
            input.right=true;services.order.clear();
            Check(free_control.UpdateFreeInput(input,camera,free_players.Slots()[0].position,.05f,dispatch) && moved);
            // 原前视线段会在本帧清零朝墙位移，但位置提交后仍更新朝向。
            Check(services.order=="CPF" && free_players.Slots()[0].position==approach_position);
            Check(std::abs(free_players.Slots()[0].rotation[1]-90)<.01f);
            const auto wall_position=free_players.Slots()[0].position;services.order.clear();Check(movement.Advance({1,0,0},.05f));
            Check(free_players.Slots()[0].position[0]>wall_position[0]+8 && std::abs(free_players.Slots()[0].position[2]-wall_position[2])<.001f);
            free_players.SetPosition(0,{500,0,500});const auto before=free_players.Slots()[0].position,rotation=free_players.Slots()[0].rotation;
            services.order.clear();Check(!movement.Advance({-1,0,0},.05f));
            Check(services.order=="C" && free_players.Slots()[0].position==before && free_players.Slots()[0].rotation==rotation);
            free_control.ResetAndSync(false,reset);services.order.clear();Check(!movement.Advance({1,0,0},.05f) && services.order.empty());
            free_control.ResetAndSync(true,reset);free_control.SetMovementMode(0);free_players.SetPosition(0,{0,0,-30});free_players.SetRotation(0,{0,0,0});
            services.order.clear();Check(movement.Advance({0,0,1},.05f));
            Check(services.order=="CAPF" && free_actions.Playback(0)->Action()=="C02" && std::abs(free_players.Slots()[0].position[2]+26.602f)<.001f);
            std::ostringstream report;movement.WriteReport(report);Check(report.str().find("\"rejected\":1")!=std::string::npos && report.str().find("\"disabled\":1")!=std::string::npos);
            free_control.SelectActor(0,0);free_control.ResetAndSync(true,reset);free_control.SetMovementMode(1);
            free_players.SetPosition(0,{0,0,-30});free_players.SetRotation(0,{0,0,0});services.order.clear();
            input={};input.forward=true;
            Check(free_control.UpdateEventInput(input,.05f,[&](auto command,auto elapsed){Check(movement.AdvanceDiscrete(command,elapsed,true));}));
            Check(services.order=="CAPGF" && std::abs(free_players.Slots()[0].position[2]+21.505f)<.001f);
            std::ostringstream discrete_report;movement.WriteReport(discrete_report);const auto diagnostic=discrete_report.str();
            Check(diagnostic.find("\"actor_height\":10")!=std::string::npos && diagnostic.find("\"requested_delta\":[0,0,")!=std::string::npos && diagnostic.find("\"resolved_delta\":[0,0,")!=std::string::npos);
            Check(diagnostic.find("\"discrete_capture\":{\"version\":1,\"mode\":\"discrete\",\"valid\":true,\"command\":1")!=std::string::npos);
            Check(diagnostic.find("\"elapsed_bits\":"+std::to_string(std::bit_cast<std::uint32_t>(.05f)))!=std::string::npos && diagnostic.find("\"initial_position_bits\":[0,0,3253731328]")!=std::string::npos);
            Check(diagnostic.find("\"final_position_bits\"")!=std::string::npos && diagnostic.find("\"ground_output_bits\"")!=std::string::npos);
            const auto distance_at=diagnostic.find("\"distance\":");Check(distance_at!=std::string::npos && std::stod(diagnostic.substr(distance_at+11))>8.4);
            Check(movement.AdvanceDiscrete(1,.05f,true));std::ostringstream blocked_report;movement.WriteReport(blocked_report);
            Check(blocked_report.str().find("\"resolved_delta\":[0,0,0]")!=std::string::npos);
            services.order.clear();input={};input.right=true;
            Check(free_control.UpdateEventInput(input,.05f,[&](auto command,auto elapsed){Check(movement.AdvanceDiscrete(command,elapsed,false));}));
            Check(services.order=="CAG" && std::abs(free_players.Slots()[0].rotation[1]-6.345f)<.001f);
            std::ostringstream turn_report;movement.WriteReport(turn_report);Check(turn_report.str().find("\"requested_delta\":[0,0,0],\"resolved_delta\":[0,0,0]")!=std::string::npos);
            Check(turn_report.str().find("\"command\":3")!=std::string::npos && turn_report.str().find("\"requested_delta_bits\"")==std::string::npos && turn_report.str().find("\"ground_output_bits\"")==std::string::npos);
            fail_camera=true;bool camera_failed=false;try{(void)movement.AdvanceDiscrete(1,.05f,true);}catch(const std::runtime_error&){camera_failed=true;}fail_camera=false;
            std::ostringstream failed_discrete;movement.WriteReport(failed_discrete);
            Check(camera_failed && failed_discrete.str().find("\"valid\":false,\"command\":1")!=std::string::npos && failed_discrete.str().find("\"initial_position_bits\"")!=std::string::npos && failed_discrete.str().find("\"final_position_bits\"")!=std::string::npos && failed_discrete.str().find("\"forward_bits\"")==std::string::npos);
            free_players.SetPosition(0,{500,0,500});const auto outside=free_players.Slots()[0].position;services.order.clear();
            Check(movement.AdvanceDiscrete(1,.05f,true) && free_players.Slots()[0].position==outside && services.order=="CA");
            free_actions.SetTaskSpeed(0,1.4f);const auto time=free_actions.Playback(0)->Time();(void)free_actions.Advance(.1f);
            Check(std::abs(free_actions.Playback(0)->Time()-time-.14f)<.001f);
            free_actions.SetTaskSpeed(0,1);bool bad_speed=false;try{free_actions.SetTaskSpeed(0,-1);}catch(const std::invalid_argument&){bad_speed=true;}Check(bad_speed);
            free_players.SetPosition(0,{0,0,-30});free_players.SetRotation(0,{0,0,0});
            free_actions.SelectTaskAction(0,"C01");free_control.SetAnalogMovementTuning(1,1.25f);services.order.clear();
            Check(free_control.State().input.event_mode==1 && movement.AdvanceModern({1,0,0},.02f));
            Check(free_control.State().input.result==1);
            std::ostringstream modern_report;movement.WriteReport(modern_report);
            Check(modern_report.str().find("\"mode\":\"modern\",\"valid\":false")!=std::string::npos && modern_report.str().find("\"forward_bits\"")==std::string::npos);
            Check(services.order=="CAPFG" && std::abs(free_players.Slots()[0].position[2]+25.7525f)<.001f);
            Check(std::abs(free_players.Slots()[0].rotation[1]-90)<.01f);
            bool legacy_rejected=false;try{(void)movement.Advance({1,0,0},.02f);}catch(const std::logic_error&){legacy_rejected=true;}Check(legacy_rejected);
            free_control.ResetAndSync(false,reset);const auto modern_stopped=free_players.Slots()[0].position;
            Check(!movement.AdvanceModern({1,0,0},.02f) && free_players.Slots()[0].position==modern_stopped);
            Check(free_control.State().input.result==0);
        }
        placement_services.reject_floor=true;failed=false;
        try{placement.SetCurrent({0,2,0});}catch(const std::runtime_error&){failed=true;}Check(failed && second.position==Point3{0,2,0});
        std::ostringstream failed_report;placement.WriteReport(failed_report);
        Check(failed_report.str().find("\"phase\":\"floor_attributes\"")!=std::string::npos && failed_report.str().find("\"completed\":false")!=std::string::npos);
        loaded=0;failed=false;
        try{roster.Prepare(roles,growth,[&](std::string_view){if(++loaded==3)throw std::runtime_error("load failure");return FixtureActor();});}
        catch(const std::exception&){failed=true;}
        Check(failed && !roster.Prepared());for(const auto& slot:roster.Slots())Check(!slot.actor);
        failed=false;try{roster.Prepare(roles,{},[](std::string_view){return FixtureActor();});}
        catch(const std::exception&){failed=true;}Check(failed && !roster.Prepared());
        roster.Prepare(roles,growth,[](std::string_view){return FixtureActor();});roster.Clear();Check(!roster.Prepared());
        std::cout<<"player initialization data checks passed\n";
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
