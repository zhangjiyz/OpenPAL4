#include "apple_update.h"
#import <CommonCrypto/CommonDigest.h>
#include <stdexcept>

namespace pal4::apple {
#ifdef PAL4_APPLE_UPDATE_REPO
static NSString *const Repository = @"https://gitee.com/" PAL4_APPLE_UPDATE_REPO;
#else
static NSString *const Repository = @"";
#endif

static NSString *Channel(Platform platform) {
    switch (platform) {
        case Platform::ios: return @"ios";
        case Platform::macos_arm64: return @"macos-arm64";
        case Platform::macos_x86_64: return @"macos-x86_64";
        default: return nil;
    }
}

NSURL *ManifestURL(Platform platform) {
    NSString *channel = Channel(platform);
    if (!Repository.length || !channel) return nil;
    return [NSURL URLWithString:[NSString stringWithFormat:@"%@/raw/updates/%@.json",Repository,channel]];
}

static NSURL *ReleaseURL(NSString *tag, NSString *name) {
    return [NSURL URLWithString:[NSString stringWithFormat:@"%@/releases/download/%@/%@", Repository, tag, name]];
}

NSDictionary *ReadManifest(NSURL *file, Platform platform) {
    if (!Repository.length || !file.isFileURL) return nil;
    NSData *data=[NSData dataWithContentsOfURL:file options:NSDataReadingMappedAlways error:nil];
    if (!data.length || data.length>4096) return nil;
    try {
        const auto m=launcher::ParseManifest({static_cast<const char *>(data.bytes),data.length},platform);
        // Build the URL from validated fields, never from a URL supplied by the manifest.
        NSString *name=@(m.file.c_str());
        return @{@"file":name,@"url":ReleaseURL(@(m.tag.c_str()), name),@"size":@(m.size),
                 @"sha256":@(m.sha256.c_str()),@"versionCode":@(m.versionCode),
                 @"versionName":@(m.version.c_str()),@"portVersion":@(m.version.c_str()),
                 @"coreVersion":@(m.coreVersion.c_str()),@"releaseNotes":@(m.releaseNotes.c_str())};
    } catch (const std::invalid_argument &) {
        return nil;
    }
}

bool UpdateAvailable(NSDictionary *asset, NSInteger installedBuild) {
    // ReadManifest has already matched the channel and package. Neither
    // display version can order installs, including old manifests without coreVersion.
    return asset && [asset[@"versionCode"] integerValue] > installedBuild;
}

bool VerifyDownload(NSURL *file, NSDictionary *asset) {
    if (!file.isFileURL || !asset) return false;
    NSData *data=[NSData dataWithContentsOfURL:file options:NSDataReadingMappedAlways error:nil];
    if (!data || data.length!=[asset[@"size"] unsignedLongLongValue] || data.length>512*1024*1024) return false;
    unsigned char hash[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(data.bytes,CC_LONG(data.length),hash);
    NSMutableString *digest=[NSMutableString stringWithCapacity:64];
    for (auto byte:hash) [digest appendFormat:@"%02x",byte];
    return [digest isEqual:asset[@"sha256"]];
}

static NSURL *OfficialAssetURL(NSDictionary *asset, Platform platform) {
    NSString *channel = Channel(platform);
    NSString *version = asset[@"versionName"];
    NSNumber *code = asset[@"versionCode"];
    NSURL *url = asset[@"url"];
    if (!Repository.length || !channel || ![version isKindOfClass:NSString.class] || !version.length ||
        ![code isKindOfClass:NSNumber.class] || code.longLongValue < 1 || code.longLongValue > 2100000000 ||
        ![code isEqualToNumber:@(code.longLongValue)] || ![url isKindOfClass:NSURL.class]) return nil;
    // ReadManifest validates the full version syntax. Also ensure version and
    // build can only contribute literal path characters at the handoff boundary.
    if ([version rangeOfCharacterFromSet:
            [NSCharacterSet characterSetWithCharactersInString:@"0123456789."].invertedSet].location != NSNotFound ||
        [version containsString:@".."]) return nil;
    NSString *build = [NSString stringWithFormat:@"%lld", code.longLongValue];
    NSString *name = platform == Platform::ios
        ? [NSString stringWithFormat:@"OpenPAL4-%@-%@-iOS-arm64-unsigned.ipa", version, build]
        : platform == Platform::macos_arm64 ? @"OpenPAL4-macOS-AppleSilicon.zip" : @"OpenPAL4-macOS-Intel.zip";
    NSString *tag = [NSString stringWithFormat:@"%@-v%@-c%@", channel, version, build];
    NSURL *expected = ReleaseURL(tag, name);
    return [name isEqual:asset[@"file"]] && [url.absoluteString isEqual:expected.absoluteString] ? expected : nil;
}

NSURL *IOSInstallerURL(IOSInstaller installer, NSDictionary *asset) {
    NSURL *ipa = OfficialAssetURL(asset, Platform::ios);
    if (!ipa) return nil;
    NSString *scheme;
    switch (installer) {
        case IOSInstaller::sideStore: scheme = @"sidestore"; break;
        case IOSInstaller::altStoreClassic: scheme = @"altstore-classic"; break;
        default: return nil;
    }
    NSURLComponents *components = [NSURLComponents new];
    components.scheme = scheme;
    components.host = @"install";
    components.queryItems = @[[NSURLQueryItem queryItemWithName:@"url" value:ipa.absoluteString]];
    return components.URL;
}

bool TrustedRedirect(NSURL *url, NSString *filename) {
    if (!Repository.length || !url) return false;
    NSURLComponents *partsOfURL = [NSURLComponents componentsWithURL:url resolvingAgainstBaseURL:NO];
    if (![partsOfURL.scheme.lowercaseString isEqual:@"https"] || partsOfURL.user || partsOfURL.password ||
        partsOfURL.fragment || (partsOfURL.port && partsOfURL.port.integerValue != 443)) return false;
    NSString *host = partsOfURL.percentEncodedHost.lowercaseString;
    NSString *path = partsOfURL.percentEncodedPath;
    if (!filename)
        return [host isEqual:@"raw.giteeusercontent.com"] && [path isEqual:ManifestURL(UpdatePlatform).path];
    // Gitee redirects a release to its numbered attachment, then to Foruda.
    // The CDN may lowercase the filename and sign its query string.
    NSArray<NSString *> *parts = [path componentsSeparatedByString:@"/"];
    NSArray<NSString *> *repo = [NSURL URLWithString:Repository].pathComponents;
    NSString *number=nil;
    if ([host isEqual:@"gitee.com"] && !partsOfURL.query && parts.count==7 && repo.count==3 &&
        [parts[1] isEqual:repo[1]] && [parts[2] isEqual:repo[2]] &&
        [parts[3] isEqual:@"attach_files"] && [parts[5] isEqual:@"download"] &&
        [parts[6] isEqual:filename]) number=parts[4];
    if ([host isEqual:@"foruda.gitee.com"] && parts.count==4 && [parts[1] isEqual:@"attach_file"] &&
        [parts[3] caseInsensitiveCompare:filename]==NSOrderedSame) number=parts[2];
    return number.length && [number rangeOfCharacterFromSet:
        [NSCharacterSet characterSetWithCharactersInString:@"0123456789"].invertedSet].location==NSNotFound;
}
}

@interface PAL4UpdateTransfer : NSObject <NSURLSessionDownloadDelegate>
@property(nonatomic,copy) NSString *filename;
@property(nonatomic) int64_t limit;
@property(nonatomic) int redirects;
@property(nonatomic,copy) void (^completion)(NSURL *, NSInteger);
@end

@implementation PAL4UpdateTransfer
- (void)URLSession:(NSURLSession *)session task:(NSURLSessionTask *)task
    willPerformHTTPRedirection:(NSHTTPURLResponse *)response newRequest:(NSURLRequest *)request
    completionHandler:(void (^)(NSURLRequest *))handler {
    handler(++_redirects<=3 && pal4::apple::TrustedRedirect(request.URL,_filename) ? request : nil);
}
- (void)URLSession:(NSURLSession *)session downloadTask:(NSURLSessionDownloadTask *)task
    didWriteData:(int64_t)bytes totalBytesWritten:(int64_t)total totalBytesExpectedToWrite:(int64_t)expected {
    if (total>_limit || expected>_limit) [task cancel];
}
- (void)URLSession:(NSURLSession *)session downloadTask:(NSURLSessionDownloadTask *)task
    didFinishDownloadingToURL:(NSURL *)file {
    NSInteger status=[(NSHTTPURLResponse *)task.response statusCode];
    _completion(status==200 ? file : nil,status);
    _completion=nil;
}
- (void)URLSession:(NSURLSession *)session task:(NSURLSessionTask *)task didCompleteWithError:(NSError *)error {
    if (_completion) _completion(nil,[(NSHTTPURLResponse *)task.response statusCode]);
    _completion=nil;
    [session finishTasksAndInvalidate];
}
@end

namespace pal4::apple {
NSURLSessionDownloadTask *UpdateTask(NSDictionary *asset, void (^completion)(NSURL *, NSInteger)) {
    NSURL *url = asset ? OfficialAssetURL(asset, UpdatePlatform) : ManifestURL(UpdatePlatform);
    if (!url) return nil;
    PAL4UpdateTransfer *transfer=[PAL4UpdateTransfer new];
    transfer.filename=asset[@"file"];
    transfer.limit=asset ? [asset[@"size"] longLongValue] : 4096;
    transfer.completion=completion;
    auto config=NSURLSessionConfiguration.ephemeralSessionConfiguration;
    config.timeoutIntervalForRequest=asset ? 45 : 12;
    config.requestCachePolicy=NSURLRequestReloadIgnoringLocalCacheData;
    config.HTTPShouldSetCookies=NO;
    NSURLSession *session=[NSURLSession sessionWithConfiguration:config delegate:transfer delegateQueue:nil];
    return [session downloadTaskWithURL:url];
}
}
