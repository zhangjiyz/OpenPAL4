#pragma once
#include <chrono>
#include <cstdint>
#include <iosfwd>
#include <string>
#include <string_view>
#include <vector>

namespace pal4::portable {
// Publishes immutable phase receipts so the network worker can inspect a load
// without touching game objects or trying to open its active SD log file.
class LoadingDiagnostics final {
public:
#ifdef __APPLE__
    // Optional synchronous sink on the game thread. The view is valid only during the call.
    inline static thread_local void (*on_snapshot)(std::string_view) noexcept = nullptr;
#endif
    LoadingDiagnostics(std::string_view world,std::string_view scene,
                       std::uint64_t generation,std::ostream& trace);
    void Phase(std::string_view name);
    void Complete();
    void Fail(std::string_view message) noexcept;
private:
    using Clock=std::chrono::steady_clock;
    struct Receipt {std::string name;double milliseconds;};
    void FinishPhase(Clock::time_point);
    void Publish(std::string_view state,std::string_view error={});
    std::string world_,scene_,phase_;
    std::uint64_t generation_;
    std::ostream& trace_;
    Clock::time_point start_,phase_start_;
    std::vector<Receipt> phases_;
    bool finished_{};
};
}
