#pragma once

#include <chrono>
#include <cstdint>
#include <thread>

namespace pal4::vulkan {

// Only the swapchain present is paced. GPU work can run while we sleep;
// frame simulation, offscreen passes and the display's own sync stay independent.
class PresentationPacer {
    using Clock = std::chrono::steady_clock;
    Clock::time_point next_{};
    Clock::duration period_{};

public:
    constexpr explicit PresentationPacer(std::uint32_t fps = 0) noexcept
        : period_(fps ? std::chrono::duration_cast<Clock::duration>(std::chrono::seconds(1)) / fps
                      : Clock::duration::zero()) {}

    constexpr Clock::time_point Deadline(Clock::time_point now) noexcept {
        // Stay on the absolute schedule across ordinary sleep jitter. If the
        // frame was late (e.g. after resume), never accumulate a catch-up burst.
        const auto deadline = next_ > now ? next_ : now;
        next_ = deadline + period_;
        return deadline;
    }

    void Wait() {
        if (period_ == Clock::duration::zero()) return;
        const auto now = Clock::now();
        const auto deadline = Deadline(now);
        if (deadline > now) std::this_thread::sleep_until(deadline);
    }
};

} // namespace pal4::vulkan
