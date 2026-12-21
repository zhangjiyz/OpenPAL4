#pragma once
#include <cstdint>
#include <memory>
#include <functional>
namespace pal4 {class NativeScriptEventRouter;}
namespace pal4::portable {
class ChapterCombatSystemOwner;class CombatActorActionEvents;class CombatActorStateQueries;
class CombatActorTurnServices;class CombatStartOwner;class CombatSystemManagerEvents;
class ChapterCombatStatsActors;
// Supplies the live actor388 retirement, replacement, status and global
// monster progress owners used by the original death callback.
class ICombatDeathExitServices {
public:
    virtual ~ICombatDeathExitServices()=default;
    virtual std::int32_t Slot(std::uint32_t actor)=0;
    virtual std::int32_t ProgressEnabled(std::uint32_t actor)=0;
    virtual bool HasReviveStatus(std::uint32_t actor)=0;
    virtual void Retire(std::uint32_t actor)=0;
    virtual void InitializeReplacement(std::uint32_t actor,std::int32_t slot)=0;
    virtual void RecordMonsterProgress(std::uint32_t id)=0;
};
// Original 57B5E0 action-end outcome listener. All dependencies outlive it.
class CombatActionEndOwner final {
public:
    CombatActionEndOwner(ChapterCombatSystemOwner&,CombatStartOwner&,CombatActorActionEvents&,
        CombatActorStateQueries&,CombatActorTurnServices&,CombatSystemManagerEvents&,pal4::NativeScriptEventRouter&);
    ~CombatActionEndOwner();
    CombatActionEndOwner(const CombatActionEndOwner&)=delete;
    CombatActionEndOwner& operator=(const CombatActionEndOwner&)=delete;
    void BindDeath(ChapterCombatStatsActors&,ICombatDeathExitServices&);
    void MonsterFled(std::uint32_t actor);
    void BindPrepare(std::function<void(std::uint32_t)> callback);
    void Close();
private:struct Impl;std::unique_ptr<Impl> impl_;
};
}
