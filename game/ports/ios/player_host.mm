#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include "player_host.h"
#include "ios_window.h"
#include "core/launcher/data_import.h"
#include <SDL_syswm.h>
#include <stdio.h>
#include <fstream>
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

class IOSPlayerHost final : public pal4::sdl_game::PlayerHost {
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

    bool PrepareResources() {
        // A self-contained build reads assets in place. Never point the
        // importer, save writes or backup settings at the signed bundle.
        const auto bundled = fs::path(NSBundle.mainBundle.resourcePath.fileSystemRepresentation) / "PAL4Data";
        locations = {bundled, root / "save", PathKey};
        if (pal4::launcher::DataReady(locations)) return true;

        locations = {root / "resources", root / "save", PathKey, [](const fs::path& staged, const fs::path& dest) {
            if (renamex_np(staged.c_str(), dest.c_str(), RENAME_EXCL) != 0)
                throw std::runtime_error("无法安装资源，未覆盖已有文件。");
        }};
        fs::create_directories(locations.root);
        // Keep saves eligible for backup, but exclude the re-importable data.
        NSURL *data = [NSURL fileURLWithFileSystemRepresentation:locations.root.c_str()
                                                   isDirectory:YES relativeToURL:nil];
        [data setResourceValue:@YES forKey:NSURLIsExcludedFromBackupKey error:nil];
        return pal4::launcher::DataReady(locations);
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

@interface PAL4ImportController : UIViewController <UIDocumentPickerDelegate> {
    DataLocations _locations;
    UILabel *_message;
    UIButton *_choose;
    UIProgressView *_progress;
}
@property(nonatomic) BOOL ready;
- (instancetype)initWithLocations:(const DataLocations&)locations;
@end

@implementation PAL4ImportController
- (instancetype)initWithLocations:(const DataLocations&)locations {
    if ((self = [super init])) _locations = locations;
    return self;
}
- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = UIColor.systemBackgroundColor;
    UILabel *title = [UILabel new];
    title.text = @"OpenPAL4";
    title.font = [UIFont preferredFontForTextStyle:UIFontTextStyleTitle1];
    title.textAlignment = NSTextAlignmentCenter;
    _message = [UILabel new];
    _message.text = @"请选择含高清界面的 .pal4data 游戏资源包。导入时会跳过存档。";
    _message.numberOfLines = 0;
    _message.textAlignment = NSTextAlignmentCenter;
    _progress = [[UIProgressView alloc] initWithProgressViewStyle:UIProgressViewStyleDefault];
    _progress.hidden = YES;
    _choose = [UIButton buttonWithType:UIButtonTypeSystem];
    _choose.configuration = UIButtonConfiguration.filledButtonConfiguration;
    [_choose setTitle:@"选择游戏资源包" forState:UIControlStateNormal];
    [_choose addTarget:self action:@selector(choosePackage) forControlEvents:UIControlEventTouchUpInside];
    UIStackView *stack = [[UIStackView alloc] initWithArrangedSubviews:@[title, _message, _progress, _choose]];
    stack.axis = UILayoutConstraintAxisVertical;
    stack.spacing = 18;
    stack.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:stack];
    UILayoutGuide *safe = self.view.safeAreaLayoutGuide;
    [NSLayoutConstraint activateConstraints:@[
        [stack.centerXAnchor constraintEqualToAnchor:safe.centerXAnchor],
        [stack.centerYAnchor constraintEqualToAnchor:safe.centerYAnchor],
        [stack.widthAnchor constraintLessThanOrEqualToAnchor:safe.widthAnchor multiplier:0.85],
        [stack.widthAnchor constraintLessThanOrEqualToConstant:480]
    ]];
}
- (void)choosePackage {
    UIDocumentPickerViewController *picker = [[UIDocumentPickerViewController alloc]
        initForOpeningContentTypes:@[UTTypeData] asCopy:NO];
    picker.delegate = self;
    [self presentViewController:picker animated:YES completion:nil];
}
- (void)documentPicker:(UIDocumentPickerViewController *)controller didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls {
    NSURL *url = urls.firstObject;
    if (!url || ![url.pathExtension.lowercaseString isEqualToString:@"pal4data"]) {
        _message.text = @"请选择扩展名为 .pal4data 的游戏资源包。";
        return;
    }
    _choose.enabled = NO;
    _message.text = @"正在校验并导入资源…";
    _progress.progress = 0;
    _progress.hidden = NO;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        @autoreleasepool {
            const BOOL scoped = [url startAccessingSecurityScopedResource];
            NSFileCoordinator *coordinator = [[NSFileCoordinator alloc] initWithFilePresenter:nil];
            NSError *error = nil;
            __block NSString *failure = nil;
            [coordinator coordinateReadingItemAtURL:url options:0 error:&error byAccessor:^(NSURL *file) {
                try {
                    std::ifstream input(file.fileSystemRepresentation, std::ios::binary);
                    if (!input) throw std::runtime_error("无法打开资源包，请检查文件是否已下载。");
                    pal4::launcher::ImportDataPackage(self->_locations, input, false,
                        [self, last = -1](std::uint64_t done, std::uint64_t total) mutable {
                            const int percent = total ? int(100 * done / total) : 0;
                            if (percent != last) {
                                last = percent;
                                dispatch_async(dispatch_get_main_queue(), ^{
                                    self->_progress.progress = percent / 100.f;
                                });
                            }
                            return true;
                        });
                    if (!pal4::launcher::DataReady(self->_locations))
                        throw std::runtime_error("资源不完整，请检查原版数据和高清界面。");
                } catch (const std::exception& e) {
                    failure = [NSString stringWithUTF8String:e.what()] ?: @"导入失败，请重新选择资源包。";
                }
            }];
            if (scoped) [url stopAccessingSecurityScopedResource];
            dispatch_async(dispatch_get_main_queue(), ^{
                if (error || failure) {
                    self->_message.text = failure ?: error.localizedDescription;
                    self->_choose.enabled = YES;
                    self->_progress.hidden = YES;
                } else {
                    self.ready = YES;
                }
            });
        }
    });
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
        if (!host.PrepareResources()) {
            UIWindow *window = [[UIWindow alloc] initWithWindowScene:gameScene];
            ((PAL4SceneDelegate *)gameScene.delegate).window = window;
            PAL4ImportController *picker = [[PAL4ImportController alloc] initWithLocations:host.locations];
            window.rootViewController = picker;
            [window makeKeyAndVisible];
            // SDL_main is entered inside UIApplicationMain. Keep UIKit responsive
            // until the asynchronous import is finished and the app is active.
            while (!picker.ready) {
                @autoreleasepool {
                    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
                }
            }
            WaitForActiveScene();
            window.hidden = YES;
            window.rootViewController = nil;
        }
        // UIKit can append launch arguments. Use the private sandbox defaults.
        char name[] = "OpenPAL4";
        char *args[] = {name, nullptr};
        return run(1, args, host);
    } catch (const std::exception& error) {
        NSLog(@"OpenPAL4: %s", error.what());
        return 1;
    }
}
}
