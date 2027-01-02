#include "core/scene/scene_player_skill_execution.h"
#include "core/characters/player.h"
#include "core/combat/combat_action_effects.h"
#include "core/combat/combat_event_property.h"
#include "core/characters/native_player_field_schema.h"
#include "core/combat/native_skill_numeric.h"
#include "core/base/random_number_generator.h"
#include "core/combat/combat_event_outcome.h"
#include "core/combat/combat_event_object_builder.h"
#include "core/combat/combat_event_object_record.h"
#include "core/characters/native_player_basic_field_schema.h"
#include "core/scripting/script_facet_virtual_thunks.h"
#include "core/objects/game_object_property_access.h"
#include "core/combat/combat_actor_status.h"
#include "core/combat/combat_health_state.h"
#include "core/combat/combat_target_event_handler.h"
#include "core/combat/combat_probability_outcome.h"
#include "core/scene/scene_player_equipment_refresh.h"
#include "core/scene/scene_player_skill_collection.h"
#include <bit>
#include <algorithm>
#include <array>
#include <cstring>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace pal4::portable {
namespace {
// The 9100 event adapters use bounded logical records; no host pointer is
// exposed as an original address. Player slot 348 yields an empty roster.
class SceneOutcome final : public ICombatEventOutcomeRuntime,
    public ICombatEventObjectBuildRuntime, public ICombatEventObjectRecordRuntime,
    public ICombatEventPropertyRuntime {
    enum : std::uint32_t { records=0xf0000000u, vector=0xf0000100u };
    CombatSkillSystemOwner& system;
    IScenePlayerSkillPropertyHost& host;
    std::uint32_t actor;
    std::array<std::uint32_t,6> words{};
    std::array<bool,2> initialized{};
    bool vector_live{};
    std::vector<NativePlayerBasicField> basic=NativePlayerBasicFieldSchema::Build();
    std::vector<ScriptBindingSpec> bindings=NativePlayerFieldSchema::ScriptBindings();

    void CheckActor(std::uint32_t token) const {
        if(token!=actor || host.ScriptToken()!=actor)throw std::invalid_argument("foreign Scene outcome actor");
    }
    const NativePlayerBasicField& Field(std::uint32_t token) const {
        if(token>=2000u){
            const auto index=token-2000u;
            if(index>=bindings.size())throw std::out_of_range("Scene outcome binding");
            const auto it=std::find_if(basic.begin(),basic.end(),[&](const auto& field){return field.name==bindings[index].name;});
            if(it==basic.end())throw std::logic_error("Scene outcome BASIC field is missing");
            return *it;
        }
        if(token<1000u || token-1000u>=basic.size())throw std::out_of_range("Scene outcome BASIC token");
        return basic[token-1000u];
    }
    float Attribute(std::uint32_t property,bool current) const {
        const auto& field=Field(property);
        if(field.slot_offset<0x658u || (field.slot_offset-0x658u)%4u || (field.slot_offset-0x658u)/4u>=84u)
            throw std::out_of_range("Scene outcome attribute offset");
        const auto state=host.ReadProperties();
        const auto index=(field.slot_offset-0x658u)/4u+(current?85u:1u);
        if(index>=state.words.size())throw std::out_of_range("Scene outcome attribute image");
        const auto bits=state.words[index];
        return field.type==2u?std::bit_cast<float>(bits):static_cast<float>(std::bit_cast<std::int32_t>(bits));
    }
    class Setter final : public IScriptFacetVirtualRuntime, public IGameObjectPropertyRuntime,
                         public ICombatActorStatusRuntime {
    public:
        explicit Setter(GameManagerPropertyState& value):state(value){}
        GameManagerPropertyState& state;
        GameObjectPropertyState* image_{};
        [[noreturn]] static void Unsupported(){throw std::logic_error("Scene outcome property setter is not bound");}
        std::uint32_t Invoke(std::uint32_t object,std::uint32_t slot,std::span<const std::uint32_t> args) override {
            if(args.size()!=2u)Unsupported();
            const auto index=args[0],bits=args[1];const auto i=std::bit_cast<std::int32_t>(index);const auto f=std::bit_cast<float>(bits);
            switch(slot){
            case 0x38u:(void)GameManagerPropertyAccess::SetFloatGroup4(state,i,f);return index;
            case 0x3cu:(void)GameManagerPropertyAccess::SetFloatArrayElement(state,i,f);return index;
            case 0x5cu:return GameManagerPropertyAccess::SetIntegerGroup3(state,i,bits);
            case 0x68u:(void)GameManagerPropertyAccess::SetFloatGroup2(state,i,f);return index;
            case 0x74u:(void)GameManagerPropertyAccess::SetFloatGroup1(state,i,f);return index;
            case 0x80u:(void)GameManagerPropertyAccess::SetFloatGroup5(state,i,f);return index;
            case 0x8cu:return GameManagerPropertyAccess::Set158(state,std::bit_cast<std::int32_t>(bits));
            case 0x94u:return GameManagerPropertyAccess::Set159(state,std::bit_cast<std::int32_t>(bits));
            case 0x9cu:return GameManagerPropertyAccess::Set160(state,std::bit_cast<std::int32_t>(bits));
            case 0xa4u:return GameManagerPropertyAccess::Set161(state,std::bit_cast<std::int32_t>(bits));
            case 0xacu:return GameManagerPropertyAccess::Set162(state,std::bit_cast<std::int32_t>(bits));
            case 0xb4u:return GameManagerPropertyAccess::Set163(state,std::bit_cast<std::int32_t>(bits));
            case 0xbcu:return GameManagerPropertyAccess::Set164(state,std::bit_cast<std::int32_t>(bits));
            case 0xc4u:return GameManagerPropertyAccess::Set165(state,std::bit_cast<std::int32_t>(bits));
            case 0xccu:return GameManagerPropertyAccess::Set166(state,std::bit_cast<std::int32_t>(bits));
            case 0xdcu:(void)GameManagerPropertyAccess::SetFloatGroup8(state,i,f);return index;
            case 0xe0u:(void)GameManagerPropertyAccess::SetFloatGroup7(state,i,f);return index;
            case 0xe4u:(void)GameManagerPropertyAccess::SetFloatGroup6(state,i,f);return index;
            default:break;
            }
            GameObjectPropertyState image{};std::copy(state.words.begin(),state.words.end(),image.words.begin());image_=&image;
            std::uint32_t result{};
            switch(slot){
            case 0x08u:result=GameObjectPropertyAccess::Set85(image,bits);break;
            case 0x20u:result=GameObjectPropertyAccess::SetIndexed116(image,index,bits);break;
            case 0x24u:result=GameObjectPropertyAccess::AdjustIndexed(image,object,index,bits,*this);break;
            case 0x40u:result=GameObjectPropertyAccess::SetIndexed86(image,index,bits);break;
            case 0x44u:result=GameObjectPropertyAccess::SetIndexed136(image,object,index,std::bit_cast<std::int32_t>(bits),*this);break;
            case 0x54u:result=GameObjectPropertyAccess::AdjustProperty(image,object,index,bits,*this);break;
            default:Unsupported();
            }
            std::copy_n(image.words.begin(),state.words.size(),state.words.begin());image_=nullptr;return result;
        }
        std::uint32_t CallGetter(std::uint32_t,std::uint32_t slot,std::uint32_t,std::uint32_t index) override {
            if(!image_)Unsupported();if(slot==0x1cu)return GameObjectPropertyAccess::GetIndexed116(*image_,index);
            if(slot==0x34u)return GameObjectPropertyAccess::GetIndexed136(*image_,index);Unsupported();
        }
        std::uint32_t CallSetter(std::uint32_t,std::uint32_t slot,std::uint32_t object,std::uint32_t index,std::uint32_t value) override {
            if(!image_)Unsupported();if(slot==0x20u)return GameObjectPropertyAccess::SetIndexed116(*image_,index,value);
            if(slot==0x44u)return GameObjectPropertyAccess::SetIndexed136(*image_,object,index,std::bit_cast<std::int32_t>(value),*this);Unsupported();
        }
        void NotifyHealthStatus(std::uint32_t object) override {(void)CombatActorStatus::UpdateHealthStatus(object,*this);}
        std::int32_t Query(std::uint32_t,std::uint32_t) override {Unsupported();}
        std::int32_t QueryIndexed(std::uint32_t,std::uint32_t offset,std::uint32_t index) override {
            if(!image_)Unsupported();
            if(offset==0x30u)return std::bit_cast<std::int32_t>(GameObjectPropertyAccess::GetIndexed86(*image_,index));
            if(offset==0x34u)return std::bit_cast<std::int32_t>(GameObjectPropertyAccess::GetIndexed136(*image_,index));
            Unsupported();
        }
        std::int32_t Set(std::uint32_t,std::uint32_t offset,std::int32_t value) override {
            if(offset!=0xacu || !image_)Unsupported();GameManagerPropertyState manager{};
            std::copy_n(image_->words.begin(),manager.words.size(),manager.words.begin());
            (void)GameManagerPropertyAccess::Set162(manager,value);
            std::copy(manager.words.begin(),manager.words.end(),image_->words.begin());return value;
        }
    };
public:
    SceneOutcome(CombatSkillSystemOwner& s,IScenePlayerSkillPropertyHost& h,std::uint32_t token):system(s),host(h),actor(token){CheckActor(actor);}
    std::uint32_t RandomNumber() override{return system.Random().Next();}
    std::uint32_t ReadWord(std::uint32_t address) override {
        if(address>=records && address<records+24u && !(address%4u))return words[(address-records)/4u];
        if(address>=CombatEventDataRegistry::kBase && address<CombatEventDataRegistry::kBase+CombatEventDataRegistry::kCount*4u && !(address%4u))
            return system.PropertyEvent((address-CombatEventDataRegistry::kBase)/4u);
        if(address>=actor && address<actor+sizeof(GameManagerPropertyState) && !(address%4u))return host.ReadProperties().words[(address-actor)/4u];
        return system.ReadSkillWord(address);
    }
    void WriteWord(std::uint32_t address,std::uint32_t value) override {
        if(address<records || address>=records+24u || address%4u)throw std::out_of_range("Scene outcome record write");words[(address-records)/4u]=value;
    }
    std::uint8_t ReadByte(std::uint32_t address) override{return system.ReadSkillByte(address);}
    void WriteByte(std::uint32_t,std::uint8_t) override{throw std::logic_error("Scene outcome event guard is read only");}
    std::int32_t FloatToInt(float value) override{return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(TruncateSkillFloat(value)));}
    double ReadEventValue(std::uint32_t event,std::uint32_t source) override {
        CheckActor(actor);if(source!=actor+4u && source!=actor+0x154u)throw std::invalid_argument("Scene outcome source image");
        return Attribute(system.ReadSkillWord(event+4u),source==actor+0x154u);
    }
    float GetAsAttribute(EventAttributeValue& value,std::uint32_t property) override {CheckActor(value.value_bits);return Attribute(property,true);}
    int SetFromAttribute(EventAttributeValue& value,std::uint32_t property,std::uint32_t bits) override {
        CheckActor(value.value_bits);const auto& field=Field(property);
        const auto binding=std::find_if(bindings.begin(),bindings.end(),[&](const auto& entry){return entry.name==field.name;});
        if(binding==bindings.end())throw std::logic_error("Scene outcome setter binding is missing");
        auto state=host.ReadProperties();Setter setter(state);
        const auto raw=field.type==2u?bits:std::bit_cast<std::uint32_t>(FloatToInt(std::bit_cast<float>(bits)));
        const std::array args{binding->callback_index,raw};
        std::uint32_t result{};
        if(binding->setter_callback==0x4af760u)result=setter.Invoke(actor,0x20u,args);
        else result=ScriptFacetVirtualThunks::Dispatch(binding->setter_callback,actor,args,setter);
        host.WriteProperties(state);return std::bit_cast<std::int32_t>(result);
    }
    bool ResetWaitable(std::uint32_t) override{throw std::logic_error("Scene outcome has no waitable");}
    std::uint32_t ApplyModeZero(std::uint32_t event,std::uint32_t target,std::uint32_t bits) override{return static_cast<std::uint32_t>(CombatEventProperty::IncrementFloatProperty(event,target,std::bit_cast<float>(bits),*this));}
    std::uint32_t ApplyModeOne(std::uint32_t event,std::uint32_t target,std::uint32_t bits) override{return static_cast<std::uint32_t>(CombatEventProperty::SetIntProperty(event,target,bits,*this));}
    std::uint32_t Query(std::uint32_t event,std::uint32_t address,std::uint32_t bits) override{return CombatEventProperty::MultiplyFloatProperty(event,address,std::bit_cast<float>(bits),*this)?1u:0u;}
    void SetEventData(std::uint32_t slot,std::uint32_t target,std::int32_t id,float scale,std::int32_t mode) override {
        CheckActor(target);if(slot>=2 || initialized[slot])throw std::logic_error("Scene outcome event slot");initialized[slot]=true;
        (void)CombatEventObjectBuilder::Build(records+slot*12u,target,std::bit_cast<std::uint32_t>(id),scale,std::bit_cast<std::uint32_t>(mode),*this);
    }
    void ProcessObject(std::uint32_t slot,std::uint32_t target) override {CheckActor(target);if(slot>=2 || !initialized[slot])throw std::logic_error("Scene outcome missing event");(void)CombatEventObjectRecord::Process(records+slot*12u,target,*this);}
    bool Matches(std::uint32_t slot,std::uint32_t kind) override {if(slot>=2 || !initialized[slot])throw std::logic_error("Scene outcome missing event");return CombatEventObjectRecord::Query(records+slot*12u,kind,*this)!=0;}
    std::uint32_t EnumerateTargets(std::uint32_t target,std::uint8_t) override {CheckActor(target);if(vector_live)throw std::logic_error("Scene outcome roster reentered");vector_live=true;return vector;}
    std::uint32_t VectorBegin(std::uint32_t token) override {if(token!=vector || !vector_live)throw std::invalid_argument("Scene outcome roster");return 0;}
    std::uint32_t VectorEnd(std::uint32_t token) override{return VectorBegin(token);}
    std::uint32_t CandidateStatus(std::uint32_t) override{throw std::logic_error("Scene outcome roster is empty");}
    std::uint32_t FreeVector(std::uint32_t token) override {if(token!=vector || !vector_live)throw std::invalid_argument("Scene outcome roster release");vector_live=false;return 0;}
};
}
GameManagerPropertyState StagedScenePlayerSkillPropertyHost::ReadProperties() const {
    GameManagerPropertyState image{};
    std::copy(state_.base.begin(),state_.base.end(),image.words.begin()+1);
    std::copy_n(state_.current.begin(),image.words.size()-85u,image.words.begin()+85);
    return image;
}
void StagedScenePlayerSkillPropertyHost::WriteProperties(const GameManagerPropertyState& image) {
    std::copy_n(image.words.begin()+1,84,state_.base.begin());
    std::copy(image.words.begin()+85,image.words.end(),state_.current.begin());
}

