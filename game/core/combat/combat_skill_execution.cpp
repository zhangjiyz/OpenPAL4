#include "core/combat/combat_skill_execution.h"
#include "core/combat/combat_conditional_actions.h"
#include "core/combat/combat_conditional_event_dispatch.h"
#include "core/combat/combat_random_selection.h"
#include "core/characters/actor_manager_combat_actor_events.h"
#include "core/combat/combat_random_condition_response.h"
#include "core/combat/combat_skill_snapshot_property.h"
#include "core/combat/combat_skill_snapshot_branches.h"
#include "core/combat/combat_actor_status.h"
#include "core/objects/game_object_property_access.h"
#include "core/scripting/script_facet_virtual_thunks.h"
#include "core/scene/scene_player_passive_skills.h"

#include "core/combat/combat_monster_model.h"
#include "core/combat/combat_monster_state_events.h"
#include "core/combat/combat_player_model.h"
#include "core/combat/combat_player_model_cache.h"
#include "core/combat/combat_property_chain.h"
#include "core/combat/combat_actor_effect_owner.h"
#include "core/combat/combat_stage_entry.h"
#include "core/characters/actor_manager_property_events.h"
#include "core/characters/actor_manager_skill_action.h"
#include "core/characters/actor_manager_skill_events.h"
#include "core/characters/actor_damage_event_setters.h"
#include "core/combat/combat_action_effects.h"
#include "core/combat/combat_action_followups.h"
#include "core/combat/combat_effect_handle_action.h"
#include "core/effects/effect_handle.h"
#include "core/combat/combat_event_object_builder.h"
#include "core/combat/combat_event_list_dispatch.h"
#include "core/combat/combat_event_object_record.h"
#include "core/combat/combat_event_outcome.h"
#include "core/combat/combat_event_property.h"
#include "core/combat/combat_float_comparison_event.h"
#include "core/combat/combat_probability_calculator.h"
#include "core/combat/combat_probability_outcome.h"
#include "core/combat/combat_target_event_handler.h"
#include "core/session/game_manager_property_access.h"
#include "core/characters/native_player_basic_field_schema.h"
#include "core/characters/native_player_field_schema.h"
#include "core/characters/actor_manager_combat_actor.h"
#include "core/characters/actor_manager_player_combat_actor.h"
#include "core/combat/native_skill_numeric.h"
#include "core/base/random_number_generator.h"
#include "core/scripting/script_skill_collection.h"
#include "core/combat/skill_system_dispatch.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>
#include <source_location>
#include <string>
#include <utility>
#include <variant>

namespace pal4::portable {
namespace {
constexpr std::uint32_t kActorAddressBase=0x20000000u;
constexpr std::uint32_t kSnapshotAddressBase=0x40000000u;
constexpr std::uint32_t kRecordAddressBase=0x60000000u;
constexpr std::uint32_t kPayloadAddressBase=0x70000000u;
constexpr std::uint32_t kAddressStride=0x1000u;
constexpr std::uint32_t kActorStateOffset=340u;
constexpr std::size_t kMaxEventPayloadWords=5u;

std::int32_t Truncate32(float value) {
    return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(TruncateSkillFloat(value)));
}

std::uint32_t FloatWord(float value) { return std::bit_cast<std::uint32_t>(value); }

bool TraceTimedSkills() {
    static const bool enabled = std::getenv("PAL4_TRACE_COMBAT_TIMED_SKILLS") != nullptr;
    return enabled;
}

} // namespace

struct CombatSkillExecution::Impl final {
    struct ActorRef final { std::uint32_t id{},offset{}; };
    struct EventRecord final { std::array<std::uint32_t,3> words{}; };
    struct EventPayload final {
        std::array<std::uint32_t,kMaxEventPayloadWords> words{};
        std::size_t count{};
    };
    struct SkillContextLease final {
        std::uint32_t owner{},skill{},context{};
        CombatActorRegistry::Lease lease;
    };

    CombatSkillSystemOwner& owner;
    CombatActorRegistry& registry;
    NativeScriptEventRouter& events;
    RandomNumberGenerator& random;
    CombatMonsterStateEvents* state_events;
    std::map<std::uint32_t,std::unique_ptr<CombatPropertyChainOwner>> properties;
    std::map<std::uint32_t,ActorSkillActionSnapshot*> snapshots;
    std::map<std::uint32_t,EventRecord> records;
    std::map<std::uint32_t,EventPayload> payloads;
    std::vector<SkillContextLease> skill_context_leases;
    std::vector<NativePlayerBasicField> basic{NativePlayerBasicFieldSchema::Build()};
    std::vector<ScriptBindingSpec> bindings{NativePlayerFieldSchema::ScriptBindings()};
    std::uint32_t random_draws{},snapshot_serial{},record_serial{},payload_serial{};
    unsigned dispatch_depth{};
    CombatActorEffectOwner* actor_effects{};
    CombatStageEntry* outcome_targets{};
    std::function<void(std::uint32_t)> conditional_retirement;
    DamageCallback skill_damage;
    std::function<void(std::uint32_t)> skill_escape;
    LootItemTransfer transfer_item;
    LootMoneyTransfer transfer_money;
    bool closed{},execution_bound{};

    Impl(CombatSkillSystemOwner& system,CombatActorRegistry& actors,
         NativeScriptEventRouter& router,RandomNumberGenerator& rng,
         CombatMonsterStateEvents* states)
        :owner(system),registry(actors),events(router),random(rng),state_events(states) {
        if(!owner.IsConstructed())throw std::logic_error("Combat SkillSystem must be constructed before actor execution");
        if(&rng != &owner.Random())throw std::invalid_argument("Combat Skill execution requires the SkillSystem RNG");
        for(const auto actor:registry.ActorIds())
            properties.emplace(actor,MakeProperty(actor));
    }

    std::unique_ptr<CombatPropertyChainOwner> MakeProperty(std::uint32_t actor) {
        return std::make_unique<CombatPropertyChainOwner>(registry,actor,
            [this](std::uint32_t source,std::int32_t delta){
                const auto hp=std::bit_cast<std::uint32_t>(CurrentStat(source,7u));
                (void)SetCurrentStat(source,7u,std::bit_cast<std::int32_t>(hp+static_cast<std::uint32_t>(delta)));
            });
    }

    ~Impl() { Close(); }

    static std::uint32_t Address(std::uint32_t base,std::uint32_t identity) {
        if(identity>(std::numeric_limits<std::uint32_t>::max()-base)/kAddressStride)
            throw std::overflow_error("Combat Skill logical address space exhausted");
        return base+identity*kAddressStride;
    }
    struct ActorAddressContext {const char* operation;std::int64_t skill;std::uint32_t context,actor,target;};
    std::uint32_t ActorAddress(std::uint32_t identity,const ActorAddressContext* detail=nullptr,
                               std::source_location location=std::source_location::current()) const {
        const bool registered=registry.Contains(identity), owned=properties.contains(identity);
        if(!registered || !owned){
            auto message=std::string("unknown Combat Skill actor: identity=")+std::to_string(identity)+
                " registry="+std::to_string(registered)+" property="+std::to_string(owned)+
                " at="+location.file_name()+":"+std::to_string(location.line())+
                " function="+location.function_name();
            if(detail)message+=" operation="+std::string(detail->operation)+" skill_or_trigger="+std::to_string(detail->skill)+
                " context="+std::to_string(detail->context)+" actor="+std::to_string(detail->actor)+
                " target="+std::to_string(detail->target);
            throw std::out_of_range(message);
        }
        return Address(kActorAddressBase,identity);
    }
    ActorRef ResolveActorAddress(std::uint32_t address) const {
        if(address<kActorAddressBase)return {};
        const auto relative=address-kActorAddressBase;
        const auto identity=relative/kAddressStride;
        const auto offset=relative%kAddressStride;
        if(!registry.Contains(identity) || !properties.contains(identity))return {};
        return {identity,offset};
    }
    CombatPropertyChainOwner& Property(std::uint32_t actor) {
        const auto it=properties.find(actor);
        if(it==properties.end() || !registry.Contains(actor))
            throw std::out_of_range("Combat actor property owner is absent");
        return *it->second;
    }
    PlayerActorState State(std::uint32_t actor) const {
        if(!registry.Contains(actor))throw std::out_of_range("unknown Combat actor");
        if(registry.Kind(actor)==CombatActorKind::player)return registry.Player(actor).ActorState();
        return registry.Monster(actor).ActorState();
    }
    std::uint32_t ReadCurrentProperty(std::uint32_t actor,std::uint32_t index) const {
        if(!registry.Contains(actor))throw std::out_of_range("unknown Combat actor");
        if(registry.Kind(actor)==CombatActorKind::player)return registry.Player(actor).CurrentPropertyWord(index);
        return registry.Monster(actor).CurrentPropertyWord(index);
    }
    std::int32_t CurrentStat(std::uint32_t actor,std::uint32_t index) const {
        if(!registry.Contains(actor))throw std::out_of_range("unknown Combat actor");
        if(registry.Kind(actor)==CombatActorKind::player)return registry.Player(actor).CurrentStat(index);
        return registry.Monster(actor).CurrentStat(index);
    }
    std::int32_t SetCurrentStat(std::uint32_t actor,std::uint32_t index,std::int32_t value) {
        if(!registry.Contains(actor))throw std::out_of_range("unknown Combat actor");
        return Property(actor).SetCurrentStat(index,value);
    }
    std::int32_t HealthState(std::uint32_t actor) const {
        if(!registry.Contains(actor))throw std::out_of_range("unknown Combat actor");
        if(registry.Kind(actor)==CombatActorKind::player)return std::bit_cast<std::int32_t>(State(actor).current[77]);
        return registry.Monster(actor).HealthState();
    }
    std::uint32_t StateWord(std::uint32_t actor,std::uint32_t index) const {
        if(index>=84u)throw std::out_of_range("Combat Skill actor state word");
        return State(actor).current[index];
    }
    std::uint32_t ReadActorAddress(ActorRef actor) const {
        const auto& state=State(actor.id);
        if(actor.offset==0u)
            return registry.Kind(actor.id)==CombatActorKind::player
                ? ActorManagerPlayerCombatActor::kVtable
                : ActorManagerCombatActor::kVtable;
        if(actor.offset>=kActorStateOffset && actor.offset<kActorStateOffset+336u && (actor.offset-kActorStateOffset)%4u==0u)
            return state.current[(actor.offset-kActorStateOffset)/4u];
        if(actor.offset>=4u && actor.offset<340u && (actor.offset-4u)%4u==0u)
            return state.base[(actor.offset-4u)/4u];
        if(actor.offset==640u)return state.current[75u];
        throw std::out_of_range("unsupported Combat actor image read: actor="+
            std::to_string(actor.id)+" offset="+std::to_string(actor.offset)+
            " address="+std::to_string(ActorAddress(actor.id)+actor.offset));
    }
    std::uint32_t SnapshotAddress(ActorSkillActionSnapshot& snapshot) {
        if(snapshot_serial>=0x0000ffffu)throw std::overflow_error("Combat Skill snapshot address space exhausted");
        const auto address=Address(kSnapshotAddressBase,++snapshot_serial);
        snapshots.emplace(address,&snapshot);
        try { owner.RegisterExecutionToken(*owner_execution,address); }
        catch(...) {snapshots.erase(address);throw;}
        return address;
    }
    void RetireSnapshot(std::uint32_t address) {
        owner.UnregisterExecutionToken(*owner_execution,address);snapshots.erase(address);
    }
    ActorSkillActionSnapshot& Snapshot(std::uint32_t address) const {
        const auto base=address&~(kAddressStride-1u);
        const auto it=snapshots.find(base);
        if(it==snapshots.end())throw std::invalid_argument("foreign Combat Skill snapshot");
        return *it->second;
    }
    std::uint32_t ReadSnapshotAddress(std::uint32_t address) const {
        const auto& snapshot=Snapshot(address);
        const auto offset=address& (kAddressStride-1u);
        if(offset>=4u && offset<340u && (offset-4u)%4u==0u) {
            std::uint32_t value{};
            std::memcpy(&value,snapshot.primary.data()+offset-4u,sizeof(value));
            return value;
        }
        if(offset>=340u && offset<676u && (offset-340u)%4u==0u)
            return snapshot.conditions[(offset-340u)/4u];
        throw std::out_of_range("unsupported Combat Skill snapshot read: address="+
            std::to_string(address)+" offset="+std::to_string(offset));
    }
    void WriteSnapshotProperty(std::uint32_t address,std::uint32_t index,std::uint32_t bits) {
        auto& snapshot=Snapshot(address);
        SetCombatSkillSnapshotGroup4(snapshot.primary, snapshot.conditions,
            std::bit_cast<std::int32_t>(index), std::bit_cast<float>(bits));
    }

