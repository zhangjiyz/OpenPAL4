#pragma once

#include "core/scripting/script_property_forwarders.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <span>

namespace pal4::portable {
class CombatActorRegistry;

// Owns the portable logical actor image and property nodes for one registered
// Combat model. The model itself remains owned by its enclosing Combat owner.
class CombatPropertyChainOwner final {
public:
    CombatPropertyChainOwner(CombatActorRegistry&, std::uint32_t actor_id);
    ~CombatPropertyChainOwner();
    CombatPropertyChainOwner(const CombatPropertyChainOwner&) = delete;
    CombatPropertyChainOwner& operator=(const CombatPropertyChainOwner&) = delete;

    [[nodiscard]] std::uint32_t ActorId() const noexcept;
    [[nodiscard]] std::uint32_t ActorImage() const noexcept;
    [[nodiscard]] std::uint32_t PropertyRoot() const;
    void RebuildBase();
    [[nodiscard]] std::uint32_t CreateStatus(std::uint32_t group,
                                             std::uint32_t variant);
    void ClearPrimaryStatuses();
    [[nodiscard]] bool HasOnlyBase() const;
    void DispatchBaseResetEvent(std::uint32_t group);
    void ResetStatusGroup(std::uint32_t group);
    [[nodiscard]] std::uint32_t QueryStatus(std::uint32_t index) const;
    [[nodiscard]] bool AllowsAction(std::int32_t action) const;
    [[nodiscard]] bool AllowsCommand(std::int32_t command,
                                     std::int32_t mode) const;
    [[nodiscard]] bool AllowsNormalAttack() const;
    [[nodiscard]] std::uint8_t CommandAvailability(std::uint32_t command) const;
    void BroadcastTurn();
    [[nodiscard]] bool AllowsDamage(std::int32_t action) const;
    [[nodiscard]] std::int32_t PropertyCount() const;
    [[nodiscard]] std::uint32_t Query236() const;
    [[nodiscard]] std::uint32_t Query244() const;
    [[nodiscard]] std::uint32_t SetPrimaryStatus(
        std::uint32_t value,
        const std::function<void(std::uint32_t)>& cleanup,
        const std::function<void(std::uint32_t, std::uint32_t)>& notify = {});
    std::uint32_t SetSecondaryStatus(std::uint32_t value,
        const std::function<void(std::uint32_t)>& cleanup,
        const std::function<void(std::uint32_t,std::uint32_t)>& notify);
    // Only for direct attack hits. Resource drains, scripts and recoil use SetCurrentStat.
    std::int32_t AddAttackHealth(std::uint32_t attacker,std::int64_t delta);
    std::int32_t SetCurrentStat(std::uint32_t index,std::int32_t value);
    [[nodiscard]] std::uint32_t Query252() const;
    [[nodiscard]] std::uint32_t Query268() const;
    [[nodiscard]] std::uint32_t QueryStat(std::uint32_t index) const;
    [[nodiscard]] std::uint32_t QueryCurrentStat(std::uint32_t index) const;
    [[nodiscard]] double QueryAttackFactor(std::uint32_t index) const;
    [[nodiscard]] std::uint32_t QueryAiType() const;
    [[nodiscard]] std::uint32_t QueryActionState() const;

    [[nodiscard]] ScriptForwardResult Forward28(
        std::uint32_t actor_id, std::span<const std::uint32_t> arguments);
    [[nodiscard]] ScriptForwardResult Forward32(
        std::uint32_t actor_id, std::span<const std::uint32_t> arguments);
    [[nodiscard]] ScriptForwardResult Forward36(std::uint32_t actor_id, std::span<const std::uint32_t> arguments,
        const std::function<void()>& immunity = {});
    [[nodiscard]] ScriptForwardResult Forward44(std::uint32_t actor_id, std::span<const std::uint32_t> arguments);
    [[nodiscard]] ScriptForwardResult Forward48(std::uint32_t actor_id, std::span<const std::uint32_t> arguments);
    [[nodiscard]] ScriptForwardResult Forward76(std::uint32_t actor_id, std::span<const std::uint32_t> arguments);
    [[nodiscard]] ScriptForwardResult Forward40(std::uint32_t actor_id, std::span<const std::uint32_t> arguments,
        const std::function<void()>& immunity = {});
    [[nodiscard]] ScriptForwardResult Forward68(std::uint32_t actor_id, std::span<const std::uint32_t> arguments);
    [[nodiscard]] ScriptForwardResult Forward72(std::uint32_t actor_id, std::span<const std::uint32_t> arguments);
    [[nodiscard]] ScriptForwardResult Forward80(std::uint32_t actor_id, std::span<const std::uint32_t> arguments);
    [[nodiscard]] ScriptForwardResult Forward84(std::uint32_t actor_id, std::span<const std::uint32_t> arguments);
    [[nodiscard]] ScriptForwardResult Forward52(std::uint32_t actor_id, std::span<const std::uint32_t> arguments);
    [[nodiscard]] ScriptForwardResult Forward56(std::uint32_t actor_id, std::span<const std::uint32_t> arguments);
    [[nodiscard]] ScriptForwardResult Forward64(std::uint32_t actor_id, std::span<const std::uint32_t> arguments);
    [[nodiscard]] ScriptForwardResult Forward88(std::uint32_t actor_id, std::span<const std::uint32_t> arguments);
    [[nodiscard]] ScriptForwardResult Forward104(
        std::uint32_t actor_id, std::span<const std::uint32_t> arguments);
    [[nodiscard]] ScriptForwardResult Forward108(
        std::uint32_t actor_id, std::span<const std::uint32_t> arguments);
    [[nodiscard]] ScriptForwardResult Forward96(
        std::uint32_t actor_id, std::span<const std::uint32_t> arguments);
    [[nodiscard]] ScriptForwardResult Forward100(
        std::uint32_t actor_id, std::span<const std::uint32_t> arguments);
    [[nodiscard]] ScriptForwardResult Forward60(
        std::uint32_t actor_id, std::span<const std::uint32_t> arguments);

    // Event tokens are the 1000+basic-schema-index and
    // 2000+script-binding-index values stored in the original event image.
    [[nodiscard]] float ReadEventAttribute(std::uint32_t actor_id,
                                           std::uint32_t game_token) const;
    [[nodiscard]] std::int32_t WriteEventAttribute(
        std::uint32_t actor_id, std::uint32_t binding_token,
        std::uint32_t value_bits,
        const std::function<void(std::uint32_t)>& conditional_cleanup = {},
        const std::function<void(std::uint32_t,std::int32_t,std::int32_t)>& parameter_notify = {},
        const std::function<void(std::uint32_t,std::int32_t,std::int32_t)>& state_notify = {});
    [[nodiscard]] std::uint32_t ReadActorStateWord(
        std::uint32_t actor_id, std::uint32_t index) const;
    void WriteActorStateWord(std::uint32_t actor_id, std::uint32_t index,
                             std::uint32_t value_bits);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
