#include "vulkan_title_settings_platform.h"

namespace pal4::sdl_game {
namespace {
class AndroidTitleSettings final : public VulkanTitleSettingsPlatform {
public:
    explicit AndroidTitleSettings(bool vsync) : vsync_(vsync) {}
    bool SystemOwnsDisplay() const noexcept override { return true; }
    bool Vsync() const noexcept override { return vsync_; }
    std::string ControllerDescription() const override {
#ifdef PAL4_IOS
        return "iOS 系统管理";
#else
        return "Android 系统管理";
#endif
    }
    portable::PlayerDisplaySettings Current() const override { return {}; }
    std::vector<portable::PlayerMonitor> Monitors() const override { return {}; }
    std::vector<portable::PlayerDisplayMode> Modes(std::string_view) const override { return {}; }
    std::string Restore() override { return {}; }
    std::optional<portable::PlayerDisplaySettings> Apply(const portable::PlayerDisplaySettings&) override { return {}; }
private:
    bool vsync_;
};
}
std::unique_ptr<VulkanTitleSettingsPlatform> CreateVulkanTitleSettingsPlatform(
    SDL_Window*, const std::filesystem::path&, VulkanTitleDisplayStartup startup, VulkanTitleDisplayHooks) {
    return std::make_unique<AndroidTitleSettings>(!startup.uncapped);
}
}
