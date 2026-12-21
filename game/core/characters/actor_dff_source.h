#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
namespace pal4::portable {
struct Texture;
struct ActorDffTexture {
    // TextureStreamRead returned null for this original material; no GPU
    // texture exists, but the original name and mask remain validated.
    static constexpr std::uint32_t MissingTexture = ~std::uint32_t{0};
    std::string name;std::uint32_t texture{};std::string mask;
};
// Original CPK member retained in memory. Texture indices refer to Actor::mesh;
// hierarchy entries map original Skin indices to the shared sampled frame space.
// Copies of an actor share these immutable bytes, never a platform resource.
struct ActorDffSource {
    std::vector<std::uint8_t> bytes;
    std::vector<std::uint32_t> hierarchy;
    std::vector<ActorDffTexture> textures;
    // Original Skin plugin membership in geometry order. The draw palette also
    // contains entries for rigid frames, so it cannot answer this question.
    std::vector<bool> geometry_skinned;
    // Optional per-variant .eff binding; never modify the diffuse texture.
    std::shared_ptr<const Texture> environment;
    float environment_coefficient{};
    bool scene_object{};
};
}
