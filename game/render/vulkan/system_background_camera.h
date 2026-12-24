#pragma once
#include "core/objects/collection_camera_bootstrap.h"
#include "core/objects/game_camera.h"
#include <bit>
#include <cstdint>

namespace pal4::vulkan {
// BJ and its preview actors share the centered 800x600 RmlUi design area.
class SystemBackgroundCamera final {
public:
    explicit SystemBackgroundCamera(const portable::Scene& world) {
        using C=pal4::CollectionCameraBootstrap;
        camera_.SetCollision(false);
        camera_.SetParameters(0,{std::bit_cast<float>(C::kLookAtBits[0]),std::bit_cast<float>(C::kLookAtBits[1]),std::bit_cast<float>(C::kLookAtBits[2])},
            {std::bit_cast<float>(C::kFirstAngleBits),std::bit_cast<float>(C::kSecondAngleBits),0},std::bit_cast<float>(C::kDistanceBits));
        camera_.Update(0,world);
    }
    portable::RenderCamera RenderPose(std::uint32_t width,std::uint32_t height) const {
        return camera_.RenderPose(float(width)/height,0,portable::GameCameraFit::preserve_vertical_widescreen);
    }
private:
    portable::GameCameraSystem camera_{{5.f,45000.f,.5f}};
};
}
