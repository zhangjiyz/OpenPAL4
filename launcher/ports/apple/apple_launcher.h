#pragma once
#include "launcher/core/import/data_import.h"

// The launcher does not include the game, SDL or the renderer. The game host
// prepares the previous session report and applies the selected UI settings.
namespace pal4::apple {
struct AppleGameSettings {
    bool active{}, fps{}, graph{}, debug{}, advance{}, speed{};
    bool mobileUi{}, combatTilt{};
    float position{}, height = .35f;
    int samples{};
    std::string version;
};
extern AppleGameSettings appleSettings;
void SavePanelSettings();
void SaveSceneSampleMask(unsigned mask);
launcher::DataLocations ResourceLocations(const std::filesystem::path& root,
                                          const std::filesystem::path& bundled = {});
bool PresentLauncher(const launcher::DataLocations&, void* scene);
}
