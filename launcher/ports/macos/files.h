#pragma once
#import <Foundation/Foundation.h>

namespace pal4::macos {
NSURL *ChoosePackage(bool saves);
void RevealFile(NSURL *file);
}
