#include "../apple_update.h"
#include <cassert>
#include <stdexcept>

using namespace pal4::apple;

int main(int argc, char **argv) {
    @autoreleasepool {
#ifndef PAL4_APPLE_UPDATE_REPO
        assert(!ManifestURL(UpdatePlatform));
        assert(!TrustedRedirect([NSURL URLWithString:@"https://gitee.com/test/repo/attach_files/1/download/a.zip"],@"a.zip"));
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
        NSString *root=@"https://gitee.com/" PAL4_APPLE_UPDATE_REPO;
        assert(([ManifestURL(target).absoluteString isEqual:
            [NSString stringWithFormat:@"%@/raw/updates/%@.json",root,channel]]));
        assert([json.lastPathComponent isEqual:[channel stringByAppendingString:@".json"]]);
        assert([json.URLByDeletingLastPathComponent.lastPathComponent isEqual:@"updates"]);
        assert(!ManifestURL(Platform::windows));
        for (NSString *key in channels) {
            auto platform=Platform([channels[key] intValue]);
            NSString *raw=[@"https://raw.giteeusercontent.com" stringByAppendingString:ManifestURL(platform).path];
            assert(TrustedRedirect([NSURL URLWithString:raw],nil)==(platform==UpdatePlatform));
            NSDictionary *result=ReadManifest(json,platform);
            assert((result!=nil)==[key isEqual:channel]);
        }
        NSDictionary *asset=ReadManifest(json,target);
        assert([asset[@"file"] isEqual:package.lastPathComponent]);
        NSString *tag=[NSString stringWithFormat:@"%@-v%@-c%@",channel,asset[@"versionName"],asset[@"versionCode"]];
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
                    [url stringByReplacingOccurrencesOfString:@"gitee.com/" withString:@"evil.example/"],
                    [url stringByReplacingOccurrencesOfString:@"gitee.com/" withString:@"user@gitee.com/"],
                    [url stringByAppendingString:@"?other=app"],
                    [url stringByAppendingString:@"#fragment"],
                    [root stringByAppendingString:@"/attach_files/123/download/other.ipa"]
                ]) {
                NSMutableDictionary *redirected = [asset mutableCopy];
                redirected[@"url"] = [NSURL URLWithString:candidate];
                assert(!IOSInstallerURL(IOSInstaller::sideStore, redirected));
                assert(!IOSInstallerURL(IOSInstaller::altStoreClassic, redirected));
            }
        }

        NSString *name=package.lastPathComponent;
        auto allow=[&](NSString *s) { return TrustedRedirect([NSURL URLWithString:s],name); };
        assert(allow([NSString stringWithFormat:@"%@/attach_files/123/download/%@",root,name]));
        assert(allow([@"https://foruda.gitee.com/attach_file/123/" stringByAppendingString:name.lowercaseString]));
        assert(!allow([@"https://example.com/attach_file/123/" stringByAppendingString:name]));
        assert(!allow([@"http://foruda.gitee.com/attach_file/123/" stringByAppendingString:name]));
        assert(!allow(@"https://foruda.gitee.com/attach_file/123/other.zip"));
        assert(!allow([NSString stringWithFormat:@"%@/attach_files/a/download/%@",root,name]));
        assert(!allow([@"https://gitee.com/other/OpenPAL4/attach_files/123/download/" stringByAppendingString:name]));
        assert(!allow([NSString stringWithFormat:@"%@/attach_files/%%31/download/%@",root,name]));
        assert(!allow([@"https://foruda.gitee.com:444/attach_file/123/" stringByAppendingString:name]));
        NSString *raw=[@"https://raw.giteeusercontent.com" stringByAppendingString:ManifestURL(UpdatePlatform).path];
        assert(TrustedRedirect([NSURL URLWithString:raw],nil));
        assert(TrustedRedirect([NSURL URLWithString:[raw stringByAppendingString:@"?signature=example"]],nil));
        assert(!TrustedRedirect([NSURL URLWithString:[raw stringByAppendingString:@".bak"]],nil));
        assert(!TrustedRedirect([NSURL URLWithString:[raw stringByReplacingOccurrencesOfString:@"/updates/"
                                                                                    withString:@"/%75pdates/"]],nil));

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
