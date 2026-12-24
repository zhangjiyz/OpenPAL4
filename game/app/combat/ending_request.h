#pragma once

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <utility>

namespace pal4 {

// Window input (544DB0) and the timed CloseSystem task (549420) can
// finish the same result before the host unwinds dispatch and leaves Combat.
class CombatEndingRequest final {
public:
    void Request(std::uint32_t result) {
        if (pending_ && *pending_ != result)
            throw std::logic_error("conflicting Combat Ending results");
        pending_ = result;
    }
    [[nodiscard]] bool Pending() const noexcept { return pending_.has_value(); }
    [[nodiscard]] std::optional<std::uint32_t> Take() noexcept {
        return std::exchange(pending_, std::nullopt);
    }
private:
    std::optional<std::uint32_t> pending_;
};

}  // namespace pal4
