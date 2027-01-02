#include "../apple_update.h"
#include <cassert>
#include <stdexcept>

using namespace pal4::apple;

#ifdef PAL4_APPLE_UPDATES
// Drive the real NSURLSession delegate synchronously, without a network
// connection. Only the session/task methods used by this fixture are faked.
@protocol TestTransfer <PAL4UpdateRequest, NSURLSessionDownloadDelegate>
- (void)startOnSession:(NSURLSession *)session;
@end
@interface OfflineSession : NSObject
@property(nonatomic) NSInteger attempts;
@property(nonatomic, strong) NSURL *url;
@property(nonatomic, strong) NSHTTPURLResponse *response;
@end
@implementation OfflineSession
- (id)downloadTaskWithURL:(NSURL *)url {
    ++_attempts;
    _url=url;
    _response=[[NSHTTPURLResponse alloc] initWithURL:url statusCode:200 HTTPVersion:@"HTTP/1.1" headerFields:@{}];
    return self;
}
- (void)resume {}
- (void)cancel {}
- (void)finishTasksAndInvalidate {}
@end

static void TestMirrorTransfer(NSDictionary *asset, NSURL *json, NSURL *package, NSString *github) {
    for (int mode=0;mode<3;++mode) {
        OfflineSession *offline=[OfflineSession new];
        NSURLSession *session=(NSURLSession *)(id)offline;
        NSURLSessionDownloadTask *task=(NSURLSessionDownloadTask *)(id)offline;
        __block int completed=0;
        __block NSDictionary *verified=nil;
        id<TestTransfer> transfer=(id<TestTransfer>)UpdateTask(mode==0 ? nil : asset,
            ^(NSURL *file, NSDictionary *value, NSInteger status) {
                assert(file && status==200);
                ++completed;
                verified=value;
            });
        [transfer startOnSession:session];
        assert(offline.attempts==1 && [offline.url.host isEqual:@"cnb.cool"]);
        if (mode==2) {
            [transfer cancel];
            [transfer URLSession:session task:task didCompleteWithError:
                [NSError errorWithDomain:NSURLErrorDomain code:NSURLErrorCancelled userInfo:nil]];
            assert(offline.attempts==1 && !completed);
            continue;
        }
        [transfer URLSession:session downloadTask:task didFinishDownloadingToURL:mode==0 ? package : json];
        [transfer URLSession:session task:task didCompleteWithError:nil];
        assert(!completed && offline.attempts==2);
        assert([offline.url.host isEqual:(mode==0 ? @"raw.githubusercontent.com" : @"github.com")]);
        [transfer URLSession:session downloadTask:task didFinishDownloadingToURL:mode==0 ? json : package];
        [transfer URLSession:session task:task didCompleteWithError:nil];
        assert(completed==1 && offline.attempts==2 && [verified[@"file"] isEqual:asset[@"file"]]);
        if (mode==1) assert([[verified[@"url"] absoluteString] isEqual:github]);
    }
}
#endif