    std::uint32_t ReadWord(std::uint32_t address) {
        if(records.contains(address&~(kAddressStride-1u))) {
            const auto base=address&~(kAddressStride-1u);
            const auto found=records.find(base);
            if(found==records.end())throw std::out_of_range("foreign Combat event record read");
            if((address-base)%4u || (address-base)/4u>=found->second.words.size())throw std::out_of_range("Combat event record read bounds");
            return found->second.words[(address-base)/4u];
        }
        const auto actor=ResolveActorAddress(address);
        if(actor.id && actor.offset==800u)
            return Property(actor.id).PropertyRoot();
        if(actor.id)return ReadActorAddress(actor);
        if(snapshots.contains(address&~(kAddressStride-1u)))
            return ReadSnapshotAddress(address);
        try {
            return owner.ReadSkillWord(address);
        } catch (const std::exception& error) {
            throw std::out_of_range("unsupported Combat Skill image read: address="+
                std::to_string(address)+" reason="+error.what());
        }
    }
    void WriteWord(std::uint32_t address,std::uint32_t value) {
        if(records.contains(address&~(kAddressStride-1u))) {
            const auto base=address&~(kAddressStride-1u);
            const auto found=records.find(base);
            if(found==records.end())throw std::out_of_range("foreign Combat event record write");
            if((address-base)%4u || (address-base)/4u>=found->second.words.size())throw std::out_of_range("Combat event record write bounds");
            found->second.words[(address-base)/4u]=value;
            return;
        }
        throw std::logic_error("unsupported Combat Skill image write: address="+
            std::to_string(address)+" value="+std::to_string(value));
    }
    std::uint8_t ReadByte(std::uint32_t address) {
        if(records.contains(address&~(kAddressStride-1u))) {
            const auto word=ReadWord(address&~3u);
            return static_cast<std::uint8_t>(word>>((address&3u)*8u));
        }
        try {
            return owner.ReadSkillByte(address);
        } catch (const std::exception& error) {
            throw std::out_of_range("unsupported Combat Skill image byte read: address="+
                std::to_string(address)+" reason="+error.what());
        }
    }
    std::uint32_t RandomNumber() { ++random_draws;return random.Next(); }
    static std::int32_t FloatToInt(float value) { return Truncate32(value); }
    static std::int64_t FloatToInt64(float value) { return TruncateSkillFloat(value); }
    float ReadEventAttribute(std::uint32_t event,std::uint32_t actor_data) {
        const auto actor_address=actor_data-kActorStateOffset;
        const auto actor=ResolveActorAddress(actor_address);
        if(!actor.id)throw std::invalid_argument("Combat event value receiver is not registered");
        const auto token=owner.ReadSkillWord(event+4u);
        return Property(actor.id).ReadEventAttribute(actor.id,token);
    }
    const std::string& BindingName(std::uint32_t binding_token) const {
        if(binding_token<2000u || binding_token-2000u>=bindings.size())
            throw std::invalid_argument("Combat event binding token");
        return bindings[binding_token-2000u].name;
    }
    std::uint32_t GameTokenForBinding(std::uint32_t binding_token) const {
        const auto& name=BindingName(binding_token);
        const auto field=std::find_if(basic.begin(),basic.end(),[&](const auto& entry){return entry.name==name;});
        if(field==basic.end())throw std::logic_error("Combat event binding field has no BASIC property: "+name);
        return 1000u+static_cast<std::uint32_t>(field-basic.begin());
    }
    struct LivePropertyBinding {
        using FloatSetter=double(*)(std::uint32_t,std::int32_t,float,IActorDamageEventRuntime&);
        using WordSetter=std::int32_t(*)(std::uint32_t,std::uint32_t,std::int32_t,IActorDamageEventRuntime&);
        std::uint32_t address_offset, getter_slot, count;
        std::uint32_t player_key, monster_key;
        std::string_view player_event, monster_event;
        FloatSetter player_float, monster_float;
        WordSetter player_word, monster_word;
    };
    static constexpr LivePropertyBinding scalar_float{584u,40u,5u,0x8b6314u,0x8b5fc0u,
        "re_attr_float_ext_changed","me_attr_float_ext_changed",
        ActorDamageEventSetters::SetCountFloat584,ActorDamageEventSetters::SetFloat584,nullptr,nullptr};
    static constexpr LivePropertyBinding attribute_float{376u,44u,4u,0x8b62fcu,0x8b5fa8u,
        "re_attr_float_changed","me_attr_float_changed",
        ActorDamageEventSetters::SetCountFloat376,ActorDamageEventSetters::SetFloat376,nullptr,nullptr};
    static constexpr LivePropertyBinding attack_react{416u,100u,6u,0x8b6304u,0x8b5fb0u,
        "re_attack_react_changed","me_attack_react_changed",
        ActorDamageEventSetters::SetCountFloat416FromInt,ActorDamageEventSetters::SetFloat416FromInt,nullptr,nullptr};
    // EXTRACT uses float virtuals 112/116, not the integer previous value of REACT.
    static constexpr LivePropertyBinding attack_extract{440u,112u,6u,0x8b6308u,0x8b5fb4u,
        "re_attack_extract_changed","me_attack_extract_changed",
        ActorDamageEventSetters::SetCountFloat440,ActorDamageEventSetters::SetFloat440,nullptr,nullptr};
    static constexpr LivePropertyBinding attack_added{392u,88u,6u,0x8b6300u,0x8b5facu,
        "re_attack_added_changed","me_attack_added_changed",nullptr,nullptr,
        ActorDamageEventSetters::SetCountWord392,ActorDamageEventSetters::SetWord392};
    // EASA uses actor virtuals 216/228, EASB 212/224.
    // Both include NONE at index zero; event 64 (SEAL) is EASB index 2.
    static constexpr LivePropertyBinding immunity_a{484u,216u,6u,0x8b6320u,0x8b5fccu,
        "re_immunity_a_changed","me_immunity_a_changed",
        ActorDamageEventSetters::SetCountFloat484,ActorDamageEventSetters::SetFloat484,nullptr,nullptr};
    static constexpr LivePropertyBinding immunity_b{508u,212u,7u,0x8b6324u,0x8b5fd0u,
        "re_immunity_b_changed","me_immunity_b_changed",
        ActorDamageEventSetters::SetCountFloat508,ActorDamageEventSetters::SetFloat508,nullptr,nullptr};
    static const LivePropertyBinding* FindLivePropertyBinding(const ScriptBindingSpec& binding) {
        if(binding.getter_callback==0x588d60u && binding.setter_callback==0x588e80u &&
           binding.callback_index<scalar_float.count)return &scalar_float;
        if(binding.getter_callback==0x588da0u && binding.setter_callback==0x588c50u &&
           binding.callback_index<attribute_float.count)return &attribute_float;
        if(binding.getter_callback==0x588cf0u && binding.setter_callback==0x588d50u &&
           binding.callback_index<attack_react.count)return &attack_react;
        if(binding.getter_callback==0x588de0u && binding.setter_callback==0x588e20u &&
           binding.callback_index<attack_extract.count)return &attack_extract;
        if(binding.getter_callback==0x588e70u && binding.setter_callback==0x588c40u &&
           binding.callback_index<attack_added.count)return &attack_added;
        if(binding.getter_callback==0x588e60u && binding.setter_callback==0x588ce0u &&
           binding.callback_index<immunity_a.count)return &immunity_a;
        if(binding.getter_callback==0x588e10u && binding.setter_callback==0x588ca0u &&
           binding.callback_index<immunity_b.count)return &immunity_b;
        return nullptr;
    }
    float ReadBindingAttribute(std::uint32_t actor, std::uint32_t binding_token) {
        const auto& name=BindingName(binding_token);
        if(name=="EAST_I")return static_cast<float>(Property(actor).QueryStatus(8u));
        if(name=="EAST_B")return static_cast<float>(Property(actor).Query244());
        if(name=="EAST_C")return static_cast<float>(Property(actor).Query252());
        const auto& binding=bindings[binding_token-2000u];
        if(const auto* live=FindLivePropertyBinding(binding)){
            const auto bits=ReadCurrentProperty(actor,(live->address_offset-340u)/4u+binding.callback_index);
            return live->player_word?static_cast<float>(std::bit_cast<std::int32_t>(bits)):std::bit_cast<float>(bits);
        }
        if(binding.getter_callback==0x588c00u && binding.callback_index<PlayerActorState::race_attack_count)
            return std::bit_cast<float>(ReadCurrentProperty(actor,PlayerActorState::race_attack_first_word+binding.callback_index));
        if(binding.IsIndexedCombatParameter())
            return static_cast<float>(std::bit_cast<std::int32_t>(Property(actor).QueryStat(binding.callback_index)));
        const auto field=std::find_if(basic.begin(),basic.end(),[&](const auto& entry){return entry.name==name;});
        if(field==basic.end())throw std::logic_error("Combat event binding field has no BASIC property: "+name);
        return Property(actor).ReadEventAttribute(actor,1000u+static_cast<std::uint32_t>(field-basic.begin()));
    }
    std::int32_t SetEventAttribute(std::uint32_t actor, std::uint32_t token, std::uint32_t bits) {
        auto cleanup=[&](std::uint32_t group){CleanupConditional(actor,group,true);};
        auto& chain=Property(actor);
        const auto& name=BindingName(token);
        const auto& binding=bindings[token-2000u];
        if(const auto* live=FindLivePropertyBinding(binding))
            return SetLivePropertyValue(actor,binding.callback_index,bits,*live);
        if(binding.setter_callback==0x588c70u && binding.callback_index<PlayerActorState::race_attack_count){
            const auto word=PlayerActorState::race_attack_first_word+binding.callback_index;
            if(registry.Kind(actor)==CombatActorKind::player)registry.Player(actor).SetCurrentPropertyWord(word,bits);
            else registry.Monster(actor).SetCurrentPropertyWord(word,bits);
            return std::bit_cast<std::int32_t>(bits);
        }
        if(binding.IsIndexedCombatParameter() && !state_events)
            throw std::logic_error("Combat parameter event owner is not bound");
        if(name=="EAST_C"){
            const auto value=std::bit_cast<std::uint32_t>(Truncate32(std::bit_cast<float>(bits)));
            const auto result=chain.SetSecondaryStatus(value,cleanup,[&](auto previous,auto current){
                if(state_events)state_events->EmitStateChange(actor,2u,
                    std::bit_cast<std::int32_t>(previous),std::bit_cast<std::int32_t>(current));
            });
            if (TraceTimedSkills())
                std::clog << "combat timed status actor=" << actor << " secondary=" << result << '\n';
            // ActorManagerPropertyState::ProcessPropertyAction2 retints the
            // active model after installing/retiring the property wrapper.
            const float alpha=chain.Query252()==4u?0.05f:1.0f;
            if(registry.Kind(actor)==CombatActorKind::player){
                auto& player=registry.Player(actor);
                if(player.HasModelChild())player.Cache().CurrentSceneModel().ResetAlphaAndQueue(alpha);
            }else{
                auto& monster=registry.Monster(actor);
                if(monster.HasModelChild())monster.ModelBinding().SceneModel().ResetAlphaAndQueue(alpha);
            }
            return std::bit_cast<std::int32_t>(result);
        }
        if(name!="EAST_B")return chain.WriteEventAttribute(actor,token,bits,cleanup,
            [&](std::uint32_t index,std::int32_t previous,std::int32_t current){
                if(!state_events)throw std::logic_error("Combat parameter event owner is not bound");
                state_events->EmitParameterChange(actor,index,previous,current);
            },
            [&](std::uint32_t index,std::int32_t previous,std::int32_t current){
                if(state_events)state_events->EmitStateChange(actor,index,previous,current);
            });
        const auto value=std::bit_cast<std::uint32_t>(Truncate32(std::bit_cast<float>(bits)));
        return std::bit_cast<std::int32_t>(chain.SetPrimaryStatus(value,cleanup,
            [&](std::uint32_t previous,std::uint32_t current){
                if(state_events)state_events->EmitPrimaryStateChange(actor,
                    std::bit_cast<std::int32_t>(previous),std::bit_cast<std::int32_t>(current));
            }));
    }
    std::uint32_t NewRecord() {
        if(record_serial>=0x0000ffffu)throw std::overflow_error("Combat event record address space exhausted");
        const auto address=Address(kRecordAddressBase,++record_serial);
        if(!records.emplace(address,EventRecord{}).second)std::terminate();
        return address;
    }
    std::uint32_t Dispatch(std::string_view name,std::span<const std::uint32_t> values,
                           std::uint32_t mode) {
        if(mode!=1u || values.empty() || values.size()>kMaxEventPayloadWords)
            throw std::invalid_argument("Combat Skill notification event payload");
        if(payload_serial>=0x0000ffffu)throw std::overflow_error("Combat Skill event payload space exhausted");
        const auto token=Address(kPayloadAddressBase,++payload_serial);
        EventPayload payload;payload.count=values.size();
        std::copy(values.begin(),values.end(),payload.words.begin());
        payloads.emplace(token,payload);
        struct Pop final { std::map<std::uint32_t,EventPayload>& values;std::uint32_t token;~Pop(){values.erase(token);} } pop{payloads,token};
        return events.Dispatch(name,token);
    }
    void Close() noexcept {
        if(closed)return;
        if(dispatch_depth || !skill_context_leases.empty() || !snapshots.empty())std::terminate();
        if(execution_bound) {
            try {
                for(const auto& [actor,property]:properties) {
                    (void)property;owner.UnregisterExecutionToken(*owner_execution,ActorAddress(actor));
                }
                owner.UnbindExecution(*owner_execution);
            }
            catch(...) { std::terminate(); }
            execution_bound=false;
        }
        properties.clear();snapshots.clear();records.clear();payloads.clear();
        skill_context_leases.clear();closed=true;
    }
    ICombatSkillExecutionCallbacks* owner_execution{};

    struct ProbabilityRuntime final : ICombatProbabilityRuntime {
        Impl& p;explicit ProbabilityRuntime(Impl& owner):p(owner){}
        std::uint32_t ReadWord(std::uint32_t a)override{return p.ReadWord(a);}
        std::uint32_t GameDatabase()override{throw std::logic_error("Combat skill probability uses original shared records");}
        float FloatArrayElement(std::uint32_t,std::uint32_t)override{throw std::logic_error("Combat skill probability has no legacy table image");}
        float DatabaseFactor(std::uint32_t)override{throw std::logic_error("Combat skill action does not query formula factors");}
        std::uint32_t RandomNumber()override{return p.RandomNumber();}
        std::int32_t ActorStat(std::uint32_t actor,std::uint32_t index)override{
            const auto ref=p.ResolveActorAddress(actor);if(!ref.id)throw std::invalid_argument("probability actor handle");
            if(p.registry.Kind(ref.id)==CombatActorKind::player)return p.registry.Player(ref.id).Stat(index);
            constexpr std::array names{"CA_MAX_HP","CA_ADDITIONAL_RAGE","CA_MAX_MP",
                "CA_PHYSICAL","CA_TOUGHNESS","CA_SPEED","CA_LUCKY","CA_WILL"};
            if(index>=names.size())throw std::out_of_range("Combat Monster base stat index");
            const auto* value=p.registry.Monster(ref.id).BaseProperties().Find(names[index]);
            if(!value || !std::holds_alternative<std::uint32_t>(*value))
                throw std::logic_error("Combat Monster base stat is absent");
            return std::bit_cast<std::int32_t>(std::get<std::uint32_t>(*value));
        }
    };
    struct Conditional final : ICombatConditionalActionsRuntime {
        static constexpr std::uint32_t begin=0x10000u;
        Impl& p;
        std::vector<std::uint32_t> candidates;
        explicit Conditional(Impl& owner):p(owner){}
        std::uint32_t Identity(std::uint32_t address) {
            const auto actor=p.ResolveActorAddress(address);
            if(!actor.id || actor.offset)throw std::invalid_argument("Combat conditional actor identity");
            return actor.id;
        }
        bool Player(std::uint32_t id) {return p.registry.Kind(id)==CombatActorKind::player;}
        std::uint32_t ReadWord(std::uint32_t address) override {
            if(address>=begin && address-begin<candidates.size()*4u && address%4u==0u)
                return p.ActorAddress(candidates[(address-begin)/4u]);
            return p.ReadWord(address);
        }
        std::int32_t FloatToInt(float value) override {return Truncate32(value);}
        std::int32_t ActorStat(std::uint32_t actor,std::uint32_t stat) override {return p.CurrentStat(Identity(actor),stat);}
        std::int32_t ActorBase(std::uint32_t actor,std::uint32_t stat) override {
            const auto id=Identity(actor);
            return Player(id)?p.registry.Player(id).Stat(stat):p.registry.Monster(id).Stat(stat);
        }
        std::int32_t ActorCounter(std::uint32_t actor) override {
            const auto id=Identity(actor);
            return std::bit_cast<std::int32_t>(Player(id)?p.registry.Player(id).TurnCount():p.registry.Monster(id).TurnCount());
        }
        std::uint32_t RandomNumber() override {return p.RandomNumber();}
        void ApplySelected(std::uint32_t target,std::int32_t id) override {
            const auto actor=Identity(target);
            if(!Player(actor))p.registry.Monster(actor).SetPendingTurnEvents(std::bit_cast<std::uint32_t>(id));
        }
        std::int32_t ReleaseIds(const std::vector<std::int32_t>&) override {return 0;}
        std::uint32_t EnumerateCandidates(std::uint32_t target,std::uint8_t) override {
            if(!p.outcome_targets || !p.conditional_retirement)
                throw std::logic_error("Combat conditional roster or retirement is unavailable");
            candidates=Player(Identity(target))?p.outcome_targets->FirstPlayers():p.outcome_targets->FirstMonsters();
            return 1u;
        }
        std::uint32_t VectorBegin(std::uint32_t) override {return begin;}
        std::uint32_t VectorEnd(std::uint32_t) override {return begin+static_cast<std::uint32_t>(candidates.size()*4u);}
        std::int32_t CandidateId(std::uint32_t candidate) override {
            const auto id=Identity(candidate);
            return Player(id)?std::bit_cast<std::int32_t>(p.registry.Player(id).RoleId()):p.registry.Monster(id).Id();
        }
        void ResetCandidate(std::uint32_t candidate,std::uint32_t stat,std::int32_t value) override {
            (void)p.SetCurrentStat(Identity(candidate),stat,value);
        }
        void RefreshCandidate(std::uint32_t candidate) override {p.conditional_retirement(Identity(candidate));}
        void FreeVector(std::uint32_t) override {candidates.clear();}
    };
    struct PropertyDispatch final : IActorManagerPropertyEventDispatchRuntime {
        Impl& p;explicit PropertyDispatch(Impl& owner):p(owner){}
        std::uint32_t Dispatch(std::string_view name,std::span<const std::uint32_t> values,
                               std::uint32_t mode)override{return p.Dispatch(name,values,mode);}
    };
    struct SkillEventRuntime final : IActorManagerSkillEventRuntime {
        Impl& p;explicit SkillEventRuntime(Impl& owner):p(owner){}
        void WriteByte(std::uint32_t,std::uint8_t)override{throw std::logic_error("Combat Skill actor byte setter is not bound");}
        std::uint32_t Dispatch(std::string_view name,std::span<const std::uint32_t> values,
                               std::uint32_t mode)override{return p.Dispatch(name,values,mode);}
    };

    // The native 32-bit adapter uses the same setters on a bounded copied property image.
    class SnapshotImageRuntime final : public IGameObjectPropertyRuntime,
                          public ICombatActorStatusRuntime {
    public:
        explicit SnapshotImageRuntime(GameObjectPropertyState& state) : state_(state) {}
        std::uint32_t CallGetter(std::uint32_t, std::uint32_t slot,
                                std::uint32_t, std::uint32_t index) override {
            if(slot==0x1cu)return GameObjectPropertyAccess::GetIndexed116(state_,index);
            if(slot==0x34u)return GameObjectPropertyAccess::GetIndexed136(state_,index);
            Unsupported();
        }
        std::uint32_t CallSetter(std::uint32_t, std::uint32_t slot,
                                std::uint32_t object, std::uint32_t index, std::uint32_t value) override {
            if(slot==0x20u)return GameObjectPropertyAccess::SetIndexed116(state_,index,value);
            if(slot==0x44u)return GameObjectPropertyAccess::SetIndexed136(state_,object,index,std::bit_cast<std::int32_t>(value),*this);
            Unsupported();
        }
        void NotifyHealthStatus(std::uint32_t object) override {
            (void)CombatActorStatus::UpdateHealthStatus(object, *this);
        }
        std::int32_t Query(std::uint32_t, std::uint32_t) override { Unsupported(); }
        std::int32_t QueryIndexed(std::uint32_t, std::uint32_t offset,
                                  std::uint32_t index) override {
            if (offset == 0x30u)
                return std::bit_cast<std::int32_t>(GameObjectPropertyAccess::GetIndexed86(state_, index));
            if (offset == 0x34u)
                return std::bit_cast<std::int32_t>(GameObjectPropertyAccess::GetIndexed136(state_, index));
            Unsupported();
        }
        std::int32_t Set(std::uint32_t, std::uint32_t offset, std::int32_t value) override {
            if (offset != 0xacu) Unsupported();
            GameManagerPropertyState manager;
            std::copy_n(state_.words.begin(),manager.words.size(),manager.words.begin());
            (void)GameManagerPropertyAccess::Set162(manager, value);
            std::copy(manager.words.begin(),manager.words.end(),state_.words.begin());
            return value;
        }
        [[noreturn]] static void Unsupported() {
            throw std::logic_error("Copied combat property setter is unavailable");
        }
    private:
        GameObjectPropertyState& state_;
    };

