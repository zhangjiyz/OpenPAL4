#include "rmlui_combat_action_factory.h"
#include "rmlui_combat_role_state.h"
#include "rmlui_combat_sequence.h"
#include "rmlui_combat_main.h"
#include "rmlui_combat_activities.h"
#include "../../app/combat/live_battle.h"

#include "core/combat/battle_session.h"
#include "core/combat/system_owner.h"
#include "core/combat/stats_actors.h"
#include "core/combat/combat_action_controller.h"
#include "core/combat/combat_actor_action_events.h"
#include "core/combat/combat_actor_registry.h"
#include "core/combat/combat_joint_event_owner.h"
#include "core/combat/combat_player_state_events.h"
#include "core/combat/combat_property_chain.h"
#include "core/combat/combat_skill_execution.h"
#include "core/combat/combat_stage_entry.h"
#include "core/combat/combat_start_owner.h"
#include "core/combat/combat_target_command_owner.h"
#include "core/scripting/tutorial.h"
#include <stdexcept>
#include <utility>

namespace pal4::sdl_game {
namespace {
using Page=RmlCombatPages::Page;

struct StagedPages {
    RmlCombatPages& pages;
    portable::ChapterCombatSystemOwner& system;
    NativeScriptEventRouter& router;
    portable::CombatStartOwner& start;
    RmlCombatStagedPageOwners owners;
    portable::TutorialServices& tutorial;
    portable::UiReader reader;
    std::uint32_t mainConsole;
    RmlCombatActivities& activities;
    std::unique_ptr<RmlCombatMain> main;
    std::unique_ptr<portable::CombatActionController> controller;
    std::unique_ptr<RmlCombatRoleState> role;
    std::function<bool(std::string_view,std::uint32_t)> openSelector,enableCommand;
    std::function<void()> closeSelector;
    bool mainRequested{},actionRequested{},roleRequested{};

    void CloseMain() {
        if(!main)return;
        main->Close();
        main.reset();
    }

    void CloseRole() {
        if(!role)return;
        role->Close();
        role.reset();
    }
    void CloseAction() {
        if(!controller)return;
        controller->Close();
        controller.reset();
    }
    void CloseOwners() {
        CloseRole();
        CloseAction();
        CloseMain();
    }
    void Retire() {
        roleRequested=false;
        actionRequested=false;
        mainRequested=false;
        CloseOwners();
    }

