#pragma once

#include <string_view>

namespace pal4::vulkan {
// A driver-specific workaround, not a general Maleoon or Huawei policy.
inline constexpr bool AllowParticleInstances(bool android, std::string_view model,
                                             std::string_view renderer) noexcept {
    if (!android || renderer != "Maleoon 910") return true;
    constexpr std::string_view brand = "HUAWEI ";
    if (model.starts_with(brand)) model.remove_prefix(brand.size());
    return model != "HBP-AL00" && model != "ALN-AL00";
}
}