ScenePlayerSkillPropertyHost::ScenePlayerSkillPropertyHost(PlayerRoster& players,std::uint32_t index)
    :players_(players),index_(index){
    if(!players_.Prepared() || index_>=players_.slots_.size() || !players_.slots_[index_].combat_source.Ready())
        throw std::logic_error("Scene Player skill property owner is not ready");
}
std::uint32_t ScenePlayerSkillPropertyHost::ScriptToken()const {
    if(!players_.Prepared() || !players_.slots_[index_].combat_source.Ready())
        throw std::logic_error("Scene Player skill property owner retired");
    return ScenePlayerSkillToken(players_.ActorIdentity(index_));
}
GameManagerPropertyState ScenePlayerSkillPropertyHost::ReadProperties()const {
    (void)ScriptToken();const auto& source=players_.slots_[index_].combat_source.state_;
    GameManagerPropertyState result;
    std::copy(source.base.begin(),source.base.end(),result.words.begin()+1);
    std::copy_n(source.current.begin(),result.words.size()-85u,result.words.begin()+85);
    return result;
}
void ScenePlayerSkillPropertyHost::WriteProperties(const GameManagerPropertyState& state){
    (void)ScriptToken();auto& source=players_.slots_[index_].combat_source.state_;
    std::copy_n(state.words.begin()+1,84,source.base.begin());
    std::copy(state.words.begin()+85,state.words.end(),source.current.begin());
}
std::vector<PlayerSkillContext>& ScenePlayerSkillPropertyHost::Timed(){
    (void)ScriptToken();return players_.slots_[index_].combat_source.state_.timed;
}
std::vector<PlayerSkillContext>& ScenePlayerSkillPropertyHost::Permanent(){
    (void)ScriptToken();return players_.slots_[index_].combat_source.state_.permanent;
}
ScenePlayerSkillExecution::ScenePlayerSkillExecution(CombatSkillSystemOwner& system,IScenePlayerSkillPropertyHost& host)
    :system_(system),host_(host),token_(host.ScriptToken()) {
    if(!token_)throw std::invalid_argument("Scene Player script token is zero");
    system_.BindExecution(*this);
    try {system_.RegisterExecutionToken(*this,token_);}
    catch(...) {system_.UnbindExecution(*this);throw;}
}
ScenePlayerSkillExecution::~ScenePlayerSkillExecution(){
    system_.UnregisterExecutionToken(*this,token_);system_.UnbindExecution(*this);
}
void ScenePlayerSkillExecution::Check(std::uint32_t token)const {
    if(token!=token_ || host_.ScriptToken()!=token_)throw std::invalid_argument("foreign Scene Player script token");
}
void ScenePlayerSkillExecution::Process(std::uint32_t skill) {
    Check(token_);system_.ProcessSkillRecord(skill,token_,token_,token_);
}
void ScenePlayerSkillExecution::ActorEvent(std::uint32_t slot,std::uint32_t actor,
    std::uint32_t,std::uint32_t,std::uint32_t target){
    Check(actor);Check(target);
    if(slot!=288u && slot!=292u)throw std::logic_error("unexpected Scene Player actor event");
}
void ScenePlayerSkillExecution::TargetEvent(std::uint32_t slot,std::uint32_t target,
    std::uint32_t actor,std::uint32_t,std::uint32_t){
    Check(target);Check(actor);
    if(slot!=316u && slot!=320u)throw std::logic_error("unexpected Scene Player target event");
}
void ScenePlayerSkillExecution::InvokeCallback(std::uint32_t callback,std::uint32_t skill,
    std::uint32_t context,std::uint32_t actor,std::uint32_t target){
    Check(context);Check(actor);Check(target);
    class Effects final:public ICombatScalarEffectsRuntime {
    public:
        Effects(CombatSkillSystemOwner& s,IScenePlayerSkillPropertyHost& h,std::uint32_t t):system(s),host(h),token(t){}
        std::uint32_t ReadWord(std::uint32_t address) override{return system.ReadSkillWord(address);}
        std::int64_t FloatToInt(float value) override{return TruncateSkillFloat(value);}
        std::int32_t SetProperty(std::uint32_t target,std::uint32_t kind,std::uint32_t bits) override {
            if(target!=token || host.ScriptToken()!=token)throw std::invalid_argument("foreign Scene Player property target");
            auto state=host.ReadProperties();
            (void)GameManagerPropertyAccess::SetFloatGroup4(state,static_cast<std::int32_t>(kind),std::bit_cast<float>(bits));
            host.WriteProperties(state);return static_cast<std::int32_t>(kind);
        }
        CombatSkillSystemOwner& system;IScenePlayerSkillPropertyHost& host;std::uint32_t token;
    } effects(system_,host_,token_);
    if(CombatActionEffects::TryScalarCallback(callback,skill,target,effects) || callback==0x7e1840u)return;
    if(callback==0x57fea0u){SceneOutcome outcome(system_,host_,token_);(void)CombatEventOutcome::Process(skill,0u,0u,target,outcome);return;}
    if(callback==0x57fdf0u && collection_){
        class ConditionalOutcome final:public ICombatProbabilityOutcomeExtendedRuntime {
        public:
            ConditionalOutcome(CombatSkillSystemOwner& system,SceneOutcome& outcome,
                               ScenePlayerSkillCollection& collection,std::uint32_t actor)
                :system_(system),outcome_(outcome),collection_(collection),actor_(actor){}
            std::uint32_t ReadWord(std::uint32_t address) override{return outcome_.ReadWord(address);}
            std::uint32_t RandomNumber() override{return outcome_.RandomNumber();}
            std::int32_t FloatToInt(float value) override{return outcome_.FloatToInt(value);}
            std::uint32_t LookupEvent(std::int32_t index) override{return system_.PropertyEvent(static_cast<std::uint32_t>(index));}
            float QueryEventValue(std::uint32_t event,std::uint32_t source) override{
                return static_cast<float>(outcome_.ReadEventValue(event,source));
            }
            std::int32_t ApplyOutcome(std::uint32_t target,std::int32_t id,std::uint32_t actor) override{
                if(target!=actor_ || actor!=actor_)throw std::logic_error("foreign Scene condition target");
                return collection_.Trigger(id)?1:0;
            }
        private:
            CombatSkillSystemOwner& system_;
            SceneOutcome& outcome_;
            ScenePlayerSkillCollection& collection_;
            std::uint32_t actor_;
        };
        SceneOutcome outcome(system_,host_,token_);
        ConditionalOutcome runtime(system_,outcome,*collection_,token_);
        (void)CombatProbabilityOutcomeExtended::Process(skill,0u,target,actor,runtime);
        return;
    }
    if(callback==0x580d70u && collection_ && system_.ReadSkillWord(skill)==7344u){
        // Original 7344 has group 40 as its only argument. The explicit
        // refresh follows any refresh triggered by removing a live passive.
        (void)collection_->CleanupTimedGroup(40u);
        collection_->Refresh();
        return;
    }
    if(callback==0x580a70u){
        class Recovery final:public ICombatTargetEventRuntime {
        public:
            Recovery(CombatSkillSystemOwner& s,IScenePlayerSkillPropertyHost& h,std::uint32_t t)
                :system(s),host(h),token(t),outcome(s,h,t){}
            std::uint32_t ReadWord(std::uint32_t a)override{return system.ReadSkillWord(a);}
            std::uint32_t RandomNumber()override{return system.Random().Next();}
            std::int32_t FloatToInt(float f)override{return static_cast<std::int32_t>(TruncateSkillFloat(f));}
            std::uint32_t TargetType(std::uint32_t t)override{Check(t);return GameManagerPropertyAccess::Get160(host.ReadProperties());}
            std::uint8_t IsStateThree(std::uint32_t t)override{Check(t);return GameManagerPropertyAccess::Get162(host.ReadProperties())==3u;}
            void SetEventData(std::uint32_t s,std::uint32_t t,std::int32_t id,float scale,std::int32_t mode)override{Check(t);outcome.SetEventData(s,t,id,scale,mode);}
            double PropertyValue(std::uint32_t t,std::uint32_t p)override{Check(t);return GameManagerPropertyAccess::GetFloatGroup4(host.ReadProperties(),static_cast<std::int32_t>(p));}
            void ApplyProperty(std::uint32_t s,float value)override{(void)outcome.Matches(s,std::bit_cast<std::uint32_t>(value));}
            std::uint32_t ProcessObject(std::uint32_t s,std::uint32_t t)override{Check(t);outcome.ProcessObject(s,t);return 0u;}
            void Check(std::uint32_t t)const{if(t!=token || host.ScriptToken()!=token)throw std::invalid_argument("foreign Scene recovery target");}
            CombatSkillSystemOwner& system;IScenePlayerSkillPropertyHost& host;std::uint32_t token;SceneOutcome outcome;
        } recovery(system_,host_,token_);
        (void)CombatTargetEventHandler::Process(skill,target,recovery);return;
    }
    // 9132 creates the target's visual attachment. Scene has no effect host;
    // retain numerical chain processing without inventing an effect handle.
    if(callback==0x581250u &&
        (system_.ReadSkillWord(skill)==17062u || system_.ReadSkillWord(skill)==17063u))return;
    if(callback==0x580550u){
        class Indexed final : public ICombatIndexedEffectsRuntime, public ICombatEventPropertyRuntime {
        public:
            Indexed(CombatSkillSystemOwner& s,IScenePlayerSkillPropertyHost& h,std::uint32_t t)
                :system(s),host(h),token(t),bindings(NativePlayerFieldSchema::ScriptBindings()){}
            std::uint32_t ReadWord(std::uint32_t address) override{return system.ReadSkillWord(address);}
            void WriteWord(std::uint32_t,std::uint32_t) override{throw std::logic_error("Scene indexed event cannot write descriptors");}
            std::uint8_t ReadByte(std::uint32_t address) override{return system.ReadSkillByte(address);}
            void WriteByte(std::uint32_t,std::uint8_t) override{throw std::logic_error("Scene indexed event cannot write guards");}
            std::int64_t FloatToInt(float value) override{return TruncateSkillFloat(value);}
            std::uint32_t LookupEvent(std::int32_t index) override{return system.PropertyEvent(static_cast<std::uint32_t>(index));}
            std::int32_t DispatchEvent(std::uint32_t event,std::uint32_t actor,std::uint32_t bits) override{
                return CombatEventProperty::IncrementFloatProperty(event,actor,std::bit_cast<float>(bits),*this);
            }
            std::uint32_t Index(EventAttributeValue& value,std::uint32_t property) const {
                if(value.value_bits!=token || host.ScriptToken()!=token || property<2000u || property-2000u>=bindings.size())
                    throw std::invalid_argument("foreign Scene indexed event property");
                const auto& binding=bindings[property-2000u];
                if(binding.getter_callback!=0x588c00u || binding.setter_callback!=0x588c70u || binding.callback_index>=7u)
                    throw std::logic_error("Scene indexed event is not a race attack property");
                return binding.callback_index;
            }
            float GetAsAttribute(EventAttributeValue& value,std::uint32_t property) override{
                return static_cast<float>(GameManagerPropertyAccess::GetFloatGroup5(host.ReadProperties(),Index(value,property)));
            }
            int SetFromAttribute(EventAttributeValue& value,std::uint32_t property,std::uint32_t bits) override{
                const auto index=Index(value,property);auto state=host.ReadProperties();
                (void)GameManagerPropertyAccess::SetFloatGroup5(state,index,std::bit_cast<float>(bits));
                host.WriteProperties(state);return static_cast<int>(index);
            }
            bool ResetWaitable(std::uint32_t) override{throw std::logic_error("Scene indexed event has no waitable owner");}
            CombatSkillSystemOwner& system;IScenePlayerSkillPropertyHost& host;std::uint32_t token;
            std::vector<ScriptBindingSpec> bindings;
        } indexed(system_,host_,token_);
        (void)CombatActionEffects::DispatchIndexed(skill,target,indexed);return;
    }
    throw std::logic_error("Scene Player skill callback is not bound: "+std::to_string(callback));
}

