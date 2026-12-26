#pragma once
#include "core/characters/player_display_settings.h"
#include "render/vulkan/render_preferences.h"
#include <functional>
#include <string>
#include <vector>

namespace pal4::portable {struct ChapterHost;}
namespace pal4::sdl_game {
// Adapts the shared settings draft to the SDL game's live, persisted owners.
// Audio callback applies both normalized mixer levels to all live channels.
class VulkanPlayerOptions final {
public:
    using ApplyAudio = std::function<void(float music,float sound)>;
    // Distance applies live; FPS and filtering apply at startup. Hide rows without a save owner.
    void ConfigureRendering(vulkan::RenderPreferences,std::function<void(vulkan::RenderPreferences)> save);
    void ConfigureVirtualPad(bool force,std::function<void(bool)> save);
    bool ForceVirtualPad() const noexcept { return force_virtual_pad_; }
    explicit VulkanPlayerOptions(portable::ChapterHost&,ApplyAudio audio={},std::string controller_backend={});
    std::vector<portable::PlayerSettingOption> Read() const;
    void Apply(const std::vector<portable::PlayerSettingOption>&);
private:
    portable::ChapterHost& host_;
    ApplyAudio audio_;
    vulkan::RenderPreferences rendering_;
    std::function<void(vulkan::RenderPreferences)> save_rendering_;
    bool force_virtual_pad_{};
    std::function<void(bool)> save_virtual_pad_;
    std::string controller_backend_;
};
}
