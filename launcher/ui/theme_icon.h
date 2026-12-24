#pragma once
#include "home.h"
#include <algorithm>
#include <array>

namespace pal4::launcher::ui {
// The same 24-unit outlines are emitted for the Java and Python launchers.
// The native backends can use bounded scratch space without a heap allocation.
inline constexpr auto maxIconPoints = (std::max)(std::size(sunIcon), std::size(moonIcon)) / 2;

template <typename Draw>
constexpr void themeContours(int mode, Draw draw) {
    const auto path = themeIcon(mode);
    std::size_t start = 0;
    for (std::size_t i = 0; i < path.size(); i += 2) {
        if (path[i] < 0) {
            draw(path.subspan(start, i - start));
            start = i + 2;
        }
    }
    if (start < path.size())
        draw(path.subspan(start));
}
} // namespace pal4::launcher::ui
