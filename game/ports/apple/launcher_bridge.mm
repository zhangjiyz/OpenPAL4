#import <Foundation/Foundation.h>
#include "apple_player.h"
#include "ui/rmlui/mobile_ui.h"
#include <exception>

namespace pal4::sdl_game {
void ApplePlayerHost::ReportSceneSampleMask(unsigned mask) {
    apple::SaveSceneSampleMask(mask);
}

bool ShowAppleLauncher(const launcher::DataLocations& locations, void* scene) {
    try {
        PrepareAppleReports(locations.saveDirectory.parent_path());
    } catch (const std::exception& error) {
        NSLog(@"OpenPAL4 reports: %s", error.what());
    }
    if (!apple::PresentLauncher(locations, scene)) return false;
    rmlui::SetMobileUiEnabled(appleSettings.mobileUi);
    return true;
}
}
