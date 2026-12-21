#pragma once
#include "core/combat/combat_ai_actions.h"
#include "core/combat/combat_ai_decision.h"
#include <functional>
#include <memory>

namespace pal4 {class NativeScriptEventRouter;class RandomNumberGenerator;}
namespace pal4::portable {
class ChapterCombatBattleSession;class ChapterCombatSystemOwner;class CombatStartOwner;
class CombatActorStartFactory;class CombatSkillSystemOwner;class CombatPlayerStateEvents;
class CombatActorEffectOwner;class EffectPlayback;class CombatFormulaCatalog;
struct OriginalDatabaseCatalogs;struct OriginalCombatData;
class ICombatDeathExitServices;class CombatMagicActions;class CombatStuntActions;class CombatPropertyActions;
class ICombatQuickEndFled;

struct ChapterCombatBattleFlowInputs {
    ChapterCombatBattleSession& battle;ChapterCombatSystemOwner& system;
    CombatStartOwner& start;CombatActorStartFactory& factory;CombatSkillSystemOwner& skills;
    CombatPlayerStateEvents& player_events;CombatActorEffectOwner& actor_effects;EffectPlayback& effects;
    pal4::NativeScriptEventRouter& router;pal4::RandomNumberGenerator& random;
    const CombatFormulaCatalog& formulas;const OriginalDatabaseCatalogs& database;const OriginalCombatData& data;
    CombatAiDecisionOwner::Log decision_log;CombatAiDecisionOwner::Missing missing_log;
    CombatAiActions::ActionLog action_log;CombatAiActions::TargetLog target_log;
    Inventory* inventory{};
    ICombatQuickEndFled* player_fled{};
};

// Owns the natural Monster AI and turn/end event graph. The UI owns Player
// ready/command handling. Close before retiring the borrowed battle session.
class ChapterCombatBattleFlow final {
public:
    explicit ChapterCombatBattleFlow(ChapterCombatBattleFlowInputs);
    ~ChapterCombatBattleFlow();
    ChapterCombatBattleFlow(const ChapterCombatBattleFlow&)=delete;
    ChapterCombatBattleFlow& operator=(const ChapterCombatBattleFlow&)=delete;
    void BindDeath(ICombatDeathExitServices&);
    void MonsterFled(std::uint32_t actor);
    void ProcessPlayerAi(std::uint32_t);
    CombatMagicActions& Magic();
    CombatStuntActions& Stunt();
    CombatPropertyActions* Property() noexcept;
    void DrainSummons();
    void BindPrepare(std::function<void(std::uint32_t)> callback);
    void Close();
private:struct Impl;std::unique_ptr<Impl> impl_;
};
}
