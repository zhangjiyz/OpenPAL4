#pragma once
#include "core/scene/world.h"
#include <functional>
#include <memory>
#include <string_view>

namespace pal4::portable {
struct ChapterHost;

// Native animation listeners dispatch by case-insensitive name. The shared
// fallback receives other animation messages as well; they are not JO events.
inline bool IsJumpDisplayResetMessage(std::string_view name) noexcept {
    return name.size() == 2 && (name[0] == 'J' || name[0] == 'j') &&
           (name[1] == 'O' || name[1] == 'o');
}

struct ChapterJumpAudio {
    // Shared field audio lease. Coordinates supplied to the backend are already Z-flipped.
    std::function<void(Point3,Point3,float)> field_listener;
    std::function<void(Point3)> listener;
    std::function<void(std::string_view,Point3,std::uint32_t,float,float)> spatial_sample;
};

class ChapterJump final {
public:
    explicit ChapterJump(ChapterHost&);
    ~ChapterJump();
    ChapterJump(const ChapterJump&)=delete;
    ChapterJump& operator=(const ChapterJump&)=delete;
    bool Advance(float elapsed);
    bool InFlight() const noexcept;
    void CancelCharge();
    void ResetPlayerToStart();
    void DrawPreview();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
