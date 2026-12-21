#include "live_battle.h"
#include "combat_host_services.h"
#include "combat_actor_visual_services.h"
#include "combat_player_ready.h"
#include "core/combat/battle_flow.h"
#include "core/combat/battle_session.h"
#include "core/effects/effect_playback.h"
#include "core/combat/death_exit_services.h"
#include "core/combat/game_stats.h"
#include "core/combat/roster_retirement.h"
#include "core/combat/player_fled.h"
#include "core/combat/quick_end.h"
#include "core/combat/combat_actor_start_factory.h"
#include "core/combat/combat_joint_event_owner.h"
#include "core/combat/combat_scene_render.h"
#include "core/combat/combat_roster.h"
#include "core/combat/combat_start_owner.h"
#include "core/combat/combat_stage_entry.h"
#include "core/combat/combat_actor_action_events.h"
#include "core/combat/combat_stunt_actions.h"
#include "core/combat/combat_magic_actions.h"
#include "core/combat/combat_property_actions.h"
#include "core/combat/combat_attack_actions.h"
#include "core/combat/combat_skill_execution.h"
#include "core/combat/system_owner.h"
#include <stdexcept>
#include <algorithm>
#include <utility>

namespace pal4::sdl_game {
struct ChapterCombatLiveBattle::Impl {
    ChapterCombatLiveBattleInputs in;
    bool scale_bound{};
    portable::ChapterCombatRosterRetirement retirement;
    portable::ChapterCombatDeathExitServices death;
    std::unique_ptr<portable::ChapterCombatBattleSession> battle;
    std::unique_ptr<portable::ChapterCombatPlayerFled> fled;
    std::unique_ptr<portable::ChapterCombatBattleFlow> flow;
    std::unique_ptr<ChapterCombatPlayerReady> ready;
    std::unique_ptr<portable::ChapterCombatQuickEnd> quick_end;
    bool activities{},console_bound{},stats_bound{},skill_escape_bound{},substitution_bound{},substituting{},closed{};
    explicit Impl(ChapterCombatLiveBattleInputs value)
        :in(std::move(value)),retirement(in.start,in.actors,in.actor_effects),
         death(in.start,in.actors.Skills(),retirement,in.settings){
        if(!in.width || !in.height || !in.start.StageEntry() || !in.bindConsoleActivity || !in.unbindConsoleActivity || !in.resetConsoleAnimations)
            throw std::invalid_argument("Combat live battle requires staged actors, UI dimensions and console activity owner");
        try {
            portable::ChapterCombatBattleInputs inputs{in.system,in.stats,in.start,in.actors,in.skills,in.random,in.router,
                in.formulas,in.effects,in.sound,in.actor_effects,in.effect_manager,in.queue,in.renderer,
                [this](float dt){in.visuals.UpdatePlayers(dt);},
                [this](float dt){in.visuals.UpdateMonsters(dt);},
                [this]{if(stats_bound){in.visuals.UnbindStats(battle->Stats());stats_bound=false;}if(activities){in.renderer.UnbindActorActivities();activities=false;}in.visuals.Close();}};
            inputs.target_effects=in.target_effects;
            battle=std::make_unique<portable::ChapterCombatBattleSession>(std::move(inputs));
            in.effects.BindScaleReceiver(this,[this](std::int32_t,float scale){ battle->FrameScale()=scale; });
            scale_bound=true;
            in.visuals.BindStats(battle->Stats());stats_bound=true;
            in.visuals.SynchronizeRoster();
            in.renderer.BindActorActivities([this](std::uint32_t){in.visuals.Render();});activities=true;
            in.bindConsoleActivity(in.visuals.Activities());console_bound=true;
            fled=std::make_unique<portable::ChapterCombatPlayerFled>(in.system,in.start,in.actors.Skills(),in.start.ManagerEvents(),battle->ActorEvents(),battle->Stats(),in.router);
            portable::ChapterCombatBattleFlowInputs flow_inputs{*battle,in.system,in.start,in.actors,in.skills,in.player_events,
                in.actor_effects,in.effects,in.router,in.random,in.formulas,in.database,in.data,
                [this](auto actor,auto source,auto,const auto& state){in.log<<"Combat AI state "<<actor<<' '<<source<<' '<<state.state<<'\n';},
                [this](auto id){in.log<<"Combat AI missing "<<id<<'\n';},
                [this](auto actor,auto,auto branch,auto,auto,auto){in.log<<"Combat AI action "<<actor<<' '<<branch<<'\n';},
                [this](auto actor,auto,auto event,auto target){in.log<<"Combat AI target "<<actor<<' '<<event<<' '<<target<<'\n';},
                in.inventory,fled.get()};
            flow=std::make_unique<portable::ChapterCombatBattleFlow>(std::move(flow_inputs));
            flow->BindDeath(death);in.stats.Subscribe();
            ready=std::make_unique<ChapterCombatPlayerReady>(in.start,in.system,in.actors.Skills(),in.actors.Motion(),battle->Joint(),in.router,
                [this](std::uint32_t token){if(!battle->Joint().OwnsActor(token))throw std::invalid_argument("foreign Combat Player ready payload");return battle->Joint().DecodeActor(token);},
                [this](std::uint32_t actor){flow->ProcessPlayerAi(actor);});
            in.start.BindSubstitution(this,[this](std::uint32_t actor){return Substitute(actor);});
            substitution_bound=true;
            fled->BindMonsterFled([this](std::uint32_t actor){flow->MonsterFled(actor);});
            battle->Attacks().BindPlayerFled([this](std::uint32_t actor){fled->Fled(actor);});
            in.actors.Skills().BindSkillEscape([this](std::uint32_t actor){battle->Attacks().EscapeWithSkill(actor);});
            skill_escape_bound=true;
            quick_end=std::make_unique<portable::ChapterCombatQuickEnd>(in.system,in.start,in.skills,in.actors.Skills(),in.queue,battle->DeathLifecycle(),in.router,*fled);
        }catch(...){Close();throw;}
    }
    bool Substitute(std::uint32_t actor){
        if(substituting)throw std::logic_error("Combat substitution reentered");
        if(!ready || !ready->ControlStarted())return false;
        auto* stage=in.start.StageEntry();if(!stage)throw std::logic_error("Combat substitution stage unavailable");
        const auto& staged=stage->PlayerStage();
        if(std::find(staged.begin(),staged.end(),actor)==staged.end())throw std::invalid_argument("Combat substitution actor outside stage");
        auto& roster=in.start.Roster();auto& manager=in.start.ManagerEvents();
        const auto selected=std::find_if(roster.Players().begin(),roster.Players().end(),[actor](const auto& p){return p.actor==actor;});
        if(selected==roster.Players().end() || selected->position>=3u)throw std::logic_error("Combat substitution slot unavailable");
        const auto candidate=std::find_if(roster.Players().begin(),roster.Players().end(),[&](const auto& p){
            return p.actor!=actor && p.position>=3u && manager.ActionState(p.actor)==0u && p.model->ActorState().current[77u]!=3u;
        });
        if(candidate==roster.Players().end())return false;
        const auto next=candidate->actor,slot=selected->position;
        auto oldLease=in.start.Registry().Retain(actor);auto nextLease=in.start.Registry().Retain(next);
        substituting=true;struct Guard{bool& value;~Guard(){value=false;}} guard{substituting};
        const auto state=manager.ActionState(actor);
        if((state==1u || state==2u || state==5u) && selected->model->ActorState().current[77u]!=3u)
            battle->ActorEvents().SetState(actor,0u,true);
        retirement.ReleaseConditionalActor(actor);
        in.actors.RetirePlayerStageMotion(actor);
        roster.MarkPlayerReserve(actor);
        in.start.InitializeReplacement(next,slot);
        in.visuals.SynchronizeRoster();
        if(const auto control=ready->ControlActor())manager.SetProgress(control,0.f);
        (void)in.router.Dispatch("stop_select_target",0u);
        (void)in.router.Dispatch("re_close_ui_control",0u);
        ready->ResetControl();
        const auto phase=in.system.ReadWord(in.system.Token()+508u);
        if(phase==4u || phase==5u)in.system.WriteWord(in.system.Token()+508u,2u);
        return true;
    }
    void CloseFlow(){
        if(quick_end){quick_end->Close();quick_end.reset();}
        if(skill_escape_bound){in.actors.Skills().UnbindSkillEscape();skill_escape_bound=false;}
        if(fled)battle->Attacks().UnbindPlayerFled();
        if(substitution_bound){in.start.UnbindSubstitution(this);substitution_bound=false;}
        ready.reset();
        if(flow){flow->Close();flow.reset();}
        if(fled){fled->Close();fled.reset();}
    }
    void ReleaseConsoleActivity(){if(!console_bound)return;in.resetConsoleAnimations();in.unbindConsoleActivity(in.visuals.Activities());console_bound=false;}
    void Close(){if(closed)return;CloseFlow();if(scale_bound){in.effects.UnbindScaleReceiver(this);scale_bound=false;}ReleaseConsoleActivity();if(battle)battle->Close();if(activities){in.renderer.UnbindActorActivities();activities=false;}battle.reset();closed=true;}
    ~Impl(){try{Close();}catch(...){std::terminate();}}
};
ChapterCombatLiveBattle::ChapterCombatLiveBattle(ChapterCombatLiveBattleInputs in):impl_(std::make_unique<Impl>(std::move(in))){}
ChapterCombatLiveBattle::~ChapterCombatLiveBattle()=default;
portable::ChapterCombatBattleSession& ChapterCombatLiveBattle::Battle()noexcept{return *impl_->battle;}
portable::ChapterCombatRosterRetirement& ChapterCombatLiveBattle::Retirement()noexcept{return impl_->retirement;}
ChapterCombatPlayerReady& ChapterCombatLiveBattle::PlayerReady()noexcept{return *impl_->ready;}
portable::ChapterCombatQuickEnd& ChapterCombatLiveBattle::QuickEnd()noexcept{return *impl_->quick_end;}
bool ChapterCombatLiveBattle::OwnsStuntRecord(std::uint32_t record)const{return impl_->flow && impl_->flow->Stunt().OwnsRecord(record);}
bool ChapterCombatLiveBattle::OwnsMagicRecord(std::uint32_t record)const{return impl_->flow && impl_->flow->Magic().OwnsRecord(record);}
bool ChapterCombatLiveBattle::OwnsPropertyRecord(std::uint32_t record)const{return impl_->flow && impl_->flow->Property() && impl_->flow->Property()->OwnsRecord(record); }
void ChapterCombatLiveBattle::SyncAttachments(){impl_->battle->SyncAttachments();}
void ChapterCombatLiveBattle::AdvanceActors(float dt){
    auto& battle = *impl_;
    const auto previous_monster_count = battle.in.start.Roster().Monsters().size();
    battle.flow->DrainSummons();
    if (battle.in.start.Roster().Monsters().size() != previous_monster_count) {
        battle.in.visuals.SynchronizeRoster();
    }
    battle.battle->AdvanceActors(dt);
}
void ChapterCombatLiveBattle::ReleaseConsoleActivity(){impl_->ReleaseConsoleActivity();}
void ChapterCombatLiveBattle::CloseFlow(){impl_->CloseFlow();}
void ChapterCombatLiveBattle::BindPrepare(std::function<void(std::uint32_t)> callback){
    impl_->flow->BindPrepare(std::move(callback));
}
void ChapterCombatLiveBattle::Close(){impl_->Close();}
}
