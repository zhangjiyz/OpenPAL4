#pragma once
#include <atomic>
#include <cstdint>

namespace pal4::android {
// SurfaceView layout, not the physical display or the previous swapchain.
// A resize arrives on the UI thread. Publish both axes in one snapshot.
class SurfaceSize {
    std::atomic<std::uint64_t> extent_{};
public:
    void Set(int w,int h) noexcept {
        extent_.store(w>0 && h>0 ? (std::uint64_t(w)<<32)|std::uint32_t(h) : 0,
                      std::memory_order_relaxed);
    }
    bool Read(int& w,int& h)const noexcept {
        const auto value=extent_.load(std::memory_order_relaxed);
        if(!value)return false;
        w=int(value>>32);
        h=int(std::uint32_t(value));
        return true;
    }
};
inline SurfaceSize surfaceSize;
}
