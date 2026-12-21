#pragma once
#include <atomic>
#include <cstdint>
#include <optional>

namespace pal4::android {
// Single game-thread consumer; UI-thread callbacks can arrive after close.
// A session owns at most one pending step. Low bits never encode a confirm.
class CombatTiltMailbox {
    std::atomic<std::uint64_t> state_{};
    std::uint64_t next_{4};
    static constexpr std::uint64_t mask=3;
public:
    std::optional<std::uint64_t> SetActive(bool active) noexcept {
        if((state_.load()!=0)==active)return {};
        const auto session=active?next_:0;
        if(active)next_+=4;
        state_.store(session);
        return session;
    }
    void Submit(std::uint64_t session,int direction) noexcept {
        if(!session || (session&mask) || direction < -1 || direction > 1)return;
        auto current=state_.load();
        if((current&~mask)!=session || (direction && (current&mask)))return;
        state_.compare_exchange_strong(current,session | (direction<0?1u:direction>0?2u:0u));
    }
    int Take() noexcept {
        auto current=state_.load();
        const auto step=current&mask;
        if(!step || !state_.compare_exchange_strong(current,current&~mask))return 0;
        return step==1?-1:1;
    }
};
}
