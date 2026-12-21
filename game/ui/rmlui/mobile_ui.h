#pragma once
#include <atomic>

namespace pal4::rmlui {
// The platform chooses this once before the UI host and its font cache start.
// Both desktop and unattended parity runs keep the original presentation.
namespace detail { inline std::atomic_bool mobileUiEnabled{false}; }
inline bool MobileUiEnabled() noexcept {
    return detail::mobileUiEnabled.load(std::memory_order_relaxed);
}
inline void SetMobileUiEnabled(bool enabled) noexcept {
    detail::mobileUiEnabled.store(enabled,std::memory_order_relaxed);
}
}
