#pragma once
#include <cstdint>
#include <cstdio>
#include <span>
#include <stdexcept>

namespace pal4::vulkan {
enum class OldTvSource { installedArchive, explicitProfile };

// The game selects OldTV by script ID, not by the contents of an FX file.
// Vulkan only runs the bundled translation; it never compiles archive bytes.
inline void CheckOldTvSource(std::span<const std::uint8_t> bytes,OldTvSource source) {
    if(bytes.size()==519u) {
        std::uint64_t hash=14695981039346656037ull;
        for(auto byte:bytes)hash=(hash^byte)*1099511628211ull;
        if(hash==0x71f719386e03242cull)return;
    }
    // Do not claim to support arbitrary profiles supplied via ConfigureOldTv.
    // A readable non-stock resource in 2d.cpk must not abort the story.
    if(source!=OldTvSource::installedArchive || bytes.empty())
        throw std::invalid_argument("unsupported original OldTV FX source profile");
    std::fprintf(stderr,"OldTV.fx differs from the original (%zu bytes); using bundled OldTV shader\n",bytes.size());
}
} // namespace pal4::vulkan
