#include "core/combat/combat_monster_model.h"
#include "core/combat/combat_model_binding.h"
#include "core/characters/native_player_basic_field_schema.h"
#include "core/characters/actor_manager_combat_actor_events.h"
#include "core/characters/actor_manager_combat_actor.h"
#include "core/characters/actor_damage_accessors.h"
#include <algorithm>
#include <bit>
#include <stdexcept>
#include <utility>

namespace pal4::portable {
namespace {
constexpr std::array<std::array<float,3>,6> positions{{
    {-92.f,0.f,-102.f},{41.f,0.f,-148.f},{161.f,0.f,-91.f},
    {-159.f,0.f,-230.f},{-34.f,0.f,-272.f},{126.f,0.f,-218.f}}};
std::string Text(const OriginalCombatRecord& record,std::string_view key){
    const auto* value=record.Find(key);
    if(!value || !std::holds_alternative<std::string>(*value))
        throw std::runtime_error("missing Monster resource field");
    return std::get<std::string>(*value);
}
}
struct CombatMonsterModel::Impl {
    static constexpr std::size_t property_prefix_words=sizeof(PlayerPropertyState)/sizeof(std::uint32_t);
    std::int32_t id;
    std::uint32_t slot;
    OriginalCombatRecord base,initial;
    std::unique_ptr<CombatModelBinding> binding;
    std::unique_ptr<CombatLiveStats> stats;
    std::vector<std::int32_t> passive_skills;
    CombatSkillCollection skills;
    std::uint32_t facet_state{},turn_count{};
    std::array<std::uint32_t,2> turn_values{};
    std::uint32_t pending_turn_events{};
    std::optional<std::int32_t> attack_added_rage;
    std::unique_ptr<CombatDamageProperty> damage;
    PlayerPropertyState base_stats{};
    std::array<std::uint32_t,84u-property_prefix_words> base_tail{};
    std::array<std::uint32_t,84> extended_current{};
    bool cleaned{}, rebuilt{};
    void ReadPropertyImage();
    Impl(const OriginalCombatRecord& record,std::int32_t number,std::uint32_t position)
        :id(number),slot(position),base(record),initial(record) {
        if(Text(record,"MA_MODEL").empty())throw std::invalid_argument("Combat monster resource missing");
        if(!Text(record,"MA_TEXTURE").empty())
            throw std::logic_error("Combat monster texture override is not implemented");
        if(const auto* value=record.Find("MA_ATK_ADDED_RAGE")) {
            if(const auto* word=std::get_if<std::uint32_t>(value))attack_added_rage=std::bit_cast<std::int32_t>(*word);
            else throw std::logic_error("Combat monster attack rage field is not numeric");
        }
    }
};
CombatMonsterModel::CombatMonsterModel(const OriginalCombatData& data,std::int32_t id,
    std::uint32_t slot) {
    if(slot>6u)throw std::invalid_argument("invalid Combat monster slot");
    const auto it=data.monsters.find(id);
    if(it==data.monsters.end())throw std::invalid_argument("unknown Combat monster ID");
    impl_=std::make_unique<Impl>(it->second,id,slot);
    impl_->passive_skills=MonsterPassiveSkills(data,it->second);
}
CombatMonsterModel::~CombatMonsterModel()=default;
std::int32_t CombatMonsterModel::Id() const noexcept{return impl_->id;}
std::uint32_t CombatMonsterModel::Slot() const noexcept{return impl_->slot;}
void CombatMonsterModel::SetStageSlot(std::uint32_t slot){if(slot>=6)throw std::out_of_range("invalid Combat monster stage slot");(void)SetMirroredStageSlot(slot);}
std::optional<std::array<float,3>> CombatMonsterModel::FormationPosition() const noexcept{
    return impl_->slot<positions.size()?std::optional{positions[impl_->slot]}:std::nullopt;
}
const OriginalCombatRecord& CombatMonsterModel::BaseProperties() const noexcept{return impl_->base;}
const OriginalCombatRecord& CombatMonsterModel::InitialProperties() const noexcept{return impl_->initial;}
const std::vector<std::int32_t>& CombatMonsterModel::PassiveSkillIds() const noexcept{return impl_->passive_skills;}
void CombatMonsterModel::BindModel(CombatActorRegistry& registry,std::uint32_t actor,CombatModelPool& pool){
    if(impl_->binding || &registry.Monster(actor)!=this)throw std::logic_error("invalid Combat monster model binding");
    impl_->binding=std::make_unique<CombatModelBinding>(registry,actor,pool);
}
bool CombatMonsterModel::HasModelChild() const{return impl_->binding && impl_->binding->Attached();}
bool CombatMonsterModel::OwnsModelChild() const{return impl_->binding && impl_->binding->OwnsChild();}
CombatModelBinding& CombatMonsterModel::ModelBinding(std::source_location caller){
    if(!impl_->binding)throw std::logic_error(std::string("Combat monster model binding is absent at ")+
        caller.file_name()+":"+std::to_string(caller.line()));
    return *impl_->binding;
}
const Actor& CombatMonsterModel::Model() const{
    if(!impl_->binding)throw std::logic_error("Combat monster model binding is absent");
    return impl_->binding->View().actor;
}
ActorPlayback& CombatMonsterModel::Playback(){return ModelBinding().View().playback;}
void CombatMonsterModel::Impl::ReadPropertyImage() {
    extended_current={};
    base_stats={};
    for (const auto& field : NativePlayerBasicFieldSchema::Build()) {
        const auto offset = field.slot_offset - 0x658u;
        if (field.slot_offset < 0x658u || offset >= sizeof(extended_current) || offset % 4) continue;
        const auto* value = initial.Find(field.name);
        if (!value) throw std::logic_error("missing Monster property");
        std::uint32_t bits{};
        if (const auto* integer = std::get_if<std::uint32_t>(value)) bits=*integer;
        else if (const auto* real = std::get_if<float>(value)) bits=std::bit_cast<std::uint32_t>(*real);
        else throw std::logic_error("text in Monster property prefix");
        extended_current[offset / 4] = bits;
        if(offset<sizeof(base_stats))base_stats.words[offset / 4] = bits;
    }
    extended_current[82u]=slot;
    std::copy(extended_current.begin()+property_prefix_words,extended_current.end(),base_tail.begin());
}
CombatLiveStats& CombatMonsterModel::BindStats(ICombatLiveStatEvents& events) {
    if(impl_->stats)throw std::logic_error("Combat monster stats already bound");
    impl_->ReadPropertyImage();
    impl_->stats=std::make_unique<CombatLiveStats>(impl_->base_stats,events);
    return *impl_->stats;
}
void CombatMonsterModel::CopyPendingRecord(const OriginalCombatData& data,std::int32_t id) {
    auto& p=*impl_;
    const auto it=data.monsters.find(id);
    if(!p.stats || OwnsModelChild() || p.pending_turn_events!=std::bit_cast<std::uint32_t>(id) ||
       it==data.monsters.end())
        throw std::logic_error("Combat pending record requires detached live actor and matching DB row");
    Impl replacement(it->second,id,p.slot);
    replacement.ReadPropertyImage();
    replacement.passive_skills=MonsterPassiveSkills(data,it->second);
    p.id=id;
    p.base=std::move(replacement.base);
    p.initial=std::move(replacement.initial);
    p.passive_skills=std::move(replacement.passive_skills);
    p.base_stats=replacement.base_stats;
    p.base_tail=replacement.base_tail;
    p.extended_current=replacement.extended_current;
    p.attack_added_rage=replacement.attack_added_rage;
}
std::int32_t CombatMonsterModel::Stat(std::uint32_t index) const {
    if(!impl_->stats)throw std::logic_error("Combat monster stats not bound");
    return impl_->stats->Stat(index);
}
std::int32_t CombatMonsterModel::HealthState() const {
    if(!impl_->stats)throw std::logic_error("Combat monster stats not bound");
    return impl_->stats->HealthState();
}
std::int32_t CombatMonsterModel::SetHealthState(std::uint32_t value) {
    if(!impl_->stats)throw std::logic_error("Combat monster stats not bound");
    return impl_->stats->SetHealthState(value);
}
std::int32_t CombatMonsterModel::CurrentStat(std::uint32_t index) const {
    if(!impl_->stats)throw std::logic_error("Combat monster stats not bound");
    if(index>=10u)throw std::out_of_range("invalid Combat monster current stat");
    return impl_->stats->CurrentStat(index);
}
std::int32_t CombatMonsterModel::SetCurrentStat(std::uint32_t index,std::int32_t value) {
    if(!impl_->stats)throw std::logic_error("Combat monster stats not bound");
    if(index!=3u && index!=7u && index!=8u && index!=9u)
        throw std::out_of_range("unsupported Combat monster current-stat update");
    return impl_->stats->SetCurrentStat(index,value);
}
void CombatMonsterModel::ClearCurrentLootSlot(std::uint32_t slot) {
    if(!impl_->stats || slot>=3u)throw std::invalid_argument("invalid Combat Monster loot slot");
    (void)impl_->stats->SetCurrentStat(slot,0);
}
void CombatMonsterModel::ClearBaseLootSlot(std::uint32_t slot) {
    if(!impl_->stats || slot>=3u)throw std::invalid_argument("invalid Combat Monster loot slot");
    impl_->base_stats.words[51u+slot]=0u;
}
PlayerActorState CombatMonsterModel::ActorState() const {
    if(!impl_->stats)throw std::logic_error("Combat monster stats not bound");
    PlayerActorState state{};
    state.current=impl_->extended_current;
    std::copy(impl_->base_stats.words.begin(),impl_->base_stats.words.end(),state.base.begin());
    state.base[82u]=impl_->slot;
    std::copy(impl_->stats->Properties().words.begin(),impl_->stats->Properties().words.end(),state.current.begin());
    state.current[77u]=static_cast<std::uint32_t>(impl_->stats->HealthState());
    for(const auto& skill:impl_->skills.Timed())
        state.timed.push_back({skill.tombstone?0:skill.id,skill.context,skill.elapsed});
    for(const auto& skill:impl_->skills.Permanent())
        state.permanent.push_back({skill.tombstone?0:skill.id,skill.context,skill.elapsed});
    return state;
}
std::uint32_t CombatMonsterModel::CurrentPropertyWord(std::uint32_t index) const {
    if(!impl_->stats)throw std::logic_error("Combat monster stats not bound");
    if(index>=impl_->extended_current.size())throw std::out_of_range("invalid Combat monster property word");
    return index<impl_->stats->Properties().words.size()?impl_->stats->Properties().words[index]:impl_->extended_current[index];
}
void CombatMonsterModel::SetParameterRaw(std::uint32_t index,std::uint32_t bits) { (*impl_->stats).SetParameterRaw(index,bits); }
void CombatMonsterModel::SetCurrentPropertyWord(std::uint32_t index,std::uint32_t bits) {
    if(!impl_->stats)throw std::logic_error("Combat monster stats not bound");
    if(index>=impl_->extended_current.size())throw std::out_of_range("invalid Combat monster property word");
    if(index==58u){(void)SetCurrentStat(7u,std::bit_cast<std::int32_t>(bits));return;}
    if(index==59u){(void)SetCurrentStat(8u,std::bit_cast<std::int32_t>(bits));return;}
    if(index==60u){(void)SetCurrentStat(9u,std::bit_cast<std::int32_t>(bits));return;}
    if(index>=13u && index<=18u){impl_->stats->SetAttackBonusRaw(index-13u,bits);return;}
    if(CombatLiveStats::IsAttributeFloatWord(index)){
        impl_->stats->SetAttributeFloatRaw(index,bits);
        return;
    }
    if(index>=PlayerActorState::race_attack_first_word &&
       index-PlayerActorState::race_attack_first_word<PlayerActorState::race_attack_count){
        impl_->extended_current[index]=bits;
        return;
    }
    if(index<impl_->stats->Properties().words.size())
        throw std::logic_error("Combat monster property setter is not bound");
    if(impl_->extended_current[index]!=bits)
        throw std::logic_error("Combat monster extended property setter is not bound");
}
void CombatMonsterModel::WritePrimaryMotionRaw(std::uint32_t value){impl_->extended_current[74u]=value;}
void CombatMonsterModel::WriteResetStateRaw(std::uint32_t index,std::uint32_t value){
    if(index>8u || index==4u)throw std::out_of_range("invalid Combat Monster reset state");
    impl_->extended_current[73u+index]=value;
}
void CombatMonsterModel::WriteScalarRaw(std::uint32_t index,std::uint32_t value){
    if(index>4u)throw std::out_of_range("invalid Combat Monster scalar");
    impl_->extended_current[61u+index]=value;
}
std::uint32_t CombatMonsterModel::SetMirroredStageSlot(std::uint32_t value){
    class Runtime final : public IActorDamageSlotRuntime {
        Impl& model;
    public:
        explicit Runtime(Impl& value):model(value){}
        void WriteWord(std::uint32_t address,std::uint32_t word) override {
            if(address==0x1000u+332u){
                model.slot=word;
                model.base_tail[82u-Impl::property_prefix_words]=word;
            }
            else if(address==0x1000u+668u)model.extended_current[82u]=word;
            else throw std::out_of_range("foreign Combat Monster stage slot write");
        }
        std::uint32_t ReadWord(std::uint32_t) override{throw std::logic_error("unexpected Combat Monster stage slot read");}
        void WriteByte(std::uint32_t,std::uint8_t) override{throw std::logic_error("unexpected Combat Monster stage slot byte");}
    } runtime(*impl_);
    return ActorDamageAccessors::SetMirrored332_668(0x1000u,value,runtime);
}
std::uint32_t CombatMonsterModel::FacetState() const noexcept{return impl_->facet_state;}
void CombatMonsterModel::SetFacetState(std::uint32_t state){impl_->facet_state=state;}
std::uint32_t CombatMonsterModel::TurnCount() const noexcept{return impl_->turn_count;}
std::int32_t CombatMonsterModel::AttackAddedRage() const {
    if(!impl_->attack_added_rage)throw std::logic_error("Combat monster attack rage source is absent");
    return *impl_->attack_added_rage;
}
void CombatMonsterModel::SetTurnCount(std::uint32_t value) noexcept{impl_->turn_count=value;}
std::uint32_t CombatMonsterModel::TurnValue(std::uint32_t index)const{return impl_->turn_values.at(index);}
void CombatMonsterModel::SetTurnValue(std::uint32_t index,std::uint32_t value){impl_->turn_values.at(index)=value;}
std::uint32_t CombatMonsterModel::PendingTurnEvents()const noexcept{return impl_->pending_turn_events;}
void CombatMonsterModel::SetPendingTurnEvents(std::uint32_t value)noexcept{impl_->pending_turn_events=value;}
void CombatSkillCollection::Adopt(CombatOwnedSkill skill) {
    if (cleaning_) throw std::logic_error("Combat skill cleanup in progress");
    if (!skill.context) throw std::invalid_argument("Combat skill context is zero");
    (skill.permanent?permanent_:timed_).push_back(skill);
    ++generation_;
}
void CombatSkillCollection::MarkTimedRemoved(std::size_t index) {
    if(cleaning_)throw std::logic_error("Combat skill cleanup in progress");
    auto& skill=timed_.at(index);
    if(skill.tombstone)throw std::logic_error("Combat skill already removed");
    skill.tombstone=true;
    ++generation_;
}
void CombatSkillCollection::MarkPermanentRemoved(std::size_t index) {
    if(cleaning_)throw std::logic_error("Combat skill cleanup in progress");
    auto& skill=permanent_.at(index);
    if(skill.tombstone)throw std::logic_error("Combat skill already removed");
    skill.tombstone=true;
    ++generation_;
}
void CombatSkillCollection::AdvanceTimedCounter(std::size_t index,std::uint32_t elapsed) {
    auto& skill=timed_.at(index);
    if(cleaning_ || skill.tombstone)throw std::logic_error("Cannot count a removed Combat skill");
    skill.elapsed += elapsed;
    ++generation_;
}
void CombatSkillCollection::CompactRemoved() {
    if(cleaning_)throw std::logic_error("Combat skill cleanup in progress");
    for(auto* entries:{&permanent_,&timed_}){
        if(std::erase_if(*entries,[](const auto& item){return item.tombstone;}))++generation_;
    }
}
void CombatSkillCollection::Cleanup(ICombatSkillRemovalEvents& events) {
    if (cleaning_) throw std::logic_error("Combat skill cleanup reentered");
    struct Guard { bool& flag; explicit Guard(bool& f):flag(f){flag=true;} ~Guard(){flag=false;} } guard(cleaning_);
    for (auto* list : {&timed_,&permanent_}) {
        while (!list->empty()) {
            const auto skill=list->front();
            list->erase(list->begin());
            ++generation_;
            events.SkillRemoved(skill);
        }
    }
}
CombatSkillCollection& CombatMonsterModel::Skills() noexcept { return impl_->skills; }
void CombatMonsterModel::CleanupSkills(ICombatSkillRemovalEvents& events) {
    impl_->cleaned=false;
    impl_->rebuilt=false;
    impl_->skills.Cleanup(events);
    impl_->cleaned=true;
}
CombatDamageProperty& CombatMonsterModel::Damage() {
    if (!impl_->damage) throw std::logic_error("Combat damage property not rebuilt");
    return *impl_->damage;
}
std::int32_t CombatMonsterModel::RebuildStats() { return RebuildStats({}); }
std::int32_t CombatMonsterModel::RebuildStats(const std::function<void()>& process_skills) {
    if (!impl_->stats) throw std::logic_error("Combat monster stats not bound");
    if (!impl_->cleaned && !process_skills) throw std::logic_error("Combat monster skill cleanup not completed");
    impl_->rebuilt=false;
    impl_->damage=std::make_unique<CombatDamageProperty>(*impl_->stats);
    class Values final : public IActorManagerCombatStatsValuesRuntime {
    public:
        CombatLiveStats& stats;
        Impl& model;
        CombatSkillCollection& skills;const std::function<void()>& process_skills;
        Values(Impl& m,const std::function<void()>& p):stats(*m.stats),model(m),skills(m.skills),process_skills(p) {}
        std::uint32_t Current(std::uint32_t i) override{return std::bit_cast<std::uint32_t>(stats.CurrentStat(i));}
        void CopyBase() override{
            stats.CopyBase(model.base_stats);
            std::copy(model.base_tail.begin(),model.base_tail.end(),model.extended_current.begin()+Impl::property_prefix_words);
        }
        void ProcessSkills() override{if(process_skills)process_skills();else if(!skills.Empty())throw std::logic_error("Combat skill execution is not bound");}
        void WriteHealth(std::uint32_t v) override{stats.WriteHealthRaw(v);}
        std::int32_t Maximum(std::uint32_t i) override{return stats.Stat(i);}
        std::uint32_t FirstBaseWord() override{return stats.Properties().words[1];}
        void SetValidated(std::uint32_t i,std::uint32_t v) override{stats.SetValidatedRaw(i,v);}
        std::int32_t UpdateHealth() override{return stats.RefreshHealth();}
    } values(*impl_,process_skills);
    const auto result=ActorManagerCombatActor::RebuildStatsValues(values);
    impl_->rebuilt=true;
    return result;
}
std::uint32_t CombatMonsterModel::JoinStageAndScene(ICombatMonsterJoinServices& services) {
    if (!impl_->stats) throw std::logic_error("Combat monster stats not bound");
    if (!impl_->rebuilt) throw std::logic_error("Combat monster stats not rebuilt");
    class Join final : public IActorManagerCombatJoinRuntime {
    public:
        CombatLiveStats& stats;
        ICombatMonsterJoinServices& services;
        Join(CombatLiveStats& s, ICombatMonsterJoinServices& v) : stats(s), services(v) {}
        std::uint32_t InvokeActorSlot48(std::uint32_t, std::uint32_t index) override {
            return std::bit_cast<std::uint32_t>(stats.Stat(index));
        }
        void InvokeActorSlot68(std::uint32_t, std::uint32_t index, std::uint32_t value) override {
            (void)stats.SetCurrentStat(index, std::bit_cast<std::int32_t>(value));
        }
        void InvokeActorSlot580(std::uint32_t) override { services.RefreshModel(); }
        std::uint32_t DispatchActor(std::string_view event, std::uint32_t, std::uint32_t) override {
            if (event == "me_join_stage") return services.JoinStage();
            if (event == "me_join_scene") return services.JoinScene();
            throw std::logic_error("unexpected Combat monster join event");
        }
    } runtime(*impl_->stats, services);
    return ActorManagerCombatActorEvents::JoinStageAndScene(1u, 0u, runtime);
}
}
