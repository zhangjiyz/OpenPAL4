#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <source_location>
namespace pal4 {class IActorManagerCombatMotionRuntime;class IActorManagerPlayerSceneRuntime;}
namespace pal4::portable {
class CombatActorRegistry;class CombatSkillExecution;class CombatStageEntry;class ICombatSchedulingContext;
// Owns logical actor images and the original motion pending bytes for a session.
class CombatActorStartMotion final {
public:
    CombatActorStartMotion(CombatActorRegistry&,CombatSkillExecution&,ICombatSchedulingContext&);
    ~CombatActorStartMotion();
    void Bind(std::uint32_t actor,std::uint32_t slot,CombatStageEntry&);
    void Retire(std::uint32_t actor);
    void Update(std::uint32_t actor,std::uint32_t flags,std::source_location caller=std::source_location::current());
    std::uint32_t ActorImage(std::uint32_t actor,std::source_location caller=std::source_location::current()) const;
    // Stable identity for every registered actor, including an unplaced reserve.
    std::uint32_t RegisteredImage(std::uint32_t actor) const;
    [[nodiscard]] std::array<float,3> FormationPosition(std::uint32_t actor,std::source_location caller=std::source_location::current()) const;
    pal4::IActorManagerCombatMotionRuntime& MonsterRuntime();
    pal4::IActorManagerPlayerSceneRuntime& PlayerRuntime();
private: struct Impl;std::unique_ptr<Impl> impl_;
};
}
