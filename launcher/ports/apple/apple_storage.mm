#import <Foundation/Foundation.h>
#include "apple_launcher.h"
#include <stdio.h>
#include <stdexcept>

namespace pal4::apple {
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

}

launcher::DataLocations ResourceLocations(const fs::path& root, const fs::path& bundled) {
    if (!bundled.empty()) {
        launcher::DataLocations packaged{bundled, root / "save", PathKey};
        if (launcher::DataReady(packaged)) return packaged;
    }
    return {root / "resources", root / "save", PathKey,
            [](const fs::path& staged, const fs::path& dest) {
                if (renamex_np(staged.c_str(), dest.c_str(), RENAME_EXCL) != 0)
                    throw std::runtime_error("无法安装资源，未覆盖已有文件。");
            }};
}
}
