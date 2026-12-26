#include "core/combat/combat_player_equipment.h"
#include "core/combat/combat_player_model.h"
#include "core/characters/original_player_data.h"
#include "core/inventory/equipment_inventory.h"
#include "core/scripting/native_script_event_router.h"
#include <filesystem>
#include <iostream>
#include <stdexcept>

using namespace pal4::portable;
namespace {
void Check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
struct Stats final:ICombatLiveStatEvents {
    void MirrorCurrentStat4(std::int32_t) override{}
    void HealthStateChanged(std::int32_t,std::int32_t) override{}
    void BecameAlive() override{}
    void CurrentStatChanged(std::uint32_t,std::int32_t,std::int32_t) override{}
};
struct Lifecycle final:ICombatModelLifecycle {
    bool CombatInactive() const override{return false;}
    void InitializeFrame(Actor&,ActorPlayback&) override{}
    void DisableCamera(Actor&,ActorPlayback&) override{}
    void Deactivate(Actor&,ActorPlayback&,std::uint32_t) override{}
};
struct HandRequests final:ICombatPlayerHandModels {
    ArenaSource& source;std::vector<CombatHandLoadRequest> calls;bool fail{};
    explicit HandRequests(ArenaSource& value):source(value){}
    std::uint32_t Load(CombatPlayerModel&,ICombatSceneModel& model,const CombatHandLoadRequest& request) override{
        const auto view=model.View();
        Check(!view.actor.mesh.vertices.empty() && !view.playback.ModelName().empty(),"equipment did not receive actual cached body");
        calls.push_back(request);
        const auto bytes=source.ReadObjectMember("gamedata\\PALWeapon\\"+request.text[0]+"\\",request.text[0]+".dff");
        Check(bytes && bytes->size()>12,"selected hand DFF is missing from original CPK");
        Check(request.alternate_resource && request.hook==(request.right?"hook_RHWeapon":"hook_LHWeapon"),"hand request context differs");
        if(fail)throw std::runtime_error("controlled hand resource failure");
        return static_cast<std::uint32_t>(calls.size());
    }
};
std::string Text(const EquipmentDefinition& item,std::string_view name){
    for(const auto& field:item.fields)if(field.name==name)return std::get<std::string>(field.value);
    throw std::logic_error("original equipment text field missing");
}
}
int main(int argc,char** argv){
    try{
        if(argc!=2)throw std::invalid_argument("expected original gamedata directory");
        const auto data=ReadOriginalPlayerData(ReadOriginalDatabasePackage(argv[1]));
        auto source=std::make_shared<ArenaSource>(std::filesystem::path(argv[1]));
        PlayerRoster scene;scene.Prepare(data.roles,data.upgrades,[&](std::string_view name){
            return source->ReadOriginalActorResource("gamedata\\PALActor\\"+std::string(name)+"\\",name,{},true);
        });
        PlayerEquipment equipment(scene,data.equipment);
        // Original Q01 calls captured at the held source checkpoint.
        equipment.Add(0,3586);equipment.Add(0,3501);
        // Q13 func5003's exact weapon must be loose in stock. An equipped
        // copy alone must not satisfy the quest or be removed in its place.
        Check(scene.Slots()[0].inventory_enabled && !equipment.FindScriptInventoryEquipment(3501u) &&
              !equipment.FindScriptInventoryEquipment(0xffffffffu),"script query counted equipped or unknown equipment");
        const auto first_loose=equipment.Acquire(3501u);
        const auto second_loose=equipment.Acquire(3501u);
        Check(first_loose && second_loose && equipment.FindScriptInventoryEquipment(3501u)==first_loose,
              "script query did not find the original first loose copy");
        Check(equipment.Stock().Remove(first_loose) && equipment.FindScriptInventoryEquipment(3501u)==second_loose &&
              equipment.Stock().Remove(second_loose) && !equipment.FindScriptInventoryEquipment(3501u),
              "script removal did not consume exactly the selected loose copy");
        // Exercise the UI-facing typed path against the original equipment
        // catalog and the actual Player/stock owners, without synthesizing a
        // new item during the equip operation.
        const auto original_weapon=scene.Slots()[0].equipment[0];
        const auto candidate=equipment.Acquire(3501u);
        const auto stock_size=equipment.Instances().size();
        const auto status=equipment.EvaluateEquip(0,candidate);
        Check(status.status==EquipmentSelectionStatus::allowed && status.slot==0,
              "original level-one weapon was not eligible for Tianhe");
        const auto equipped=equipment.EquipExisting(0,candidate);
        Check(equipped.status==EquipmentSelectionStatus::allowed && scene.Slots()[0].equipment[0]==candidate &&
              equipment.Instances().size()==stock_size && equipment.IsEquipped(candidate),
              "existing equipment was not installed on its original owner");
        Check(equipment.EvaluateEquip(0,candidate).status==EquipmentSelectionStatus::already_equipped,
              "equipped instance was offered a second time");
        Check(!equipment.RemoveUnequipped(candidate) && equipment.IsEquipped(candidate) &&
              equipment.Instances().size()==stock_size,
              "discard removed an equipped instance");
        Check(equipment.UnequipSlot(0,0) && scene.Slots()[0].equipment[0]==0 &&
              !equipment.IsEquipped(candidate) && equipment.Instances().size()==stock_size,
              "unequip did not preserve stock ownership");
        const auto before_preview=scene.Slots()[0].combat_source.State().current;
        const auto preview=equipment.PreviewStats(0,original_weapon);
        Check(preview && preview->core[3]>before_preview[4] && !scene.Slots()[0].equipment[0] &&
              scene.Slots()[0].combat_source.State().current==before_preview &&
              equipment.Instances().size()==stock_size,"weapon preview missing or mutated the player");
        Check(equipment.EquipExisting(0,original_weapon).status==EquipmentSelectionStatus::allowed &&
              scene.Slots()[0].equipment[0]==original_weapon,
              "typed equip failed to restore the original weapon");
        Check(!equipment.PreviewStats(0,original_weapon) &&
              preview->core==scene.Slots()[0].progress.effective.core &&
              preview->elements==scene.Slots()[0].progress.effective.elements,
              "attribute preview differs from actual equipment refresh");
        Check(equipment.RemoveUnequipped(candidate) && !equipment.RemoveUnequipped(candidate) &&
              equipment.Instances().size()+1==stock_size && equipment.Seen(3501u) &&
              scene.Slots()[0].equipment[0]==original_weapon,
              "typed discard did not remove exactly one loose sequence");
        const auto& player=scene.Slots()[0];Stats stats;
        CombatPlayerModel combat(player,equipment.Instances(),player.role.Text("RA_MODEL"),stats);
        CombatActorRegistry registry;const auto actor=registry.Register(combat);
        Lifecycle lifecycle;CombatModelPool pool(source,lifecycle);
        std::int32_t story=20300;
        HandRequests hands(*source);CombatPlayerEquipment activation(hands,[&story]{return story;});
        combat.BindCache(registry,actor,pool,activation);combat.Cache().Activate();
        Check(hands.calls.size()==1,"Q01 Player did not issue one hand load");
        const auto sequence=combat.Equipment()[0];const EquipmentInstance* weapon{};
        for(const auto& item:combat.EquipmentInstances())if(item.sequence==sequence)weapon=&item;
        Check(weapon && weapon->definition==3501,"Q01 original weapon instance differs");
        const auto& request=hands.calls[0];
        Check(!request.right && request.role_slot==0 && request.text[0]==Text(weapon->snapshot,"EA_MODEL") &&
              request.text[1]==Text(weapon->snapshot,"EA_TEXTURE") && request.text[2]==Text(weapon->snapshot,"EA_EF1") &&
              request.text[3]==Text(weapon->snapshot,"EA_EF2") && request.text[4]==Text(weapon->snapshot,"EA_EF3"),"original Q01 hand request fields differ");
        Check(combat.Model().mesh.vertices.size()>0 && combat.Playback().ModelName()==combat.RequestedModel(),"cache consumer did not retain body");
        pal4::NativeScriptEventRouter router;unsigned touches{};
        combat.Cache().RestoreRequestedModel(router,[&]{++touches;});
        Check(touches==1 && combat.Cache().Active() && combat.Playback().ModelName()==combat.RequestedModel(),"restore of requested model changed the active model");
        bool missing_skills_rejected=false;
        try{combat.Cache().RestoreRequestedModel(router,{});}catch(const std::logic_error&){missing_skills_rejected=true;}
        Check(missing_skills_rejected,"model restore accepted missing SkillSystem");
        std::cout<<"Q01 weapon="<<weapon->definition<<" model="<<request.text[0]<<" hook="<<request.hook<<'\n';
        combat.Cache().DeactivateCurrent();hands.fail=true;bool rejected=false;
        bool inactive_restore_rejected=false;
        try{combat.Cache().RestoreRequestedModel(router,[&]{++touches;});}catch(const std::logic_error&){inactive_restore_rejected=true;}
        Check(inactive_restore_rejected && touches==1,"inactive model restore was accepted or touched SkillSystem");
        try{combat.Cache().Activate();}catch(const std::runtime_error&){rejected=true;}
        Check(rejected && combat.Cache().Active(),"hand failure did not preserve original partial activation");
        combat.Cache().DeactivateCurrent();hands.fail=false;combat.Cache().Close();registry.Unregister(actor);
        // The factory may span multiple encounters. T01 uses a different
        // body and a story-selected sword, without replacing equipped 3501.
        for(const auto progress : {20300,120299,120300}){
            story=progress;
            hands.calls.clear();
            CombatPlayerModel archer(player,equipment.Instances(),player.role.Text("RA_MODEL"),stats);
            const auto id=registry.Register(archer);
            archer.BindCache(registry,id,pool,activation);
            archer.Cache().Activate();
            archer.Cache().PrepareStunt("T01");
            const bool early=story<120300;
            Check(archer.Playback().ModelName()=="101T01" && hands.calls.size()==2 &&
                  !hands.calls[1].right && hands.calls[1].text[0]==(early?"JQ02A":"JQJA") &&
                  hands.calls[1].text[1]==(early?"JQ02":"JQJ1"),
                  "T01 stunt hand did not follow current story");
            archer.Cache().RestoreRequestedModel(router,[&]{++touches;});
            Check(archer.Playback().ModelName()==archer.RequestedModel() && archer.Equipment()[0]==sequence,
                  "T01 changed the ordinary model or equipped weapon");
            archer.Cache().Close();registry.Unregister(id);
        }
        // Original M01 equips the second Player with these two records.
        equipment.Add(1,3526);equipment.Add(1,3604);hands.calls.clear();
        const auto& companion_source=scene.Slots()[1];
        CombatPlayerModel companion(companion_source,equipment.Instances(),companion_source.role.Text("RA_MODEL"),stats);
        const auto companion_actor=registry.Register(companion);
        companion.BindCache(registry,companion_actor,pool,activation);companion.Cache().Activate();
        Check(hands.calls.size()==2 && !hands.calls[0].right && hands.calls[1].right &&
              hands.calls[0].role_slot==1 && hands.calls[1].role_slot==1,"M01 companion hand order or role slot differs");
        const EquipmentInstance* companion_weapon{};
        for(const auto& item:companion.EquipmentInstances())if(item.sequence==companion.Equipment()[0])companion_weapon=&item;
        Check(companion_weapon && companion_weapon->definition==3526,"M01 companion weapon differs");
        const auto common=Text(companion_weapon->snapshot,"EA_MODEL");
        const auto left=Text(companion_weapon->snapshot,"EA_LHAND"),right=Text(companion_weapon->snapshot,"EA_RHAND");
        Check(hands.calls[0].text[0]==(left.empty()?common:left) && hands.calls[1].text[0]==(right.empty()?common:right),"M01 companion selected wrong hand variants");
        std::cout<<"M01 weapon="<<companion_weapon->definition<<" left="<<hands.calls[0].text[0]<<" right="<<hands.calls[1].text[0]<<'\n';
        companion.Cache().Close();registry.Unregister(companion_actor);
        Check(!scene.Slots()[1].inventory_enabled &&
              equipment.EvaluateEquip(0,scene.Slots()[1].equipment[0]).status==EquipmentSelectionStatus::already_equipped,
              "inactive companion equipment was offered to another player");
        std::cout<<"original equipment selection through actual Player cache passed; hand attachment is a controlled receiver\n";
        return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
