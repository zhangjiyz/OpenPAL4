#pragma once
#import <Foundation/Foundation.h>
#include "launcher/core/update/update_manifest.h"

namespace pal4::apple {
using launcher::Platform;
#ifdef PAL4_IOS
inline constexpr Platform UpdatePlatform = Platform::ios;
#elif defined(__arm64__)
inline constexpr Platform UpdatePlatform = Platform::macos_arm64;
#else
inline constexpr Platform UpdatePlatform = Platform::macos_x86_64;
#endif

NSURL *ManifestURL(Platform platform);
NSDictionary *ReadManifest(NSURL *file, Platform platform);
bool UpdateAvailable(NSDictionary *asset, NSInteger installedBuild);
bool VerifyDownload(NSURL *file, NSDictionary *asset);
bool TrustedRedirect(NSURL *url, NSString *filename);

enum class IOSInstaller { sideStore, altStoreClassic };
// Returns nil unless the asset identifies this repository's canonical iOS
// Release IPA. No local sandbox path or CDN redirect is sent to another app.
NSURL *IOSInstallerURL(IOSInstaller installer, NSDictionary *asset);

// A nil asset fetches the channel manifest. Consume or move the temporary file
// synchronously in the completion block, before NSURLSession removes it.
NSURLSessionDownloadTask *UpdateTask(NSDictionary *asset, void (^completion)(NSURL *, NSInteger));
}
