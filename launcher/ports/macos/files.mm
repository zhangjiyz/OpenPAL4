#include "files.h"
#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

namespace pal4::macos {
NSURL *ChoosePackage(bool saves) {
    NSOpenPanel *picker=NSOpenPanel.openPanel;
    picker.message=saves?@"请选择独立存档包":@"请选择含高清界面的 .pal4data 游戏资源包。";
    picker.allowedContentTypes=@[[UTType typeWithFilenameExtension:saves?@"pal4save":@"pal4data"]];
    return [picker runModal] == NSModalResponseOK ? picker.URL : nil;
}

void RevealFile(NSURL *file) {
    [NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:@[file]];
}
}
