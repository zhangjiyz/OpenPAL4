#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include "core/launcher/data_import.h"
#include <atomic>
#include <chrono>
#include <fstream>
#include <future>
#include <stdexcept>

namespace pal4::sdl_game {
namespace {
namespace fs = std::filesystem;

std::string PathKey(std::string_view component, bool fromDisk) {
    @autoreleasepool {
        NSString *text = [[NSString alloc] initWithBytes:component.data() length:component.size()
                                              encoding:NSUTF8StringEncoding];
        NSString *nfc = text.precomposedStringWithCanonicalMapping;
        if (!nfc || (!fromDisk && component != nfc.UTF8String)) return {};
        return nfc.lowercaseString.UTF8String;
    }
}

void Import(const launcher::DataLocations& locations, const fs::path& package) {
    NSPanel *panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 400, 64)
                                               styleMask:NSWindowStyleMaskTitled
                                                 backing:NSBackingStoreBuffered defer:NO];
    panel.title = @"OpenPAL4 · 正在校验并导入资源…";
    NSProgressIndicator *bar = [[NSProgressIndicator alloc] initWithFrame:NSMakeRect(20, 22, 360, 20)];
    bar.indeterminate = NO;
    bar.maxValue = 100;
    [panel.contentView addSubview:bar];
    [panel center];

    std::atomic<int> percent{0};
    auto worker = std::async(std::launch::async, [&] {
        @autoreleasepool {
            std::ifstream input(package, std::ios::binary);
            if (!input) throw std::runtime_error("无法打开资源包，请检查文件是否可读。");
            launcher::ImportDataPackage(locations, input, false, [&](std::uint64_t done, std::uint64_t total) {
                percent = total ? int(100 * done / total) : 0;
                return true;
            });
            if (!launcher::DataReady(locations)) throw std::runtime_error("缺少必要资源，请选择含高清界面的完整资源包。");
        }
    });

    // SDL's event loop hasn't started yet. Service AppKit while the importer runs.
    NSModalSession session = [NSApp beginModalSessionForWindow:panel];
    while (worker.wait_for(std::chrono::milliseconds(30)) != std::future_status::ready) {
        @autoreleasepool {
            [NSApp runModalSession:session];
            bar.doubleValue = percent.load();
        }
    }
    [NSApp endModalSession:session];
    [panel orderOut:nil];
    worker.get();
}
}

bool PrepareMacResources(const fs::path& root) {
    @autoreleasepool {
        const launcher::DataLocations locations{root / "resources", root / "save", PathKey,
            [](const fs::path& staged, const fs::path& dest) {
                if (renamex_np(staged.c_str(), dest.c_str(), RENAME_EXCL) != 0)
                    throw std::runtime_error("无法安装资源，未覆盖已有文件。");
            }};
        if (launcher::DataReady(locations)) return true;

        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        [NSApp finishLaunching];
        [NSApp activate];
        for (;;) {
            @autoreleasepool {
                NSOpenPanel *picker = [NSOpenPanel openPanel];
                picker.title = @"OpenPAL4";
                picker.message = @"请选择含高清界面的 .pal4data 游戏资源包。导入时会跳过包内存档。";
                picker.prompt = @"导入";
                picker.allowedContentTypes = @[[UTType typeWithFilenameExtension:@"pal4data"]];
                if ([picker runModal] != NSModalResponseOK) return false;
                try {
                    Import(locations, picker.URL.fileSystemRepresentation);
                    return true;
                } catch (const std::exception& error) {
                    NSAlert *alert = [[NSAlert alloc] init];
                    alert.messageText = @"资源导入失败";
                    alert.informativeText = [NSString stringWithUTF8String:error.what()] ?: @"请检查资源包。";
                    [alert addButtonWithTitle:@"重新选择"];
                    [alert addButtonWithTitle:@"退出"];
                    if ([alert runModal] != NSAlertFirstButtonReturn) return false;
                }
            }
        }
    }
}
}
