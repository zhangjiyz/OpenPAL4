#pragma once
#import <UIKit/UIKit.h>

namespace pal4::ios {
// Call on the main thread after verifying and staging the downloaded IPA.
// The external installer requests the official hosted release; manual share
// hands off the already verified local copy through the system share sheet.
void PresentSelfSignedUpdate(UIViewController *presenter, UIView *anchor, NSURL *verifiedPackage,
                             NSDictionary *asset);
}