    const NativePlayerBasicField& SnapshotField(std::uint32_t token) const {
        if(token>=2000u)token=GameTokenForBinding(token);
        if(token<1000u || token-1000u>=basic.size())throw std::invalid_argument("Copied combat property token");
        const auto& field=basic[token-1000u];
        if(field.slot_offset<0x654u || field.slot_offset>=0x654u+sizeof(GameObjectPropertyState))
            throw std::invalid_argument("Copied combat field outside base image: "+field.name);
        return field;
    }
    float ReadSnapshotAttribute(std::uint32_t receiver,std::uint32_t token) {
        const auto& field=SnapshotField(token);
        const auto bits=ReadSnapshotAddress(receiver+field.slot_offset-0x654u);
        return field.type==2u?std::bit_cast<float>(bits):static_cast<float>(std::bit_cast<std::int32_t>(bits));
    }
    struct SnapshotSetter final:IScriptFacetVirtualRuntime {
        GameObjectPropertyState& state; SnapshotImageRuntime runtime;
        explicit SnapshotSetter(GameObjectPropertyState& image):state(image),runtime(image){}
        std::uint32_t Invoke(std::uint32_t script,std::uint32_t slot,std::span<const std::uint32_t> args) override {
            if(args.size()!=2u)SnapshotImageRuntime::Unsupported();
            const auto index=args[0],bits=args[1];
            GameManagerPropertyState manager;
            std::copy_n(state.words.begin(),manager.words.size(),manager.words.begin());
            const auto integer = std::bit_cast<std::int32_t>(bits);
            const auto value = std::bit_cast<float>(bits);
            const auto signed_index = std::bit_cast<std::int32_t>(index);
            std::uint32_t result{};
            bool use_manager = true;
            switch (slot) {
            case 0x08u: result = GameObjectPropertyAccess::Set85(state, bits); use_manager = false; break;
            case 0x10u: result = GameObjectPropertyAccess::Set168(state, bits); use_manager = false; break;
            case 0x18u: result = GameObjectPropertyAccess::Set167And83(state, bits); use_manager = false; break;
            case 0x20u: result = GameObjectPropertyAccess::SetIndexed116(state, index, bits); use_manager = false; break;
            case 0x24u: result = GameObjectPropertyAccess::AdjustIndexed(state,script,index,bits,runtime); use_manager = false; break;
            case 0x54u: result = GameObjectPropertyAccess::AdjustProperty(state,script,index,bits,runtime); use_manager = false; break;
            case 0x40u: result = GameObjectPropertyAccess::SetIndexed86(state, index, bits); use_manager = false; break;
            case 0x44u:
                result = GameObjectPropertyAccess::SetIndexed136(state, script, index, integer, runtime);
                use_manager = false;
                break;
            case 0x38u: result = std::bit_cast<std::uint32_t>(static_cast<float>(GameManagerPropertyAccess::SetFloatGroup4(manager, signed_index, value))); break;
            case 0x3cu: result = std::bit_cast<std::uint32_t>(static_cast<float>(GameManagerPropertyAccess::SetFloatArrayElement(manager, signed_index, value))); break;
            case 0x5cu: result = GameManagerPropertyAccess::SetIntegerGroup3(manager, signed_index, bits); break;
            case 0x68u: result = std::bit_cast<std::uint32_t>(static_cast<float>(GameManagerPropertyAccess::SetFloatGroup2(manager, signed_index, value))); break;
            case 0x74u: result = std::bit_cast<std::uint32_t>(static_cast<float>(GameManagerPropertyAccess::SetFloatGroup1(manager, signed_index, value))); break;
            case 0x80u: result = std::bit_cast<std::uint32_t>(static_cast<float>(GameManagerPropertyAccess::SetFloatGroup5(manager, signed_index, value))); break;
            case 0x8cu: result = GameManagerPropertyAccess::Set158(manager, integer); break;
            case 0x94u: result = GameManagerPropertyAccess::Set159(manager, integer); break;
            case 0x9cu: result = GameManagerPropertyAccess::Set160(manager, integer); break;
            case 0xa4u: result = GameManagerPropertyAccess::Set161(manager, integer); break;
            case 0xacu: result = GameManagerPropertyAccess::Set162(manager, integer); break;
            case 0xb4u: result = GameManagerPropertyAccess::Set163(manager, integer); break;
            case 0xbcu: result = GameManagerPropertyAccess::Set164(manager, integer); break;
            case 0xc4u: result = GameManagerPropertyAccess::Set165(manager, integer); break;
            case 0xccu: result = GameManagerPropertyAccess::Set166(manager, integer); break;
            case 0xdcu: result = std::bit_cast<std::uint32_t>(static_cast<float>(GameManagerPropertyAccess::SetFloatGroup8(manager, signed_index, value))); break;
            case 0xe0u: result = std::bit_cast<std::uint32_t>(static_cast<float>(GameManagerPropertyAccess::SetFloatGroup7(manager, signed_index, value))); break;
            case 0xe4u: result = std::bit_cast<std::uint32_t>(static_cast<float>(GameManagerPropertyAccess::SetFloatGroup6(manager, signed_index, value))); break;
            default: SnapshotImageRuntime::Unsupported();
            }
            if (use_manager) std::copy(manager.words.begin(),manager.words.end(),state.words.begin());
            return result;
        }
    };
    int WriteSnapshotAttribute(std::uint32_t receiver,std::uint32_t token,std::uint32_t bits) {
        const auto& field=SnapshotField(token);
        const auto binding=std::find_if(bindings.begin(),bindings.end(),[&](const auto& b){return b.name==field.name;});
        if(binding==bindings.end())throw std::invalid_argument("Copied combat field setter is unavailable: "+field.name);
        auto& copied=Snapshot(receiver);
        GameObjectPropertyState image{};
        std::memcpy(image.words.data()+1,copied.primary.data(),copied.primary.size());
        std::copy(copied.conditions.begin(),copied.conditions.end(),image.words.begin()+85);
        SnapshotSetter setter(image);
        const auto value=field.type==2u?bits:std::bit_cast<std::uint32_t>(Truncate32(std::bit_cast<float>(bits)));
        const std::array args{binding->callback_index,value};
        std::uint32_t result{};
        if(binding->setter_callback==0x4bb630u)result=setter.Invoke(receiver,0x10u,args);
        else if(binding->setter_callback==0x4af760u)result=setter.Invoke(receiver,0x20u,args);
        else result=ScriptFacetVirtualThunks::Dispatch(binding->setter_callback,receiver,args,setter);
        std::memcpy(copied.primary.data(),image.words.data()+1,copied.primary.size());
        std::copy_n(image.words.begin()+85,copied.conditions.size(),copied.conditions.begin());
        return std::bit_cast<std::int32_t>(result);
    }

    struct EventRuntime final : ICombatEventObjectBuildRuntime,
        ICombatEventObjectRecordRuntime,ICombatEventPropertyRuntime {
        Impl& p; std::uint32_t copied; explicit EventRuntime(Impl& owner,std::uint32_t snapshot=0):p(owner),copied(snapshot){}
        std::uint32_t ReadWord(std::uint32_t address)override{return p.ReadWord(address);}
        void WriteWord(std::uint32_t address,std::uint32_t value)override{p.WriteWord(address,value);}
        std::uint8_t ReadByte(std::uint32_t address)override{return p.ReadByte(address);}
        void WriteByte(std::uint32_t,std::uint8_t)override{throw std::logic_error("Combat Skill event guard write is not bound");}
        double ReadEventValue(std::uint32_t event,std::uint32_t source)override {
            if(copied) {
                if(source!=copied+4u && source!=copied+0x154u)throw std::invalid_argument("Copied combat event source");
                return p.ReadSnapshotAttribute(copied,p.owner.ReadSkillWord(event+4u));
            }
            return p.ReadEventAttribute(event,source);
        }
        float GetAsAttribute(EventAttributeValue& value,std::uint32_t property)override {
            if(copied) {
                if(value.value_bits!=copied)throw std::invalid_argument("Copied combat event attribute receiver");
                return p.ReadSnapshotAttribute(copied,property);
            }
            const auto actor_address=value.value_bits;
            auto actor=p.ResolveActorAddress(actor_address);
            if(!actor.id && actor_address>=kActorStateOffset)
                actor=p.ResolveActorAddress(actor_address-kActorStateOffset);
            if(!actor.id)throw std::invalid_argument("Combat event attribute actor");
            if(property>=2000u)return p.ReadBindingAttribute(actor.id,property);
            return p.Property(actor.id).ReadEventAttribute(actor.id,property);
        }
        int SetFromAttribute(EventAttributeValue& value,std::uint32_t property,std::uint32_t bits)override {
            if(copied) {
                if(value.value_bits!=copied)throw std::invalid_argument("Copied combat event setter receiver");
                return p.WriteSnapshotAttribute(copied,property,bits);
            }
            const auto actor=p.ResolveActorAddress(value.value_bits);
            if(!actor.id)throw std::invalid_argument("Combat event setter actor");
            return p.SetEventAttribute(actor.id,property,bits);
        }
        bool ResetWaitable(std::uint32_t)override{throw std::logic_error("Combat events have no waitable owner");}
        std::uint32_t ApplyModeZero(std::uint32_t event,std::uint32_t actor,std::uint32_t bits)override {
            return static_cast<std::uint32_t>(CombatEventProperty::IncrementFloatProperty(event,actor,
                std::bit_cast<float>(bits),*this));
        }
        std::uint32_t ApplyModeOne(std::uint32_t event,std::uint32_t actor,std::uint32_t bits)override {
            return static_cast<std::uint32_t>(CombatEventProperty::SetIntProperty(event,actor,bits,*this));
        }
        std::uint32_t Query(std::uint32_t event,std::uint32_t address,std::uint32_t multiplier)override {
            return CombatEventProperty::MultiplyFloatProperty(event,address,
                std::bit_cast<float>(multiplier),*this)?1u:0u;
        }
    };

    struct ActionRuntime final : IActorManagerSkillActionRuntime {
        Impl& p;ProbabilityRuntime probability;
        explicit ActionRuntime(Impl& owner):p(owner),probability(owner){}
        std::uint32_t FindSkill(std::uint32_t id)override{return p.owner.FindSkill(std::bit_cast<std::int32_t>(id));}
        bool CheckRandom(std::uint32_t actor,std::uint32_t index)override {
            return CombatProbabilityCalculator::CheckPrimaryRandomCondition(actor+kActorStateOffset,index,probability);
        }
        std::uint32_t CurrentState(std::uint32_t actor)override {
            const auto ref=p.ResolveActorAddress(actor);if(!ref.id)throw std::invalid_argument("Combat action actor");
            return p.StateWord(ref.id,75u);
        }
        void InvokeSpecial(std::uint32_t actor,std::uint32_t target,std::uint32_t skill,std::uint32_t index)override {
            const std::array values{actor+716u,target,skill,index};
            (void)p.Dispatch("ae_immunity_state_a",values,1u);
        }
        ActorSkillActionSnapshot CaptureState(std::uint32_t actor)override {
            const auto ref=p.ResolveActorAddress(actor);if(!ref.id)throw std::invalid_argument("Combat action snapshot actor");
            const auto state=p.State(ref.id);ActorSkillActionSnapshot result;
            std::memcpy(result.primary.data(),state.base.data(),result.primary.size());
            result.conditions=state.current;
            const auto& skills=p.registry.Kind(ref.id)==CombatActorKind::player?
                p.registry.Player(ref.id).Skills():p.registry.Monster(ref.id).Skills();
            result.active_skills.reserve(skills.Permanent().size()+skills.Timed().size());
            const auto capture=[&](const auto& entries){
                for(const auto& item:entries){
                    if(item.tombstone){result.active_skills.emplace_back();continue;}
                    const auto record=p.owner.FindSkill(item.id);
                    const auto mutex=record?std::bit_cast<std::int32_t>(p.owner.ReadSkillWord(record+60u)):-1;
                    result.active_skills.push_back({static_cast<std::uint32_t>(item.id),mutex});
                }
            };
            capture(skills.Permanent());capture(skills.Timed());
            return result;
        }
        void ProcessSkillChain(std::uint32_t skill,ActorSkillActionSnapshot& target,
                               ActorSkillActionSnapshot& actor)override {
            const auto target_address=p.SnapshotAddress(target);
            struct Retire final {
                Impl& p;std::uint32_t first,second;
                ~Retire(){if(second)p.RetireSnapshot(second);p.RetireSnapshot(first);}
            } retire{p,target_address,0};
            const auto actor_address=p.SnapshotAddress(actor);retire.second=actor_address;
            p.owner.ProcessSkillRecord(skill,target_address,target_address,
                                       actor_address);
        }
        bool CheckRandomExtended(std::uint32_t actor,std::uint32_t threshold)override {
            return CombatProbabilityCalculator::CheckSecondaryRandomCondition(actor+kActorStateOffset,threshold,probability);
        }
        void InvokeFollowup(std::uint32_t actor,std::uint32_t target,std::uint32_t skill,
                            std::uint32_t threshold)override {
            const std::array values{actor+716u,target,skill,threshold};
            (void)p.Dispatch("ae_immunity_state_b",values,1u);
        }
        void AdoptSkill(std::uint32_t actor,std::uint32_t skill,std::uint32_t target) {
            const auto receiver=p.ResolveActorAddress(actor),context=p.ResolveActorAddress(target);
            if(!receiver.id || !context.id)throw std::invalid_argument("Combat action skill context actor");
            const auto id=std::bit_cast<std::int32_t>(p.owner.ReadSkillWord(skill));
            const auto permanent=p.owner.ReadSkillWord(skill+12u)==0xffffffffu;
            CombatOwnedSkill owned{id,context.id,permanent,0u};
            auto lease=p.registry.Retain(context.id);
            p.skill_context_leases.push_back({receiver.id,std::bit_cast<std::uint32_t>(id),context.id,std::move(lease)});
            try {
                if(p.registry.Kind(receiver.id)==CombatActorKind::player)p.registry.Player(receiver.id).Skills().Adopt(owned);
                else p.registry.Monster(receiver.id).Skills().Adopt(owned);
            } catch(...) {
                p.skill_context_leases.pop_back();
                throw;
            }
        }
        std::uint32_t ProcessComplexList(std::uint32_t actor,std::uint32_t skill,
                                        std::uint32_t target)override {
            const auto receiver=p.ResolveActorAddress(actor);
            if(!receiver.id || receiver.offset)throw std::invalid_argument("Combat skill recipient");
            p.CleanupConditional(receiver.id,p.owner.ReadSkillWord(skill+60u),true,skill);
            AdoptSkill(actor,skill,target);
            p.ProcessNewSkill(actor,skill,target);
            return 1u;
        }
    };

    void SetScalarValue(std::uint32_t actor,std::uint32_t index,std::uint32_t bits) {
        (void)SetLivePropertyValue(actor,index,bits,scalar_float);
    }

