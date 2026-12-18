#import <UIKit/UIKit.h>

#include "../apple/apple_player.h"
#include "ios_window.h"
#include "core/launcher/data_import.h"
#include <SDL_syswm.h>
#include <stdio.h>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using pal4::launcher::DataLocations;
__weak UIWindowScene *gameScene;

void WaitForActiveScene() {
    while (!gameScene || gameScene.activationState != UISceneActivationStateForegroundActive) {
        @autoreleasepool {
            [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
        }
    }
}

std::string PathKey(std::string_view component, bool fromDisk) {
    @autoreleasepool {
        NSString *text = [[NSString alloc] initWithBytes:component.data() length:component.size()
                                              encoding:NSUTF8StringEncoding];
        NSString *nfc = text.precomposedStringWithCanonicalMapping;
        if (!nfc || (!fromDisk && component != nfc.UTF8String)) return {};
        return nfc.lowercaseString.UTF8String;
    }
}

class IOSPlayerHost final : public pal4::sdl_game::ApplePlayerHost {
public:
    fs::path root;
    DataLocations locations;

    IOSPlayerHost() {
        NSURL *support = [NSFileManager.defaultManager URLForDirectory:NSApplicationSupportDirectory
            inDomain:NSUserDomainMask appropriateForURL:nil create:YES error:nil];
        if (!support) throw std::runtime_error("无法创建应用数据目录");
        root = fs::path(support.fileSystemRepresentation) / "OpenPAL4";
        fs::create_directories(root);
    }

    void PrepareResources() {
        // A self-contained build reads assets in place. Never point the
        // importer, save writes or backup settings at the signed bundle.
        const auto bundled = fs::path(NSBundle.mainBundle.resourcePath.fileSystemRepresentation) / "PAL4Data";
        locations = {bundled, root / "save", PathKey};
        if (pal4::launcher::DataReady(locations)) return;

        locations = {root / "resources", root / "save", PathKey, [](const fs::path& staged, const fs::path& dest) {
            if (renamex_np(staged.c_str(), dest.c_str(), RENAME_EXCL) != 0)
                throw std::runtime_error("无法安装资源，未覆盖已有文件。");
        }};
        fs::create_directories(locations.root);
        // Keep saves eligible for backup, but exclude the re-importable data.
        NSURL *data = [NSURL fileURLWithFileSystemRepresentation:locations.root.c_str()
                                                   isDirectory:YES relativeToURL:nil];
        [data setResourceValue:@YES forKey:NSURLIsExcludedFromBackupKey error:nil];
    }

    pal4::sdl_game::PlayerStartupDefaults Defaults() const override {
        return {locations.root / "gamedata", root / "logs", root, {}, 1280, 720};
    }
    fs::path ShaderPath(std::string_view name) const override {
        return fs::path(NSBundle.mainBundle.resourcePath.fileSystemRepresentation) / name;
    }
};
}

@interface PAL4SceneDelegate : UIResponder <UIWindowSceneDelegate>
@property(nonatomic, strong) UIWindow *window;
@end

@implementation PAL4SceneDelegate
- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)session
        options:(UISceneConnectionOptions *)options {
    gameScene = (UIWindowScene *)scene;
}
@end

namespace pal4::sdl_game {
void AttachIosWindow(SDL_Window* window) {
    SDL_SysWMinfo info{};
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(window, &info)) throw std::runtime_error(SDL_GetError());
    UIWindow *native = info.info.uikit.window;
    native.windowScene = gameScene;
    native.frame = gameScene.coordinateSpace.bounds;
    ((PAL4SceneDelegate *)gameScene.delegate).window = native;
    SDL_ShowWindow(window);
}

TouchInsets IosTouchInsets(SDL_Window* window) {
    SDL_SysWMinfo info{};
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(window, &info)) return {};
    // Both SDL_GetWindowSize and UIKit use points, even on Retina displays.
    const UIEdgeInsets safe = info.info.uikit.window.safeAreaInsets;
    return {float(safe.left), float(safe.right), float(safe.bottom)};
}

int RunPlayerHost(int, char**, RunPlayer run) {
    try {
        IOSPlayerHost host;
        WaitForActiveScene();
        host.PrepareResources();
        if (!ShowAppleLauncher(host.locations, (__bridge void *)gameScene)) return 0;
        WaitForActiveScene();
        // UIKit can append launch arguments. Use the private sandbox defaults.
        char name[] = "OpenPAL4";
        char *args[] = {name, nullptr};
        return RunAppleGame(1, args, host, run);
    } catch (const std::exception& error) {
        NSLog(@"OpenPAL4: %s", error.what());
        return 1;
    }
}
}
