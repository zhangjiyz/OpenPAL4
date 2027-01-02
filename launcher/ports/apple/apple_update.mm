#include "apple_update.h"
#include "launcher/core/update/update_sources.h"
#import <CommonCrypto/CommonDigest.h>
#include <stdexcept>

namespace pal4::apple {

static NSString *Channel(Platform platform) {
#ifndef PAL4_APPLE_UPDATES
    return nil;
#else
    switch (platform) {
        case Platform::ios: return @"ios";
        case Platform::macos_arm64: return @"macos-arm64";
        case Platform::macos_x86_64: return @"macos-x86_64";
        default: return nil;
    }
#endif
}

static NSArray<NSURL *> *Sources(const std::array<std::string,2> &urls) {
    return @[[NSURL URLWithString:@(urls[0].c_str())], [NSURL URLWithString:@(urls[1].c_str())]];
}

static NSArray<NSURL *> *ManifestURLs(Platform platform) {
    NSString *channel = Channel(platform);
    NSString *releaseChannel = channel ? [channel stringByAppendingString:@"-release"] : nil;
    return releaseChannel ? Sources(launcher::updates::Manifests(releaseChannel.UTF8String)) : nil;
}

NSURL *ManifestURL(Platform platform) {
    return ManifestURLs(platform).firstObject;
}

NSDictionary *ReadManifest(NSURL *file, Platform platform) {
    if (!Channel(platform) || !file.isFileURL) return nil;
    NSData *data=[NSData dataWithContentsOfURL:file options:NSDataReadingMappedAlways error:nil];
    if (!data.length || data.length>4096) return nil;
    try {
        const auto m=launcher::ParseManifest({static_cast<const char *>(data.bytes),data.length},platform);
        // Build the URL from validated fields, never from a URL supplied by the manifest.
        NSString *name=@(m.file.c_str());
        return @{@"file":name,@"tag":@(m.tag.c_str()),@"url":Sources(launcher::updates::Assets(m.tag,m.file)).firstObject,@"size":@(m.size),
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

static NSArray<NSURL *> *OfficialAssetURLs(NSDictionary *asset, Platform platform) {
    NSString *channel = Channel(platform);
    NSURL *url = asset[@"url"];
    if (!channel || ![url isKindOfClass:NSURL.class]) return nil;
    // Revalidate at installer handoff, using the same per-architecture rules as
    // the initial read. The only permitted URLs are derived from parsed fields.
    NSMutableDictionary *fields = [asset mutableCopy];
    [fields removeObjectForKey:@"url"];
    fields[@"platform"] = channel;
    if (![NSJSONSerialization isValidJSONObject:fields]) return nil;
    NSData *data = [NSJSONSerialization dataWithJSONObject:fields options:0 error:nil];
    if (!data.length) return nil;
    NSArray<NSURL *> *urls;
    try {
        const auto m = launcher::ParseManifest({static_cast<const char *>(data.bytes), data.length}, platform);
        urls = Sources(launcher::updates::Assets(m.tag, m.file));
    } catch (const std::exception &) { return nil; }
    for (NSURL *expected in urls)
        if ([url.absoluteString isEqual:expected.absoluteString]) return urls;
    return nil;
}

NSURL *IOSInstallerURL(IOSInstaller installer, NSDictionary *asset) {
    if (!OfficialAssetURLs(asset, Platform::ios)) return nil;
    NSURL *ipa = asset[@"url"];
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

bool TrustedRedirect(NSURL *origin, NSURL *destination) {
    if (!Channel(UpdatePlatform) || !origin || !destination) return false;
    auto parts = [NSURLComponents componentsWithURL:destination resolvingAgainstBaseURL:NO];
    if (![parts.scheme.lowercaseString isEqual:@"https"] || parts.user || parts.password ||
        parts.fragment || (parts.port && parts.port.integerValue != 443) || !parts.percentEncodedPath.length)
        return false;
    NSString *host = parts.percentEncodedHost.lowercaseString;
    return ([origin.host isEqual:@"cnb.cool"] && [host isEqual:@"asset.cnb.cool"]) ||
           ([origin.host isEqual:@"github.com"] &&
            ([host isEqual:@"release-assets.githubusercontent.com"] || [host isEqual:@"objects.githubusercontent.com"]));
}
}

@interface PAL4UpdateTransfer : NSObject <PAL4UpdateRequest, NSURLSessionDownloadDelegate>
@property(nonatomic,copy) NSArray<NSURL *> *sources;
@property(nonatomic,copy) NSDictionary *asset;
@property(nonatomic,copy) void (^completion)(NSURL *, NSDictionary *, NSInteger);
@end

@implementation PAL4UpdateTransfer {
    NSURLSessionDownloadTask *_current;
    NSUInteger _index;
    BOOL _cancelled, _redirected, _missing;
}
- (void)startOnSession:(NSURLSession *)session {
    _redirected = NO;
    _current = [session downloadTaskWithURL:_sources[_index]];
    [_current resume];
}
- (void)resume {
    @synchronized(self) {
        if (_cancelled || _current || !_completion) return;
        auto config = NSURLSessionConfiguration.ephemeralSessionConfiguration;
        config.timeoutIntervalForRequest = _asset ? 45 : 12;
        config.requestCachePolicy = NSURLRequestReloadIgnoringLocalCacheData;
        config.HTTPShouldSetCookies = NO;
        _missing = !_asset;
        [self startOnSession:[NSURLSession sessionWithConfiguration:config delegate:self delegateQueue:nil]];
    }
}
- (void)cancel {
    @synchronized(self) {
        _cancelled = YES;
        [_current cancel];
    }
}
- (int64_t)countOfBytesReceived {
    @synchronized(self) { return _current.countOfBytesReceived; }
}
- (void)URLSession:(NSURLSession *)session task:(NSURLSessionTask *)task
    willPerformHTTPRedirection:(NSHTTPURLResponse *)response newRequest:(NSURLRequest *)request
    completionHandler:(void (^)(NSURLRequest *))handler {
    const bool allowed = !_redirected && pal4::apple::TrustedRedirect(_sources[_index], request.URL);
    _redirected = YES;
    handler(allowed ? request : nil);
}
- (void)URLSession:(NSURLSession *)session downloadTask:(NSURLSessionDownloadTask *)task
    didWriteData:(int64_t)bytes totalBytesWritten:(int64_t)total totalBytesExpectedToWrite:(int64_t)expected {
    const int64_t limit = _asset ? [_asset[@"size"] longLongValue] : 4096;
    // A server exceeding the cap is a failed attempt, not user cancellation.
    if (total > limit || expected > limit) [task cancel];
}
- (void)URLSession:(NSURLSession *)session downloadTask:(NSURLSessionDownloadTask *)task
    didFinishDownloadingToURL:(NSURL *)file {
    if ([(NSHTTPURLResponse *)task.response statusCode] != 200) return;
    NSDictionary *verified = nil;
    if (!_asset) {
        verified = pal4::apple::ReadManifest(file, pal4::apple::UpdatePlatform);
    } else if (pal4::apple::VerifyDownload(file, _asset)) {
        // External iOS installers re-fetch the URL. Pass the successful
        // release origin, never the temporary file or a signed CDN URL.
        NSMutableDictionary *result = [_asset mutableCopy];
        result[@"url"] = _sources[_index];
        verified = [result copy];
    }
    if (!verified) return; // didCompleteWithError starts the next source.
    @synchronized(self) {
        if (_cancelled) return;
        _completion(file, verified, 200);
        _completion = nil;
    }
}
- (void)URLSession:(NSURLSession *)session task:(NSURLSessionTask *)task didCompleteWithError:(NSError *)error {
    @synchronized(self) {
        if (_completion && !_cancelled) {
            if (error || [(NSHTTPURLResponse *)task.response statusCode] != 404) _missing = NO;
            if (++_index < _sources.count) {
                [self startOnSession:session];
                return;
            }
            _completion(nil, nil, _missing ? 404 : 0);
        }
        _completion = nil;
        _current = nil;
    }
    [session finishTasksAndInvalidate];
}
@end

namespace pal4::apple {
id<PAL4UpdateRequest> UpdateTask(NSDictionary *asset, void (^completion)(NSURL *, NSDictionary *, NSInteger)) {
    auto urls = asset ? OfficialAssetURLs(asset, UpdatePlatform) : ManifestURLs(UpdatePlatform);
    if (!urls || !completion) return nil;
    auto transfer = [PAL4UpdateTransfer new];
    transfer.sources = urls;
    transfer.asset = asset;
    transfer.completion = completion;
    return transfer;
}
}
