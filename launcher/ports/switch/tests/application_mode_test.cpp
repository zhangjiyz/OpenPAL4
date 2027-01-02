// Host-only libnx stand-ins. Exercise the same decision and dialog paths
// without linking against the Switch SDK or starting any graphics.
#include <initializer_list>
#include <stdexcept>
#include <string_view>

namespace {
void Check(bool condition) {
    if (!condition) throw std::runtime_error("Switch launcher mode check failed");
}
enum AppletType { AppletType_Application, AppletType_SystemApplet, AppletType_LibraryApplet,
                  AppletType_OverlayApplet, AppletType_SystemApplication };
AppletType type;
AppletType appletGetAppletType() { return type; }
struct ErrorApplicationConfig {};
constexpr bool R_SUCCEEDED(int result) { return result == 0; }
int created, shown, consoles, closed, createResult, showResult;
int errorApplicationCreate(ErrorApplicationConfig*, std::string_view prompt, std::string_view details) {
    ++created;
    Check(prompt.size() < 0x800 && details.size() < 0x800);
    Check(prompt.find("相册") != prompt.npos && prompt.find("按住 R") != prompt.npos &&
          prompt.find("hbmenu") != prompt.npos && details.find("Applet Mode") != details.npos);
    return createResult;
}
int errorApplicationShow(ErrorApplicationConfig*) { ++shown; return showResult; }
int* consoleInit(void*) { ++consoles; return &consoles; }
void consoleExit(void*) { ++closed; }
void consoleUpdate(void*) {}
struct PadState {};
constexpr int HidNpadStyleSet_NpadStandard = 0, HidNpadButton_B = 1, HidNpadButton_Plus = 2;
void padConfigureInput(int, int) {}
void padInitializeDefault(PadState*) {}
void padUpdate(PadState*) {}
int button;
int padGetButtonsDown(PadState*) { return button; }
int polls;
bool appletMainLoop() { return ++polls == 1; }
} // namespace

#include "../application_mode.h"

int main() {
    using pal4::switch_game::CheckLauncherMode;
    for (auto mode : {AppletType_Application, AppletType_SystemApplication}) {
        type = mode;
        Check(CheckLauncherMode());
    }
    Check(!created && !shown && !consoles);
    for (auto mode : {AppletType_LibraryApplet, AppletType_SystemApplet, AppletType_OverlayApplet}) {
        type = mode;
        Check(!CheckLauncherMode());
    }
    Check(created == 3 && shown == 3 && !consoles);
    type = AppletType_LibraryApplet;
    createResult = 1;
    button = HidNpadButton_B;
    Check(!CheckLauncherMode() && shown == 3 && polls == 1);
    polls = 0;
    createResult = 0;
    showResult = 1;
    button = HidNpadButton_Plus;
    Check(!CheckLauncherMode() && shown == 4 && polls == 1);
    Check(consoles == 2 && closed == 2);
}