    std::int32_t SetLivePropertyValue(std::uint32_t actor,std::uint32_t index,std::uint32_t bits,
                                     const LivePropertyBinding& binding) {
        if(index>=binding.count)throw std::out_of_range("Combat live property binding index");
        const auto address=ActorAddress(actor);
        const bool player=registry.Kind(actor)==CombatActorKind::player;
        class Runtime final : public IActorDamageEventRuntime {
            Impl& p;std::uint32_t actor_,address_;
            const LivePropertyBinding& binding_;
            bool player_;
            std::array<std::uint32_t,3> record_{};
        public:
            Runtime(Impl& p,std::uint32_t actor,std::uint32_t address,
                    const LivePropertyBinding& binding,bool player)
                :p(p),actor_(actor),address_(address),binding_(binding),player_(player){}
            std::uint32_t ReadWord(std::uint32_t a)override {
                if(a==(player_?binding_.player_key:binding_.monster_key))return 1u;
                if(a>=0x100u && a<0x10cu && !(a%4u))return record_[(a-0x100u)/4u];
                throw std::out_of_range("Combat float event read");
            }
            void WriteWord(std::uint32_t a,std::uint32_t v)override {
                const auto base=address_+binding_.address_offset;
                if(a>=base && a-base<binding_.count*4u && (a-base)%4u==0u) {
                    const auto index=(a-base)/4u;
                    if(binding_.getter_slot==40u){
                        if(player_)p.registry.Player(actor_).WriteScalarRaw(index,v);
                        else p.registry.Monster(actor_).WriteScalarRaw(index,v);
                    }else{
                        const auto word=(a-address_-340u)/4u;
                        if(player_)p.registry.Player(actor_).SetCurrentPropertyWord(word,v);
                        else p.registry.Monster(actor_).SetCurrentPropertyWord(word,v);
                    }
                    return;
                }
                if(a>=0x100u && a<0x10cu && !(a%4u)){record_[(a-0x100u)/4u]=v;return;}
                throw std::out_of_range("Combat float event write");
            }
            std::uint32_t TemporaryRecord()override{return 0x100u;}
            std::uint32_t EventRouter()override{return 1u;}
            void DispatchEvent(std::uint32_t router,std::uint32_t key,std::uint32_t record,std::uint32_t mode)override {
                if(router!=1u || key!=1u || record!=0x100u || mode!=1u || record_[0]!=address_+716u)
                    throw std::invalid_argument("Combat float event identity");
                (void)p.Dispatch(player_?binding_.player_event:binding_.monster_event,record_,mode);
            }
            double ActorFloatVirtual(std::uint32_t a,std::uint32_t slot,std::uint32_t i)override {
                if(a!=address_ || slot!=binding_.getter_slot || i>=binding_.count)
                    throw std::invalid_argument("Combat float query");
                const auto word=(binding_.address_offset-340u)/4u+i;
                return static_cast<double>(std::bit_cast<float>(p.ReadCurrentProperty(actor_,word)));
            }
            void ResetTemporaryHandle(std::uint32_t&,std::uint32_t&)override{throw std::logic_error("unexpected scalar handle");}
            std::int32_t ActorStateVirtual(std::uint32_t,std::uint32_t)override{throw std::logic_error("unexpected scalar state query");}
            std::int32_t ActorIntVirtual(std::uint32_t a,std::uint32_t slot,std::uint32_t i)override {
                // Native reaction setter's previous value uses Actor slot 88
                // (integer attack bonus), not the float reaction getter.
                if(a!=address_ || (binding_.getter_slot!=88u && binding_.getter_slot!=100u) || slot!=88u || i>=binding_.count)
                    throw std::invalid_argument("Combat attack added value query");
                return std::bit_cast<std::int32_t>(p.ReadCurrentProperty(actor_,(attack_added.address_offset-340u)/4u+i));
            }
            void ActorVoidVirtual(std::uint32_t,std::uint32_t)override{throw std::logic_error("unexpected scalar callback");}
            void SetValidatedProperty(std::uint32_t,std::uint32_t,std::int32_t)override{throw std::logic_error("unexpected scalar validated write");}
            void UpdateHealthStatus(std::uint32_t)override{throw std::logic_error("unexpected scalar health update");}
        } runtime(*this,actor,address,binding,player);
        const auto value=std::bit_cast<float>(bits);
        if(const auto setter=player?binding.player_word:binding.monster_word)
            return setter(address,index,Truncate32(value),runtime);
        const auto setter=player?binding.player_float:binding.monster_float;
        (void)setter(address,static_cast<std::int32_t>(index),value,runtime);
        return 0;
    }

    struct SnapshotScalar final : ICombatScalarEffectsRuntime {
        Impl& p;explicit SnapshotScalar(Impl& owner):p(owner){}
        std::uint32_t ReadWord(std::uint32_t address)override{return p.ReadWord(address);}
        std::int64_t FloatToInt(float value)override{return TruncateSkillFloat(value);}
        std::int32_t SetProperty(std::uint32_t target,std::uint32_t kind,std::uint32_t value)override {
            if(p.snapshots.contains(target&~(kAddressStride-1u))){p.WriteSnapshotProperty(target,kind,value);return static_cast<std::int32_t>(kind);}
            const auto actor=p.ResolveActorAddress(target);if(!actor.id)throw std::invalid_argument("Combat scalar actor");
            p.SetScalarValue(actor.id,kind,value);
            return static_cast<std::int32_t>(kind);
        }
    };

    struct Outcome final : ICombatProbabilityOutcomeRuntime {
        Impl& p;
        explicit Outcome(Impl& owner):p(owner){}
        std::uint32_t RandomNumber()override{return p.RandomNumber();}
        std::uint32_t ReadWord(std::uint32_t address)override{return p.ReadWord(address);}
        std::int32_t FloatToInt(float value)override{return Truncate32(value);}
        std::int32_t ApplyOutcome(std::uint32_t target,std::int32_t id,std::uint32_t context)override {
            ActionRuntime action(p);
            return ActorManagerSkillAction::Process(target,std::bit_cast<std::uint32_t>(id),context,action);
        }
    };

    struct ConditionalOutcome final : ICombatProbabilityOutcomeExtendedRuntime {
        Impl& p;
        explicit ConditionalOutcome(Impl& owner):p(owner){}
        std::uint32_t RandomNumber()override{return p.RandomNumber();}
        std::uint32_t ReadWord(std::uint32_t address)override{return p.ReadWord(address);}
        std::int32_t FloatToInt(float value)override{return Truncate32(value);}
        std::int32_t ApplyOutcome(std::uint32_t caster,std::int32_t id,std::uint32_t recipient)override {
            // 57FE87 calls the caster's +108h (5897F0), not the recipient's
            // +10Ch (9000). Execute the cure now, without adopting a new skill.
            return p.TriggerSkillForTarget(caster,std::bit_cast<std::uint32_t>(id),recipient);
        }
        float QueryEventValue(std::uint32_t event,std::uint32_t actor_data)override{return p.ReadEventAttribute(event,actor_data);}
        std::uint32_t LookupEvent(std::int32_t index)override{return p.owner.PropertyEvent(std::bit_cast<std::uint32_t>(index));}
    };

    struct RandomActorSelection final : ICombatRandomSelectionRuntime {
        Impl& p;explicit RandomActorSelection(Impl& owner):p(owner){}
        std::uint32_t ReadWord(std::uint32_t address)override{return p.ReadWord(address);}
        std::uint32_t RandomNumber()override{return p.RandomNumber();}
        std::int32_t FloatToInt(float value)override{return Truncate32(value);}
        void ApplySelected(std::uint32_t,std::int32_t,std::uint32_t)override{throw std::logic_error("Combat9133 does not use alternate selection");}
        void ApplySelectedActorEvent(std::uint32_t actor,std::int32_t id,std::uint32_t target)override{p.TriggerSkillForTarget(actor,std::bit_cast<std::uint32_t>(id),target);}
        std::int32_t ReleaseCollection(const std::vector<std::int32_t>&)override{return 0;}
    };

    struct Comparison final : ICombatFloatComparisonEventRuntime {
        Impl& p;explicit Comparison(Impl& owner):p(owner){}
        std::uint32_t ReadWord(std::uint32_t address)override{return p.ReadWord(address);}
        std::int32_t FloatToInt(float value)override{return Truncate32(value);}
        std::uint32_t LookupEvent(std::int32_t index)override{return p.owner.PropertyEvent(std::bit_cast<std::uint32_t>(index));}
        double ReadEventValue(std::uint32_t event,std::uint32_t context_address)override{return p.ReadEventAttribute(event,context_address);}
        void OnEqualZero(std::uint32_t context,std::uint32_t source)override {
            const auto receiver=p.ResolveActorAddress(context);if(!receiver.id)throw std::invalid_argument("Combat immunity actor");
            const std::array values{context+716u};(void)p.Dispatch("ae_immunity_normal",values,1u);
            (void)source;
        }
        void Dispatch(std::uint32_t source,std::int32_t id,std::uint32_t context)override {
            p.TriggerSkillForTarget(source,std::bit_cast<std::uint32_t>(id),context);
        }
    };

    struct ConditionalSkillDispatch final : ICombatConditionalEventDispatchRuntime {
        Impl& p;
        explicit ConditionalSkillDispatch(Impl& owner):p(owner){}
        std::uint32_t ReadWord(std::uint32_t address) override {return p.ReadWord(address);}
        std::int32_t FloatToInt(float value) override {return Truncate32(value);}
        bool ElementExists(std::uint32_t target,std::int32_t mutex) override {
            const auto ref=p.ResolveActorAddress(target);
            if(!ref.id || ref.offset)throw std::invalid_argument("Combat9134 target actor");
            const auto& skills=p.registry.Kind(ref.id)==CombatActorKind::player?
                p.registry.Player(ref.id).Skills():p.registry.Monster(ref.id).Skills();
            // The original searches the recipient's active skill records by MUTEX_ID.
            const auto matches=[&](const CombatOwnedSkill& entry){
                if(entry.tombstone)return false;
                const auto record=p.owner.FindSkill(entry.id);
                if(!record)throw std::logic_error("Combat9134 owned skill record is absent");
                return p.owner.ReadSkillWord(record+60u)==std::bit_cast<std::uint32_t>(mutex);
            };
            return std::ranges::any_of(skills.Permanent(),matches) || std::ranges::any_of(skills.Timed(),matches);
        }
        void Dispatch(std::uint32_t source,std::int32_t id,std::uint32_t target) override {
            p.TriggerSkillForTarget(source,std::bit_cast<std::uint32_t>(id),target);
        }
    };

    struct TargetEventRuntime final : ICombatTargetEventRuntime {
        Impl& p;EventRuntime event;
        explicit TargetEventRuntime(Impl& owner, std::uint32_t snapshot = 0)
            : p(owner), event(owner, snapshot) {}

        GameManagerPropertyState CopiedManager(std::uint32_t target) const {
            if (target != event.copied)
                throw std::invalid_argument("Copied combat recovery receiver");
            const auto& copy = p.Snapshot(target);
            GameManagerPropertyState image{};
            image.words[0] = ScriptSkillCollection::kVtable;
            std::memcpy(image.words.data() + 1u, copy.primary.data(), copy.primary.size());
            std::copy_n(copy.conditions.begin(), kGameManagerConditionWords,
                        image.words.begin() + kGameManagerConditionFirstWord);
            return image;
        }
        ~TargetEventRuntime() override {
            for(const auto record:records)if(record)p.records.erase(record);
        }
        std::uint32_t ReadWord(std::uint32_t address)override{return p.ReadWord(address);}
        std::uint32_t RandomNumber()override{return p.RandomNumber();}
        std::int32_t FloatToInt(float value)override{return Truncate32(value);}
        std::uint32_t TargetType(std::uint32_t target)override {
            if (event.copied) return GameManagerPropertyAccess::Get160(CopiedManager(target));
            const auto actor=p.ResolveActorAddress(target);if(!actor.id)throw std::invalid_argument("Combat recovery target");
            return p.StateWord(actor.id,75u);
        }
        std::uint8_t IsStateThree(std::uint32_t target)override {
            if (event.copied) return GameManagerPropertyAccess::Get162(CopiedManager(target)) == 3u;
            const auto actor=p.ResolveActorAddress(target);if(!actor.id)throw std::invalid_argument("Combat recovery target");
            return p.HealthState(actor.id)==3?1u:0u;
        }
        void SetEventData(std::uint32_t slot,std::uint32_t target,std::int32_t id,float scale,std::int32_t mode)override {
            if(slot>=records.size())throw std::out_of_range("Combat recovery event slot");
            const auto record=p.NewRecord();
            records[slot]=record;
            (void)CombatEventObjectBuilder::Build(record,target,std::bit_cast<std::uint32_t>(id),scale,
                std::bit_cast<std::uint32_t>(mode),event);
        }
        double PropertyValue(std::uint32_t target,std::uint32_t index)override {
            if (event.copied)
                return GameManagerPropertyAccess::GetFloatGroup4(CopiedManager(target), static_cast<std::int32_t>(index));
            const auto actor=p.ResolveActorAddress(target);if(!actor.id)throw std::invalid_argument("Combat recovery property actor");
            const auto word=p.Property(actor.id).ReadActorStateWord(actor.id,index);
            return std::bit_cast<float>(word);
        }
        void ApplyProperty(std::uint32_t slot,float value)override {
            if(slot>=records.size() || !records[slot])throw std::logic_error("Combat recovery event was not built");
            (void)CombatEventObjectRecord::Query(records[slot],FloatWord(value),event);
        }
        std::uint32_t ProcessObject(std::uint32_t slot,std::uint32_t target)override {
            if(slot>=records.size() || !records[slot])throw std::logic_error("Combat recovery event was not built");
            return CombatEventObjectRecord::Process(records[slot],target,event);
        }
        std::array<std::uint32_t,2> records{};
    };

    struct EventOutcome final:pal4::ICombatEventOutcomeRuntime {
        Impl& p;EventRuntime event;std::array<std::uint32_t,2> records{};std::vector<std::uint32_t> targets;bool vector_live{};
        static constexpr std::uint32_t vector_token=0x11000000u,array_token=0x11001000u;
        explicit EventOutcome(Impl& owner,std::uint32_t snapshot=0):p(owner),event(owner,snapshot){}
        ~EventOutcome()override{for(auto record:records)if(record)p.records.erase(record);}
        std::uint32_t RandomNumber()override{return p.RandomNumber();}
        std::uint32_t ReadWord(std::uint32_t a)override{if(vector_live && a>=array_token && (a-array_token)%4u==0u && (a-array_token)/4u<targets.size())return targets[(a-array_token)/4u];return p.ReadWord(a);}
        std::int32_t FloatToInt(float f)override{return Truncate32(f);}
        void SetEventData(std::uint32_t slot,std::uint32_t target,std::int32_t id,float scale,std::int32_t mode)override{if(slot>=records.size() || records[slot])throw std::logic_error("Combat9100 event slot");records[slot]=p.NewRecord();(void)CombatEventObjectBuilder::Build(records[slot],target,std::bit_cast<std::uint32_t>(id),scale,std::bit_cast<std::uint32_t>(mode),event);}
        void ProcessObject(std::uint32_t slot,std::uint32_t target)override{if(slot>=records.size() || !records[slot])throw std::logic_error("Combat9100 missing event");(void)CombatEventObjectRecord::Process(records[slot],target,event);}
        bool Matches(std::uint32_t slot,std::uint32_t kind)override{if(slot>=records.size() || !records[slot])throw std::logic_error("Combat9100 missing event");return CombatEventObjectRecord::Query(records[slot],kind,event)!=0;}
        std::uint32_t EnumerateTargets(std::uint32_t target,std::uint8_t)override{
            if(vector_live)throw std::logic_error("Combat9100 vector reentered");
            // Original copied-property receiver 8430E8 slot 348 returns an empty target vector.
            if(event.copied){
                if(event.copied!=target)throw std::invalid_argument("Copied combat outcome roster receiver");
                targets.clear();vector_live=true;return vector_token;
            }
            const auto actor=p.ResolveActorAddress(target);if(!actor.id)throw std::invalid_argument("Combat9100 target actor");
            targets.clear();if(p.registry.Kind(actor.id)==CombatActorKind::monster){if(!p.outcome_targets)throw std::logic_error("Combat9100 related roster not bound");const auto element=p.StateWord(actor.id,82u);
                for(auto id:p.outcome_targets->FirstMonsters()){if(!p.registry.Contains(id))throw std::logic_error("Combat9100 retired roster actor");const auto other=p.StateWord(id,82u);const bool match=(element==0u || element==2u)?other==1u:element==1u?(other==0u || other==2u):(element==3u || element==5u)?other==4u:element==4u?(other==3u || other==5u):false;if(match)targets.push_back(p.ActorAddress(id));}}
            vector_live=true;return vector_token;
        }
        std::uint32_t VectorBegin(std::uint32_t v)override{if(v!=vector_token || !vector_live)throw std::invalid_argument("Combat9100 vector");return targets.empty()?0u:array_token;}
        std::uint32_t VectorEnd(std::uint32_t v)override{const auto begin=VectorBegin(v);return begin?begin+static_cast<std::uint32_t>(4u*targets.size()):0u;}
        std::uint32_t CandidateStatus(std::uint32_t a)override{const auto actor=p.ResolveActorAddress(a);if(!actor.id)throw std::invalid_argument("Combat9100 candidate");return p.Property(actor.id).Query252();}
        std::uint32_t FreeVector(std::uint32_t v)override{if(v!=vector_token || !vector_live)throw std::invalid_argument("Combat9100 vector free");vector_live=false;targets.clear();return 0u;}
    };