bool CanUseSceneRecovery(CombatSkillSystemOwner& system,std::int32_t id){
    // Inspect records only. Browsing the menu must not initialize or seed
    // the shared SkillSystem.
    const auto& skills=system.OriginalData().skills;
    const auto skill=skills.find(id);
    if(skill==skills.end())return false;
    const auto word=[](const OriginalCombatRecord& record,std::string_view field) {
        const auto* value=record.Find(field);
        const auto* number=value?std::get_if<std::uint32_t>(value):nullptr;
        return number?std::optional{*number}:std::nullopt;
    };
    const auto number=[](const OriginalCombatRecord& record,std::string_view field) {
        const auto* value=record.Find(field);
        const auto* result=value?std::get_if<float>(value):nullptr;
        return result?*result:std::numeric_limits<float>::quiet_NaN();
    };
    const auto* recovery=&skill->second;
    const bool revives=word(*recovery,"FUNCTION")==9100u;
    if(revives){
        // The original revive clears the death state (event 43), then
        // runs an ordinary proportional HP recovery.
        if(word(*recovery,"TRIGER")!=2u || number(*recovery,"SKILL_PARAM_1")!=1.f ||
           number(*recovery,"SKILL_PARAM_2")!=0.f || number(*recovery,"SKILL_PARAM_4")!=43.f ||
           number(*recovery,"SKILL_PARAM_5")!=0.f || number(*recovery,"SKILL_PARAM_6")!=2.f ||
           number(*recovery,"SKILL_PARAM_7")!=0.f || number(*recovery,"SKILL_PARAM_8")!=0.f ||
           number(*recovery,"SKILL_PARAM_9")!=0.f)return false;
        const auto next=word(*recovery,"ATTACHED_SKILL");
        if(!next)return false;
        const auto linked=skills.find(std::bit_cast<std::int32_t>(*next));
        if(linked==skills.end())return false;
        recovery=&linked->second;
    }
    if(word(*recovery,"TRIGER")!=2u || word(*recovery,"FUNCTION")!=9118u)return false;
    const auto first=number(*recovery,"SKILL_PARAM_4"),second=number(*recovery,"SKILL_PARAM_7");
    const auto valid=[](float event,float amount,float mode) {
        if(event==0.f)return amount==0.f && mode==0.f;
        return (event==2.f || event==6.f) && std::isfinite(amount) && amount>0.f &&
            (mode==0.f || (mode==4.f && amount<=1.f));
    };
    if((first==0.f && second==0.f) ||
       !valid(first,number(*recovery,"SKILL_PARAM_5"),number(*recovery,"SKILL_PARAM_6")) ||
       !valid(second,number(*recovery,"SKILL_PARAM_8"),number(*recovery,"SKILL_PARAM_9")))return false;
    if(revives && (first!=2.f || second!=0.f || number(*recovery,"SKILL_PARAM_6")!=4.f))return false;

    auto attached=word(*recovery,"ATTACHED_SKILL");
    if(!revives && attached &&
       (*attached==17050u || *attached==17053u)){
        // The original two medicines clear one of the two disjoint sets
        // of group 40 states. Do not accept arbitrary branching records.
        const auto first_state=*attached==17050u?1u:4u;
        auto current=*attached;
        for(unsigned state=first_state;state<first_state+3u;++state){
            const auto branch=skills.find(static_cast<std::int32_t>(current));
            if(branch==skills.end())return false;
            const auto& record=branch->second;
            if(word(record,"TRIGER")!=2u || word(record,"FUNCTION")!=9001u ||
               number(record,"SKILL_PARAM_1")!=1.f || number(record,"SKILL_PARAM_2")!=40.f ||
               number(record,"SKILL_PARAM_3")!=static_cast<float>(state) ||
               number(record,"SKILL_PARAM_4")!=7344.f)return false;
            const auto next=word(record,"ATTACHED_SKILL");
            if(next!=(state==first_state+2u?17062u:current+1u))return false;
            current=*next;
        }
        const auto cleanse=skills.find(7344);
        if(cleanse==skills.end() || word(cleanse->second,"FUNCTION")!=9124u ||
           word(cleanse->second,"TRIGER")!=2u || word(cleanse->second,"ATTACHED_SKILL")!=0u ||
           number(cleanse->second,"SKILL_PARAM_1")!=40.f)return false;
        constexpr std::array rest{"SKILL_PARAM_2","SKILL_PARAM_3","SKILL_PARAM_4","SKILL_PARAM_5",
                                  "SKILL_PARAM_6","SKILL_PARAM_7","SKILL_PARAM_8","SKILL_PARAM_9"};
        for(const auto* name:rest)if(number(cleanse->second,name)!=0.f)return false;
        attached=current;
    }
    if(attached==0u)return !revives;
    const auto visual=revives?17063u:17062u;
    if(attached!=visual)return false;
    const auto tail=skills.find(static_cast<std::int32_t>(visual));
    return tail!=skills.end() && word(tail->second,"TRIGER")==2u &&
        word(tail->second,"FUNCTION")==9132u && word(tail->second,"ATTACHED_SKILL")==0u;
}

