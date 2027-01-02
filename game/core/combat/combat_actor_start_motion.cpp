#include "core/combat/combat_actor_start_motion.h"
#include "core/combat/combat_actor_registry.h"
#include "core/combat/portable_combat_actor_state_queries.h"
#include "core/combat/combat_model_binding.h"
#include "core/combat/combat_monster_model.h"
#include "core/combat/combat_player_model.h"
#include "core/combat/combat_player_model_cache.h"
#include "core/combat/combat_stage_entry.h"
#include "core/combat/combat_system_manager_events.h"
#include "core/characters/actor_manager_combat_actor_motion.h"
#include "core/characters/actor_manager_player_scene_transition.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace pal4::portable {
struct CombatActorStartMotion::Impl {
    static constexpr std::uint32_t base=0x10000000u,stride=0x1000u,child_offset=0x800u;
    struct State {std::uint32_t slot{};std::uint8_t pending{};CombatStageEntry* stage{};};
    struct Iterator {std::vector<std::uint32_t> actors;std::size_t index{};};
    CombatActorRegistry& registry;CombatActorStateQueries queries;ICombatSchedulingContext& context;
    std::map<std::uint32_t,State> states;std::map<std::uint32_t,Iterator> iterators;std::uint32_t serial{};
    Impl(CombatActorRegistry& r,CombatSkillExecution& s,ICombatSchedulingContext& c):registry(r),queries(s),context(c){}
    std::uint32_t Image(std::uint32_t a,std::source_location caller=std::source_location::current())const {
        if(!states.contains(a) || a>(0xffffffffu-base)/stride){
            std::string detail="Combat motion actor image: actor="+std::to_string(a)+" bound=";
            for(const auto& [id,state]:states){(void)state;detail+=std::to_string(id)+",";}
            detail+=" caller="+std::string(caller.file_name())+":"+std::to_string(caller.line())+" "+caller.function_name();
            throw std::out_of_range(detail);
        }
        return base+a*stride;
    }
    std::uint32_t Actor(std::uint32_t address,std::uint32_t offset=0)const {
        if(address<base+offset || (address-base-offset)%stride)throw std::invalid_argument("foreign Combat motion address");
        auto a=(address-base-offset)/stride;(void)Image(a);return a;
    }
    bool Player(std::uint32_t a)const{return registry.Kind(a)==CombatActorKind::player;}
    bool Child(std::uint32_t a){return Player(a)?registry.Player(a).HasModelChild():registry.Monster(a).HasModelChild();}
    ICombatSceneModel& Model(std::uint32_t a){return Player(a)?registry.Player(a).Cache().CurrentSceneModel():registry.Monster(a).ModelBinding().SceneModel();}
    ActorPlayback& Playback(std::uint32_t a){return Player(a)?registry.Player(a).Playback():registry.Monster(a).Playback();}
    bool Ready(std::uint32_t a){const auto state=Player(a)?registry.Player(a).FacetState():registry.Monster(a).FacetState();
        const auto health=Player(a)?registry.Player(a).ActorState().current[77]:static_cast<std::uint32_t>(registry.Monster(a).HealthState());
        return (state==1u || state==2u || state==5u) && health!=3u;}
    std::array<float,3> FormationPosition(std::uint32_t a)const{
        (void)Image(a);
        if(Player(a)){static constexpr std::array<std::array<float,3>,3> pos{{{-58,0,172},{8,0,156},{70,0,170}}};
            const auto slot=states.at(a).slot;if(slot>=pos.size())throw std::out_of_range("Combat Player formation");return pos[slot];}
        const auto position=registry.Monster(a).FormationPosition();if(!position)throw std::logic_error("Combat Monster formation missing");return *position;
    }
    void Formation(std::uint32_t a){Model(a).SetPosition(FormationPosition(a));}
    void Rotate(std::uint32_t a,std::array<float,3> value,std::uint32_t mode){if(mode>1)throw std::invalid_argument("Combat rotation mode");
        if(mode){const auto current=Model(a).RotationDegrees();for(std::size_t i=0;i<3;++i)value[i]+=current[i];}Model(a).SetRotationDegrees(value);}
    void Play(std::uint32_t a,std::string_view name){const auto touch=[this]{context.TouchSkillSystem();};
        if(Player(a))registry.Player(a).Cache().PlayAction(name,1,touch);else registry.Monster(a).ModelBinding().PlayAction(name,1,touch);}
    std::uint32_t NewIterator(std::uint32_t a,bool player){auto* stage=states.at(a).stage;auto list=player?stage->PlayerStage():stage->Stage();
        if(++serial==0)throw std::overflow_error("Combat motion iterator space");iterators.emplace(serial,Iterator{std::move(list)});return serial;}
    Iterator& Iter(std::uint32_t i){return iterators.at(i);}
    std::uint32_t Member(std::uint32_t i){auto& it=Iter(i);return Image(it.actors.at(it.index));}
    struct Monster final:pal4::IActorManagerCombatMotionRuntime {
        Impl& p;explicit Monster(Impl& v):p(v){}
        std::uint32_t ReadWord(std::uint32_t v)override{auto a=p.Actor(v,808);return p.Child(a)?p.Image(a)+child_offset:0;}
        std::uint8_t ReadByte(std::uint32_t v)override{return p.states.at(p.Actor(v,1160)).pending;}
        void WriteByte(std::uint32_t v,std::uint8_t b)override{p.states.at(p.Actor(v,1160)).pending=b;}
        bool IsActorReady(std::uint32_t a)override{return p.Ready(p.Actor(a));}
        std::uint32_t ActorSlot444(std::uint32_t a,std::uint32_t mode)override{if(mode)throw std::invalid_argument("Monster formation mode");return p.Actor(a);}
        void ChildSlot4(std::uint32_t c,std::uint32_t a)override{if(c!=p.Image(a)+child_offset)throw std::invalid_argument("Monster formation child");p.Formation(a);}
        void Normalize(pal4::ActorManagerVec3& v)override{const float n=std::sqrt(v.x*v.x+v.y*v.y+v.z*v.z);if(n!=0){v.x/=n;v.y/=n;v.z/=n;}}
        pal4::ActorManagerVec3 ChildPosition(std::uint32_t a)override{auto v=p.Model(p.Actor(a)).View().position;return {v[0],v[1],v[2]};}
        double Acos(float v)override{return std::acos(static_cast<double>(v));}
        std::uint32_t ChildSlot8(std::uint32_t a,const pal4::ActorManagerVec3& v,std::uint32_t mode)override{
            const auto actor=p.Actor(a);if(p.Child(actor))p.Rotate(actor,{v.x,v.y,v.z},mode);return 0;
        }
        void ActorSlot564(std::uint32_t a,std::uint32_t name,std::uint32_t mode)override{if(name!=pal4::ActorManagerCombatActorMotion::kGlobalMotion || mode!=1)throw std::invalid_argument("Monster animation");p.Play(p.Actor(a),"z01");}
        void ActorSlot396(std::uint32_t a,std::uint32_t mode)override{pal4::ActorManagerCombatActorMotion::Update(a,mode,*this);}
        std::uint32_t ActorSlot464(std::uint32_t a)override{return p.NewIterator(p.Actor(a),false);}
        bool IteratorAtEnd(std::uint32_t i)override{return p.Iter(i).index>=p.Iter(i).actors.size();}
        std::uint32_t IteratorActor(std::uint32_t i)override{return p.Member(i);}
        void IteratorNext(std::uint32_t i)override{++p.Iter(i).index;}
        void DeleteIterator(std::uint32_t i,std::uint32_t flags)override{if(flags!=1 || p.iterators.erase(i)!=1)throw std::invalid_argument("Monster iterator");}
        std::optional<std::string_view> GlobalAnimationName()override{return "z01";}
        std::string_view AnimationName(std::uint32_t v)override{return p.Playback(p.Actor(v,child_offset+368)).Action();}
        bool EqualIgnoreCase(std::string_view a,std::string_view b)override{return a.size()==b.size() && std::equal(a.begin(),a.end(),b.begin(),[](unsigned char x,unsigned char y){return std::tolower(x)==std::tolower(y);});}
    } monster{*this};
    struct PlayerRuntime final:pal4::IActorManagerPlayerSceneRuntime {
        Impl& p;explicit PlayerRuntime(Impl& v):p(v){}
        std::uint32_t ReadWord(std::uint32_t v)override{auto a=p.Actor(v,808);return p.Child(a)?p.Image(a)+child_offset:0;}
        std::uint8_t ReadByte(std::uint32_t v)override{return p.states.at(p.Actor(v,1308)).pending;}
        void WriteByte(std::uint32_t v,std::uint8_t b)override{p.states.at(p.Actor(v,1308)).pending=b;}
        bool IsActorReady(std::uint32_t a)override{return p.Ready(p.Actor(a));}
        std::uint32_t ResolveAnimationTransform(std::uint32_t a,std::uint32_t mode)override{if(mode)throw std::invalid_argument("Player formation mode");return p.Actor(a);}
        void SetAnimationTransform(std::uint32_t c,std::uint32_t a)override{if(c!=p.Image(a)+child_offset)throw std::invalid_argument("Player formation child");p.Formation(a);}
        std::uint32_t ActorSlot(std::uint32_t a)override{return p.states.at(p.Actor(a)).slot;}
        std::uint32_t MoveChild(std::uint32_t a,const std::array<float,3>& v,std::uint32_t mode)override{
            const auto actor=p.Actor(a);if(p.Child(actor))p.Rotate(actor,v,mode);return 0;
        }
        std::int32_t QueryCurrentStat(std::uint32_t a,std::uint32_t i)override{return p.registry.Player(p.Actor(a)).CurrentStat(i);}
        std::uint32_t SecondaryState(std::uint32_t a)override{return p.queries.SecondaryState(p.Actor(a));}
        std::uint32_t PrimaryState(std::uint32_t a)override{return p.queries.PrimaryState(p.Actor(a));}
        void SelectAnimation(std::uint32_t a,std::uint32_t d,std::uint32_t enabled)override{
            if(enabled!=1)throw std::invalid_argument("Player animation flags");
            if(d==pal4::ActorManagerPlayerSceneTransition::kPrimaryAnimation)p.Play(p.Actor(a),"z10");
            else if(d==pal4::ActorManagerPlayerSceneTransition::kSecondaryAnimation)p.Play(p.Actor(a),"z11");
            else if(d==pal4::ActorManagerPlayerSceneTransition::kDefaultAnimation)p.Play(p.Actor(a),"z01");else throw std::invalid_argument("Player animation descriptor");}
        std::uint32_t CreateActorIterator(std::uint32_t a)override{return p.NewIterator(p.Actor(a),true);}
        bool IteratorDone(std::uint32_t i)override{return p.Iter(i).index>=p.Iter(i).actors.size();}
        std::uint32_t IteratorActor(std::uint32_t i)override{return p.Member(i);}
        void AdvanceIterator(std::uint32_t i)override{++p.Iter(i).index;}
        void DestroyIterator(std::uint32_t i)override{if(p.iterators.erase(i)!=1)throw std::invalid_argument("Player iterator");}
        std::string_view MatchAnimationName()override{return "z01";}
        std::string_view AnimationName(std::uint32_t c)override{return p.Playback(p.Actor(c,child_offset)).Action();}
        void ActivateActor(std::uint32_t a,std::uint32_t active)override{pal4::ActorManagerPlayerSceneTransition::Update(a,active,*this);}
    } player{*this};
};
CombatActorStartMotion::CombatActorStartMotion(CombatActorRegistry& r,CombatSkillExecution& s,ICombatSchedulingContext& c):impl_(std::make_unique<Impl>(r,s,c)){}
CombatActorStartMotion::~CombatActorStartMotion(){if(!impl_->states.empty() || !impl_->iterators.empty())std::terminate();}
void CombatActorStartMotion::Bind(std::uint32_t a,std::uint32_t slot,CombatStageEntry& stage){
    if(!impl_->registry.Contains(a) || a>(0xffffffffu-Impl::base)/Impl::stride || !impl_->states.emplace(a,Impl::State{slot,0,&stage}).second)
        throw std::logic_error("Combat motion actor cannot bind");}