    struct MultiEffect final:ICombatMultiEffectRuntime,IActorManagerCombatSummonRuntime {
        Impl& p;std::vector<std::uint32_t> targets;bool live{};
        static constexpr std::uint32_t token=0x12000000u,array=0x12001000u;
        explicit MultiEffect(Impl& owner):p(owner){}
        [[noreturn]] static void Unused(){throw std::logic_error("Combat9115 unused scalar path");}
        std::uint32_t RandomNumber()override{Unused();}
        std::uint32_t ReadWord(std::uint32_t a)override{if(live && a>=array && (a-array)%4u==0u && (a-array)/4u<targets.size())return targets[(a-array)/4u];return p.ReadWord(a);}
        std::int32_t FloatToInt(float value)override{return Truncate32(value);}
        void SetEventData(std::uint32_t,std::uint32_t,std::int32_t,float,std::int32_t)override{Unused();}
        void ProcessObject(std::uint32_t,std::uint32_t)override{Unused();}
        bool Matches(std::uint32_t,std::uint32_t)override{Unused();}
        std::uint32_t CandidateStatus(std::uint32_t)override{Unused();}
        std::uint32_t EnumerateTargets(std::uint32_t target,std::uint8_t)override{
            const auto actor=p.ResolveActorAddress(target);if(!actor.id || actor.offset || live || !p.outcome_targets)throw std::logic_error("Combat9115 roster unavailable");
            const auto ids=p.registry.Kind(actor.id)==CombatActorKind::player?p.outcome_targets->FirstPlayers():p.outcome_targets->FirstMonsters();
            for(auto id:ids){if(!p.registry.Contains(id))throw std::logic_error("Combat9115 retired roster actor");targets.push_back(p.ActorAddress(id));}
            live=true;return token;
        }
        std::uint32_t VectorBegin(std::uint32_t v)override{if(v!=token || !live)throw std::invalid_argument("Combat9115 vector");return targets.empty()?0u:array;}
        std::uint32_t VectorEnd(std::uint32_t v)override{const auto begin=VectorBegin(v);return begin?begin+static_cast<std::uint32_t>(targets.size()*4u):0u;}
        std::uint32_t FreeVector(std::uint32_t v)override{if(v!=token || !live)throw std::invalid_argument("Combat9115 vector free");live=false;targets.clear();return 0;}
        bool CheckCandidateActive(std::uint32_t actor)override{const auto ref=p.ResolveActorAddress(actor);if(!ref.id || ref.offset)throw std::invalid_argument("Combat9115 candidate");return p.Property(ref.id).Query268()!=3u;}
        void DispatchPair(std::uint32_t source,std::int32_t first,std::int32_t second)override{const auto ref=p.ResolveActorAddress(source);if(!ref.id || ref.offset)throw std::invalid_argument("Combat9115 source");if(p.registry.Kind(ref.id)==CombatActorKind::monster)ActorManagerCombatActorEvents::Summon(std::bit_cast<std::uint32_t>(first),std::bit_cast<std::uint32_t>(second),*this);}
        void DispatchPair(std::string_view event,std::uint32_t first,std::uint32_t second,std::uint32_t mode)override{if(event!="summon" || mode!=1u)throw std::invalid_argument("Combat9115 event");if(!p.Dispatch(event,std::array{first,second},mode))throw std::logic_error("Combat summon event consumer is not bound");}
    };

    struct Scalar final : ICombatScalarEffectsRuntime {
        Impl& p;SnapshotScalar snapshots;
        explicit Scalar(Impl& owner):p(owner),snapshots(owner){}
        std::uint32_t ReadWord(std::uint32_t address)override{return p.ReadWord(address);}
        std::int64_t FloatToInt(float value)override{return TruncateSkillFloat(value);}
        std::int32_t SetProperty(std::uint32_t target,std::uint32_t kind,std::uint32_t value)override{return snapshots.SetProperty(target,kind,value);}
    };

    bool TriggerSkillForTarget(std::uint32_t actor_address,std::uint32_t skill_id,
                               std::uint32_t target_address) {
        const auto actor=ResolveActorAddress(actor_address),target=ResolveActorAddress(target_address);
        if(!actor.id || !target.id)throw std::invalid_argument("Combat TriggerSkillForTarget actor");
        class TriggerRuntime final : public IScriptSkillCollectionRuntime,
                                    public IActorManagerSkillEventRuntime {
            Impl& p;
        public:
            explicit TriggerRuntime(Impl& owner):p(owner){}
            void InitializeOuterBase(std::uint32_t)override{throw std::logic_error("unexpected Skill trigger initialization");}
            void InitializeInnerBase(std::uint32_t)override{throw std::logic_error("unexpected Skill trigger initialization");}
            std::uint32_t ReadWord(std::uint32_t)override{throw std::logic_error("unexpected Skill trigger list read");}
            void WriteWord(std::uint32_t,std::uint32_t)override{throw std::logic_error("unexpected Skill trigger list write");}
            void WriteByte(std::uint32_t,std::uint8_t)override{throw std::logic_error("unexpected Skill trigger list byte write");}
            std::uint32_t Allocate(std::uint32_t)override{throw std::logic_error("unexpected Skill trigger allocation");}
            void Free(std::uint32_t)override{throw std::logic_error("unexpected Skill trigger free");}
            std::uint32_t GameDatabase()override{throw std::logic_error("Skill trigger uses the typed original catalog");}
            std::uint32_t FindSkillRecord(std::int32_t id)override{return p.owner.FindSkill(id);}
            std::uint32_t ResolveSkillRecord(std::uint32_t)override{throw std::logic_error("unexpected Skill trigger record resolution");}
            void UpdateHealthStatus(std::uint32_t actor)override {
                const auto receiver=p.ResolveActorAddress(actor);if(!receiver.id)throw std::invalid_argument("Skill trigger health actor");
                const auto hp=p.CurrentStat(receiver.id,7u);
                (void)p.SetCurrentStat(receiver.id,7u,hp);
            }
            std::uint32_t SkillSystemInstance()override{return p.owner.SkillSystemAddress();}
            void ProcessSkillChain(std::uint32_t system,std::uint32_t skill,
                std::uint32_t source,std::uint32_t context,std::uint32_t target)override {
                if(system!=p.owner.SkillSystemAddress())throw std::invalid_argument("foreign Combat SkillSystem chain");
                p.owner.ProcessSkillRecord(skill,context,source,target);
            }
            std::uint32_t InvokeVirtual(std::uint32_t receiver,std::uint32_t slot,
                                        std::span<const std::uint32_t> args)override {
                const auto ref=p.ResolveActorAddress(receiver);if(!ref.id)throw std::invalid_argument("Skill trigger hook receiver");
                if(slot==280u && args.size()==4u) {
                    SkillEventRuntime runtime(p);
                    return ActorManagerSkillEvents::TriggerSkill(receiver,args[0],args[1],args[2],args[3],runtime);
                }
                if(slot==284u && args.size()==4u) {
                    ActorManagerSkillEvents::EmptyFourArgumentCallback(args[0],args[1],args[2],args[3]);return 0u;
                }
                if((slot==308u || slot==312u) && args.size()==3u) {
                    PropertyRuntime runtime(p);
                    return slot==308u?
                        ActorManagerPropertyEvents::ForwardSlot96(receiver,args[0],args[1],args[2],runtime):
                        ActorManagerPropertyEvents::ForwardSlot100(receiver,args[0],args[1],args[2],runtime);
                }
                throw std::logic_error("Combat TriggerSkillForTarget virtual is not bound");
            }
            std::uint32_t Dispatch(std::string_view name,std::span<const std::uint32_t> values,
                                   std::uint32_t mode)override{return p.Dispatch(name,values,mode);}
        } runtime(*this);
        ++dispatch_depth;
        struct Reset final { unsigned& depth;~Reset(){--depth;} } reset{dispatch_depth};
        return ScriptSkillCollection::TriggerSkillForTarget(actor_address,
            std::bit_cast<std::int32_t>(skill_id),target_address,runtime);
    }

    struct PropertyRuntime final : IActorManagerPropertyEventRuntime {
        Impl& p;explicit PropertyRuntime(Impl& owner):p(owner){}
        void WriteByte(std::uint32_t,std::uint8_t)override{throw std::logic_error("Combat property event actor marker write is not bound");}
        void AddSkillNative(std::uint32_t,std::uint32_t,std::uint32_t)override{throw std::logic_error("Combat dynamic skill event is not bound");}
        void RemoveSkillNative(std::uint32_t,std::uint32_t,std::uint32_t)override{throw std::logic_error("Combat dynamic skill event is not bound");}
        std::uint32_t Dispatch(std::string_view name,std::span<const std::uint32_t> values,std::uint32_t mode)override{return p.Dispatch(name,values,mode);}
        std::uint32_t CombatWounded(std::uint32_t,std::uint32_t)override{throw std::logic_error("Combat wounded event is not bound");}
        std::uint32_t RegisterActorEvent(std::uint32_t)override{throw std::logic_error("Combat actor event registration is not bound");}
        std::uint32_t ReadWord(std::uint32_t address)override{return p.ReadWord(address);}
        std::uint32_t InvokeProperty(std::uint32_t property,std::uint32_t slot,std::uint32_t actor,
            std::uint32_t first,std::uint32_t second,std::uint32_t third)override {
            const auto ref=p.ResolveActorAddress(actor);if(!ref.id)throw std::invalid_argument("Combat property event actor");
            auto& chain=p.Property(ref.id);
            switch(slot){
            case 96u:if(property!=chain.PropertyRoot())throw std::invalid_argument("foreign Combat property root");return chain.Forward96(ref.id,std::array{chain.ActorImage(),first,second,third}).eax;
            case 100u:if(property!=chain.PropertyRoot())throw std::invalid_argument("foreign Combat property root");return chain.Forward100(ref.id,std::array{chain.ActorImage(),first,second,third}).eax;
            case 104u:if(property!=chain.PropertyRoot())throw std::invalid_argument("foreign Combat property root");return chain.Forward104(ref.id,std::array{chain.ActorImage(),first,second,third}).eax;
            case 108u:if(property!=chain.PropertyRoot())throw std::invalid_argument("foreign Combat property root");return chain.Forward108(ref.id,std::array{chain.ActorImage(),first,second,third}).eax;
            default:throw std::logic_error("Combat property event slot is not bound");
            }
        }
    };

    struct SkillContextRuntime : IScriptSkillContextRuntime {
        Impl& p;
        explicit SkillContextRuntime(Impl& owner):p(owner){}
        virtual std::uint32_t ResolveContext(std::uint32_t context) const {return context;}
        std::uint32_t ReadWord(std::uint32_t address) override {return p.owner.ReadSkillWord(address);}
        std::uint32_t SkillSystemInstance() override {return p.owner.SkillSystemAddress();}
        void ProcessSkillChain(std::uint32_t system,std::uint32_t skill,std::uint32_t actor,
                               std::uint32_t context,std::uint32_t target) override {
            if(system!=SkillSystemInstance())throw std::invalid_argument("foreign Combat SkillSystem context");
            p.owner.ProcessSkillRecord(skill,actor,ResolveContext(context),target);
        }
        std::uint32_t InvokeVirtual(std::uint32_t receiver,std::uint32_t slot,
                                    std::span<const std::uint32_t> args) override {
            if(!p.ResolveActorAddress(receiver).id)throw std::invalid_argument("foreign Combat skill context actor");
            if(slot==280u && args.size()==4u){SkillEventRuntime runtime(p);return ActorManagerSkillEvents::TriggerSkill(receiver,args[0],args[1],ResolveContext(args[2]),args[3],runtime);}
            if(slot==284u && args.size()==4u){ActorManagerSkillEvents::EmptyFourArgumentCallback(args[0],args[1],ResolveContext(args[2]),args[3]);return 0u;}
            if((slot==308u || slot==312u) && args.size()==3u){
                PropertyRuntime runtime(p);const auto context=ResolveContext(args[0]);
                return slot==308u?ActorManagerPropertyEvents::ForwardSlot96(receiver,context,args[1],args[2],runtime):
                    ActorManagerPropertyEvents::ForwardSlot100(receiver,context,args[1],args[2],runtime);
            }
            throw std::logic_error("Combat skill context virtual callback is not bound");
        }
    };

    std::string EffectText(std::uint32_t field) const {
        const auto data=owner.ReadSkillWord(field+4u),size=owner.ReadSkillWord(field+8u);
        if(size>65536u || (size && !data))throw std::invalid_argument("invalid Combat skill effect text");
        std::string out;out.reserve(size);
        for(std::uint32_t i=0;i<size;++i)out.push_back(static_cast<char>(owner.ReadSkillByte(data+i)));
        return out;
    }

    void NotifySkillAdded(std::uint32_t actor,std::uint32_t skill,std::uint32_t context) {
        const auto receiver=ResolveActorAddress(actor).id;
        if(actor_effects){
            // 52C5C0 -> 52E740: the actor owns this effect, not the casting task.
            actor_effects->MarkSkillChanged(receiver);
            actor_effects->ReplaceDynamicSkill(receiver,std::bit_cast<std::int32_t>(owner.ReadSkillWord(skill)),
                                               EffectText(skill+68u),EffectText(skill+84u));
        }
        const std::array payload{actor+716u,skill,context};
        (void)Dispatch("ae_add_skill",payload,1u);
        (void)SetCurrentStat(receiver,7u,CurrentStat(receiver,7u));
    }

    void ProcessNewSkill(std::uint32_t actor,std::uint32_t skill,std::uint32_t context) {
        SkillContextRuntime runtime(*this);
        (void)ScriptSkillContext::Handle({skill,context},1u,actor,actor,runtime);
        NotifySkillAdded(actor,skill,context);
    }

    void ProcessActorSkillBatch(std::uint32_t actor_id,std::uint32_t trigger,std::uint32_t target_id,bool nested=false) {
        if(closed || (dispatch_depth && !nested))throw std::logic_error("Combat Skill batch reentered or closed");
        const ActorAddressContext diagnostic{"ProcessActorSkillBatch",static_cast<std::int64_t>(trigger),0u,actor_id,target_id};
        const auto actor_address=ActorAddress(actor_id,&diagnostic);
        const auto target_address=ActorAddress(target_id,&diagnostic);
        auto actor_lease=registry.Retain(actor_id);
        auto target_lease=registry.Retain(target_id);
        auto& collection=registry.Kind(actor_id)==CombatActorKind::player?
            registry.Player(actor_id).Skills():registry.Monster(actor_id).Skills();
        class Batch final : public SkillContextRuntime {
            enum : std::uint32_t { permanent_base=0x80000000u,timed_base=0x90000000u,
                permanent_context=0xa0000000u,timed_context=0xb0000000u };
            CombatSkillCollection& collection;std::uint32_t actor;
            std::uint64_t generation;
            void Check() const {if(collection.Generation()!=generation)throw std::logic_error("Combat skill collection mutated during batch");}
            const CombatOwnedSkill& Item(std::uint32_t base,std::uint32_t address,std::uint32_t width,bool permanent) const {
                Check();const auto& values=permanent?collection.Permanent():collection.Timed();
                const auto index=(address-base)/width;
                if(index>=values.size())throw std::out_of_range("Combat skill batch entry");
                return values[index];
            }
            std::uint32_t ResolveContext(std::uint32_t token) const override {
                Check();const bool permanent=token>=permanent_context && token<timed_context;
                const auto base=permanent?permanent_context:timed_context;
                if(token<base || (token-base)%4u)throw std::invalid_argument("foreign Combat skill context token");
                const auto& values=permanent?collection.Permanent():collection.Timed();
                const auto index=(token-base)/4u;
                if(index>=values.size() || values[index].context>std::numeric_limits<std::uint32_t>::max())
                    throw std::logic_error("Combat skill source context has no live actor owner");
                const auto& skill=values[index];
                const auto source=static_cast<std::uint32_t>(skill.context);
                const auto receiver=p.ResolveActorAddress(actor).id;
                if(skill.context_kind==CombatSkillContextKind::copied_scene_self){
                    // Scene passives use the owning player's script facet as their source.
                    // Dispatch through this player's Combat copy, even for a reserve
                    // actor without a staged model. Keep the raw token for writeback.
                    if(p.registry.Kind(receiver)!=CombatActorKind::player ||
                       source!=ScenePlayerSkillToken(PlayerRoster::ActorIdentityValue(p.registry.Player(receiver).RoleData().words[4])))
                        throw std::logic_error("foreign copied Scene Player skill context");
                    return actor;
                }
                const ActorAddressContext diagnostic{"BatchContext",skill.id,source,receiver,0u};
                return p.ActorAddress(source,&diagnostic);
            }
        public:
            Batch(Impl& owner,CombatSkillCollection& values,std::uint32_t a)
                :SkillContextRuntime(owner),collection(values),actor(a),generation(values.Generation()) {
                if(collection.Permanent().size()>0x00ffffffu || collection.Timed().size()>0x00ffffffu)
                    throw std::length_error("Combat skill collection address space exhausted");
            }
            std::uint32_t ReadWord(std::uint32_t address) override {
                Check();
                if(address==actor+696u)return permanent_base;
                if(address==actor+700u)return permanent_base+static_cast<std::uint32_t>(collection.Permanent().size()*8u);
                if(address==actor+680u)return timed_base;
                if(address==actor+684u)return timed_base+static_cast<std::uint32_t>(collection.Timed().size()*12u);
                if(address>=permanent_base && address<timed_base) {
                    const auto& item=Item(permanent_base,address,8u,true);
                    const auto offset=(address-permanent_base)%8u;
                    if(offset==0u){if(item.tombstone)return 0u;const auto skill=p.owner.FindSkill(item.id);if(!skill)throw std::out_of_range("Combat permanent skill record missing");return skill;}
                    if(offset==4u)return permanent_context+((address-permanent_base)/8u)*4u;
                }
                if(address>=timed_base && address<permanent_context) {
                    const auto& item=Item(timed_base,address,12u,false);
                    const auto offset=(address-timed_base)%12u;
                    if(offset==0u){if(item.tombstone)return 0u;const auto skill=p.owner.FindSkill(item.id);if(!skill)throw std::out_of_range("Combat timed skill record missing");return skill;}
                    if(offset==4u)return timed_context+((address-timed_base)/12u)*4u;
                }
                return p.owner.ReadSkillWord(address);
            }
        } runtime(*this,collection,actor_address);
        ++dispatch_depth;
        struct Reset {unsigned& depth;~Reset(){--depth;}} reset{dispatch_depth};
        (void)ScriptSkillCollection::ProcessSkillsBatch(actor_address,trigger,target_address,runtime);
    }

