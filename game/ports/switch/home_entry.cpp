#include "launcher/ports/switch/launch_policy.h"
#include <switch.h>
#include <cstdio>
#include <unistd.h>

// The installed HOME forwarder has a fixed SD path. Keep this entry UI-free:
// both HOME and hbmenu must use the single, updatable copy of the player.
int main() {
    using pal4::switch_game::playerPath;
    if (envHasNextLoad() && access(playerPath, R_OK) == 0 &&
        R_SUCCEEDED(envSetNextLoad(playerPath, playerPath)))
        return 0;

    consoleInit(nullptr);
    std::printf("OpenPAL4: cannot open %s\n"
                "Install the full SD package or open PAL4 Vulkan from hbmenu.\n"
                "Press B to exit.\n", playerPath);
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad{};
    padInitializeDefault(&pad);
    while (appletMainLoop()) {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & (HidNpadButton_B | HidNpadButton_Plus))
            break;
        consoleUpdate(nullptr);
    }
    consoleExit(nullptr);
    return 1;
}