    void CreateAction(portable::ChapterCombatBattleSession& battle,portable::CombatSkillExecution& skills) {
        if(controller)return;
        auto& view=pages.View(Page::action);
        for(const auto* control:{"BtnDefend","BtnStunt","BtnMagic","BtnArticle","BtnFlee"})
            view.SetEnabled(control,false);
        controller=std::make_unique<portable::CombatActionController>(router,start.Registry(),
            battle.Joint(),battle.Commands(),portable::CombatActionControllerBindings{
                [this](bool shown){
                    if(!shown && closeSelector)closeSelector();
                    pages.SetVisible(Page::action,shown);
                },
                [this](bool enabled){
                    auto& view=pages.View(Page::action);
                    view.SetEnabled("BtnAttack",enabled);
                    view.SetSelected("BtnAttack",enabled);
                },
                [this](unsigned index){(void)tutorial.ShowFromUi(index);},
                [this,&skills](std::uint32_t actor){
                    return system.ReadByte(system.Token()+516u)==0u &&
                        skills.Property(actor).CommandAvailability(0u)!=0;
                },
                [this,&battle](std::uint32_t key){
                    return system.ReadByte(system.Token()+516u)==0u &&
                        portable::HandleCombatActionTargetKey(battle.Targets(),system,battle.Joint(),key);
                },
                openSelector,enableCommand,
                [this](std::string_view control,bool enabled,bool selected){
                    auto& view=pages.View(Page::action);
                    view.SetEnabled(control,enabled);
                    view.SetSelected(control,selected);
                }});
    }
    void Publish() {
        if((!mainRequested && !roleRequested && !actionRequested) || !start.StageEntry())return;
        auto* battle=owners.battle();
        auto* live=owners.live();
        if(!battle || !live || &live->Battle()!=battle)return;
        try {Publish(*battle,owners.skills());}
        catch(...) {CloseOwners();throw;}
    }
    void Publish(portable::ChapterCombatBattleSession& battle,portable::CombatSkillExecution& skills) {
        if(mainRequested && !main) {
            auto next=std::make_unique<RmlCombatMain>(pages,activities.Manager(),mainConsole,system,start,
                battle,owners.live()->PlayerReady(),router);
            next->SetVisible(true);
            main=std::move(next);
        }
        if(roleRequested && !role) {
            auto& actions=battle.ActorEvents();
            auto& stats=battle.Stats();
            auto& joint=battle.Joint();
            auto next=std::make_unique<RmlCombatRoleState>(pages.View(Page::role),reader,mainConsole,
                start,skills,system,owners.timers,owners.party,router,stats,
                [&actions,&stats,&joint](std::uint32_t token){
                    if(actions.OwnsCurrentPayload(token))return actions.Actor(token);
                    if(stats.OwnsCurrentPayload(token))return stats.DecodeActorIdentity(token);
                    if(joint.OwnsActor(token))return joint.DecodeActor(token);
                    throw std::invalid_argument("foreign Combat Role actor payload");
                },[this](std::uint32_t token){
                    const auto& record=owners.playerEvents.Record(token);
                    return std::pair{record.actor,record.index};
                },owners.statusClick);
            next->SetVisible(true,mainConsole);
            // Stage entry can precede this deferred UI owner. Restore the
            // current display after SetVisible clears the role slots, just as
            // the original re_join_stage and combat_prepare events would.
            for(const auto actor:start.StageEntry()->PlayerStage()) {
                next->RefreshActor(actor);
                next->RefreshStatus(actor);
            }
            role=std::move(next);
        }
        if(actionRequested)CreateAction(battle,skills);
    }
};
}

std::unique_ptr<RmlCombatSession> CreateRmlCombatSessionWithAction(
    RmlChapterUi& ui,RmlCombatPages& pages,portable::ChapterCombatSystemOwner& system,
    NativeScriptEventRouter& router,portable::CombatStartOwner& start,
    RmlCombatStagedPageOwners owners,
    portable::TutorialServices& tutorial,const DialogManagerState& settings,
    portable::UiReader reader,RmlCombatSessionServices services) {
    constexpr auto action=static_cast<unsigned>(Page::action);
    constexpr auto role=static_cast<unsigned>(Page::role);
    constexpr auto mainIndex=static_cast<unsigned>(Page::main);
    for(unsigned i=0;i<services.pages.size();++i)
        if(i!=mainIndex && i!=action && i!=role && !services.pages[i])
            throw std::invalid_argument("Combat requires live Ending page services");
    if(!services.visibility || !services.key || services.pages[mainIndex] || services.pages[action] || services.pages[role] ||
       services.publishStagedPages || services.retireStagedPages)
        throw std::invalid_argument("Combat factory requires exclusive Action and Role bindings");
    if(!reader || !services.update || !services.activities || !owners.battle || !owners.live || !owners.skills || !owners.statusClick)
        throw std::invalid_argument("Combat sequence requires the original UI source and live frame update");
    auto binding=std::make_shared<StagedPages>(StagedPages{pages,system,router,start,std::move(owners),tutorial,
        reader,services.mainConsoleToken,*services.activities,{},{},{},
        services.open_selector,services.enable_command,services.close_selector});
    services.pages[mainIndex]=[binding](const auto& event){
        if(binding->main)(void)binding->main->Pointer(event);
    };
    services.pages[action]=[binding](const auto& event){
        if(binding->controller)(void)binding->controller->Pointer(event);
    };
    services.pages[role]=[binding](const auto& event){
        if(binding->role)(void)binding->role->Pointer(event);
    };
    services.visibility=[binding,next=std::move(services.visibility)](Page page,bool enable,std::uint32_t parent){
        if(page==Page::main) {
            binding->mainRequested=enable;
            if(enable){
                // The original Show exposes CombatMainWindow before the
                // staged actor owners exist; Show then finds its console and
                // requests Action and Role. Bind their live owners later.
                binding->pages.SetVisible(Page::main,true);
                binding->Publish();
            } else {
                binding->CloseMain();
                binding->pages.SetVisible(Page::main,false);
            }
            return;
        }
        if(page==Page::action) {
            binding->actionRequested=enable;
            if(enable)binding->Publish();
            else binding->CloseAction();
            return;
        }
        if(page==Page::role) {
            binding->roleRequested=enable;
            if(enable)binding->Publish();
            else binding->CloseRole();
            return;
        }
        next(page,enable,parent);
    };
    services.publishStagedPages=[binding]{binding->Publish();};
    services.retireStagedPages=[binding]{binding->Retire();};
    services.key=[binding,next=std::move(services.key)](std::uint32_t key){
        return (binding->controller && binding->controller->Key(key)) || next(key);
    };
    if(services.activities) {
        const auto main=static_cast<unsigned>(Page::main);
        if(services.activityKeys[main] || services.activityKeys[action])
            throw std::invalid_argument("Combat activity keys require exclusive Main and Action bindings");
        services.activityKeys[main]=[binding](std::uint32_t key){
            return binding->main && binding->main->Key(key);
        };
        services.activityKeys[action]=[binding](std::uint32_t key){
            return binding->controller && binding->controller->Key(key);
        };
    }
    auto& main=pages.View(Page::main);
    auto sequence=std::make_shared<RmlCombatSequence>(main,std::move(reader));
    services.update=[sequence,binding,&main,&start,&settings,next=std::move(services.update)](float elapsed){
        next(elapsed);
        if(main.Presented() && start.StageEntry())sequence->Refresh(start,settings);
#if defined(__ANDROID__) || defined(__APPLE__)
        if(binding->main && main.Presented()){
            std::uint32_t actor{};
            if(auto* battle=binding->owners.battle();battle && start.StageEntry()){
                const auto& targets=battle->Targets();
                if(targets.Active() && targets.CurrentTarget() && targets.IsValidTarget(targets.CurrentTarget()))
                    actor=targets.CurrentTarget();
            }
            binding->pages.ShowMonsterInfo(start.Registry(),actor);
        }
#endif
    };
    return std::make_unique<RmlCombatSession>(ui,pages,system,router,std::move(services));
}
}