    struct RemovalRuntime final : ICombatSkillRemovalEvents {
        Impl& p;std::uint32_t actor;
        RemovalRuntime(Impl& owner,std::uint32_t id):p(owner),actor(id){}
        void SkillRemoved(const CombatOwnedSkill& skill)override {
            const auto lease=std::find_if(p.skill_context_leases.begin(),p.skill_context_leases.end(),
                [&](const auto& entry){return skill.context_kind==CombatSkillContextKind::combat_actor &&
                    entry.owner==actor && entry.skill==std::bit_cast<std::uint32_t>(skill.id) && entry.context==skill.context;});
            if(p.actor_effects && !skill.tombstone)p.actor_effects->ReleaseDynamicSkill(actor,skill.id);
            const std::array values{p.ActorAddress(actor)+716u,skill.tombstone?0xffffffffu:std::bit_cast<std::uint32_t>(skill.id)};
            try {(void)p.Dispatch("ae_remove_skill",values,1u);}
            catch(...) {if(lease!=p.skill_context_leases.end())p.skill_context_leases.erase(lease);throw;}
            if(lease!=p.skill_context_leases.end())p.skill_context_leases.erase(lease);
        }
    };

    std::int32_t RebuildActorStats(std::uint32_t actor, bool nested = false) {
        // The original rebuild replaces the owned damage property before
        // replaying active skills. Expired skills must not leave wrappers behind.
        Property(actor).RebuildBase();
        const auto replay = [&] { ProcessActorSkillBatch(actor, 1u, actor, nested); };
        if (registry.Kind(actor) == CombatActorKind::player)
            return registry.Player(actor).RebuildStats(replay);
        return registry.Monster(actor).RebuildStats(replay);
    }

    void CleanupActorSkills(std::uint32_t actor) {
        if(!registry.Contains(actor))throw std::out_of_range("unknown Combat actor skill cleanup");
        RemovalRuntime removal(*this,actor);
        if(registry.Kind(actor)==CombatActorKind::player)registry.Player(actor).CleanupSkills(removal);
        else registry.Monster(actor).CleanupSkills(removal);
    }

    // 589170 runs ProcessObjectFadeAndListUpdate before insertion. An explicit
    // conditional cleanup still operates only on timed records; an incoming
    // skill replaces matches in its own lifetime list, not in both lists.
    void CleanupConditional(std::uint32_t actor,std::uint32_t group,bool nested,
                            std::uint32_t incoming=0u){
        if(closed || (dispatch_depth && !nested))throw std::logic_error("Combat conditional skill cleanup reentered");
        auto lease=registry.Retain(actor);
        const bool player=registry.Kind(actor)==CombatActorKind::player;
        auto& collection=player?registry.Player(actor).Skills():registry.Monster(actor).Skills();
        const bool permanent=incoming && owner.ReadSkillWord(incoming+12u)==0xffffffffu;
        const bool same_id=incoming && !group;
        const auto& entries=permanent?collection.Permanent():collection.Timed();
        bool rebuild=false;
        for(std::size_t i=0;i<entries.size();++i){const auto item=entries.at(i);if(item.tombstone)continue;
            const auto record=owner.FindSkill(item.id);if(!record)throw std::out_of_range("Combat conditional skill record missing");
            if(same_id ? record!=incoming : owner.ReadSkillWord(record+60u)!=group)continue;
            if(!incoming && !actor_effects)throw std::logic_error("Combat skill effect owner is not bound");
            if(permanent)collection.MarkPermanentRemoved(i);
            else collection.MarkTimedRemoved(i);
            if(!permanent || !same_id){
                if(actor_effects){
                    actor_effects->MarkSkillChanged(actor);
                    // ReplaceDynamicSkill only retires an effect with the
                    // same ID; a different member of this group has its own.
                    if(incoming && record!=incoming)actor_effects->ReleaseDynamicSkill(actor,item.id);
                }
                const std::array values{ActorAddress(actor)+716u,record};++dispatch_depth;
                try{(void)Dispatch("ae_remove_mutex_skill",values,1u);}catch(...){--dispatch_depth;throw;}--dispatch_depth;
            }
            if(owner.ReadSkillWord(record+8u)==1u)rebuild=true;
        }
        if(rebuild)(void)RebuildActorStats(actor,true);
    }

    struct SkillListCleanup final : ICombatEventListDispatchRuntime {
        Impl& owner;
        explicit SkillListCleanup(Impl& owner):owner(owner){}
        std::uint32_t ReadWord(std::uint32_t address) override {return owner.ReadWord(address);}
        std::int32_t FloatToInt(float value) override {return Truncate32(value);}
        std::int32_t DispatchId(std::uint32_t target,std::int32_t id) override {
            if(owner.snapshots.contains(target)){
                // Native snapshot +0x110 removes matching entries; +0x114 is empty.
                owner.Snapshot(target).RemoveSkill(static_cast<std::uint32_t>(id));
                return 1;
            }
            const auto ref=owner.ResolveActorAddress(target);
            if(!ref.id || ref.offset)throw std::invalid_argument("Combat skill removal list actor");
            auto lease=owner.registry.Retain(ref.id);
            const bool player=owner.registry.Kind(ref.id)==CombatActorKind::player;
            auto& collection=player?owner.registry.Player(ref.id).Skills():owner.registry.Monster(ref.id).Skills();
            for(const bool permanent:{false,true}) {
                const auto& entries=permanent?collection.Permanent():collection.Timed();
                for(std::size_t i=0;i<entries.size();++i) {
                    const auto item=entries.at(i);
                    if(item.tombstone || item.id!=id)continue;
                    const auto record=owner.owner.FindSkill(item.id);
                    if(!record || !owner.actor_effects)throw std::logic_error("Combat skill removal services are not bound");
                    // Leave the entry in place while any enclosing skill batch is active.
                    if(permanent)collection.MarkPermanentRemoved(i);
                    else collection.MarkTimedRemoved(i);
                    owner.actor_effects->MarkSkillChanged(ref.id);
                    owner.actor_effects->ReleaseDynamicSkill(ref.id,item.id);
                    const std::array values{target+716u,record};
                    (void)owner.Dispatch("ae_remove_skill",values,1u);
                }
            }
            // The original rebuilds the recipient after every list ID, even an unused zero.
            (void)owner.RebuildActorStats(ref.id,true);
            return 1;
        }
    };

    void ActorEvent(std::uint32_t slot,std::uint32_t actor,std::uint32_t skill,
                    std::uint32_t skill_id,std::uint32_t target) {
        if(snapshots.contains(actor&~(kAddressStride-1u))) {
            if(slot!=288u && slot!=292u)throw std::invalid_argument("snapshot actor skill hook slot");
            return;
        }
        const auto ref=ResolveActorAddress(actor);if(!ref.id)throw std::invalid_argument("Combat actor hook receiver");
        if(slot==288u){SkillEventRuntime runtime(*this);(void)ActorManagerSkillEvents::CallFunctionId(actor,skill,skill_id,target,runtime);return;}
        if(slot==292u){ActorManagerSkillEvents::EmptyThreeArgumentCallback(skill,skill_id,target);return;}
        throw std::invalid_argument("Combat actor skill hook slot");
    }
    void TargetEvent(std::uint32_t slot,std::uint32_t target,std::uint32_t actor,
                     std::uint32_t skill,std::uint32_t skill_id) {
        if(snapshots.contains(target&~(kAddressStride-1u))) {
            if(slot!=316u && slot!=320u)throw std::invalid_argument("snapshot target skill hook slot");
            return;
        }
        const auto ref=ResolveActorAddress(target);if(!ref.id)throw std::invalid_argument("Combat target hook receiver");
        PropertyRuntime runtime(*this);
        if(slot==316u){(void)ActorManagerPropertyEvents::ForwardSlot104(target,actor,skill,skill_id,runtime);return;}
        if(slot==320u){(void)ActorManagerPropertyEvents::ForwardSlot108(target,actor,skill,skill_id,runtime);return;}
        throw std::invalid_argument("Combat target skill hook slot");
    }
    struct SlotConsume final : ICombatSlotConsumeRuntime, ICombatMoneyTransferRuntime {
        Impl& p;
        explicit SlotConsume(Impl& owner):p(owner){}
        std::uint32_t Id(std::uint32_t address) {
            const auto actor=p.ResolveActorAddress(address);
            if(!actor.id || actor.offset)throw std::invalid_argument("foreign Combat loot actor");
            return actor.id;
        }
        bool Player(std::uint32_t actor) const {return p.registry.Kind(actor)==CombatActorKind::player;}
        std::uint32_t ReadWord(std::uint32_t address)override{
            const auto ref=p.ResolveActorAddress(address);
            if(ref.id && (ref.offset==708u || ref.offset==712u)){
                const auto slot=(ref.offset-708u)/4u;
                return Player(ref.id)?p.registry.Player(ref.id).TurnValue(slot).value_or(0u):p.registry.Monster(ref.id).TurnValue(slot);
            }
            return p.ReadWord(address);
        }
        void WriteWord(std::uint32_t address,std::uint32_t value)override{
            const auto ref=p.ResolveActorAddress(address);
            if(!ref.id)throw std::invalid_argument("foreign Combat loot image");
            if(ref.offset==708u || ref.offset==712u){
                const auto slot=(ref.offset-708u)/4u;
                if(Player(ref.id))p.registry.Player(ref.id).SetTurnValue(slot,value);
                else p.registry.Monster(ref.id).SetTurnValue(slot,value);
                return;
            }
            if(ref.offset<208u || ref.offset>216u || ref.offset%4u || value)
                throw std::invalid_argument("foreign Combat loot image write");
            const auto slot=(ref.offset-208u)/4u;
            if(Player(ref.id))p.registry.Player(ref.id).SetBasePropertyWord(51u+slot,0u);
            else p.registry.Monster(ref.id).ClearBaseLootSlot(slot);
        }
        std::uint32_t RandomNumber()override{return p.RandomNumber();}
        std::int32_t GetSlot(std::uint32_t actor,std::uint32_t slot)override{return p.CurrentStat(Id(actor),slot);}
        void SetSlot(std::uint32_t actor,std::uint32_t slot,std::int32_t value)override{
            if(slot>=3u || value)throw std::invalid_argument("invalid Combat loot clear");
            const auto id=Id(actor);
            if(Player(id))(void)p.registry.Player(id).SetCurrentStat(slot,0);
            else p.registry.Monster(id).ClearCurrentLootSlot(slot);
        }
        std::int32_t TransferSlots(std::uint32_t actor,std::int32_t item,std::int32_t count)override{
            if(!Player(Id(actor)))return 0;
            if(!p.transfer_item)throw std::logic_error("Combat stolen item inventory is not bound");
            const auto id=std::bit_cast<std::uint32_t>(item);
            const std::array payload{id,std::bit_cast<std::uint32_t>(count)};
            p.transfer_item(id,count);
            (void)p.Dispatch("add_property",payload,1u);
            return static_cast<std::int32_t>(p.Dispatch("add_picked_property",payload,1u));
        }
        std::int32_t TransferPositiveSlot(std::uint32_t actor,std::int32_t value)override{
            if(!Player(Id(actor)))return 0;
            if(!p.transfer_money)throw std::logic_error("Combat stolen money inventory is not bound");
            const std::array payload{std::bit_cast<std::uint32_t>(value)};
            p.transfer_money(value);
            (void)p.Dispatch("add_money",payload,1u);
            return static_cast<std::int32_t>(p.Dispatch("add_picked_money",payload,1u));
        }
        std::int32_t FloatToInt(float value)override{return Truncate32(value);}
        std::int32_t TransferValue(std::uint32_t actor,std::int32_t value)override{
            return TransferPositiveSlot(actor,value);
        }
        std::int32_t Fallback(std::uint32_t actor)override{
            if(!Player(Id(actor)))return 0;
            const std::array payload{actor>>24u};
            return static_cast<std::int32_t>(p.Dispatch("pick_up_fail",payload,1u));
        }
    };

    struct ConditionCleanup final : ICombatActionFollowupsRuntime {
        Impl& owner;
        std::uint32_t recipient;
        explicit ConditionCleanup(Impl& owner, std::uint32_t recipient)
            : owner(owner), recipient(recipient) {}
        std::uint32_t ReadWord(std::uint32_t address) override { return owner.ReadWord(address); }
        std::int32_t FloatToInt(float value) override { return Truncate32(value); }
        void CleanupCondition(std::uint32_t actor, std::int32_t group, std::uint32_t mode) override {
            if (actor != recipient || mode != 0u)
                throw std::invalid_argument("Combat9124 cleanup recipient or mode");
            owner.CleanupConditional(actor, std::bit_cast<std::uint32_t>(group), true);
        }
        std::uint32_t NotifyCleanup(std::uint32_t actor) override {
            if (actor != recipient) throw std::invalid_argument("Combat9124 cleanup recipient");
            // Original slot 276 runs even if no timed skill matched the requested group.
            return std::bit_cast<std::uint32_t>(owner.RebuildActorStats(actor,true));
        }
        [[noreturn]] static void Unused() { throw std::logic_error("Unexpected Combat9124 operation"); }
        std::int32_t TransferValue(std::uint32_t, std::int32_t) override { Unused(); }
        std::uint32_t EnumerateTargets(std::uint32_t, std::uint8_t) override { Unused(); }
        std::uint32_t VectorBegin(std::uint32_t) override { Unused(); }
        std::uint32_t VectorEnd(std::uint32_t) override { Unused(); }
        void ResetSlot(std::uint32_t, std::uint32_t, std::int32_t) override { Unused(); }
        void RefreshActor(std::uint32_t) override { Unused(); }
        std::int32_t FreeVector(std::uint32_t) override { Unused(); }
    };

    struct TargetEffect final:pal4::ICombatEffectHandleActionRuntime {
        Impl& p;std::uint32_t skill,target;bool snapshot;
        TargetEffect(Impl& owner,std::uint32_t s,std::uint32_t t,bool copy):p(owner),skill(s),target(t),snapshot(copy){}
        void BuildHandle(std::uint32_t a,pal4::CombatEffectHandle& out,std::uint32_t first,std::uint32_t second)override{
            if(a!=target || first!=skill+100u || second!=skill+116u)throw std::invalid_argument("Combat9132 effect operands");
            if(snapshot){out={0u,0u};return;}
            const auto actor=p.ResolveActorAddress(a);if(!actor.id || !p.actor_effects)throw std::logic_error("Combat9132 target effect service not bound");
            const auto resource=p.EffectText(first),hook=p.EffectText(second);const auto handle=p.actor_effects->CreateNamedForRegistered(actor.id,resource,hook);out={handle.id,handle.owner};
        }
        void ResetHandle(pal4::CombatEffectHandle& value)override{pal4::EffectSystemHandleWords h{value[0],value[1]};pal4::EffectHandle::ResetThunk(h);value={h.id,h.system};}
    };

    struct StatTransfer final : ICombatStatTransferRuntime {
        Impl& owner;
        ProbabilityRuntime probability;

        explicit StatTransfer(Impl& implementation)
            : owner(implementation), probability(implementation) {}

        std::uint32_t ReadWord(std::uint32_t address) override { return owner.ReadWord(address); }
        std::uint32_t RandomNumber() override { return owner.RandomNumber(); }
        std::int64_t FloatToInt(float value) override { return TruncateSkillFloat(value); }

        bool CheckFurther(std::uint32_t state, std::uint32_t index) override {
            return CombatProbabilityCalculator::CheckTertiaryRandomCondition(state, index, probability);
        }

        std::int32_t DispatchAction(std::uint32_t target, std::uint32_t context,
                                    std::uint32_t action, std::uint32_t mode) override {
            PropertyRuntime events(owner);
            // Preserve the notification context separately from the transfer source.
            return static_cast<std::int32_t>(
                ActorManagerPropertyEvents::ImmunitySkill(target, context, action, mode, events));
        }

        std::int32_t GetStat(std::uint32_t actor, std::uint32_t index) override {
            // Native actor slot 48 forwards to the current property word at actor+344.
            return std::bit_cast<std::int32_t>(owner.ReadWord(actor + 344u + 4u * index));
        }

        std::int32_t AddStat(std::uint32_t actor, std::uint32_t index, std::int64_t delta) override {
            if(owner.snapshots.contains(actor)){
                // 9110 can also run on a copied property receiver (+54h).
                auto& current=owner.Snapshot(actor).conditions;
                GameObjectPropertyState image{};
                std::copy(current.begin(),current.end(),image.words.begin()+85);
                SnapshotImageRuntime runtime(image);
                const auto result=GameObjectPropertyAccess::AdjustProperty(
                    image,actor,index,static_cast<std::uint32_t>(delta),runtime);
                std::copy_n(image.words.begin()+85,current.size(),current.begin());
                return std::bit_cast<std::int32_t>(result);
            }
            const auto ref = owner.ResolveActorAddress(actor);
            if (!ref.id || ref.offset) throw std::invalid_argument("invalid Combat stat-transfer actor");
            const auto bits = static_cast<std::uint32_t>(delta);
            const auto sum = std::bit_cast<std::uint32_t>(owner.CurrentStat(ref.id, index)) + bits;
            return owner.SetCurrentStat(ref.id, index, std::bit_cast<std::int32_t>(sum));
        }
    };

