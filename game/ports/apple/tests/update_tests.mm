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
            [NSString stringWithFormat:@"%@/raw/%@-update/latest.json",root,channel]]));
        for (NSString *key in channels) {
            NSDictionary *result=ReadManifest(json,Platform([channels[key] intValue]));
            assert((result!=nil)==[key isEqual:channel]);
        }
        NSDictionary *asset=ReadManifest(json,target);
        assert([asset[@"file"] isEqual:package.lastPathComponent]);
        NSString *tag=[NSString stringWithFormat:@"%@-v%@-c%@",channel,asset[@"versionName"],asset[@"versionCode"]];
        NSString *url=[NSString stringWithFormat:@"%@/releases/download/%@/%@",root,tag,package.lastPathComponent];
        assert([[asset[@"url"] absoluteString] isEqual:url]);
        assert(VerifyDownload(package,asset));
        NSMutableDictionary *bad=[asset mutableCopy];
        bad[@"sha256"]=@"wrong";
        assert(!VerifyDownload(package,bad));
        bad[@"sha256"]=asset[@"sha256"];
        bad[@"size"]=@1;
        assert(!VerifyDownload(package,bad));

        NSString *name=package.lastPathComponent;
        auto allow=[&](NSString *s) { return TrustedRedirect([NSURL URLWithString:s],name); };
        assert(allow([NSString stringWithFormat:@"%@/attach_files/123/download/%@",root,name]));
        assert(allow([@"https://foruda.gitee.com/attach_file/123/" stringByAppendingString:name.lowercaseString]));
        assert(!allow([@"https://example.com/attach_file/123/" stringByAppendingString:name]));
        assert(!allow([@"http://foruda.gitee.com/attach_file/123/" stringByAppendingString:name]));
        assert(!allow(@"https://foruda.gitee.com/attach_file/123/other.zip"));
        assert(!allow([NSString stringWithFormat:@"%@/attach_files/a/download/%@",root,name]));
        assert(!allow([@"https://gitee.com/other/OpenPAL4/attach_files/123/download/" stringByAppendingString:name]));
        NSString *raw=[@"https://raw.giteeusercontent.com" stringByAppendingString:ManifestURL(UpdatePlatform).path];
        assert(TrustedRedirect([NSURL URLWithString:raw],nil));
        assert(!TrustedRedirect([NSURL URLWithString:[raw stringByAppendingString:@".bak"]],nil));

        NSData *bytes=[NSData dataWithContentsOfURL:json];
        NSMutableDictionary *fields=[NSJSONSerialization JSONObjectWithData:bytes options:NSJSONReadingMutableContainers error:nil];
        assert(fields.count==8 && [fields[@"portVersion"] isEqual:asset[@"versionName"]]);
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
        assert(rejected(@"versionCode",@0));
        assert(rejected(@"versionCode",@"25"));
        assert(rejected(@"file",@"../other.zip"));
        assert(rejected(@"size",@(512*1024*1024+1)));
        assert(rejected(@"sha256",@"1234"));
        assert(rejected(@"releaseNotes",[@"" stringByPaddingToLength:1201 withString:@"x" startingAtIndex:0]));
#endif
    }
}
