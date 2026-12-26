#pragma once
#include "media/audio/sound_3d.h"
#include <array>
#include <functional>
#include <memory>

namespace pal4::portable {
// The caller selects an OpenAL distance model explicitly. This is platform
// behavior, not a claim about the original Miles provider's rolloff.
enum class OpenAlDistanceModel { none, inverse_clamped, linear_clamped, exponent_clamped };
struct OpenAlLoopbackFormat { int sample_rate; int channels; };
class OpenAlSound3d final {
public:
    using Result=std::function<void(std::uint64_t,std::uint32_t,std::string_view)>;
    explicit OpenAlSound3d(OpenAlDistanceModel model,Result result);
    OpenAlSound3d(OpenAlDistanceModel model,Result result,OpenAlLoopbackFormat format);
    ~OpenAlSound3d();
    OpenAlSound3d(const OpenAlSound3d&)=delete;
    OpenAlSound3d& operator=(const OpenAlSound3d&)=delete;
    // Positions and orientation are already in OpenAL's coordinate system.
    void SetListener(const std::array<float,3>& position,const std::array<float,3>& forward,
                     const std::array<float,3>& up,float gain=1.f);
    void SetListenerPosition(const std::array<float,3>& position);
    void Execute(const Sound3dCommand& command);
    void Poll();
    // Called by the output callback only while the loopback owner is alive.
    void RenderLoopback(std::int16_t* output,int frames) noexcept;
private:
    struct Impl;std::unique_ptr<Impl> impl_;
};
}
