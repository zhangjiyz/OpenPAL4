#pragma once

#include "core/characters/player_property_validator.h"
#include <cstdint>
#include <stdexcept>

namespace pal4::portable {

// Callbacks are synchronous. Exceptions leave already committed state intact.
class ICombatLiveStatEvents {
public:
    virtual ~ICombatLiveStatEvents() = default;
    virtual void MirrorCurrentStat4(std::int32_t requested) = 0;
    virtual void HealthStateChanged(std::int32_t previous, std::int32_t current) = 0;
    virtual void BecameAlive() = 0;
    virtual void CurrentStatChanged(std::uint32_t index, std::int32_t previous,
                                    std::int32_t requested) = 0;
};

// Owns the copied 0xf4-byte property prefix, not a combat roster or skill runtime.
class CombatLiveStats final {
public:
    explicit CombatLiveStats(PlayerPropertyState initial, ICombatLiveStatEvents& events);
    CombatLiveStats(PlayerPropertyState initial, ICombatLiveStatEvents& events, std::int32_t initial_health_state);
    [[nodiscard]] std::int32_t Stat(std::uint32_t index) const noexcept;
    [[nodiscard]] std::int32_t CurrentStat(std::uint32_t index) const noexcept;
    [[nodiscard]] std::int32_t HealthState() const noexcept { return health_state_; }
    std::int32_t SetHealthState(std::uint32_t value,bool player=false);
    [[nodiscard]] std::int32_t SetCurrentStat(std::uint32_t index, std::int32_t requested);
    [[nodiscard]] std::int32_t AddCurrentStat(std::uint32_t index, std::int32_t delta);
    // Debug invulnerability floor for a living player. Zero clears it; values
    // are capped to maximum HP and installing a floor never lowers current HP.
    void SetDebugHealthFloor(std::int32_t value);
    [[nodiscard]] const PlayerPropertyState& Properties() const noexcept { return properties_; }
    // Used by shared 531450 property sequence; no attribute events are sent.
    void CopyBase(const PlayerPropertyState& base) {
        properties_=base;
        if(test_health_lock_)WriteHealthRaw(properties_.words[58]);
    }
    void WriteHealthRaw(std::uint32_t value) { WriteCurrentRaw(7u,value); }
    void LockCurrentHealthForTest(std::int32_t value);
    void WriteCurrentRaw(std::uint32_t index,std::uint32_t value);
    void SetParameterRaw(std::uint32_t index,std::uint32_t value) { if(index>=8u) throw std::out_of_range("Combat parameter index"); properties_.words[1u+index]=value; }
    // Actor +392 stores the six signed elemental attack bonus words.
    void SetAttackBonusRaw(std::uint32_t index,std::uint32_t bits) {
        if(index>=6u)throw std::out_of_range("Combat attack bonus index");
        properties_.words[13u+index]=bits;
    }
    // Relative to the Actor +340 property prefix: attributes +376,
    // six attack reactions +416, six damage extractions +440, and
    // elemental/status immunities +484/+508 (including each NONE slot).
    static constexpr bool IsAttributeFloatWord(std::uint32_t word) noexcept {
        return (word>=9u && word<=12u) || (word>=19u && word<=30u) ||
               (word>=36u && word<=48u);
    }
    void SetAttributeFloatRaw(std::uint32_t word,std::uint32_t bits) {
        if(!IsAttributeFloatWord(word))
            throw std::out_of_range("Combat float attribute word");
        properties_.words[word]=bits;
    }
    void SetValidatedRaw(std::uint32_t index,std::uint32_t value);
    std::int32_t RefreshHealth();
private:
    void UpdateHealth();
    PlayerPropertyState properties_;
    ICombatLiveStatEvents& events_;
    std::int32_t health_state_{},test_health_lock_{},debug_health_floor_{};
};
}