void CombatActorStartMotion::Retire(std::uint32_t a){if(impl_->states.erase(a)!=1)throw std::out_of_range("Combat motion actor");}
void CombatActorStartMotion::Update(std::uint32_t a,std::uint32_t flags,std::source_location caller){
    // A queued prepare task can outlive a player's stage binding. With no
    // child (+808) and no pending transition (+1308, owned by the binding),
    // the original Player::Update does nothing. Do not recreate the binding.
    if(!impl_->states.contains(a) && impl_->registry.Contains(a) &&
       impl_->Player(a) && !impl_->registry.Player(a).HasModelChild())return;
    const auto image=impl_->Image(a,caller);
    try{
        if(impl_->Player(a))pal4::ActorManagerPlayerSceneTransition::Update(image,flags,impl_->player);
        else pal4::ActorManagerCombatActorMotion::Update(image,flags,impl_->monster);
    }catch(const std::out_of_range& e){throw std::out_of_range(std::string(e.what())+" during motion update actor="+std::to_string(a));}
}
std::uint32_t CombatActorStartMotion::ActorImage(std::uint32_t a,std::source_location caller)const{return impl_->Image(a,caller);}
std::uint32_t CombatActorStartMotion::RegisteredImage(std::uint32_t a)const{
    if(!impl_->registry.Contains(a) || a>(0xffffffffu-Impl::base)/Impl::stride)throw std::out_of_range("Combat registered actor image");
    return Impl::base+a*Impl::stride;
}
std::array<float,3> CombatActorStartMotion::FormationPosition(std::uint32_t a,std::source_location caller)const{
    (void)impl_->Image(a,caller);
    return impl_->FormationPosition(a);
}
pal4::IActorManagerCombatMotionRuntime& CombatActorStartMotion::MonsterRuntime(){return impl_->monster;}
pal4::IActorManagerPlayerSceneRuntime& CombatActorStartMotion::PlayerRuntime(){return impl_->player;}
}
