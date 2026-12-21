#pragma once
#include "core/characters/actor.h"
#include <functional>
#include <span>
#include <string_view>
namespace pal4::portable {
// Scene objects retain strict parsing; their rigid parts can depend on world ambient light.
enum class ActorDffGeometryPolicy { strict, effect_clump, scene_object };
// The callback provides decoded textures from the user's original resource package.
// Shadow loading preserves serialized samplers and binds palettes through the
// explicit main HAnim mapping. The shadow's own frame tree remains unchanged;
// CPU/GL skinning consume the borrowed main pose, never autonomous shadow clips.
Actor ReadOriginalActor(std::span<const std::uint8_t> dff,
                        const std::function<Texture(std::string_view)>& texture,
                        std::string_view diffuse_override={},
                        const std::function<Texture()>& override_texture={},
                        bool preserve_texture_sampler=false,
                        const Actor* skin_source=nullptr,
                        std::span<const std::uint32_t> source_hierarchy={},
                        ActorDffGeometryPolicy geometry_policy=ActorDffGeometryPolicy::strict);
// Narrow original-archive exceptions must explicitly decide whether a named
// missing material is accepted; the ordinary eight-argument API stays strict.
Actor ReadOriginalActor(std::span<const std::uint8_t> dff,
                        const std::function<Texture(std::string_view)>& texture,
                        std::string_view diffuse_override,
                        const std::function<Texture()>& override_texture,
                        bool preserve_texture_sampler,
                        const Actor* skin_source,
                        std::span<const std::uint32_t> source_hierarchy,
                        ActorDffGeometryPolicy geometry_policy,
                        const std::function<bool(std::string_view)>& absent_texture);
}
