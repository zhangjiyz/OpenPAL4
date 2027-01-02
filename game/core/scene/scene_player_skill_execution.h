#pragma once
#include "core/session/game_manager_property_access.h"
#include "core/combat/combat_skill_system_owner.h"
#include "core/scene/scene_player_combat_source.h"
#include <cstdint>
#include <optional>

namespace pal4::portable {
class PlayerRoster;
class ScenePlayerSkillCollection;
struct EquipmentInstance;
// Check the full original field item chain without touching the shared RNG.
bool CanUseSceneRecovery(CombatSkillSystemOwner&,std::int32_t skill);
struct SceneRageCost { unsigned caster; std::int32_t amount; };
bool ApplySceneRecovery(CombatSkillSystemOwner&,PlayerRoster&,std::int32_t skill,
                        unsigned selected,bool whole_party,std::span<const EquipmentInstance>,
                        std::optional<SceneRageCost> rage={});
// Magic rows refer to an attached Skill. The field-use test is Skill.TYPE,
// not the icon category or Magic.TARGET.
bool CanUseSceneMagic(CombatSkillSystemOwner&,std::int32_t magic);
bool ApplySceneMagic(CombatSkillSystemOwner&,PlayerRoster&,std::int32_t magic,
                     unsigned caster,unsigned selected,std::span<const EquipmentInstance>);
// Implemented by the live Scene Player owner. The token is its registered
// script-facet identity and all operations refer to that same live player.
class IScenePlayerSkillPropertyHost {
public:
    virtual ~IScenePlayerSkillPropertyHost()=default;
    virtual std::uint32_t ScriptToken() const=0;
    virtual GameManagerPropertyState ReadProperties() const=0;
    virtual void WriteProperties(const GameManagerPropertyState&)=0;
};

class StagedScenePlayerSkillPropertyHost final : public IScenePlayerSkillPropertyHost {
public:
    StagedScenePlayerSkillPropertyHost(PlayerActorState& state,std::uint32_t token):state_(state),token_(token){}
    std::uint32_t ScriptToken() const override {return token_;}
    GameManagerPropertyState ReadProperties() const override;
    void WriteProperties(const GameManagerPropertyState&) override;
private:
    PlayerActorState& state_;
    std::uint32_t token_;
};

class ScenePlayerSkillPropertyHost final : public IScenePlayerSkillPropertyHost {
public:
    ScenePlayerSkillPropertyHost(PlayerRoster&,std::uint32_t index);
    std::uint32_t ScriptToken() const override;
    GameManagerPropertyState ReadProperties() const override;
    void WriteProperties(const GameManagerPropertyState&) override;
private:
    friend class ScenePlayerSkillCollection;
    std::vector<PlayerSkillContext>& Timed();
    std::vector<PlayerSkillContext>& Permanent();
    PlayerRoster& players_;std::uint32_t index_;
};

class ScenePlayerSkillExecution final : public ICombatSkillExecutionCallbacks {
public:
    ScenePlayerSkillExecution(CombatSkillSystemOwner&,IScenePlayerSkillPropertyHost&);
    ~ScenePlayerSkillExecution() override;
    ScenePlayerSkillExecution(const ScenePlayerSkillExecution&)=delete;
    ScenePlayerSkillExecution& operator=(const ScenePlayerSkillExecution&)=delete;
    void Process(std::uint32_t skill_record);
    // The collection must remain alive during each bound skill dispatch.
    void BindCollection(ScenePlayerSkillCollection& collection) {collection_=&collection;}
    [[nodiscard]] std::uint32_t Token() const {Check(token_);return token_;}
    void ActorEvent(std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t) override;
    void TargetEvent(std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t) override;
    void InvokeCallback(std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t) override;
private:
    void Check(std::uint32_t) const;
    CombatSkillSystemOwner& system_;IScenePlayerSkillPropertyHost& host_;std::uint32_t token_;
    ScenePlayerSkillCollection* collection_{};
};
}
