#include "apple_update.h"
#import <CommonCrypto/CommonDigest.h>
#include <stdexcept>

namespace pal4::apple {
#ifdef PAL4_APPLE_UPDATE_REPO
static NSString *const Repository = @"https://gitee.com/" PAL4_APPLE_UPDATE_REPO;
#else
static NSString *const Repository = @"";
#endif

NSURL *ManifestURL(Platform platform) {
    if (!Repository.length) return nil;
    NSString *branch;
    switch (platform) {
        case Platform::ios: branch=@"ios-update"; break;
        case Platform::macos_arm64: branch=@"macos-arm64-update"; break;
        case Platform::macos_x86_64: branch=@"macos-x86_64-update"; break;
        default: return nil;
    }
    return [NSURL URLWithString:[NSString stringWithFormat:@"%@/raw/%@/latest.json",Repository,branch]];
}

NSDictionary *ReadManifest(NSURL *file, Platform platform) {
    if (!Repository.length) return nil;
    NSData *data=[NSData dataWithContentsOfURL:file options:NSDataReadingMappedAlways error:nil];
    if (!data.length || data.length>4096) return nil;
    try {
        const auto m=launcher::ParseManifest({static_cast<const char *>(data.bytes),data.length},platform);
        // Build the URL from validated fields, never from a URL supplied by the manifest.
        NSString *name=@(m.file.c_str());
        NSString *path=[NSString stringWithFormat:@"%@/releases/download/%@/%@",Repository,@(m.tag.c_str()),name];
        return @{@"file":name,@"url":[NSURL URLWithString:path],@"size":@(m.size),
                 @"sha256":@(m.sha256.c_str()),@"versionCode":@(m.versionCode),
                 @"versionName":@(m.version.c_str()),@"releaseNotes":@(m.releaseNotes.c_str())};
    } catch (const std::invalid_argument &) {
        return nil;
    }
}

bool VerifyDownload(NSURL *file, NSDictionary *asset) {
    NSData *data=[NSData dataWithContentsOfURL:file options:NSDataReadingMappedAlways error:nil];
    if (!data || data.length!=[asset[@"size"] unsignedLongLongValue] || data.length>512*1024*1024) return false;
    unsigned char hash[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(data.bytes,CC_LONG(data.length),hash);
    NSMutableString *digest=[NSMutableString stringWithCapacity:64];
    for (auto byte:hash) [digest appendFormat:@"%02x",byte];
    return [digest isEqual:asset[@"sha256"]];
}

bool TrustedRedirect(NSURL *url, NSString *filename) {
    if (!Repository.length || ![url.scheme.lowercaseString isEqual:@"https"] || url.user || url.password || url.fragment ||
        (url.port && url.port.integerValue!=443)) return false;
    NSString *host=url.host.lowercaseString;
    if (!filename)
        return [host isEqual:@"raw.giteeusercontent.com"] && [url.path isEqual:ManifestURL(UpdatePlatform).path];
    // Gitee redirects a release to its numbered attachment, then to Foruda.
    // The CDN may lowercase the filename and sign its query string.
    NSArray<NSString *> *parts=url.pathComponents;
    NSArray<NSString *> *repo=[NSURL URLWithString:Repository].pathComponents;
    NSString *number=nil;
    if ([host isEqual:@"gitee.com"] && !url.query && parts.count==7 &&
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
    if (!Repository.length) return nil;
    PAL4UpdateTransfer *transfer=[PAL4UpdateTransfer new];
    transfer.filename=asset[@"file"];
    transfer.limit=asset ? [asset[@"size"] longLongValue] : 4096;
    transfer.completion=completion;
    auto config=NSURLSessionConfiguration.ephemeralSessionConfiguration;
    config.timeoutIntervalForRequest=asset ? 45 : 12;
    config.requestCachePolicy=NSURLRequestReloadIgnoringLocalCacheData;
    config.HTTPShouldSetCookies=NO;
    NSURLSession *session=[NSURLSession sessionWithConfiguration:config delegate:transfer delegateQueue:nil];
    return [session downloadTaskWithURL:asset ? asset[@"url"] : ManifestURL(UpdatePlatform)];
}
}
