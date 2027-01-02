#include "core/combat/combat_actor_start.h"
#include "core/inventory/equipment_inventory.h"
#include "core/combat/combat_dialog_property_callbacks.h"
#include <algorithm>
#include <bit>
#include <stdexcept>
#include <string>

namespace pal4::portable {
struct CombatActorStart::Impl final : ICombatDialogPropertyRuntime {
    CombatRoster& roster;CombatActorRegistry& registry;CombatStageEntry& stage;
    pal4::NativeScriptEventRouter& router;const ChapterCombatRequestConfig& config;
    const PlayerRoster& players;std::span<const EquipmentInstance> inventory;
    const EquipmentInventory* live_inventory{};
    std::array<CombatRoster::PlayerBinding,4> bindings;ICombatActorStartServices& services;
    std::array<std::uint32_t,2> subscriptions{};
    std::uint32_t current{};bool player{},busy{},initialized{},monsters_started{},monsters_done{},players_started{};
    Impl(CombatRoster& r,CombatActorRegistry& a,CombatStageEntry& s,pal4::NativeScriptEventRouter& e,
         const ChapterCombatRequestConfig& c,const PlayerRoster& p,std::span<const EquipmentInstance> i,
         std::array<CombatRoster::PlayerBinding,4> b,ICombatActorStartServices& v)
        :roster(r),registry(a),stage(s),router(e),config(c),players(p),inventory(i),bindings(std::move(b)),services(v) {
        RequireDependencies();
        try {
            subscriptions[0]=router.Subscribe(router.Key("me_new_added"),2,[this](std::uint32_t actor){OnAdded(actor,false);});
            subscriptions[1]=router.Subscribe(router.Key("re_new_added"),2,[this](std::uint32_t actor){OnAdded(actor,true);});
        }catch(...){Unsubscribe();throw;}
    }
    void Unsubscribe() noexcept {for(auto& id:subscriptions){if(id)(void)router.Unsubscribe(id);id=0;}}
    ~Impl(){Unsubscribe();}
    void RequireDependencies() const {
        if(&roster.registry_!=&registry || &stage.roster_!=&roster || &stage.router_!=&router || stage.closed_)
            throw std::invalid_argument("Combat actor start dependency mismatch or closed stage");
    }
    const CombatRoster::PlayerEntry& PlayerEntry(std::uint32_t actor) const {
        const auto& entries=roster.Players();const auto it=std::find_if(entries.begin(),entries.end(),[actor](const auto& e){return e.actor==actor;});
        if(it==entries.end())throw std::out_of_range("foreign Combat Player");return *it;
    }
    std::uint32_t ActorFromFacet(std::uint32_t event) override {
        if(!busy || !current || event!=current)throw std::logic_error("foreign Combat new-actor event");return current;
    }
    std::int32_t ActorSlot(std::uint32_t actor) override {
        if(actor!=current)throw std::logic_error("Combat new-actor identity mismatch");
        if(!player)return static_cast<std::int32_t>(registry.Monster(actor).Slot());
        const auto& entry=PlayerEntry(actor);
        const auto slot=entry.position==6u?players.Slots().at(entry.source_index).script_index:entry.position;
        return std::bit_cast<std::int32_t>(slot);
    }
    void GetProperties(std::uint32_t actor,std::array<std::uint32_t,6>& occupied) override {
        if(actor!=current)throw std::logic_error("Combat occupancy receiver mismatch");
        const auto& staged=player?stage.PlayerStage():stage.Stage();
        for(const auto id:staged){
            const auto slot=player?PlayerEntry(id).position:registry.Monster(id).Slot();
            if(slot>=occupied.size())throw std::logic_error("invalid staged Combat slot");occupied[slot]=1;
        }
    }
    std::uint8_t InitializeEffects(std::uint32_t actor,std::uint32_t slot) override {
        if(actor!=current || initialized)throw std::logic_error("duplicate Combat actor initialization");
        initialized=true;
        if(player){
            roster.SetPlayerPosition(actor,slot);const auto before=stage.PlayerStage().size();
            services.InitializePlayer(registry.Player(actor),actor,slot,stage);
            if(stage.PlayerStage().size()!=before+1 || stage.PlayerStage().back()!=actor)
                throw std::logic_error("Player initializer did not join stage synchronously");
        }else{
            auto& model=registry.Monster(actor);model.SetStageSlot(slot);const auto before=stage.Stage().size();
            services.InitializeMonster(model,actor,slot,stage);
            if(stage.Stage().size()!=before+1 || stage.Stage().back()!=actor)
                throw std::logic_error("Monster initializer did not join stage synchronously");
        }
        return 1;
    }
    void OnAdded(std::uint32_t actor,bool is_player){
        if(!busy || actor!=current || player!=is_player)throw std::logic_error("foreign Combat creation notification");
        if(is_player)(void)CombatDialogPropertyCallbacks::HandlePrimary(actor,*this);
        else (void)CombatDialogPropertyCallbacks::HandleExtended(actor,*this);
    }
    void Notify(std::uint32_t actor,bool is_player){
        if(current)throw std::logic_error("Combat actor creation reentered");
        struct Reset {Impl& self;~Reset(){self.current=0;self.initialized=false;}} reset{*this};
        current=actor;player=is_player;initialized=false;
        if(is_player)services.PreparePlayer(registry.Player(actor),actor);
        else services.PrepareMonster(registry.Monster(actor),actor);
        RequireDependencies();
        (void)router.Dispatch(is_player?"re_new_added":"me_new_added",actor);
    }
};
CombatActorStart::CombatActorStart(CombatRoster& r,CombatActorRegistry& a,CombatStageEntry& s,
    pal4::NativeScriptEventRouter& e,const ChapterCombatRequestConfig& c,const PlayerRoster& p,
    std::span<const EquipmentInstance> i,std::array<CombatRoster::PlayerBinding,4> b,ICombatActorStartServices& v)
    :impl_(std::make_unique<Impl>(r,a,s,e,c,p,i,std::move(b),v)){}
CombatActorStart::CombatActorStart(CombatRoster& r,CombatActorRegistry& a,CombatStageEntry& s,
    pal4::NativeScriptEventRouter& e,const ChapterCombatRequestConfig& c,const PlayerRoster& p,
    const EquipmentInventory& i,std::array<CombatRoster::PlayerBinding,4> b,ICombatActorStartServices& v)
    :CombatActorStart(r,a,s,e,c,p,std::span<const EquipmentInstance>{},std::move(b),v){impl_->live_inventory=&i;}
CombatActorStart::~CombatActorStart()=default;
void CombatActorStart::CreateMonsters(std::uint32_t config,std::int32_t count){
    auto& p=*impl_;if(p.busy || p.monsters_started || p.players_started)throw std::logic_error("Combat monster creation order is invalid");
    struct Guard{bool& busy;~Guard(){busy=false;}} guard{p.busy};p.busy=true;p.RequireDependencies();p.services.ValidateReady();
    p.monsters_started=true;
    p.roster.CreateMonsters(p.config,config,count,[&](std::uint32_t actor,std::int32_t state){
        bool applying_skill=false;
        try {
            p.Notify(actor,false);
            // 0x5334A0: only this CbMonster was marked by the field fragrance.
            // Apply after me_new_added, otherwise stage entry resets the timed list.
            if(state==1){
                applying_skill=true;
                p.services.ApplyMonsterEntrySkill(actor,17020u);
            }
        } catch(const std::out_of_range& error) {
            // The roster appends before notifying. Avoid another registry lookup
            // in a failed lookup's unwind path.
            if(p.roster.Monsters().empty())throw;
            const auto& monster=*p.roster.Monsters().back();
            throw std::out_of_range("monster="+std::to_string(monster.Id())+
                " slot="+std::to_string(monster.Slot())+" state="+std::to_string(state)+
                (applying_skill?" skill=17020: ":" notify: ")+error.what());
        }
    });
    p.monsters_done=true;
}
void CombatActorStart::CreateSummonedMonster(std::int32_t id) {
    auto& p=*impl_;
    if(p.busy || !p.monsters_done || !p.players_started)
        throw std::logic_error("Combat summon requires live actor owners");
    struct Guard{bool& busy;~Guard(){busy=false;}} guard{p.busy};
    p.busy=true;
    p.RequireDependencies();
    p.services.ValidateReady();
    p.roster.CreateSummonedMonster(id,[&](auto actor){p.Notify(actor,false);});
}
void CombatActorStart::CreatePlayers(){
    auto& p=*impl_;if(p.busy || !p.monsters_done || p.players_started)throw std::logic_error("Combat Player creation order is invalid");
    struct Guard{bool& busy;~Guard(){busy=false;}} guard{p.busy};p.busy=true;p.RequireDependencies();p.services.ValidateReady();
    p.players_started=true;
    const std::span<const EquipmentInstance> inventory=p.live_inventory?p.live_inventory->Instances():p.inventory;
    p.roster.CreatePlayers(p.players,inventory,p.bindings,
        [&](std::uint32_t index){p.services.PreparePlayerSource(index);},
        [&](std::uint32_t actor){p.Notify(actor,true);});
}
bool CombatActorStart::HasPlayers() const noexcept{return !impl_->stage.PlayerStage().empty();}
void CombatActorStart::InitializeReplacement(std::uint32_t actor,std::uint32_t slot){
    auto& p=*impl_;if(p.busy || p.current)throw std::logic_error("Combat replacement entry reentered");
    p.RequireDependencies();
    const bool is_player=p.registry.Kind(actor)==CombatActorKind::player;
    if(slot>=(is_player?3u:6u))throw std::out_of_range("Combat replacement slot");
    const auto& staged=is_player?p.stage.PlayerStage():p.stage.Stage();
    if(std::find(staged.begin(),staged.end(),actor)!=staged.end())throw std::logic_error("Combat replacement already staged");
    for(const auto other:staged) {
        const auto occupied=is_player?p.PlayerEntry(other).position:p.registry.Monster(other).Slot();
        if(occupied==slot)throw std::logic_error("Combat replacement slot is occupied");
    }
    auto lease=p.registry.Retain(actor);
    struct Guard{Impl& p;~Guard(){p.current=0;p.initialized=false;p.busy=false;}} guard{p};
    p.busy=true;p.current=actor;p.player=is_player;p.initialized=false;
    (void)p.InitializeEffects(actor,slot);
}
}
