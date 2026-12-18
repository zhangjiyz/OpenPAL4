#pragma once

#include <atomic>
#include <cstdint>

namespace pal4::portable {

struct PartyDebugActions {
    unsigned stats{};
    bool lock_health{}, no_chase{}, one_hit_kill{};
    std::int32_t money{};
};

// UI producer, simulation consumer. Sticky options survive a drain, but money
// is counted per tap even when multiple taps fall in a single slow frame.
class PartyDebugQueue {
    static constexpr unsigned health=8, chase=16, lethal=32;
    std::atomic<unsigned> flags_{}, money_{};
public:
    void Submit(int action) noexcept {
        switch(action){
        case 1: case 2: case 3: flags_.fetch_or(1u<<(action-1));break;
        case 4: flags_.fetch_or(health);break;
        case 5: flags_.fetch_and(~health);break;
        // 6 opens feedback and is handled directly by the platform.
        case 7: {
            unsigned pending=money_.load();
            while(pending<=2147483647u-1000u && !money_.compare_exchange_weak(pending,pending+1000u)){}
            break;
        }
        case 8: flags_.fetch_or(chase);break;
        case 9: flags_.fetch_and(~chase);break;
        case 10: flags_.fetch_or(lethal);break;
        case 11: flags_.fetch_and(~lethal);break;
        }
    }
    PartyDebugActions Take() noexcept {
        const auto bits=flags_.fetch_and(health|chase|lethal);
        return {bits&7u, bool(bits&health), bool(bits&chase), bool(bits&lethal),
                static_cast<std::int32_t>(money_.exchange(0))};
    }
    void Reset() noexcept {flags_.store(0);money_.store(0);}
};

} // namespace pal4::portable
