#include "core/combat/combat_player_model.h"
#include "core/combat/combat_player_model_cache.h"
#include "core/combat/combat_monster_model.h"
#include "core/characters/actor_manager_player_stat_refresh.h"
#include "core/characters/actor_damage_accessors.h"
#include "core/session/game_data_race_stats.h"
#include <bit>
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace pal4::portable {
namespace {
PlayerActorState CombatEntryState(const ScenePlayerCombatSource& source) {
    auto state=CopyPlayerActorState(source);
    // Player CopyFromSource (0x53883f, 0x538846) resets AI_TYPE after
    // copying the Scene records. Slot 16 writes actor+672; actor+336 is
    // the base word used on stat rebuild. Neither write targets the Scene.
    state.current[83]=0u;
    state.base[83]=0u;
    return state;
}
PlayerPropertyState Properties(const std::array<std::uint32_t,84>& words) {
    PlayerPropertyState result{};
    std::copy_n(words.begin(),result.words.size(),result.words.begin());
    return result;
}
bool MatchesStats(const std::array<std::uint32_t,84>& words,const PlayerStats& stats) {
    if(!std::equal(stats.core.begin(),stats.core.end(),words.begin()+1))return false;
    for(std::size_t i=0;i<stats.rates.size();++i)if(words[9+i]!=std::bit_cast<std::uint32_t>(stats.rates[i]))return false;
    for(std::size_t i=0;i<stats.attack.size();++i)
        if(words[13+i]!=stats.attack[i] || words[19+i]!=std::bit_cast<std::uint32_t>(stats.react[i]) || words[25+i]!=std::bit_cast<std::uint32_t>(stats.extract[i]))return false;
    return std::equal(stats.elements.begin(),stats.elements.end(),words.begin()+31);
}
}
struct CombatPlayerModel::Impl {
    std::uint32_t role_id;
    PlayerProgress progress;
    std::array<std::uint32_t,6> equipment;
    std::vector<EquipmentInstance> equipment_instances;
    PlayerRoleState role;
    PlayerCollections collections;
    std::string requested;
    PlayerActorState copied;
    CombatLiveStats stats;
    CombatSkillCollection skills;
    std::uint32_t facet_state{},turn_count{};
    std::unique_ptr<CombatDamageProperty> damage;
    bool rebuilding{},debug_one_hit_kill{};
    std::unique_ptr<CombatPlayerModelCache> cache;
    bool cache_claimed{};
    Impl(const PlayerSlot& player,std::span<const EquipmentInstance> inventory,std::string name,ICombatLiveStatEvents& events)
        :role_id(player.role.Number("ROLE_ID")),progress(player.progress),equipment(player.equipment),role(CopyPlayerRoleData(player.combat_source)),collections(CopyPlayerCollections(player.combat_source)),
         requested(std::move(name)),
         copied(CombatEntryState(player.combat_source)),
         stats(Properties(copied.current),events,std::bit_cast<std::int32_t>(copied.current[77])) {
        if(role_id<1001 || role_id>1004 || requested.empty() || !player.actor)
            throw std::invalid_argument("invalid Combat Player source or model");
        // Native CopyRoleData copies the live Scene record, including mutable
        // saved favor and model fields, rather than re-reading database defaults.
        if(role.words[4]!=role_id-1001u || role.words[5]!=role_id || requested!=role.texts[2])
            throw std::logic_error("Combat Player Role/model source is inconsistent: role="+std::to_string(role_id)+
                " slot="+std::to_string(role.words[4])+" requested="+requested+" role_model="+role.texts[2]);
        const auto scene_self=ScenePlayerSkillToken(PlayerRoster::ActorIdentityValue(role.words[4]));
        const auto copy_skills=[&](const auto& entries,bool permanent){
            for(const auto& skill:entries){
                const auto kind=skill.context==scene_self?CombatSkillContextKind::copied_scene_self:
                    CombatSkillContextKind::combat_actor;
                skills.Adopt({skill.skill_id,skill.context,permanent,skill.elapsed,false,kind});
            }
        };
        copy_skills(copied.timed,false);
        copy_skills(copied.permanent,true);
        if(!MatchesStats(copied.base,progress.base) || !MatchesStats(copied.current,progress.effective) ||
           copied.current[55]!=std::bit_cast<std::uint32_t>(progress.level) || copied.current[56]!=std::bit_cast<std::uint32_t>(progress.experience) ||
           copied.current[58]!=std::bit_cast<std::uint32_t>(progress.hp) || copied.current[59]!=std::bit_cast<std::uint32_t>(progress.rage) ||
           copied.current[60]!=std::bit_cast<std::uint32_t>(progress.mp) || copied.base[82]!=player.script_index || copied.current[82]!=player.script_index)
            throw std::logic_error("Combat Player Scene source is out of sync");
        for(const auto sequence:equipment) {
            if(!sequence)continue;
            if(std::any_of(equipment_instances.begin(),equipment_instances.end(),[&](const auto& item){return item.sequence==sequence;}))continue;
            const auto found=std::find_if(inventory.begin(),inventory.end(),[&](const auto& item){return item.sequence==sequence;});
            if(found==inventory.end() || std::count_if(inventory.begin(),inventory.end(),[&](const auto& item){return item.sequence==sequence;})!=1)
                throw std::invalid_argument("Combat Player equipment instance not uniquely owned");
            if(!found->definition || found->snapshot.id!=found->definition)
                throw std::invalid_argument("Combat Player equipment instance record mismatch");
            equipment_instances.push_back(*found);
        }
    }
};
CombatPlayerModel::CombatPlayerModel(const PlayerSlot& player,std::span<const EquipmentInstance> inventory,std::string model,ICombatLiveStatEvents& events)
    :impl_(std::make_unique<Impl>(player,inventory,std::move(model),events)) {}
CombatPlayerModel::~CombatPlayerModel(){impl_->cache.reset();if(impl_->cache_claimed)std::terminate();}
void CombatPlayerModel::ClaimModelCache(){if(impl_->cache_claimed)throw std::logic_error("Player model cache already claimed");impl_->cache_claimed=true;}
void CombatPlayerModel::ReleaseModelCache() noexcept{impl_->cache_claimed=false;}
std::uint32_t CombatPlayerModel::RoleId() const noexcept{return impl_->role_id;}
const std::string& CombatPlayerModel::RequestedModel() const noexcept{return impl_->requested;}
void CombatPlayerModel::BindCache(CombatActorRegistry& registry,std::uint32_t actor,CombatModelPool& pool,IPlayerCacheActivation& service){
    if(impl_->cache || &registry.Player(actor)!=this)throw std::logic_error("invalid Combat Player cache binding");
    impl_->cache=std::unique_ptr<CombatPlayerModelCache>(new CombatPlayerModelCache(registry,actor,pool,service));
}
bool CombatPlayerModel::HasModelChild() const{return impl_->cache && impl_->cache->Active();}
CombatPlayerModelCache& CombatPlayerModel::Cache(){if(!impl_->cache)throw std::logic_error("Combat Player cache is absent");return *impl_->cache;}
const CombatPlayerModelCache& CombatPlayerModel::Cache() const{if(!impl_->cache)throw std::logic_error("Combat Player cache is absent");return *impl_->cache;}
const PlayerProgress& CombatPlayerModel::SourceProgress() const noexcept{return impl_->progress;}
const PlayerRoleState& CombatPlayerModel::RoleData() const noexcept{return impl_->role;}
const PlayerCollections& CombatPlayerModel::Collections() const noexcept{return impl_->collections;}
const std::array<std::uint32_t,6>& CombatPlayerModel::Equipment() const noexcept{return impl_->equipment;}
const std::vector<EquipmentInstance>& CombatPlayerModel::EquipmentInstances() const noexcept{return impl_->equipment_instances;}
const PlayerStats& CombatPlayerModel::BaseStats() const noexcept{return impl_->progress.base;}
PlayerActorState CombatPlayerModel::ActorState() const {
    auto result=impl_->copied;
    std::copy(impl_->stats.Properties().words.begin(),impl_->stats.Properties().words.end(),result.current.begin());
    result.current[77]=static_cast<std::uint32_t>(impl_->stats.HealthState());
    result.timed.clear();result.permanent.clear();
    for(const auto& skill:impl_->skills.Timed())result.timed.push_back({skill.tombstone?0:skill.id,skill.context,skill.elapsed});
    for(const auto& skill:impl_->skills.Permanent())result.permanent.push_back({skill.tombstone?0:skill.id,skill.context,skill.elapsed});
    return result;
}
std::uint32_t CombatPlayerModel::BasePropertyWord(std::uint32_t index) const {
    return impl_->copied.base.at(index);
}
void CombatPlayerModel::SetBasePropertyWord(std::uint32_t index,std::uint32_t value) {
    impl_->copied.base.at(index)=value;
}
void CombatPlayerModel::SetElementRaw(std::uint32_t index,std::uint32_t value) {
    if(index>=5u)throw std::out_of_range("invalid Combat Player element");
    auto properties=impl_->stats.Properties();properties.words[31u+index]=value;impl_->stats.CopyBase(properties);
}
bool CombatPlayerModel::HasLearnedStunt(std::uint32_t id) const {
    const auto& learned=impl_->collections.learned;
    return std::find(learned.begin(),learned.end(),id)!=learned.end();
}
void CombatPlayerModel::InsertLearnedStunt(std::uint32_t id) {
    auto& learned=impl_->collections.learned;
    if(!HasLearnedStunt(id))learned.insert(std::lower_bound(learned.begin(),learned.end(),id),id);
}
std::int32_t CombatPlayerModel::SetHealthState(std::uint32_t value) {
    return impl_->stats.SetHealthState(value,true);
}
std::uint32_t CombatPlayerModel::CurrentPropertyWord(std::uint32_t index) const {
    if(index>=impl_->copied.current.size())throw std::out_of_range("invalid Combat Player property word");
    return index<impl_->stats.Properties().words.size()?impl_->stats.Properties().words[index]:impl_->copied.current[index];
}
void CombatPlayerModel::SetParameterRaw(std::uint32_t index,std::uint32_t bits) { (impl_->stats).SetParameterRaw(index,bits); }
void CombatPlayerModel::SetCurrentPropertyWord(std::uint32_t index,std::uint32_t bits) {
    if(index>=impl_->copied.current.size())throw std::out_of_range("invalid Combat Player property word");
    if(index==58u){(void)SetCurrentStat(7u,std::bit_cast<std::int32_t>(bits));return;}
    if(index==59u){(void)SetCurrentStat(8u,std::bit_cast<std::int32_t>(bits));return;}
    if(index==60u){(void)SetCurrentStat(9u,std::bit_cast<std::int32_t>(bits));return;}
    if(index>=13u && index<=18u){impl_->stats.SetAttackBonusRaw(index-13u,bits);return;}
    if(CombatLiveStats::IsAttributeFloatWord(index)){
        impl_->stats.SetAttributeFloatRaw(index,bits);
        return;
    }
    if(index>=PlayerActorState::race_attack_first_word &&
       index-PlayerActorState::race_attack_first_word<PlayerActorState::race_attack_count){
        impl_->copied.current[index]=bits;
        return;
    }
    if(index<impl_->stats.Properties().words.size())
        throw std::logic_error("Combat Player property setter is not bound");
    if(impl_->copied.current[index]!=bits)
        throw std::logic_error("Combat Player extended property setter is not bound");
}
void CombatPlayerModel::WritePrimaryMotionRaw(std::uint32_t value){impl_->copied.current[74u]=value;}
void CombatPlayerModel::WriteResetStateRaw(std::uint32_t index,std::uint32_t value){
    if(index>8u || index==4u)throw std::out_of_range("invalid Combat Player reset state");
    impl_->copied.current[73u+index]=value;
}
void CombatPlayerModel::WriteScalarRaw(std::uint32_t index,std::uint32_t value){
    if(index>4u)throw std::out_of_range("invalid Combat Player scalar");
    impl_->copied.current[61u+index]=value;
}
std::optional<std::uint32_t> CombatPlayerModel::TurnValue(std::uint32_t index)const{return impl_->copied.turn_values.at(index);}
void CombatPlayerModel::SetTurnValue(std::uint32_t index,std::uint32_t value){impl_->copied.turn_values.at(index)=value;}
std::uint32_t CombatPlayerModel::SetMirroredStageSlot(std::uint32_t value){
    class Runtime final : public IActorDamageSlotRuntime {
        PlayerActorState& state;
    public:
        explicit Runtime(PlayerActorState& value):state(value){}
        void WriteWord(std::uint32_t address,std::uint32_t word) override {
            if(address==0x1000u+332u)state.base[82u]=word;
            else if(address==0x1000u+668u)state.current[82u]=word;
            else throw std::out_of_range("foreign Combat Player stage slot write");
        }
        std::uint32_t ReadWord(std::uint32_t) override{throw std::logic_error("unexpected Combat Player stage slot read");}
        void WriteByte(std::uint32_t,std::uint8_t) override{throw std::logic_error("unexpected Combat Player stage slot byte");}
    } runtime(impl_->copied);
    return ActorDamageAccessors::SetMirrored332_668(0x1000u,value,runtime);
}
std::uint32_t CombatPlayerModel::FacetState() const noexcept{return impl_->facet_state;}
void CombatPlayerModel::SetFacetState(std::uint32_t state){impl_->facet_state=state;}
std::uint32_t CombatPlayerModel::TurnCount() const noexcept{return impl_->turn_count;}
void CombatPlayerModel::SetTurnCount(std::uint32_t value) noexcept{impl_->turn_count=value;}
CombatSkillCollection& CombatPlayerModel::Skills() noexcept{return impl_->skills;}
const CombatSkillCollection& CombatPlayerModel::Skills() const noexcept{return impl_->skills;}
void CombatPlayerModel::CleanupSkills(ICombatSkillRemovalEvents& events){impl_->skills.Cleanup(events);}
std::int32_t CombatPlayerModel::Stat(std::uint32_t index) const {
    if(index>=8)throw std::out_of_range("unsupported Combat Player stat");
    return impl_->stats.Stat(index);
}
std::int32_t CombatPlayerModel::CurrentStat(std::uint32_t index) const {
    if(index>=10)throw std::out_of_range("invalid Combat Player current stat");
    return impl_->stats.CurrentStat(index);
}
std::int32_t CombatPlayerModel::IndexedStat(std::uint32_t index) const {
    if(index>=10u)throw std::out_of_range("invalid Combat Player indexed stat");
    return std::bit_cast<std::int32_t>(impl_->copied.base[51u+index]);
}
void CombatPlayerModel::SetIndexedStat(std::uint32_t index,std::int32_t value) {
    if(index>=10u)throw std::out_of_range("invalid Combat Player indexed stat");
    auto state=Properties(impl_->copied.base);(void)pal4::PlayerPropertyValidator::Set(state,index,value);
    std::copy(state.words.begin(),state.words.end(),impl_->copied.base.begin());
}
void CombatPlayerModel::LockCurrentHealthForTest(std::int32_t value) {
    impl_->stats.LockCurrentHealthForTest(value);
}
void CombatPlayerModel::SetDebugOneHitKill(bool enabled) noexcept{impl_->debug_one_hit_kill=enabled;}
bool CombatPlayerModel::DebugOneHitKill() const noexcept{return impl_->debug_one_hit_kill;}
void CombatPlayerModel::SetDebugHealthFloor(std::int32_t value) {
    impl_->stats.SetDebugHealthFloor(value);
}
std::int32_t CombatPlayerModel::SetCurrentStat(std::uint32_t index,std::int32_t value) {
    // Player +0x44 (0x56D560) accepts slots 0..9. CombatLiveStats owns
    // validation, synchronous events and the out-of-range index return.
    return impl_->stats.SetCurrentStat(index,value);
}
std::int32_t CombatPlayerModel::AddCurrentStat(std::uint32_t index,std::int32_t value) {
    return impl_->stats.AddCurrentStat(index,value);
}
std::int32_t CombatPlayerModel::RebuildStats() {
    return RebuildStats({});
}
std::int32_t CombatPlayerModel::RebuildStats(const std::function<void()>& process_skills) {
    auto& p=*impl_;
    if(p.rebuilding)throw std::logic_error("Combat Player stat rebuild reentered");
    if(!p.skills.Empty() && !process_skills)throw std::logic_error("Combat Player skill processing is not bound");
    struct Guard {bool& flag;explicit Guard(bool& v):flag(v){flag=true;}~Guard(){flag=false;}} guard(p.rebuilding);
    class Runtime final : public IActorManagerPlayerStatRuntime {
        enum : std::uint32_t {actor=0x1000,temporary=0x3000,old_damage=0x4000,new_damage=0x5000};
        Impl& p;const std::function<void()>& process_skills;std::uint32_t temp_word{},slot_word{};std::uint8_t temp_owner{},slot_owner{};
        std::unique_ptr<CombatDamageProperty> pending;
    public:
        Runtime(Impl& value,const std::function<void()>& callback):p(value),process_skills(callback){if(p.damage){slot_word=old_damage;slot_owner=1;}}
        std::uint32_t ReadWord(std::uint32_t a) override {
            if(a==temporary+4)return temp_word;
            if(a==actor+800)return slot_word;
            if(a==actor+572)return p.stats.Properties().words[58];
            throw std::out_of_range("Combat Player rebuild read");
        }
        void WriteWord(std::uint32_t a,std::uint32_t v) override {
            if(a==temporary+4){temp_word=v;return;}if(a==actor+800){slot_word=v;if(v==new_damage)p.damage=std::move(pending);return;}
            if(a==actor+572){p.stats.WriteHealthRaw(v);return;}
            if(a==actor+580){p.stats.WriteCurrentRaw(9,v);return;}
            throw std::out_of_range("Combat Player rebuild write");
        }
        std::uint8_t ReadByte(std::uint32_t a) override {if(a==temporary)return temp_owner;if(a==actor+796)return slot_owner;throw std::out_of_range("Combat Player rebuild byte");}
        void WriteByte(std::uint32_t a,std::uint8_t v) override {if(a==temporary){temp_owner=v;return;}if(a==actor+796){slot_owner=v;return;}throw std::out_of_range("Combat Player rebuild byte");}
        void DeleteActor(std::uint32_t a,std::uint32_t flags) override {if(a!=old_damage || flags!=1)throw std::logic_error("Combat Player damage owner");p.damage.reset();}
        void Free(std::uint32_t a) override {if(a!=new_damage && a!=temporary)throw std::logic_error("Combat Player allocation");}
        std::uint32_t Allocate(std::uint32_t bytes) override {if(bytes!=12)throw std::logic_error("Combat Player allocation size");return new_damage;}
        std::uint32_t ConstructDamage(std::uint32_t a) override {if(a!=new_damage)throw std::logic_error("Combat Player damage storage");pending=std::make_unique<CombatDamageProperty>(p.stats);return new_damage;}
        std::uint32_t TemporarySlotAddress() override{return temporary;}
        std::int32_t ActorSlot52(std::uint32_t a,std::uint32_t i) override {if(a!=actor)throw std::logic_error("Combat Player actor");return p.stats.CurrentStat(i);}
        void CopyBytes(std::uint32_t d,std::uint32_t s,std::uint32_t n) override {
            if(d!=actor+340 || s!=actor+4 || n!=0x150)throw std::logic_error("Combat Player stat copy");
            p.stats.CopyBase(Properties(p.copied.base));
            std::copy(p.copied.base.begin()+61,p.copied.base.end(),p.copied.current.begin()+61);
        }
        void ProcessInventoryItemSlots(std::uint32_t slots,std::uint32_t d,std::uint32_t s) override {
            if(slots!=actor+896 || d!=actor+340 || s!=actor+4)throw std::logic_error("Combat Player inventory receiver");
            GameDataRaceStats result;std::copy_n(p.stats.Properties().words.begin(),36,result.Data().begin());
            for(const auto sequence:p.equipment)if(sequence){
                const auto it=std::find_if(p.equipment_instances.begin(),p.equipment_instances.end(),[&](const auto& item){return item.sequence==sequence;});
                if(it==p.equipment_instances.end())throw std::logic_error("Combat Player equipment missing");
                const auto& v=it->snapshot.stats;GameDataRaceStats addition;(void)addition.Reset();auto& w=addition.Data();
                std::copy(v.core.begin(),v.core.end(),w.begin()+1);
                for(std::size_t i=0;i<4;++i)w[9+i]=std::bit_cast<std::uint32_t>(v.rates[i]);
                for(std::size_t i=0;i<6;++i){w[13+i]=v.attack[i];w[19+i]=std::bit_cast<std::uint32_t>(v.react[i]);w[25+i]=std::bit_cast<std::uint32_t>(v.extract[i]);}
                std::copy(v.elements.begin(),v.elements.end(),w.begin()+31);(void)result.AddFrom(addition,1,2);
            }
            auto values=p.stats.Properties();std::copy(result.Data().begin(),result.Data().end(),values.words.begin());p.stats.CopyBase(values);
        }
        void ProcessSkills(std::uint32_t a,std::uint32_t mode,std::uint32_t context) override {if(a!=actor || mode!=1 || context!=actor)throw std::logic_error("Combat Player skills receiver");if(process_skills)process_skills();}
        std::int32_t DataElement(std::uint32_t d,std::uint32_t i) override {if(d!=actor+340)throw std::logic_error("Combat Player data");return p.stats.Stat(i);}
        void SetValidatedProperty(std::uint32_t d,std::uint32_t i,std::uint32_t v) override {if(d!=actor+340)throw std::logic_error("Combat Player data");p.stats.SetValidatedRaw(i,v);}
        std::int32_t GetProperty(std::uint32_t d,std::uint32_t i) override {if(d!=actor+340)throw std::logic_error("Combat Player data");return p.stats.CurrentStat(i);}
        std::int32_t UpdateHealthStatus(std::uint32_t a) override {if(a!=actor)throw std::logic_error("Combat Player actor");return p.stats.RefreshHealth();}
        std::int32_t Run(){return ActorManagerPlayerStatRefresh::Rebuild(actor,*this);}
    } runtime(p,process_skills);
    return runtime.Run();
}
const Actor& CombatPlayerModel::Model() const{return const_cast<CombatPlayerModel*>(this)->Cache().Current().actor;}
ActorPlayback& CombatPlayerModel::Playback(std::source_location caller){return Cache().Current(caller).playback;}
}