    struct RandomConditionResponse final:ICombatRandomConditionResponseRuntime {
        Impl& owner;ProbabilityRuntime probability;
        explicit RandomConditionResponse(Impl& p):owner(p),probability(p){}
        std::uint32_t RandomNumber()override{return owner.RandomNumber();}
        std::uint32_t ReadWord(std::uint32_t a)override{return owner.ReadWord(a);}
        bool CheckCondition(std::uint32_t a,std::uint32_t mode)override{
            if(!owner.snapshots.contains(a&~(kAddressStride-1u))){
                const auto ref=owner.ResolveActorAddress(a);if(!ref.id || ref.offset!=340u)throw std::invalid_argument("foreign Combat9127 condition owner");
            }
            return CombatProbabilityCalculator::CheckTertiaryRandomCondition(a,mode,probability);
        }
        std::int32_t ApplyEvent(std::uint32_t target,std::uint32_t context,std::uint32_t action,std::uint32_t mode)override{
            // Snapshot vtable +0x14c is native nullsub_96 (0x4b0330).
            if(owner.snapshots.contains(target))return 0;
            PropertyRuntime events(owner);return static_cast<std::int32_t>(ActorManagerPropertyEvents::ImmunitySkill(target,context,action,mode,events));
        }
        std::int32_t ActorStat(std::uint32_t actor,std::uint32_t slot)override{
            if(owner.snapshots.contains(actor)){StatTransfer transfer(owner);return transfer.GetStat(actor,slot);}
            const auto ref=owner.ResolveActorAddress(actor);if(!ref.id || ref.offset)throw std::invalid_argument("foreign Combat9127 target");return owner.CurrentStat(ref.id,slot);
        }
        std::int32_t AdjustStat(std::uint32_t actor,std::uint32_t slot,std::int32_t delta)override{
            if(owner.snapshots.contains(actor)){StatTransfer transfer(owner);return transfer.AddStat(actor,slot,delta);}
            const auto ref=owner.ResolveActorAddress(actor);if(!ref.id || ref.offset)throw std::invalid_argument("foreign Combat9127 target");
            const auto sum=std::bit_cast<std::uint32_t>(owner.CurrentStat(ref.id,slot))+std::bit_cast<std::uint32_t>(delta);
            return owner.SetCurrentStat(ref.id,slot,std::bit_cast<std::int32_t>(sum));
        }
        std::int32_t TriggerEvent(std::uint32_t actor)override{
            const auto source=owner.ResolveActorAddress(actor);
            if(!source.id || source.offset)throw std::invalid_argument("foreign Combat9130 source");
            if(owner.registry.Kind(source.id)==CombatActorKind::monster)return 0;
            if(!owner.skill_escape)throw std::logic_error("Combat9130 skill escape is not bound");
            owner.skill_escape(source.id);
            return 0;
        }
    };

    struct CopiedSkills {
        Impl& p;
        std::uint32_t ReadWord(std::uint32_t a){return p.ReadWord(a);}
        std::uint32_t RandomNumber(){return p.RandomNumber();}
        std::uint32_t LookupSkill(std::uint32_t id){return p.owner.FindSkill(std::bit_cast<std::int32_t>(id));}
        std::uint32_t LookupEvent(std::int32_t id){return p.owner.PropertyEvent(std::bit_cast<std::uint32_t>(id));}
        ActorSkillActionSnapshot& Resolve(std::uint32_t actor){return *p.snapshots.at(actor);}
        double SnapshotEventValue(std::uint32_t event,std::uint32_t actor){
            // The comparison explicitly receives +0x154 (current state), not
            // the base property image. A temporary immunity must count here.
            const auto& field=p.SnapshotField(p.owner.ReadSkillWord(event+4u));
            const auto bits=Resolve(actor).conditions.at((field.slot_offset-0x658u)/4u);
            return field.type==2u?std::bit_cast<float>(bits):static_cast<float>(std::bit_cast<std::int32_t>(bits));
        }
        void ProcessCopiedChain(std::uint32_t skill,std::uint32_t actor,std::uint32_t target){
            (void)Resolve(actor);(void)Resolve(target);
            p.owner.ProcessSkillRecord(skill,actor,actor,target);
        }
        void ProcessNestedCopy(std::uint32_t skill,ActorSkillActionSnapshot& source,ActorSkillActionSnapshot& target){
            ActionRuntime(p).ProcessSkillChain(skill,source,target);
        }
    };

    void InvokeCallback(std::uint32_t callback,std::uint32_t skill,std::uint32_t context,
                        std::uint32_t actor,std::uint32_t target) {
        if(callback==0x7e1840u)return;
        if(callback==0x5803b0u){
            StatTransfer runtime(*this);
            (void)CombatActionEffects::HandleStatDeltaThree(skill,target,runtime);
            return;
        }
        if(callback==0x5811c0u){
            // Original FUNCTION 9130 calls the caster's slot 380, not the selected target.
            RandomConditionResponse runtime(*this);
            (void)CombatRandomConditionResponse::Trigger(skill,actor,runtime);
            return;
        }
        if(callback==0x581210u || callback==0x5813f0u){
            // FUNCTION 9135 removes the listed skills from the caster, not the
            // recipient (which may be an AI preview snapshot). 9131 uses the recipient.
            SkillListCleanup runtime(*this);
            if(callback==0x581210u)(void)CombatEventListDispatch::Process(skill,target,runtime);
            else (void)CombatEventListDispatch::ProcessSecond(skill,actor,runtime);
            return;
        }
        if(snapshots.contains(target&~(kAddressStride-1u))) {
            if(callback==0x5810b0u){RandomConditionResponse runtime(*this);(void)CombatRandomConditionResponse::Process(skill,context,target,runtime);return;}
            if(callback==0x581430u || callback==0x581380u || callback==0x57fd80u){
                CopiedSkills copy{*this};
                CombatSnapshotBranches(copy).Process(callback,skill,actor,target);
                return;
            }
            if (callback == 0x580a70u) {
                // The original AI preview runs recovery on the copied property receiver.
                TargetEventRuntime runtime(*this, target);
                (void)CombatTargetEventHandler::Process(skill, target, runtime);
                return;
            }
            if(callback==0x57fea0u){EventOutcome runtime(*this,target);(void)CombatEventOutcome::Process(skill,0u,0u,target,runtime);return;}
            if(callback==0x581250u){TargetEffect runtime(*this,skill,target,true);pal4::CombatEffectHandleAction::Process(skill,target,runtime);return;}
            if(callback==0x5800b0u || callback==0x580390u || callback==0x580510u ||
               callback==0x580530u || callback==0x580550u) {
                Scalar runtime(*this);
                if(CombatActionEffects::TryScalarCallback(callback,skill,target,runtime))return;
                if(callback==0x580550u){
                    class Indexed final : public ICombatIndexedEffectsRuntime {
                        Impl& p;public:explicit Indexed(Impl& p):p(p){}
                        std::uint32_t ReadWord(std::uint32_t a)override{return p.ReadWord(a);}
                        std::int64_t FloatToInt(float v)override{return TruncateSkillFloat(v);}
                        std::uint32_t LookupEvent(std::int32_t)override{throw std::logic_error("snapshot indexed property event is outside M01 skill");}
                        std::int32_t DispatchEvent(std::uint32_t,std::uint32_t,std::uint32_t)override{throw std::logic_error("snapshot indexed property event is outside M01 skill");}
                    } indexed(*this);
                    (void)CombatActionEffects::DispatchIndexed(skill,target,indexed);return;
                }
            }
            throw std::logic_error("Combat skill snapshot callback is not bound: callback="+std::to_string(callback)+" skill="+std::to_string(owner.ReadSkillWord(skill)));
        }
        const auto actor_ref=ResolveActorAddress(actor),target_ref=ResolveActorAddress(target);
        if(!actor_ref.id || !target_ref.id)throw std::invalid_argument("Combat skill callback actor identity");
        if(callback==0x57fea0u){EventOutcome runtime(*this);(void)CombatEventOutcome::Process(skill,0u,0u,target,runtime);return;}
        if(callback==0x580590u){MultiEffect runtime(*this);(void)CombatEventOutcome::ProcessMultiEffect(0u,skill,actor,target,runtime);return;}
        if(callback==0x5810b0u){RandomConditionResponse runtime(*this);(void)CombatRandomConditionResponse::Process(skill,context,target,runtime);return;}
        if(callback==0x581250u){TargetEffect runtime(*this,skill,target,false);pal4::CombatEffectHandleAction::Process(skill,target,runtime);return;}
        if(callback==0x580550u){
            struct Indexed final:ICombatIndexedEffectsRuntime {
                Impl& owner;
                explicit Indexed(Impl& value):owner(value){}
                std::uint32_t ReadWord(std::uint32_t address) override{return owner.ReadWord(address);}
                std::int64_t FloatToInt(float value) override{return TruncateSkillFloat(value);}
                std::uint32_t LookupEvent(std::int32_t index) override{return owner.owner.PropertyEvent(static_cast<std::uint32_t>(index));}
                std::int32_t DispatchEvent(std::uint32_t event,std::uint32_t actor,std::uint32_t bits) override{
                    EventRuntime runtime(owner);
                    return static_cast<std::int32_t>(runtime.ApplyModeZero(event,actor,bits));
                }
            } indexed(*this);
            (void)CombatActionEffects::DispatchIndexed(skill,target,indexed);
            return;
        }
        if(callback==0x5800f0u){
            StatTransfer runtime(*this);
            (void)CombatActionEffects::ProcessStatTransfer(skill,actor,context,target,runtime);
            return;
        }
        if(callback==0x5801f0u || callback==0x5802d0u){
            SlotConsume runtime(*this);
            if(callback==0x5801f0u)(void)CombatActionEffects::ConsumeSlotsZeroOne(skill,actor,target,runtime);
            else (void)CombatActionEffects::ConsumeSlotTwo(skill,actor,target,runtime);
            return;
        }
        if(callback==0x5806d0u || callback==0x5808e0u){if(!skill_damage)throw std::logic_error("Combat Skill damage provider is not bound");skill_damage(callback,skill,actor_ref.id,target_ref.id);return;}
        if(callback==0x57fd80u){Outcome runtime(*this);(void)CombatProbabilityOutcome::Process(skill,0u,actor,target,runtime);return;}
        if(callback==0x57fdf0u){ConditionalOutcome runtime(*this);(void)CombatProbabilityOutcomeExtended::Process(skill,0u,actor,target,runtime);return;}
        if(callback==0x581280u){RandomActorSelection runtime(*this);(void)CombatRandomSelection::ProcessActorEvent(skill,actor,target,runtime);return;}
        if(callback==0x581380u){
            ConditionalSkillDispatch runtime(*this);
            CombatConditionalEventDispatch::Process(skill,actor,target,runtime);
            return;
        }
        if(callback==0x581430u){Comparison runtime(*this);CombatFloatComparisonEvent::Process(skill,actor,target,runtime);return;}
        if(callback==0x580a70u){TargetEventRuntime runtime(*this);(void)CombatTargetEventHandler::Process(skill,target,runtime);return;}
        if(callback==0x580d40u){SlotConsume runtime(*this);(void)CombatActionFollowups::Transfer(skill,actor,target,runtime);return;}
        if(callback==0x580d70u){
            if(target_ref.offset)throw std::invalid_argument("Combat9124 target actor");
            ConditionCleanup runtime(*this,target_ref.id);
            (void)CombatActionFollowups::CleanupConditions(skill,target_ref.id,runtime);
            return;
        }
        if(callback==0x580dc0u || callback==0x580f20u){
            Conditional runtime(*this);
            if(callback==0x580f20u)(void)CombatConditionalActions::ResetMatching(skill,actor,context,runtime);
            else (void)CombatConditionalActions::Select(skill,actor,target,runtime);
            return;
        }
        Scalar scalar(*this);
        if(CombatActionEffects::TryScalarCallback(callback,skill,target,scalar))return;
        throw std::logic_error("Combat Skill callback is not bound: "+std::to_string(callback));
    }
};