namespace {
struct MagicRecovery {
    std::int32_t skill,cost;
    bool whole_party;
};
std::optional<MagicRecovery> ResolveMagicRecovery(CombatSkillSystemOwner& system,std::int32_t id){
    const auto& data=system.OriginalData();
    const auto magic=data.magic.find(id);
    if(magic==data.magic.end())return {};
    const auto field=[](const OriginalCombatRecord& row,std::string_view name){
        const auto* value=row.Find(name);
        return value?std::get_if<std::uint32_t>(value):nullptr;
    };
    const auto* effect=field(magic->second,"ATTACHED_SKILL");
    const auto* target=field(magic->second,"TARGET");
    const auto* cost=field(magic->second,"CONSUMED_MP");
    if(!effect || !target || (*target!=1 && *target!=3) || !cost || std::bit_cast<std::int32_t>(*cost)<0)return {};
    const auto skill=std::bit_cast<std::int32_t>(*effect);
    const auto record=data.skills.find(skill);
    if(record==data.skills.end())return {};
    const auto* type=field(record->second,"TYPE");
    if(!type || *type!=3 || !CanUseSceneRecovery(system,skill))return {};
    return MagicRecovery{skill,std::bit_cast<std::int32_t>(*cost),*target==3};
}

bool CommitRecovery(CombatSkillSystemOwner& system,PlayerRoster& players,std::int32_t skill,
                    unsigned selected,bool whole_party,std::span<const EquipmentInstance> inventory,
                    std::optional<unsigned> caster,std::int32_t mana,std::int32_t rage){
    if(!players.Prepared() || players.GraphicsSuspended() || selected>=players.Slots().size() ||
       !players.Slots()[selected].inventory_enabled)return false;
    if(caster && (*caster>=players.Slots().size() || !players.Slots()[*caster].inventory_enabled ||
                  mana<0 || rage<0 || (mana && players.Slots()[*caster].progress.mp<mana) ||
                  (rage && players.Slots()[*caster].progress.rage<rage)))return false;
    struct Staged {std::uint32_t index;ScenePlayerCombatSource source;PlayerProgress progress;
                   std::array<std::uint32_t,6> equipment;};
    std::vector<Staged> staged;
    for(std::uint32_t i=0;i<players.Slots().size();++i){
        const auto& slot=players.Slots()[i];
        // Scene activation marks only the visible leader; inventory_enabled is
        // the persistent party membership used by the system menu.
        if(!slot.inventory_enabled || (!whole_party && i!=selected && caster!=i))continue;
        if(!slot.combat_source.Ready())return false;
        staged.push_back({i,slot.combat_source,slot.progress,slot.equipment});
    }
    if(staged.empty())return false;
    const auto random=system.Random();
    const bool was_constructed=system.IsConstructed();
    try{
        (void)system.Construct();
        const auto record=system.FindSkill(skill);
        const auto next=system.ReadSkillWord(record+56u);
        const bool has_conditions=next==17050u || next==17053u;
        if(has_conditions && whole_party){
            system.Random()=random;
            if(!was_constructed)system.Destroy();
            return false;
        }
        for(auto& item:staged){
            auto state=item.source.State();
            // A single-target caster can be a different player. Include that
            // player in the same transaction, without healing them as well.
            if(caster==item.index){
                if(mana){
                    item.progress.mp-=mana;
                    state.current[60]=static_cast<std::uint32_t>(item.progress.mp);
                }
                if(rage){
                    item.progress.rage-=rage;
                    state.current[59]=static_cast<std::uint32_t>(item.progress.rage);
                }
                if(!whole_party && item.index!=selected){
                    item.source.ApplyCombatState(std::move(state),item.source.Role(),item.source.Collections());
                    continue;
                }
            }
            StagedScenePlayerSkillPropertyHost host(state,ScenePlayerSkillToken(PlayerRoster::ActorIdentityValue(item.index)));
            ScenePlayerSkillExecution execution(system,host);
            if(has_conditions){
                ScenePlayerSkillCollection* active{};
                ScenePlayerSkillCollection collection(system,execution,state.timed,state.permanent,
                    [&]{RefreshStagedScenePlayer(state,execution.Token(),item.equipment,inventory,active);},
                    [&]{state.current[77]=static_cast<std::uint32_t>(CombatHealthState(
                        std::bit_cast<std::int32_t>(state.current[58]),
                        std::bit_cast<std::int32_t>(state.current[1])));});
                active=&collection;
                execution.BindCollection(collection);
                (void)collection.Trigger(skill);
                SyncScenePlayerProgress(state,item.progress);
            }else{
                execution.Process(record);
                item.progress.hp=std::bit_cast<std::int32_t>(state.current[58]);
                item.progress.rage=std::bit_cast<std::int32_t>(state.current[59]);
                item.progress.mp=std::bit_cast<std::int32_t>(state.current[60]);
                item.progress.dead=item.progress.hp<=0;
            }
            item.source.ApplyCombatState(std::move(state),item.source.Role(),item.source.Collections());
        }
    }catch(...){
        system.Random()=random;
        if(!was_constructed && system.IsConstructed())system.Destroy();
        throw;
    }
    for(auto& item:staged)players.ApplyCombatResult(item.index,std::move(item.source),item.equipment,item.progress);
    return true;
}
}

bool ApplySceneRecovery(CombatSkillSystemOwner& system,PlayerRoster& players,std::int32_t skill,
                        unsigned selected,bool whole_party,std::span<const EquipmentInstance> inventory,
                        std::optional<SceneRageCost> rage){
    return CanUseSceneRecovery(system,skill) &&
           CommitRecovery(system,players,skill,selected,whole_party,inventory,
                          rage?std::optional{rage->caster}:std::nullopt,0,rage?rage->amount:0);
}
bool CanUseSceneMagic(CombatSkillSystemOwner& system,std::int32_t magic){
    return ResolveMagicRecovery(system,magic).has_value();
}
bool ApplySceneMagic(CombatSkillSystemOwner& system,PlayerRoster& players,std::int32_t magic,
                     unsigned caster,unsigned selected,std::span<const EquipmentInstance> inventory){
    const auto action=ResolveMagicRecovery(system,magic);
    return action && CommitRecovery(system,players,action->skill,selected,action->whole_party,
                                    inventory,caster,action->cost,0);
}
}