int main(int argc, char **argv) {
    @autoreleasepool {
#ifndef PAL4_APPLE_UPDATES
        assert(!ManifestURL(UpdatePlatform));
        assert(!TrustedRedirect([NSURL URLWithString:@"https://cnb.cool/"],[NSURL URLWithString:@"https://asset.cnb.cool/a"]));
        return 0;
#else
        assert(argc==4);
        NSString *channel=@(argv[1]);
        NSURL *json=[NSURL fileURLWithPath:@(argv[2])];
        NSURL *package=[NSURL fileURLWithPath:@(argv[3])];
        NSDictionary *channels=@{@"ios":@(int(Platform::ios)), @"macos-arm64":@(int(Platform::macos_arm64)),
                                 @"macos-x86_64":@(int(Platform::macos_x86_64))};
        assert(channels[channel]);
        auto target=Platform([channels[channel] intValue]);
        NSString *root=@"https://cnb.cool/OpenPAL4/OpenPAL4/-";
        NSString *releaseChannel=[channel stringByAppendingString:@"-release"];
        assert(([ManifestURL(target).absoluteString isEqual:
            [NSString stringWithFormat:@"%@/git/raw/updates/%@.json",root,releaseChannel]]));
        assert([json.lastPathComponent isEqual:[channel stringByAppendingString:@".json"]]);
        assert([json.URLByDeletingLastPathComponent.lastPathComponent isEqual:@"updates"]);
        assert(!ManifestURL(Platform::windows));
        for (NSString *key in channels) {
            auto platform=Platform([channels[key] intValue]);
            NSDictionary *result=ReadManifest(json,platform);
            assert((result!=nil)==[key isEqual:channel]);
        }
        NSDictionary *asset=ReadManifest(json,target);
        assert([asset[@"file"] isEqual:package.lastPathComponent]);
        NSString *tag=asset[@"tag"];
        NSString *url=[NSString stringWithFormat:@"%@/releases/download/%@/%@",root,tag,package.lastPathComponent];
        assert([[asset[@"url"] absoluteString] isEqual:url]);
        assert(VerifyDownload(package,asset));
        auto assertInstaller = [&](IOSInstaller installer, NSString *scheme) {
            NSURL *result = IOSInstallerURL(installer, asset);
            if (target != Platform::ios) {
                assert(!result);
                return;
            }
            NSURLComponents *components = [NSURLComponents componentsWithURL:result resolvingAgainstBaseURL:NO];
            assert([components.scheme isEqual:scheme] && [components.host isEqual:@"install"]);
            assert(!components.user && !components.fragment && components.queryItems.count == 1);
            assert([components.queryItems[0].name isEqual:@"url"]);
            assert([components.queryItems[0].value isEqual:url]);
        };
        if (target == Platform::ios) {
            NSMutableDictionary *unified = [asset mutableCopy];
            unified[@"tag"] = @"R1";
            unified[@"file"] = [NSString stringWithFormat:@"OpenPAL4-iOS-arm64-unsigned-C%@-P%@.ipa",
                asset[@"coreVersion"], asset[@"portVersion"]];
            unified[@"url"] = [NSURL URLWithString:[NSString stringWithFormat:@"%@/releases/download/R1/%@",
                root, unified[@"file"]]];
            assert(IOSInstallerURL(IOSInstaller::sideStore, unified));
            unified[@"tag"] = @"R2";
            assert(!IOSInstallerURL(IOSInstaller::sideStore, unified));
        }
        assertInstaller(IOSInstaller::sideStore, @"sidestore");
        assertInstaller(IOSInstaller::altStoreClassic, @"altstore-classic");
        assert(!IOSInstallerURL(static_cast<IOSInstaller>(99), asset));
        assert(!ReadManifest([NSURL URLWithString:@"https://example.com/ios.json"], target));
        NSMutableDictionary *bad=[asset mutableCopy];
        bad[@"sha256"]=@"wrong";
        assert(!VerifyDownload(package,bad));
        bad[@"sha256"]=asset[@"sha256"];
        bad[@"size"]=@1;
        assert(!VerifyDownload(package,bad));
        if (target == Platform::ios) {
            for (NSString *candidate in @[
                    [url stringByReplacingOccurrencesOfString:@"https://" withString:@"http://"],
                    [url stringByReplacingOccurrencesOfString:@"cnb.cool/" withString:@"evil.example/"],
                    [url stringByReplacingOccurrencesOfString:@"cnb.cool/" withString:@"user@cnb.cool/"],
                    [url stringByAppendingString:@"?other=app"],
                    [url stringByAppendingString:@"#fragment"],
                    [url stringByAppendingString:@".other.ipa"]
                ]) {
                NSMutableDictionary *redirected = [asset mutableCopy];
                redirected[@"url"] = [NSURL URLWithString:candidate];
                assert(!IOSInstallerURL(IOSInstaller::sideStore, redirected));
                assert(!IOSInstallerURL(IOSInstaller::altStoreClassic, redirected));
            }
        }

        NSString *github=[NSString stringWithFormat:@"https://github.com/betesla/OpenPAL4/releases/download/%@/%@",
                          tag, package.lastPathComponent];
        NSMutableDictionary *alternate=[asset mutableCopy];
        alternate[@"url"]=[NSURL URLWithString:github];
        if (target==Platform::ios) {
            NSURL *handoff=IOSInstallerURL(IOSInstaller::sideStore, alternate);
            NSURLComponents *parts=[NSURLComponents componentsWithURL:handoff resolvingAgainstBaseURL:NO];
            assert(parts.queryItems.count==1 && [parts.queryItems[0].value isEqual:github]);
        }
        auto allow = [&](NSString *from,NSString *to) {
            return TrustedRedirect([NSURL URLWithString:from],[NSURL URLWithString:to]);
        };
        NSString *cdn=@"https://asset.cnb.cool/a?signature=example";
        NSString *assets=@"https://release-assets.githubusercontent.com/a?signature=example";
        assert(allow(url,cdn) && allow(ManifestURL(target).absoluteString,cdn));
        assert(allow(github,assets) && allow(github,@"https://objects.githubusercontent.com/a"));
        assert(!allow(github,cdn) && !allow(url,assets));
        assert(!allow(@"https://raw.githubusercontent.com/betesla/OpenPAL4/updates/ios-release.json", assets));
        for (NSString *badURL in @[@"https://asset.cnb.cool.evil.test/a", @"https://asset.cnb.cool:444/a",
                                   @"https://user@asset.cnb.cool/a", @"https://asset.cnb.cool/a#extra",
                                   @"http://asset.cnb.cool/a", @"https://cnb.cool/a"])
            assert(!allow(url,badURL));
        if (target==UpdatePlatform) TestMirrorTransfer(asset,json,package,github);

        NSData *bytes=[NSData dataWithContentsOfURL:json];
        NSMutableDictionary *fields=[NSJSONSerialization JSONObjectWithData:bytes options:NSJSONReadingMutableContainers error:nil];
        assert(fields.count==9 && [fields[@"portVersion"] isEqual:asset[@"versionName"]]);
        assert([asset[@"portVersion"] isEqual:fields[@"versionName"]]);
        assert([fields[@"coreVersion"] length] && [fields[@"coreVersion"] isEqual:asset[@"coreVersion"]]);
        const NSInteger installed=[asset[@"versionCode"] integerValue];
        assert(UpdateAvailable(asset,installed-1));
        assert(!UpdateAvailable(asset,installed));
        assert(!UpdateAvailable(asset,installed+1));
        NSMutableDictionary *otherCore=[asset mutableCopy];
        otherCore[@"coreVersion"]=@"999.0.0";
        assert(!UpdateAvailable(otherCore,installed));
        // Both generations of legacy manifests (with/without portVersion)
        // still identify the selected Apple channel and use versionCode.
        NSMutableDictionary *legacy=[fields mutableCopy];
        for (NSString *key in @[@"coreVersion",@"portVersion"]) {
            [legacy removeObjectForKey:key];
            NSData *data=[NSJSONSerialization dataWithJSONObject:legacy options:0 error:nil];
            const auto old=pal4::launcher::ParseManifest({static_cast<const char *>(data.bytes),data.length},target);
            assert(old.coreVersion.empty() && old.versionCode==installed);
            assert(old.version==[asset[@"versionName"] UTF8String]);
        }
        auto rejected=[&](NSString *key, id value) {
            NSMutableDictionary *invalid=[fields mutableCopy];
            invalid[key]=value;
            NSData *data=[NSJSONSerialization dataWithJSONObject:invalid options:0 error:nil];
            try {
                (void)pal4::launcher::ParseManifest({static_cast<const char *>(data.bytes),data.length},target);
            } catch (const std::invalid_argument &) {
                return true;
            }
            return false;
        };
        assert(rejected(@"tag",@"android-v0.1.24-c25"));
        assert(rejected(@"coreVersion",@"not-a-version"));
        assert(rejected(@"portVersion",@"999.0.0-bad"));
        assert(rejected(@"versionCode",@0));
        assert(rejected(@"versionCode",@"25"));
        assert(rejected(@"file",@"../other.zip"));
        assert(rejected(@"size",@(512*1024*1024+1)));
        assert(rejected(@"sha256",@"1234"));
        assert(rejected(@"releaseNotes",[@"" stringByPaddingToLength:1201 withString:@"x" startingAtIndex:0]));
#endif
    }
}