CombatSkillExecution::CombatSkillExecution(CombatSkillSystemOwner& owner,
    CombatActorRegistry& registry,NativeScriptEventRouter& events,RandomNumberGenerator& random,
    CombatMonsterStateEvents* state_events)
    :impl_(std::make_unique<Impl>(owner,registry,events,random,state_events)) {
    impl_->owner_execution=this;
    owner.BindExecution(*this);
    impl_->execution_bound=true;
    try {
        for(const auto& [actor,property]:impl_->properties) {
            (void)property;owner.RegisterExecutionToken(*this,impl_->ActorAddress(actor));
        }
    } catch(...) {
        for(const auto& [actor,property]:impl_->properties) {
            (void)property;
            try {owner.UnregisterExecutionToken(*this,impl_->ActorAddress(actor));} catch(const std::logic_error&) {}
        }
        owner.UnbindExecution(*this);impl_->execution_bound=false;throw;
    }
}
CombatSkillExecution::~CombatSkillExecution()=default;
void CombatSkillExecution::BindSkillDamage(DamageCallback callback){auto& p=*impl_;if(p.closed || p.dispatch_depth || p.skill_damage || !callback)throw std::invalid_argument("Combat Skill damage binding");p.skill_damage=std::move(callback);}
void CombatSkillExecution::UnbindSkillDamage(){auto& p=*impl_;if(p.dispatch_depth || !p.skill_damage)throw std::logic_error("Combat Skill damage unbind state");p.skill_damage={};}
void CombatSkillExecution::BindSkillEscape(std::function<void(std::uint32_t)> escape){
    auto& p=*impl_;
    if(p.closed || p.dispatch_depth || p.skill_escape || !escape)throw std::invalid_argument("Combat Skill escape binding");
    p.skill_escape=std::move(escape);
}
void CombatSkillExecution::UnbindSkillEscape(){
    auto& p=*impl_;
    if(p.dispatch_depth || !p.skill_escape)throw std::logic_error("Combat Skill escape unbind state");
    p.skill_escape={};
}
void CombatSkillExecution::BindLootInventory(LootItemTransfer item,LootMoneyTransfer money) {
    auto& p=*impl_;
    if(p.closed || p.dispatch_depth || p.transfer_item || p.transfer_money || !item || !money)
        throw std::invalid_argument("Combat Skill loot inventory binding");
    p.transfer_item=std::move(item);
    p.transfer_money=std::move(money);
}
void CombatSkillExecution::NotifyInventoryChange(std::uint32_t id,std::int32_t delta){const std::array payload{id,std::bit_cast<std::uint32_t>(delta)};(void)impl_->Dispatch("add_property",payload,1u);}
void CombatSkillExecution::UnbindLootInventory() {
    auto& p=*impl_;
    if(p.dispatch_depth || !p.transfer_item || !p.transfer_money)
        throw std::logic_error("Combat Skill loot inventory unbind state");
    p.transfer_item={};
    p.transfer_money={};
}
void CombatSkillExecution::RegisterActor(std::uint32_t actor) {
    auto& p=*impl_;if(p.closed || p.dispatch_depth)throw std::logic_error("Combat Skill actor registration during dispatch or after close");
    if(p.properties.contains(actor))throw std::logic_error("Combat Skill actor already registered");
    auto property=p.MakeProperty(actor);
    p.properties.emplace(actor,std::move(property));
    try {p.owner.RegisterExecutionToken(*this,p.ActorAddress(actor));}
    catch(...) {p.properties.erase(actor);throw;}
}
void CombatSkillExecution::RetireActor(std::uint32_t actor) {
    auto& p=*impl_;if(p.closed || p.dispatch_depth)throw std::logic_error("Combat Skill actor retirement during dispatch or after close");
    (void)p.Property(actor);
    if(std::any_of(p.skill_context_leases.begin(),p.skill_context_leases.end(),[actor](const auto& lease){
        return lease.context==actor && lease.owner!=actor;
    }))throw std::logic_error("Combat Skill actor is retained by another actor's skill");
    for(const auto& [other,property]:p.properties){
        (void)property;if(other==actor)continue;
        const auto& collection=p.registry.Kind(other)==CombatActorKind::player?
            p.registry.Player(other).Skills():p.registry.Monster(other).Skills();
        const auto refers=[actor](const CombatOwnedSkill& skill){
            return skill.context_kind==CombatSkillContextKind::combat_actor && skill.context==actor;
        };
        if(std::any_of(collection.Timed().begin(),collection.Timed().end(),refers) ||
           std::any_of(collection.Permanent().begin(),collection.Permanent().end(),refers))
            throw std::logic_error("Combat Skill actor is referenced by another actor's skill");
    }
    ++p.dispatch_depth;struct Reset{unsigned& depth;~Reset(){--depth;}} reset{p.dispatch_depth};
    p.CleanupActorSkills(actor);
    if(std::any_of(p.skill_context_leases.begin(),p.skill_context_leases.end(),[actor](const auto& lease){return lease.owner==actor || lease.context==actor;}))
        throw std::logic_error("Combat Skill actor retains an unmatched context");
    p.owner.UnregisterExecutionToken(*this,p.ActorAddress(actor));p.properties.erase(actor);
}
void CombatSkillExecution::ProcessSkill(std::int32_t skill_id,
    std::uint32_t context,std::uint32_t actor,std::uint32_t target) {
    auto& p=*impl_;
    if(p.closed)throw std::logic_error("Combat Skill execution is closed");
    const Impl::ActorAddressContext diagnostic{"ProcessSkill",skill_id,context,actor,target};
    const auto c=p.ActorAddress(context,&diagnostic);
    const auto a=p.ActorAddress(actor,&diagnostic);
    const auto t=p.ActorAddress(target,&diagnostic);
    if(p.dispatch_depth)throw std::logic_error("Combat Skill top-level execution reentered");
    ++p.dispatch_depth;
    struct Reset{unsigned& depth;~Reset(){--depth;}} reset{p.dispatch_depth};
    p.owner.ProcessSkillById(skill_id,c,a,t);
}
void CombatSkillExecution::ApplySelfStatus(std::uint32_t actor,std::uint32_t skill_id){
    auto& p=*impl_;
    if(p.closed || p.dispatch_depth)throw std::logic_error("Combat self status reentered or closed");
    const auto address=p.ActorAddress(actor);
    auto lease=p.registry.Retain(actor);
    ++p.dispatch_depth;
    struct Reset{unsigned& depth;~Reset(){--depth;}} reset{p.dispatch_depth};
    Impl::ActionRuntime action(p);
    (void)ActorManagerSkillAction::Process(address,skill_id,address,action);
}
void CombatSkillExecution::TriggerSkillForTarget(std::uint32_t actor,std::uint32_t skill_id,std::uint32_t target){
    auto& p=*impl_;if(p.closed || p.dispatch_depth)throw std::logic_error("Combat skill trigger reentered or closed");
    const Impl::ActorAddressContext diagnostic{"TriggerSkillForTarget",skill_id,0u,actor,target};
    const auto actor_address=p.ActorAddress(actor,&diagnostic);
    const auto target_address=p.ActorAddress(target,&diagnostic);
    auto actor_lease=p.registry.Retain(actor),target_lease=p.registry.Retain(target);
    p.TriggerSkillForTarget(actor_address,skill_id,target_address);
}
void CombatSkillExecution::ProcessActorSkillBatch(std::uint32_t actor,std::uint32_t trigger,std::uint32_t target) {
    impl_->ProcessActorSkillBatch(actor,trigger,target);
}
std::int32_t CombatSkillExecution::RebuildPlayerStats(std::uint32_t actor) {
    auto& p=*impl_;
    if(p.closed || p.dispatch_depth)throw std::logic_error("Combat Player rebuild during skill dispatch");
    auto lease=p.registry.Retain(actor);
    if(p.registry.Kind(actor)!=CombatActorKind::player)throw std::logic_error("Combat Player rebuild requires a player");
    return p.RebuildActorStats(actor);
}
std::uint32_t CombatSkillExecution::NotifyImmunityNormal(std::uint32_t actor) {
    auto& p=*impl_;if(p.closed)throw std::logic_error("Combat Skill execution is closed");
    auto lease=p.registry.Retain(actor);
    Impl::PropertyDispatch dispatch(p);
    return ActorManagerPropertyEvents::ImmunityNormal(p.ActorAddress(actor),dispatch);
}
void CombatSkillExecution::AdvanceTimedSkills(std::uint32_t actor,std::uint32_t elapsed) {
    auto& p=*impl_;
    if(p.closed || p.dispatch_depth)throw std::logic_error("Combat skill turn reentered or closed");
    auto lease=p.registry.Retain(actor);
    auto& list=p.registry.Kind(actor)==CombatActorKind::player?p.registry.Player(actor).Skills():p.registry.Monster(actor).Skills();
    const auto release=[&](const CombatOwnedSkill& item){
        const auto it=std::find_if(p.skill_context_leases.begin(),p.skill_context_leases.end(),[&](const auto& e){
            return item.context_kind==CombatSkillContextKind::combat_actor &&
                e.owner==actor && e.skill==std::bit_cast<std::uint32_t>(item.id) && e.context==item.context;
        });
        if(it!=p.skill_context_leases.end())p.skill_context_leases.erase(it);
    };
    // Original dynamic update compacts previous null entries before counting this turn.
    for(const auto& item:list.Timed())if(item.tombstone)release(item);
    for(const auto& item:list.Permanent())if(item.tombstone)release(item);
    list.CompactRemoved();
    for(std::size_t i=0;i<list.Timed().size();++i){
        const auto item=list.Timed().at(i);
        if(item.tombstone)continue;
        const auto record=p.owner.FindSkill(item.id);
        if(!record)throw std::out_of_range("Combat timed skill record missing");
        const auto limit=std::bit_cast<std::int32_t>(p.owner.ReadSkillWord(record+12u));
        const bool expires=std::bit_cast<std::int32_t>(item.elapsed+elapsed)>=limit;
        if (TraceTimedSkills())
            std::clog << "combat timed tick actor=" << actor << " skill=" << item.id
                      << " elapsed=" << item.elapsed + elapsed << " limit=" << limit
                      << " expires=" << expires << '\n';
        if(expires && !p.actor_effects)throw std::logic_error("Combat timed skill effect owner is missing");
        list.AdvanceTimedCounter(i,elapsed);
        if(!expires)continue;
        list.MarkTimedRemoved(i);
        p.actor_effects->MarkSkillChanged(actor);
        p.actor_effects->ReleaseDynamicSkill(actor,item.id);
        const std::array payload{p.ActorAddress(actor)+716u,record};
        {
            ++p.dispatch_depth;
            struct Restore{unsigned& depth;~Restore(){--depth;}} restore{p.dispatch_depth};
            (void)p.Dispatch("ae_remove_skill",payload,1u);
        }
        // Slot 276 runs for each expired entry, after its slot-304 removal notification.
        (void)p.RebuildActorStats(actor);
        if (TraceTimedSkills()) {
            const auto& property = p.Property(actor);
            std::clog << "combat timed retire actor=" << actor << " skill=" << item.id
                      << " secondary=" << property.Query252()
                      << " damage_allowed=" << property.AllowsDamage(0) << '\n';
        }
    }
}
void CombatSkillExecution::ResetMonsterSkills(std::uint32_t actor) {
    auto& p=*impl_;
    if(p.closed || p.dispatch_depth)throw std::logic_error("Combat Monster skill reset during dispatch");
    auto lease=p.registry.Retain(actor);
    const auto& passive=p.registry.Monster(actor).PassiveSkillIds();
    std::vector<std::uint32_t> records;
    records.reserve(passive.size());
    for(const auto id:passive){
        const auto skill=p.owner.FindSkill(id);
        // The original M13A passive is a permanent conditional turn skill
        // without installation-time property behavior or a dynamic VFX.
        if(!skill || p.owner.ReadSkillWord(skill+12u)!=0xffffffffu ||
           p.owner.ReadSkillWord(skill+8u)!=6u || p.owner.ReadSkillWord(skill+76u)!=0u ||
           std::find(records.begin(),records.end(),skill)!=records.end())
            throw std::logic_error("unsupported Monster passive installation: "+std::to_string(id));
        records.push_back(skill);
    }
    ++p.dispatch_depth;
    struct Reset{unsigned& depth;~Reset(){--depth;}} reset{p.dispatch_depth};
    p.CleanupActorSkills(actor);
    const auto address=p.ActorAddress(actor);
    Impl::ActionRuntime install(p);
    for(const auto skill:records){
        install.AdoptSkill(address,skill,address);
        p.NotifySkillAdded(address,skill,address);
    }
}
void CombatSkillExecution::ResetPlayerSkills(std::uint32_t actor) {
    auto& p=*impl_;
    if(p.closed || p.dispatch_depth)
        throw std::logic_error("Combat Player skill reset during dispatch");
    auto lease=p.registry.Retain(actor);
    const auto& player=p.registry.Player(actor);
    const auto& equipment=player.EquipmentInstances();
    if(std::none_of(equipment.begin(),equipment.end(),[&](const auto& item){
        if(!item.snapshot.skill)return false;
        const auto record=p.owner.FindSkill(std::bit_cast<std::int32_t>(item.snapshot.skill));
        return record && p.owner.ReadSkillWord(record+12u)==0xffffffffu;
    })) {
        CleanupActorSkills(actor);
        return;
    }

    const auto passives=CollectScenePlayerPassiveSkills(
        p.owner.OriginalData(),p.owner,player.Equipment(),equipment,player.Collections());
    std::vector<std::uint32_t> installed;
    for(const auto id:passives){
        const auto record=p.owner.FindSkill(id);
        const auto mutex=p.owner.ReadSkillWord(record+60u);
        // HandleFade replaces the preceding permanent entry with the same ID
        // (or the same nonzero mutex group), retaining the last source position.
        std::erase_if(installed,[&](const auto existing){
            return mutex ? p.owner.ReadSkillWord(existing+60u)==mutex : existing==record;
        });
        installed.push_back(record);
    }

    ++p.dispatch_depth;
    struct Reset{unsigned& depth;~Reset(){--depth;}} reset{p.dispatch_depth};
    p.CleanupActorSkills(actor);
    const auto address=p.ActorAddress(actor);
    Impl::ActionRuntime install(p);
    for(const auto record:installed){
        install.AdoptSkill(address,record,address);
        p.NotifySkillAdded(address,record,address);
    }
}
std::int32_t CombatSkillExecution::RebuildMonsterStats(std::uint32_t actor) {
    auto& p=*impl_;
    if(p.closed || p.dispatch_depth)throw std::logic_error("Combat Monster rebuild during dispatch");
    auto lease=p.registry.Retain(actor);
    if(p.registry.Kind(actor)!=CombatActorKind::monster)throw std::logic_error("Combat Monster rebuild requires a monster");
    return p.RebuildActorStats(actor);
}
void CombatSkillExecution::CleanupActorSkills(std::uint32_t actor) {
    auto& p=*impl_;
    if(p.closed || p.dispatch_depth)throw std::logic_error("Combat Skill cleanup during dispatch");
    ++p.dispatch_depth;
    struct Reset{unsigned& depth;~Reset(){--depth;}} reset{p.dispatch_depth};
    p.CleanupActorSkills(actor);
}
void CombatSkillExecution::BindConditionalRetirement(std::function<void(std::uint32_t)> retire){
    auto& p=*impl_;
    if(p.closed || p.dispatch_depth || p.conditional_retirement || !retire)
        throw std::logic_error("Combat conditional retirement binding invalid");
    p.conditional_retirement=std::move(retire);
}
void CombatSkillExecution::UnbindConditionalRetirement(){
    auto& p=*impl_;
    if(p.dispatch_depth || !p.conditional_retirement)
        throw std::logic_error("Combat conditional retirement unbinding invalid");
    p.conditional_retirement={};
}
void CombatSkillExecution::BindOutcomeTargets(CombatStageEntry& stage){auto& p=*impl_;if(p.closed || p.dispatch_depth || p.outcome_targets)throw std::logic_error("Combat9100 target roster already bound or busy");p.outcome_targets=&stage;}
void CombatSkillExecution::UnbindOutcomeTargets(CombatStageEntry& stage){auto& p=*impl_;if(p.dispatch_depth || p.outcome_targets!=&stage)throw std::logic_error("Combat9100 target roster mismatch or busy");p.outcome_targets=nullptr;}
void CombatSkillExecution::BindActorEffects(CombatActorEffectOwner& effects) {
    auto& p=*impl_;if(p.closed || p.dispatch_depth || p.actor_effects || !effects.Uses(p.registry))throw std::logic_error("Combat skill effect owner mismatch, already bound or active");
    p.actor_effects=&effects;
}
void CombatSkillExecution::UnbindActorEffects(CombatActorEffectOwner& effects) {
    auto& p=*impl_;if(p.closed || p.dispatch_depth || p.actor_effects!=&effects)throw std::logic_error("Combat skill effect owner mismatch or active");
    p.actor_effects=nullptr;
}
bool CombatSkillExecution::UsesActorEffects(const CombatActorEffectOwner& effects) const noexcept {
    return !impl_->closed && impl_->actor_effects==&effects;
}
void CombatSkillExecution::CleanupConditionalSkillsFromEvent(std::uint32_t actor,std::uint32_t group) {
    impl_->CleanupConditional(actor,group,true);
}
void CombatSkillExecution::CleanupConditionalSkills(std::uint32_t actor,std::uint32_t group) {
    impl_->CleanupConditional(actor,group,false);
}
void CombatSkillExecution::ApplyDeathEvent(std::uint32_t actor) {
    auto& p=*impl_;
    if(p.closed || p.dispatch_depth)throw std::logic_error("Combat death event during skill dispatch");
    auto lease=p.registry.Retain(actor);
    ++p.dispatch_depth;
    struct Reset{unsigned& depth;~Reset(){--depth;}} reset{p.dispatch_depth};
    Impl::EventRuntime event(p);
    (void)CombatEventProperty::SetIntProperty(p.owner.PropertyEvent(43u),p.ActorAddress(actor),
                                             std::bit_cast<std::uint32_t>(3.f),event);
}
std::uint32_t CombatSkillExecution::DeathEventDescriptor() const {
    if(impl_->closed)throw std::logic_error("Combat Skill execution is closed");
    return impl_->owner.PropertyEvent(43u);
}
std::uint32_t CombatSkillExecution::SkillSystemAddress() const {
    if(impl_->closed)throw std::logic_error("Combat Skill execution is closed");
    return impl_->owner.SkillSystemAddress();
}
bool CombatSkillExecution::Uses(const CombatActorRegistry& registry,const CombatSkillSystemOwner& owner)const noexcept{
    return !impl_->closed && &impl_->registry==&registry && &impl_->owner==&owner;
}
std::uint32_t CombatSkillExecution::FacetState(std::uint32_t actor) const {
    const auto& p=*impl_;
    if(p.closed)throw std::logic_error("Combat Skill execution is closed");
    return p.registry.Kind(actor)==CombatActorKind::player
        ? p.registry.Player(actor).FacetState() : p.registry.Monster(actor).FacetState();
}
std::vector<std::int32_t> CombatSkillExecution::StatusIconIds(std::uint32_t actor,bool permanent) const {
    const auto& p=*impl_;if(p.closed)throw std::logic_error("Combat Skill execution is closed");
    const auto& collection=p.registry.Kind(actor)==CombatActorKind::player
        ? p.registry.Player(actor).Skills() : p.registry.Monster(actor).Skills();
    const auto& entries=permanent?collection.Permanent():collection.Timed();
    std::vector<std::int32_t> result;result.reserve(entries.size());
    for(const auto& entry:entries){
        if(entry.tombstone){result.push_back(-1);continue;}
        const auto skill=p.owner.FindSkill(entry.id);if(!skill)throw std::out_of_range("Combat status skill record missing");
        result.push_back(std::bit_cast<std::int32_t>(p.owner.ReadSkillWord(skill+64u)));
    }
    return result;
}
std::uint32_t CombatSkillExecution::RandomDraws() const noexcept{return impl_->random_draws;}
CombatPropertyChainOwner& CombatSkillExecution::Property(std::uint32_t actor) {
    if(impl_->closed)throw std::logic_error("Combat Skill execution is closed");
    return impl_->Property(actor);
}
std::vector<std::uint32_t> CombatSkillExecution::ReadEventPayload(std::uint32_t token) const {
    const auto it=impl_->payloads.find(token);
    if(it==impl_->payloads.end())throw std::invalid_argument("Combat Skill event payload is not live");
    return {it->second.words.begin(),it->second.words.begin()+it->second.count};
}
std::uint32_t CombatSkillExecution::EventPayloadActor(std::uint32_t token) const {
    const auto it=impl_->payloads.find(token);
    if(it==impl_->payloads.end() || !it->second.count)throw std::invalid_argument("Combat Skill actor event payload is not live");
    const auto ref=impl_->ResolveActorAddress(it->second.words[0]);
    if(!ref.id || ref.offset!=716u)throw std::invalid_argument("Combat Skill event does not contain an actor facet");
    return ref.id;
}
void CombatSkillExecution::ActorEvent(std::uint32_t slot,std::uint32_t actor,
    std::uint32_t skill,std::uint32_t skill_id,std::uint32_t target) {
    impl_->ActorEvent(slot,actor,skill,skill_id,target);
}
void CombatSkillExecution::TargetEvent(std::uint32_t slot,std::uint32_t target,
    std::uint32_t actor,std::uint32_t skill,std::uint32_t skill_id) {
    impl_->TargetEvent(slot,target,actor,skill,skill_id);
}
void CombatSkillExecution::InvokeCallback(std::uint32_t callback,std::uint32_t skill,
    std::uint32_t context,std::uint32_t actor,std::uint32_t target) {
    impl_->InvokeCallback(callback,skill,context,actor,target);
}

} // namespace pal4::portable
