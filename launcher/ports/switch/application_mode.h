#pragma once

#include <cstdio>
#ifdef __SWITCH__
#include <switch.h>
#endif

namespace pal4::switch_game {

// Before RomFS, networking, launcher graphics or any next-load request.
// Closing the explanation never grants permission to continue in applet mode.
inline bool CheckLauncherMode() {
    const auto type = appletGetAppletType();
    if (type == AppletType_Application || type == AppletType_SystemApplication)
        return true;

    ErrorApplicationConfig message{};
    if (R_SUCCEEDED(errorApplicationCreate(&message,
            "相册小程序模式内存不足，无法启动 OpenPAL4。\n"
            "请回到 HOME，按住 R 启动任一已安装的游戏，直到进入 hbmenu 再松开 R，然后打开 OpenPAL4。",
            "请使用完整内存模式，不要从相册进入。\n"
            "1. 返回 HOME，按住右肩键 R，启动一款已安装的游戏。\n"
            "2. 选择用户时继续按住 R，进入 hbmenu 后再松开。\n"
            "3. 确认没有 Applet Mode 标记，再打开 OpenPAL4。")) &&
        R_SUCCEEDED(errorApplicationShow(&message)))
        return false;

    // Some environments cannot open a second applet. libnx's built-in
    // console only has a Latin font; don't depend on the game's font assets.
    if (!consoleInit(nullptr)) return false;
    std::puts("OpenPAL4 needs full memory. Do not use Album.\n"
              "From HOME, hold R while launching an installed game.\n"
              "Keep holding R until hbmenu opens, then start OpenPAL4.\n"
              "Press B or + to exit.");
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad{};
    padInitializeDefault(&pad);
    while (appletMainLoop()) {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & (HidNpadButton_B | HidNpadButton_Plus)) break;
        consoleUpdate(nullptr);
    }
    consoleExit(nullptr);
    return false;
}

} // namespace pal4::switch_game
