#include "core/scene/scene_player_equipment_refresh.h"
#include "core/scene/scene_player_skill_collection.h"
#include "core/scene/scene_player_skill_execution.h"
#include "core/characters/player_manager_slot_script_data.h"
#include "core/combat/combat_actor_status.h"
#include "core/objects/game_object_property_access.h"
#include "core/base/random_number_generator.h"
#include <algorithm>
#include <bit>
#include <optional>
#include <stdexcept>
#include <utility>

namespace pal4::portable {
namespace {
void Require(bool condition,const char* message){if(!condition)throw std::logic_error(message);}
class Refresh final:public IPlayerManagerSlotScriptRuntime,public IGameObjectPropertyRuntime,public ICombatActorStatusRuntime {
public:
    Refresh(PlayerActorState& value,std::uint32_t token,const std::array<std::uint32_t,6>& slots,
            std::span<const EquipmentInstance> inventory)
        :state(value),actor(token),equipment(slots),instances(inventory){}
    PlayerActorState& state;std::uint32_t actor;const std::array<std::uint32_t,6>& equipment;
    std::span<const EquipmentInstance> instances;ScenePlayerSkillCollection* skills{};
    GameObjectPropertyState Image()const{
        GameObjectPropertyState result;std::copy(state.base.begin(),state.base.end(),result.words.begin()+1);
        std::copy(state.current.begin(),state.current.end(),result.words.begin()+85);return result;
    }
    void Store(const GameObjectPropertyState& image){std::copy_n(image.words.begin()+1,84,state.base.begin());std::copy_n(image.words.begin()+85,84,state.current.begin());}
    std::uint32_t GetValue(std::uint32_t object,std::uint32_t index)override{Require(object==actor,"foreign Scene refresh actor");return GameObjectPropertyAccess::GetIndexed136(Image(),index);}
    std::uint32_t GetMaximum(std::uint32_t object,std::uint32_t index)override{Require(object==actor,"foreign Scene refresh maximum");return state.current.at(1+index);}
    std::uint32_t SetValue(std::uint32_t object,std::uint32_t index,std::uint32_t value)override{
        Require(object==actor,"foreign Scene refresh setter");image_for_vital=Image();
        const auto result=GameObjectPropertyAccess::SetIndexed136(image_for_vital,actor,index,std::bit_cast<std::int32_t>(value),*this);
        Store(image_for_vital);return result;
    }
    std::uint32_t ReadDword(std::uint32_t address)override{Require(address>=actor+4 && address<actor+340 && !((address-actor-4)%4),"invalid Scene refresh read");return state.base[(address-actor-4)/4];}
    void WriteDword(std::uint32_t address,std::uint32_t value)override{Require(address>=actor+340 && address<actor+676 && !((address-actor-340)%4),"invalid Scene refresh write");state.current[(address-actor-340)/4]=value;}
    void ProcessInventory(std::uint32_t a,std::uint32_t b,std::uint32_t c)override{
        Require(a==actor+0x2ccu && b==actor+0x154u && c==actor+4u,"foreign Scene equipment slots");
        ApplyPlayerEquipmentStats(state.current,equipment,instances);
    }
    void ProcessSkills(std::uint32_t object,std::uint32_t mode,std::uint32_t target)override{
        Require(object==actor && mode==1u && target==actor,"invalid Scene refresh skill batch");
        if(skills)skills->Process(mode);
    }
    std::uint32_t CallGetter(std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t)override{throw std::logic_error("unexpected Scene vital getter");}
    std::uint32_t CallSetter(std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t)override{throw std::logic_error("unexpected Scene vital setter");}
    void NotifyHealthStatus(std::uint32_t object)override{(void)CombatActorStatus::UpdateHealthStatus(object,*this);}
    std::int32_t Query(std::uint32_t,std::uint32_t)override{throw std::logic_error("unexpected Scene health query");}
    std::int32_t QueryIndexed(std::uint32_t,std::uint32_t offset,std::uint32_t index)override{
        if(offset==0x30u)return std::bit_cast<std::int32_t>(GameObjectPropertyAccess::GetIndexed86(image_for_vital,index));
        if(offset==0x34u)return std::bit_cast<std::int32_t>(GameObjectPropertyAccess::GetIndexed136(image_for_vital,index));
        throw std::logic_error("unexpected Scene health indexed query");
    }
    std::int32_t Set(std::uint32_t,std::uint32_t offset,std::int32_t value)override{
        Require(offset==0xacu,"unexpected Scene health setter");GameManagerPropertyState image;
        std::copy_n(image_for_vital.words.begin(),image.words.size(),image.words.begin());
        (void)GameManagerPropertyAccess::Set162(image,value);
        std::copy(image.words.begin(),image.words.end(),image_for_vital.words.begin());return value;
    }
private:GameObjectPropertyState image_for_vital;
};
PlayerStats Stats(const std::array<std::uint32_t,84>& words){
    PlayerStats result;std::copy_n(words.begin()+1,8,result.core.begin());
    for(std::size_t i=0;i<4;++i)result.rates[i]=std::bit_cast<float>(words[9+i]);
    for(std::size_t i=0;i<6;++i){result.attack[i]=words[13+i];result.react[i]=std::bit_cast<float>(words[19+i]);result.extract[i]=std::bit_cast<float>(words[25+i]);}
    std::copy_n(words.begin()+31,5,result.elements.begin());return result;
}
}
void RefreshStagedScenePlayer(PlayerActorState& state,std::uint32_t token,
    const std::array<std::uint32_t,6>& equipment,std::span<const EquipmentInstance> instances,
    ScenePlayerSkillCollection* skills) {
    Refresh refresh(state,token,equipment,instances);
    refresh.skills=skills;
    (void)PlayerManagerSlotScriptData::Refresh(token,refresh);
}

void SyncScenePlayerProgress(const PlayerActorState& state,PlayerProgress& result) {
    result.base=Stats(state.base);result.effective=Stats(state.current);
    result.level=std::bit_cast<std::int32_t>(state.current[55]);
    result.experience=std::bit_cast<std::int32_t>(state.current[56]);
    result.hp=std::bit_cast<std::int32_t>(state.current[58]);
    result.rage=std::bit_cast<std::int32_t>(state.current[59]);
    result.mp=std::bit_cast<std::int32_t>(state.current[60]);
    result.dead=result.hp<=0;
}

PlayerEquipment::SceneRefresh MakeScenePlayerEquipmentRefresh(CombatSkillSystemOwner& system,bool preview){
    return [&system,preview](std::uint32_t index,ScenePlayerCombatSource& source,PlayerProgress& progress,
        const std::array<std::uint32_t,6>& equipment,std::span<const EquipmentInstance> instances){
        Require(index<4 && source.Ready(),"Scene equipment refresh dependencies are not ready");
        auto state=source.State();const auto saved_random=system.Random();
        const bool was_constructed=system.IsConstructed();
        const auto rollback=[&]{
            system.Random()=saved_random;
            if(!was_constructed && system.IsConstructed())system.Destroy();
        };
        try{
            const auto actor=ScenePlayerSkillToken(PlayerRoster::ActorIdentityValue(index));
            StagedScenePlayerSkillPropertyHost host(state,actor);
            std::optional<ScenePlayerSkillExecution> execution;
            std::optional<ScenePlayerSkillCollection> collection;
            if(!state.timed.empty() || !state.permanent.empty()){
                (void)system.Construct();
                execution.emplace(system,host);
                collection.emplace(system,*execution,state.timed,state.permanent,
                    []{throw std::logic_error("reentrant Scene equipment refresh");},
                    []{throw std::logic_error("unexpected Scene equipment skill health callback");});
            }
            RefreshStagedScenePlayer(state,actor,equipment,instances,collection?&*collection:nullptr);
            auto result=progress;SyncScenePlayerProgress(state,result);
            source.ApplyCombatState(std::move(state),source.Role(),source.Collections());progress=result;
        }catch(...){
            rollback();
            throw;
        }
        if(preview)rollback();
    };
}
}
