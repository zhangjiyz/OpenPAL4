#include "core/characters/player_equipment.h"
#include "core/scripting/script_party_membership.h"
#include "core/characters/player_manager_leader_transition.h"
#include "core/inventory/equipment_inventory.h"
#include "core/resources/original_database.h"
#include "core/scripting/script_player_equipment.h"
#include "core/scripting/script_player_attribute_sync.h"
#include "core/session/game_data_race_stats.h"
#include "core/scripting/script_inventory_text.h"
#include "core/objects/game_object_property_access.h"
#include "core/session/game_manager_property_access.h"
#include "core/combat/combat_actor_status.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <iomanip>
#include <limits>
#include <ostream>
#include <stdexcept>
#include <unordered_set>

namespace pal4::portable {
namespace {
void Require(bool valid,const char* error) {if(!valid)throw std::runtime_error(error);}
std::uint32_t Word(std::istream& input) {
    unsigned char b[4]{};Require(bool(input.read(reinterpret_cast<char*>(b),4)),"truncated equipment cache");
    return b[0]|(std::uint32_t(b[1])<<8)|(std::uint32_t(b[2])<<16)|(std::uint32_t(b[3])<<24);
}
std::string Text(std::istream& input,std::uint32_t limit) {
    const auto size=Word(input);Require(size<=limit,"equipment text exceeds limit");
    std::string text(size,'\0');Require(bool(input.read(text.data(),size)),"truncated equipment text");
    Require(text.find('\0')==std::string::npos,"equipment embedded NUL");
    for(std::size_t i=0;i<text.size();) {
        const auto c=static_cast<unsigned char>(text[i++]);if(c<128)continue;
        unsigned count{};std::uint32_t point{},minimum{};
        if(c>=0xc2 && c<=0xdf){count=1;point=c&31;minimum=0x80;}
        else if(c>=0xe0 && c<=0xef){count=2;point=c&15;minimum=0x800;}
        else if(c>=0xf0 && c<=0xf4){count=3;point=c&7;minimum=0x10000;}
        else throw std::runtime_error("invalid equipment UTF-8");
        Require(text.size()-i>=count,"truncated equipment UTF-8");
        while(count--){const auto next=static_cast<unsigned char>(text[i++]);Require((next&0xc0)==0x80,"invalid equipment UTF-8 continuation");point=(point<<6)|(next&63);}
        Require(point>=minimum && point<=0x10ffff && !(point>=0xd800 && point<=0xdfff),"invalid equipment Unicode point");
    }
    return text;
}
const RoleValue& Field(const EquipmentDefinition& record,std::string_view name) {
    for(const auto& field:record.fields)if(field.name==name)return field.value;
    throw std::runtime_error("missing equipment field "+std::string(name));
}
// 与原400字节Equip记录的前144字节一致；这里全部为数值。
pal4::GameDataRaceStats Encode(const PlayerStats& stats) {
    pal4::GameDataRaceStats result;(void)result.Reset();auto& words=result.Data();
    std::copy(stats.core.begin(),stats.core.end(),words.begin()+1);
    for(std::size_t i=0;i<4;++i)words[9+i]=std::bit_cast<std::uint32_t>(stats.rates[i]);
    for(std::size_t i=0;i<6;++i){words[13+i]=stats.attack[i];words[19+i]=std::bit_cast<std::uint32_t>(stats.react[i]);words[25+i]=std::bit_cast<std::uint32_t>(stats.extract[i]);}
    std::copy(stats.elements.begin(),stats.elements.end(),words.begin()+31);return result;
}
PlayerStats Decode(const pal4::GameDataRaceStats& data) {
    PlayerStats stats;const auto& words=data.Data();
    std::copy_n(words.begin()+1,8,stats.core.begin());
    for(std::size_t i=0;i<4;++i)stats.rates[i]=std::bit_cast<float>(words[9+i]);
    for(std::size_t i=0;i<6;++i){stats.attack[i]=words[13+i];stats.react[i]=std::bit_cast<float>(words[19+i]);stats.extract[i]=std::bit_cast<float>(words[25+i]);}
    std::copy_n(words.begin()+31,5,stats.elements.begin());return stats;
}
class SavedEquipmentTextRuntime final : public IScriptEventValueRuntime {
public:
    SavedEquipmentTextRuntime(InventoryItemSlotsState& slots,
                              std::uint32_t index,
                              const std::string& text)
        : slots_(slots), index_(index), text_(text) {}
    const char* ReadCString(std::uint32_t record) override {
        if (record != 1u) throw std::logic_error("saved equipment text record");
        return text_.c_str();
    }
    std::int32_t InvokeParsedValue(std::uint32_t object,
                                  std::int32_t value) override {
        if (object != 1u) throw std::logic_error("saved equipment slot owner");
        return std::bit_cast<std::int32_t>(InventoryItemSlots::SetIndexed(
            slots_, static_cast<std::int32_t>(index_),
            std::bit_cast<std::uint32_t>(value)));
    }
private:
    InventoryItemSlotsState& slots_;
    std::uint32_t index_;
    const std::string& text_;
};

class SavedVitalRuntime final : public IGameObjectPropertyRuntime,
                                public ICombatActorStatusRuntime {
public:
    explicit SavedVitalRuntime(GameObjectPropertyState& state) : state_(state) {}
    std::uint32_t CallGetter(std::uint32_t, std::uint32_t, std::uint32_t,
                             std::uint32_t) override {
        throw std::logic_error("unexpected saved vital getter");
    }
    std::uint32_t CallSetter(std::uint32_t, std::uint32_t, std::uint32_t,
                             std::uint32_t, std::uint32_t) override {
        throw std::logic_error("unexpected saved vital setter");
    }
    void NotifyHealthStatus(std::uint32_t actor) override {
        (void)CombatActorStatus::UpdateHealthStatus(actor, *this);
    }
    std::int32_t Query(std::uint32_t, std::uint32_t) override {
        throw std::logic_error("unexpected saved vital query");
    }
    std::int32_t QueryIndexed(std::uint32_t, std::uint32_t offset,
                              std::uint32_t index) override {
        if (offset == 0x30u)
            return std::bit_cast<std::int32_t>(
                GameObjectPropertyAccess::GetIndexed86(state_, index));
        if (offset == 0x34u)
            return std::bit_cast<std::int32_t>(
                GameObjectPropertyAccess::GetIndexed136(state_, index));
        throw std::logic_error("unexpected saved vital property offset");
    }
    std::int32_t Set(std::uint32_t, std::uint32_t offset,
                     std::int32_t value) override {
        if (offset != 0xacu)
            throw std::logic_error("unexpected saved health status setter");
        GameManagerPropertyState manager;
        std::copy_n(state_.words.begin(), manager.words.size(),
                    manager.words.begin());
        (void)GameManagerPropertyAccess::Set162(manager, value);
        std::copy(manager.words.begin(), manager.words.end(),
                  state_.words.begin());
        return value;
    }
private:
    GameObjectPropertyState& state_;
};
GameObjectPropertyState SavedPropertyState(const PlayerSlot& slot) {
    const auto& source=slot.combat_source.State();
    GameObjectPropertyState state;
    std::copy(source.base.begin(),source.base.end(),state.words.begin()+1);
    std::copy(source.current.begin(),source.current.end(),state.words.begin()+85);
    return state;
}
std::int32_t WriteSavedCurrentStat(PlayerSlot& slot,GameObjectPropertyState& state,
                                  std::uint32_t stat,std::int32_t value) {
    SavedVitalRuntime runtime(state);
    const auto written=GameObjectPropertyAccess::SetIndexed136(state,1u,stat,value,runtime);
    const auto& source=slot.combat_source.State();
    auto current=source.current;
    std::copy_n(state.words.begin()+85,current.size(),current.begin());
    slot.combat_source.RestoreSavedRecords(source.base,current);
    return std::bit_cast<std::int32_t>(written);
}
std::int32_t Clamp(std::int32_t value,std::uint32_t maximum) {
    const auto cap=std::bit_cast<std::int32_t>(maximum);return value>cap?cap:(value<0?0:value);
}
}
void ApplyPlayerEquipmentStats(std::array<std::uint32_t,84>& current,
                               const std::array<std::uint32_t,6>& equipment,
                               std::span<const EquipmentInstance> instances) {
    pal4::GameDataRaceStats effective;
    std::copy_n(current.begin(), effective.Data().size(), effective.Data().begin());
    for (const auto sequence : equipment) {
        if (!sequence) continue;
        const auto found = std::find_if(instances.begin(), instances.end(),
            [sequence](const auto& item) { return item.sequence == sequence; });
        Require(found != instances.end(), "equipment slot references missing instance");
        Require(std::count_if(instances.begin(), instances.end(),
            [sequence](const auto& item) { return item.sequence == sequence; }) == 1,
            "duplicate equipment instance sequence");
        (void)effective.AddFrom(Encode(found->snapshot.stats), 1, 2);
    }
    std::copy(effective.Data().begin(), effective.Data().end(), current.begin());
}
EquipmentCatalog ReadEquipment(std::istream& input) {
    Require(Word(input)==0x51453450 && Word(input)==1,"unsupported equipment cache");
    const auto count=Word(input);Require(count>0 && count<=10000 && Word(input)==58,"invalid equipment counts");
    EquipmentCatalog result;for(auto& category:result.classes){category=Word(input);Require(category<5,"invalid equipment relation");}
    std::vector<RoleField> schema(58);std::unordered_set<std::string> names;
    for(auto& field:schema){field.name=Text(input,64);field.type=Word(input);
        Require(!field.name.empty() && field.name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_")==std::string::npos && names.insert(field.name).second,"invalid equipment schema");
        Require(field.type>=1 && field.type<=3,"invalid equipment field type");}
    constexpr std::array core={"CA_MAX_HP","CA_ADDITIONAL_RAGE","CA_MAX_MP","CA_PHYSICAL","CA_TOUGHNESS","CA_SPEED","CA_LUCKY","CA_WILL"};
    constexpr std::array rates={"CA_ADDITIONAL_CRITICAL","CA_FEND_OFF","CA_ADDITIONAL_HITTING","CA_PAY_FOR_SPARE"};
    constexpr std::array channels={"PHYSICAL","WATER","FIRE","THUNDER","AIR","EARTH"};
    constexpr std::array elements={"EFE_WATER","EFE_FIRE","EFE_THUNDER","EFE_AIR","EFE_EARTH"};
    for(std::uint32_t index=0;index<count;++index) {
        EquipmentDefinition record;record.fields=schema;
        for(auto& field:record.fields) {
            if(field.type==2)field.value=Text(input,65536);
            else if(field.type==1)field.value=Word(input);
            else {const auto value=std::bit_cast<float>(Word(input));Require(std::isfinite(value),"non-finite equipment value");field.value=value;}
        }
        const auto number=[&](std::string_view name){return std::get<std::uint32_t>(Field(record,name));};
        const auto real=[&](std::string_view name){return std::get<float>(Field(record,name));};
        record.id=number("ID");record.type=number("TYPE");record.skill=number("EA_SKILL_ID");
        Require(record.id>0 && record.type<7,"invalid equipment ID/type");
        for(std::size_t i=0;i<core.size();++i)record.stats.core[i]=number(core[i]);
        for(std::size_t i=0;i<rates.size();++i)record.stats.rates[i]=real(rates[i]);
        for(std::size_t i=0;i<channels.size();++i){const auto prefix=std::string("CA_ATTACK_")+channels[i];record.stats.attack[i]=number(prefix+"_ADDITIONAL");record.stats.react[i]=real(prefix+"_REACT");record.stats.extract[i]=real(prefix+"_EXTRACT");}
        for(std::size_t i=0;i<elements.size();++i)record.stats.elements[i]=number(elements[i]);
        Require(result.definitions.emplace(record.id,std::move(record)).second,"duplicate equipment ID");
    }
    Require(input.peek()==std::char_traits<char>::eof() && !input.bad(),"trailing equipment bytes");return result;
}
struct PlayerEquipment::Impl final:pal4::IScriptPlayerEquipmentRuntime {
    static constexpr std::uint32_t manager=0x10000,database=0x20000,inventory=0x30000,records=0x100000;
    PlayerRoster& players;const EquipmentCatalog& catalog;
    EquipmentInventory stock;
    SceneRefresh scene_refresh,scene_preview;
    std::uint32_t calls{},refreshes{};
    Impl(PlayerRoster& p,const EquipmentCatalog& c):players(p),catalog(c),stock(c){}
    static std::uint32_t Player(std::uint32_t i){return manager+0x1000u+i*0x1000u;}
    PlayerSlot& Slot(std::uint32_t base) {
        Require(base>=Player(0) && base<=Player(3) && (base-Player(0))%0x1000==0,"invalid equipment player handle");
        return players.slots_[(base-Player(0))/0x1000];
    }
    const EquipmentInstance& Instance(std::uint32_t token) const {
        return stock.Instance(token);
    }
    const EquipmentDefinition& Definition(const EquipmentInstance& instance) const{return instance.snapshot;}
    std::uint32_t PlayerManager() override{return manager;}
    std::uint32_t PlayerByIndex(std::uint32_t owner,std::int32_t index) override {
        Require(owner==manager,"invalid equipment manager");return index>=0 && index<4?Player(static_cast<std::uint32_t>(index)):0;
    }
    std::uint8_t IsEquipment(std::uint32_t table,std::uint32_t id) override {
        Require(table==database+0x58,"invalid equipment table");return catalog.definitions.contains(id);
    }
    std::uint32_t ProcessInventoryCollection(std::uint32_t collection,std::uint32_t id) override {
        Require(collection==inventory+0x7c,"invalid equipment collection");
        const auto& definition=catalog.definitions.at(id);
        // 非零技能需要接入技能批处理，不能当作只有数值的装备放行。
        Require(!definition.skill || bool(scene_refresh),"equipment skill processing is not bound");
        return stock.Acquire(id);
    }
    pal4::InventoryItemSlotsState ReadEquipmentSlots(std::uint32_t address) override {return {Slot(address-0x920).equipment};}
    void WriteWord(std::uint32_t address,std::uint32_t value) override {
        for(unsigned i=0;i<4;++i)if(address>=Player(i)+0x920 && address<Player(i)+0x938 && (address-Player(i)-0x920)%4==0){Slot(Player(i)).equipment[(address-Player(i)-0x920)/4]=value;return;}
        throw std::logic_error("unbound equipment slot write");
    }
    std::uint8_t RefreshEquipmentState(std::uint32_t script) override {
        auto& player=Slot(script-0x654);
        auto p=player.progress;
        auto source=player.combat_source;
        Refresh((script-0x654-Player(0))/0x1000u,source,p,player.equipment);
        player.combat_source=std::move(source);
        player.progress=p;
        ++refreshes;return static_cast<std::uint8_t>(p.effective.core[2]);
    }
    void Refresh(std::uint32_t index,ScenePlayerCombatSource& source,PlayerProgress& p,
                 const std::array<std::uint32_t,6>& slots) const {
        if(scene_refresh){
            scene_refresh(index,source,p,slots,stock.Instances());
            return;
        }
        if(source.Ready()){
            const auto& state=source.State();
            Require(state.timed.empty() && state.permanent.empty(),"Scene Player skill refresh is not bound");
        }
        // 43F4B0: 基础属性复制后按六槽顺序叠加，保留并重新钳制HP/MP/怒气。
        auto effective=Encode(p.base);
        for(const auto sequence:slots)if(sequence) {
            const auto& instances=stock.Instances();
            const auto found=std::find_if(instances.begin(),instances.end(),[&](auto item){return item.sequence==sequence;});
            Require(found!=instances.end(),"equipment slot references missing instance");
            const auto& definition=Definition(*found);Require(!definition.skill,"equipment skill processing is not bound");
            (void)effective.AddFrom(Encode(definition.stats),1,2);
        }
        p.effective=Decode(effective);p.hp=Clamp(p.hp,p.effective.core[0]);p.mp=Clamp(p.mp,p.effective.core[2]);p.rage=Clamp(p.rage,100);p.dead=p.hp<=0;
        source.UpdateProgress(p);
    }
    std::uint32_t ReadDword(std::uint32_t address) override {
        const auto offset=(address-records)%0x1000;const auto token=address-offset;const auto& instance=Instance(token);
        if(offset==0x94)return Definition(instance).type;
        if(offset==0x190)return instance.sequence;
        throw std::logic_error("unbound equipment record read");
    }
    std::uint32_t GetGameDatabase() override{return database;}
    std::uint32_t ProcessGameDatabaseArray(std::uint32_t table,std::uint32_t type) override {
        Require(table==database+0x58 && type<catalog.classes.size(),"invalid equipment type lookup");return catalog.classes[type];
    }
    std::uint32_t GetInventory() override{return inventory;}
    std::uint32_t FindInventoryEntry(std::uint32_t,std::uint32_t,std::uint32_t) override{throw std::logic_error("unbound inventory entry lookup");}
    std::uint32_t ProcessEntry(std::uint32_t,std::uint32_t,std::uint32_t) override{throw std::logic_error("unbound inventory entry processing");}
    void InsertEntry(std::uint32_t,std::uint32_t) override{throw std::logic_error("unbound inventory result insertion");}
};
PlayerEquipment::PlayerEquipment(PlayerRoster& players,const EquipmentCatalog& catalog):impl_(std::make_unique<Impl>(players,catalog)){}
PlayerEquipment::~PlayerEquipment()=default;
EquipmentInventory& PlayerEquipment::Stock(){return impl_->stock;}
const EquipmentInventory& PlayerEquipment::Stock()const{return impl_->stock;}
EquipmentSelection PlayerEquipment::EvaluateEquip(std::uint32_t player,std::uint32_t sequence)const {
    using Status=EquipmentSelectionStatus;
    if(player>=4 || !impl_->players.Prepared())return {Status::invalid_player,0};
    const auto& selected=impl_->players.slots_[player];
    if(!selected.inventory_enabled)return {Status::unavailable_player,0};
    const auto& instances=impl_->stock.Instances();
    const auto it=std::find_if(instances.begin(),instances.end(),
        [sequence](const auto& item){return sequence && item.sequence==sequence;});
    if(it==instances.end())return {Status::unknown_instance,0};
    // Original listing excludes inactive members' instances and the action
    // dialog rejects active members' instances, together protecting all slots.
    for(const auto& slot:impl_->players.slots_)
        if(std::find(slot.equipment.begin(),slot.equipment.end(),sequence)!=slot.equipment.end())
            return {Status::already_equipped,0};
    constexpr std::array names{"ePT_TIANHE_LV_LMT","ePT_LINSHA_LV_LMT",
                               "ePT_MENGLI_LV_LMT","ePT_ZIYING_LV_LMT"};
    const auto required=std::bit_cast<std::int32_t>(std::get<std::uint32_t>(Field(it->snapshot,names[player])));
    if(required<=0)return {Status::role_restricted,0};
    if(selected.progress.level<required)return {Status::level_too_low,0};
    if(it->snapshot.skill && !impl_->scene_refresh)return {Status::unsupported_skill,0};
    Require(it->snapshot.type<impl_->catalog.classes.size(),"invalid equipment type");
    const auto category=impl_->catalog.classes[it->snapshot.type];
    Require(category<=4,"invalid equipment slot category");
    const auto slot=category<4?category:(selected.equipment[4]==0?4u:(selected.equipment[5]==0?5u:4u));
    return {Status::allowed,slot};
}
std::optional<PlayerStats> PlayerEquipment::PreviewStats(std::uint32_t player,std::uint32_t sequence) const {
    const auto selection=EvaluateEquip(player,sequence);
    if(selection.status!=EquipmentSelectionStatus::allowed)return {};
    const auto& slot=impl_->players.slots_[player];
    auto source=slot.combat_source;
    auto progress=slot.progress;
    auto equipment=slot.equipment;
    equipment.at(selection.slot)=sequence;
    if(impl_->scene_preview)impl_->scene_preview(player,source,progress,equipment,impl_->stock.Instances());
    else impl_->Refresh(player,source,progress,equipment);
    return progress.effective;
}
EquipmentSelection PlayerEquipment::EquipExisting(std::uint32_t player,std::uint32_t sequence) {
    const auto selection=EvaluateEquip(player,sequence);
    if(selection.status!=EquipmentSelectionStatus::allowed)return selection;
    auto& equipment=impl_->players.slots_[player].equipment;
    const auto previous=equipment[selection.slot];
    equipment[selection.slot]=sequence;
    try {(void)impl_->RefreshEquipmentState(Impl::Player(player)+0x654u);}
    catch(...) {equipment[selection.slot]=previous;throw;}
    return selection;
}
bool PlayerEquipment::UnequipSlot(std::uint32_t player,std::uint32_t slot) {
    if(player>=4 || slot>=6 || !impl_->players.Prepared() || !impl_->players.slots_[player].inventory_enabled)return false;
    auto& equipment=impl_->players.slots_[player].equipment;
    if(!equipment[slot])return false;
    const auto previous=equipment[slot];equipment[slot]=0;
    try {(void)impl_->RefreshEquipmentState(Impl::Player(player)+0x654u);}
    catch(...) {equipment[slot]=previous;throw;}
    return true;
}
void PlayerEquipment::Add(std::int32_t player,std::uint32_t equipment) {
    Require(impl_->players.Prepared(),"equipment requires prepared players");++impl_->calls;
    const auto before=impl_->stock.CaptureSaveState();
    const auto valid=player>=0 && player<4;
    const auto slots=valid?impl_->players.slots_[static_cast<std::size_t>(player)].equipment:std::array<std::uint32_t,6>{};
    try{(void)pal4::ScriptPlayerEquipment::Add(player,equipment,*impl_);}
    catch(...){if(valid)impl_->players.slots_[static_cast<std::size_t>(player)].equipment=slots;impl_->stock.RestoreSaveState(before);throw;}
}
void PlayerEquipment::SetPlayerLevel(std::int32_t player,std::int32_t level,
                                    std::span<const UpgradeRecord> upgrades,const OriginalTable& stunts) {
    if(player<0 || player>=4 || level<1 || level>=100)return;
    auto& players=impl_->players;
    Require(players.Prepared() && !players.GraphicsSuspended(),"player level requires a live roster");
    auto& slot=players.slots_[player];
    auto source=slot.combat_source;
    const auto& role=source.Role();
    constexpr std::array requirements{"ePT_TIANHE_LV_LMT","ePT_LINSHA_LV_LMT","ePT_MENGLI_LV_LMT","ePT_ZIYING_LV_LMT"};
    const auto role_index=role.words[4];
    Require(role_index<requirements.size(),"invalid player level role selector");
    const auto column=[&](std::string_view field){
        const auto found=std::find_if(stunts.fields.begin(),stunts.fields.end(),[&](const auto& value){return value.name==field && value.type==1u;});
        Require(found!=stunts.fields.end(),"missing original Stunt learning field");
        return static_cast<std::size_t>(found-stunts.fields.begin());
    };
    const auto id_column=column("ID"), level_column=column(requirements[role_index]);
    auto collections=source.Collections();
    for(const auto& row:stunts.rows){
        const auto required=std::bit_cast<std::int32_t>(std::get<std::uint32_t>(row.at(level_column)));
        if(required<=0 || required>level)continue;
        const auto id=std::get<std::uint32_t>(row.at(id_column));
        const auto position=std::lower_bound(collections.learned.begin(),collections.learned.end(),id);
        if(position==collections.learned.end() || *position!=id)collections.learned.insert(position,id);
    }

    auto progress=slot.progress;
    progress.level=level;
    const auto find_upgrade=[&](std::uint32_t wanted){
        return std::find_if(upgrades.begin(),upgrades.end(),[&](const auto& row){return row.role_id==role_index+1001u && row.level==wanted;});
    };
    const auto upgrade=find_upgrade(static_cast<std::uint32_t>(level));
    if(upgrade!=upgrades.end()){
        const auto prior=find_upgrade(static_cast<std::uint32_t>(level-1));
        const auto lower=prior==upgrades.end()?0:std::bit_cast<std::int32_t>(prior->experience);
        const auto upper=std::bit_cast<std::int32_t>(upgrade->experience-1u);
        progress.experience=std::min(std::max(progress.experience,lower),upper);
        const auto elements=progress.base.elements;
        progress.base=upgrade->stats;
        progress.base.elements=elements;
    }
    auto effective=Encode(progress.base);
    std::array<std::uint32_t,84> current{};
    std::copy(effective.Data().begin(),effective.Data().end(),current.begin());
    ApplyPlayerEquipmentStats(current,slot.equipment,impl_->stock.Instances());
    std::copy_n(current.begin(),effective.Data().size(),effective.Data().begin());
    progress.effective=Decode(effective);
    progress.hp=Clamp(std::bit_cast<std::int32_t>(progress.effective.core[0]),progress.effective.core[0]);
    progress.mp=Clamp(std::bit_cast<std::int32_t>(progress.effective.core[2]),progress.effective.core[2]);
    progress.dead=progress.hp<=0;
    source.RestoreSavedRoleAndCollections(role,collections);
    source.UpdateProgress(progress);
    slot.combat_source=std::move(source);
    slot.progress=progress;
}
void PlayerEquipment::RestorePartyVital(bool health) {
    auto& players=impl_->players;
    Require(players.Prepared() && !players.GraphicsSuspended(),"party recovery requires a live roster");
    for(auto& slot:players.slots_){
        if(!slot.inventory_enabled)continue;
        auto state=SavedPropertyState(slot);
        const auto maximum=GameObjectPropertyAccess::GetIndexed86(state,health?0u:2u);
        const auto value=WriteSavedCurrentStat(slot,state,health?7u:9u,std::bit_cast<std::int32_t>(maximum));
        if(health){
            slot.progress.hp=value;
            slot.progress.dead=slot.progress.hp<=0;
        }else{
            slot.progress.mp=value;
        }
    }
}
void PlayerEquipment::FillPartyRage() {
    auto& players=impl_->players;
    Require(players.Prepared() && !players.GraphicsSuspended(),"party rage refill requires a live roster");
    // Original giSetFullRage (0x5D8B90) checks roster membership, not scene visibility.
    for(auto& slot:players.slots_){
        if(!slot.inventory_enabled)continue;
        auto state=SavedPropertyState(slot);
        slot.progress.rage=WriteSavedCurrentStat(slot,state,8u,100);
    }
}
void PlayerEquipment::SetPlayerAttributes(std::int32_t player,std::int32_t attribute,std::int32_t percent){
    auto& owner=*impl_;
    Require(owner.players.Prepared() && !owner.players.GraphicsSuspended(),"player attribute sync requires a live roster");
    class Runtime final:public pal4::IScriptPlayerAttributeSyncRuntime {
        Impl& owner_;
        PlayerSlot& Slot(std::uint32_t state){return owner_.Slot(state-0x654u);}
    public:
        explicit Runtime(Impl& owner):owner_(owner){}
        std::uint32_t PlayerManager()override{return Impl::manager;}
        std::uint32_t PlayerByIndex(std::uint32_t manager,std::int32_t index)override{
            Require(manager==Impl::manager,"invalid attribute player manager");
            return index>=0 && index<4?Impl::Player(static_cast<std::uint32_t>(index)):0u;
        }
        std::int32_t ReadMaxStat(std::uint32_t address,std::uint32_t stat)override{
            const auto& source=Slot(address).combat_source.State();GameObjectPropertyState state;
            std::copy(source.base.begin(),source.base.end(),state.words.begin()+1);
            std::copy(source.current.begin(),source.current.end(),state.words.begin()+85);
            return std::bit_cast<std::int32_t>(GameObjectPropertyAccess::GetIndexed86(state,stat));
        }
        std::uint32_t Ftol(double value)override{
            const auto converted=!std::isfinite(value) || value<-2147483648.0 || value>=2147483648.0
                ?std::numeric_limits<std::int32_t>::min():static_cast<std::int32_t>(value);
            return std::bit_cast<std::uint32_t>(converted);
        }
        std::uint32_t WriteCurrentStat(std::uint32_t address,std::uint32_t stat,std::uint32_t value)override{
            auto& slot=Slot(address);const auto& source=slot.combat_source.State();GameObjectPropertyState state;
            std::copy(source.base.begin(),source.base.end(),state.words.begin()+1);
            std::copy(source.current.begin(),source.current.end(),state.words.begin()+85);
            SavedVitalRuntime runtime(state);const auto actual=GameObjectPropertyAccess::SetIndexed136(state,1u,stat,std::bit_cast<std::int32_t>(value),runtime);
            auto current=source.current;std::copy_n(state.words.begin()+85,current.size(),current.begin());slot.combat_source.RestoreSavedRecords(source.base,current);
            if(stat==7u){slot.progress.hp=std::bit_cast<std::int32_t>(actual);slot.progress.dead=slot.progress.hp<=0;}
            else if(stat==9u)slot.progress.mp=std::bit_cast<std::int32_t>(actual);
            return actual;
        }
    } runtime(owner);
    (void)pal4::ScriptPlayerAttributeSync::Set(player,attribute,percent,runtime);
}
bool PlayerEquipment::ChangePartyMembership(std::int32_t player,bool adding) {
    auto& owner=*impl_;
    Require(owner.players.Prepared() && !owner.players.GraphicsSuspended(),
            "party membership requires prepared players");
    class Party final : public pal4::IScriptPartyRosterRuntime {
        Impl& owner;
        static std::uint32_t Offset(std::uint32_t address) { return (address-Impl::Player(0u))%0x1000u; }
        PlayerSlot& Slot(std::uint32_t address) { return owner.Slot(address-Offset(address)); }
    public:
        explicit Party(Impl& value):owner(value){}
        std::uint32_t PlayerManager() override { return Impl::manager; }
        std::uint32_t PlayerByIndex(std::uint32_t manager,std::uint32_t index) override {
            Require(manager==Impl::manager,"invalid party manager");
            return index<owner.players.Slots().size()?Impl::Player(index):0u;
        }
        std::uint32_t ReadDword(std::uint32_t address) override {
            const auto offset=Offset(address);
            if(offset==0xb08u)return Slot(address).inventory_enabled;
            Require(offset>=0x920u && offset<0x938u && offset%4u==0,"invalid party equipment field");
            return Slot(address).equipment[(offset-0x920u)/4u];
        }
        void WriteDword(std::uint32_t address,std::uint32_t value) override {
            if(Offset(address)==0xb08u){Slot(address).inventory_enabled=value!=0u;return;}
            owner.WriteWord(address,value);
        }
        std::uint32_t InventoryManager() override { return Impl::inventory; }
        std::uint32_t FindItem(std::uint32_t collection,std::uint32_t key,std::uint32_t category) override {
            Require(collection==Impl::inventory+0x7cu && category==7u,"invalid party equipment lookup");
            const auto& stock=owner.stock.Instances();
            return std::any_of(stock.begin(),stock.end(),[&](const auto& entry){return entry.sequence==key;})?key:0u;
        }
        std::uint8_t CheckPlayerCondition(std::uint32_t sequence) override {
            for(const auto& slot:owner.players.Slots())
                if(slot.inventory_enabled && std::find(slot.equipment.begin(),slot.equipment.end(),sequence)!=slot.equipment.end())
                    return 1u;
            return 0u;
        }
        void SortPlayers(std::vector<std::uint32_t>& players,std::uint32_t comparator) override {
            Require(comparator==pal4::PlayerManagerLeaderTransition::kComparator,"invalid party order comparator");
            std::sort(players.begin(),players.end(),[&](auto left,auto right){
                return std::bit_cast<std::int32_t>(Slot(left).script_index)<std::bit_cast<std::int32_t>(Slot(right).script_index);
            });
        }
        void SetPartyOrder(std::uint32_t script,std::uint32_t position) override {
            Require(Offset(script)==0x654u,"invalid party order field");
            owner.players.SetPartyOrder((script-0x654u-Impl::Player(0u))/0x1000u,position);
        }
        std::uint32_t FreePartyList(const std::vector<std::uint32_t>&) noexcept override { return 0u; }
    } party(owner);
    bool changed=false;
    (void)pal4::ScriptPartyMembership::ChangeRoster(static_cast<std::uint32_t>(player),adding,party,
        [&](std::uint32_t){changed=true;});
    return changed;
}
const std::vector<EquipmentInstance>& PlayerEquipment::Instances() const{return impl_->stock.Instances();}
bool PlayerEquipment::OwnsRoster(const PlayerRoster& players) const noexcept {
    return &impl_->players == &players;
}
std::array<std::array<std::uint32_t,6>,4>
PlayerEquipment::ParseSavedSlotTexts(
    const std::array<std::array<std::string,6>,4>& text) const {
    std::array<std::array<std::uint32_t,6>,4> staged{};
    for (std::size_t player = 0u; player < staged.size(); ++player) {
        InventoryItemSlotsState slots{};
        for (std::uint32_t index = 0u; index < 6u; ++index) {
            SavedEquipmentTextRuntime runtime(slots, index,
                                              text[player][index]);
            (void)ScriptInventoryText::ForwardParsedValue(1u, 1u, runtime);
        }
        staged[player] = slots.ids;
    }
    return staged;
}
void PlayerEquipment::RestoreSavedSlotTexts(
    const std::array<std::array<std::string,6>,4>& text) {
    auto& players = impl_->players;
    if (!players.Prepared() || players.GraphicsSuspended())
        throw std::logic_error("saved equipment slots require a live prepared roster");
    for (const auto& slot : players.slots_)
        if (!slot.combat_source.Ready())
            throw std::logic_error("saved equipment slot owner is unavailable");
    const auto staged = ParseSavedSlotTexts(text);
    for (std::size_t player = 0u; player < staged.size(); ++player)
        players.slots_[player].equipment = staged[player];
}
void PlayerEquipment::ReapplySavedVitals(
    const std::array<std::array<std::int32_t,2>,4>& hp_mp) {
    auto& players = impl_->players;
    if (!players.Prepared() || players.GraphicsSuspended())
        throw std::logic_error("saved vital fields require a live prepared roster");
    std::array<std::array<std::uint32_t,84>,4> base{}, current{};
    std::array<std::array<std::int32_t,2>,4> applied{};
    for (std::size_t player = 0u; player < base.size(); ++player) {
        const auto& slot = players.slots_[player];
        if (!slot.combat_source.Ready())
            throw std::logic_error("saved vital owner is unavailable");
        const auto& source = slot.combat_source.State();
        base[player] = source.base;
        GameObjectPropertyState state;
        std::copy(source.base.begin(), source.base.end(), state.words.begin() + 1);
        std::copy(source.current.begin(), source.current.end(),
                  state.words.begin() + 85);
        SavedVitalRuntime runtime(state);
        constexpr auto actor = 1u;
        (void)GameObjectPropertyAccess::SetIndexed136(
            state, actor, 7u, hp_mp[player][0], runtime);
        (void)GameObjectPropertyAccess::SetIndexed136(
            state, actor, 9u, hp_mp[player][1], runtime);
        std::copy_n(state.words.begin() + 85, current[player].size(),
                    current[player].begin());
        applied[player] = {
            std::bit_cast<std::int32_t>(current[player][58u]),
            std::bit_cast<std::int32_t>(current[player][60u])};
    }
    for (std::size_t player = 0u; player < base.size(); ++player) {
        auto& slot = players.slots_[player];
        slot.combat_source.RestoreSavedRecords(base[player], current[player]);
        slot.progress.hp = applied[player][0];
        slot.progress.mp = applied[player][1];
        slot.progress.dead =
            std::bit_cast<std::int32_t>(current[player][77u]) == 3;
    }
}
std::uint32_t PlayerEquipment::Acquire(std::uint32_t id){
    const auto token=impl_->stock.Acquire(id);return token?impl_->stock.Instance(token).sequence:0;
}
bool PlayerEquipment::IsEquipped(std::uint32_t sequence) const {
    return sequence != 0 && std::any_of(impl_->players.slots_.begin(),
        impl_->players.slots_.end(), [sequence](const auto& slot) {
            return std::find(slot.equipment.begin(), slot.equipment.end(), sequence) !=
                slot.equipment.end();
        });
}
std::optional<std::uint32_t> PlayerEquipment::FindScriptInventoryEquipment(std::uint32_t id) const {
    const auto& definitions=impl_->stock.Catalog().definitions;
    const auto definition=definitions.find(id);
    if(definition==definitions.end())return {};
    for(const auto& instance:impl_->stock.Instances()){
        if(instance.definition!=id || instance.snapshot.type!=definition->second.type)continue;
        // giCheckEquipInInventory and giRemoveEquipment use player+0xb08,
        // unlike the trade/discard check that also protects inactive players.
        const auto in_use=std::ranges::any_of(impl_->players.Slots(),[&](const auto& slot){
            return slot.inventory_enabled &&
                std::ranges::find(slot.equipment,instance.sequence)!=slot.equipment.end();
        });
        if(!in_use)return instance.sequence;
    }
    return {};
}
bool PlayerEquipment::CanUseForgeMaterial(std::uint32_t sequence) const {
    if(!sequence || std::ranges::none_of(Instances(),[&](const auto& item){return item.sequence==sequence;}))return false;
    for(const auto& player:impl_->players.slots_)
        if(!player.inventory_enabled && std::ranges::find(player.equipment,sequence)!=player.equipment.end())return false;
    return true;
}
bool PlayerEquipment::ConsumeForgeMaterial(std::uint32_t sequence,std::uint32_t product){
    if(!CanUseForgeMaterial(sequence) || !product || product==sequence || IsEquipped(product))return false;
    const auto& instances=Instances();
    const auto created=std::ranges::find(instances,product,&EquipmentInstance::sequence);
    if(created==instances.end())return false;
    // 590FB0 -> 590AE0: replace the worn sequence and refresh the owner before
    // retiring the old entry. All original foundry upgrades retain their slot.
    for(std::uint32_t i=0;i<impl_->players.slots_.size();++i){
        auto& player=impl_->players.slots_[i];
        const auto worn=std::ranges::find(player.equipment,sequence);
        if(worn==player.equipment.end())continue;
        const auto slot=static_cast<std::size_t>(worn-player.equipment.begin());
        const auto category=impl_->catalog.classes.at(created->snapshot.type);
        if(category!=(slot<4?slot:4u))return false;
        auto source=player.combat_source;
        const auto progress=player.progress;
        *worn=product;
        try{
            (void)impl_->RefreshEquipmentState(Impl::Player(i)+0x654u);
            if(!RemoveUnequipped(sequence))throw std::runtime_error("foundry material still referenced");
        }catch(...){
            *worn=sequence;
            player.combat_source=std::move(source);
            player.progress=progress;
            throw;
        }
        return true;
    }
    return RemoveUnequipped(sequence);
}
bool PlayerEquipment::RemoveUnequipped(std::uint32_t sequence) {
    return sequence != 0 && !IsEquipped(sequence) && impl_->stock.Remove(sequence);
}
bool PlayerEquipment::SetUnequippedStrengthenedStats(std::uint32_t sequence,const PlayerStats& stats,std::uint32_t potential) {
    return sequence != 0 && !IsEquipped(sequence) && impl_->stock.SetStrengthenedStats(sequence,stats,potential);
}
bool PlayerEquipment::SetUnequippedEnchantment(std::uint32_t sequence,const EquipmentEnchantment& enchantment) {
    return sequence != 0 && !IsEquipped(sequence) && impl_->stock.SetEnchantment(sequence,enchantment);
}
void PlayerEquipment::BindSceneRefresh(SceneRefresh refresh,SceneRefresh preview){
    if(refresh && impl_->scene_refresh)throw std::logic_error("Scene Player equipment refresh is already bound");
    impl_->scene_refresh=std::move(refresh);
    impl_->scene_preview=std::move(preview);
}
bool PlayerEquipment::Seen(std::uint32_t id)const{return impl_->stock.Seen(id);}
std::span<const std::uint32_t> PlayerEquipment::Recent()const{return impl_->stock.Recent();}
void PlayerEquipment::WriteReport(std::ostream& output) const {
    output<<"{\"calls\":"<<impl_->calls<<",\"refreshes\":"<<impl_->refreshes<<",\"instances\":[";
    for(std::size_t i=0;i<impl_->stock.Instances().size();++i){if(i)output<<',';const auto& item=impl_->stock.Instances()[i];output<<"{\"sequence\":"<<item.sequence<<",\"definition\":"<<item.definition<<'}';}
    output<<"],\"recent\":[";for(std::size_t i=0;i<impl_->stock.Recent().size();++i){if(i)output<<',';output<<impl_->stock.Recent()[i];}
    output<<"],\"players\":";WritePlayerReport(output,impl_->players);output<<'}';
}
}
