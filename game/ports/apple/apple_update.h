#pragma once
#import <Foundation/Foundation.h>
#import <CommonCrypto/CommonDigest.h>

namespace pal4::apple {
// Only the fork's Apple release tags and exact, architecture-specific assets
// are eligible. Never offer an Android package or execute a downloaded file.
inline NSDictionary *FindUpdate(NSArray *releases, NSInteger installed) {
    NSRegularExpression *tagPattern=[NSRegularExpression regularExpressionWithPattern:
        @"^apple-v([0-9]+[.][0-9]+[.][0-9]+)-c([0-9]+)$" options:0 error:nil];
    NSDictionary *best=nil;
    for(NSDictionary *release in releases){
        if(![release isKindOfClass:NSDictionary.class] || ![release[@"draft"] isEqual:@NO] ||
           ![release[@"prerelease"] isEqual:@NO] || ![release[@"assets"] isKindOfClass:NSArray.class])continue;
        NSString *tag=release[@"tag_name"];
        if(![tag isKindOfClass:NSString.class] || tag.length>64)continue;
        auto match=[tagPattern firstMatchInString:tag options:0 range:NSMakeRange(0,tag.length)];
        if(!match)continue;
        NSInteger build=[tag substringWithRange:[match rangeAtIndex:2]].integerValue;
        if(build<=installed)continue;
        NSString *version=[tag substringWithRange:[match rangeAtIndex:1]];
#ifdef PAL4_IOS
        NSString *name=[NSString stringWithFormat:@"OpenPAL4-%@-%ld-iOS-arm64-unsigned.ipa",version,(long)build];
#elif defined(__arm64__)
        NSString *name=@"OpenPAL4-macOS-AppleSilicon.zip";
#else
        NSString *name=@"OpenPAL4-macOS-Intel.zip";
#endif
        NSString *url=[NSString stringWithFormat:@"https://github.com/zhangjiyz/OpenPAL4/releases/download/%@/%@",tag,name];
        for(NSDictionary *asset in release[@"assets"]){
            if(![asset isKindOfClass:NSDictionary.class] || ![name isEqual:asset[@"name"]] ||
               ![url isEqual:asset[@"browser_download_url"]] || ![asset[@"size"] isKindOfClass:NSNumber.class] ||
               [asset[@"size"] longLongValue]<=0 || [asset[@"size"] longLongValue]>512*1024*1024)continue;
            NSString *digest=asset[@"digest"];
            if(![digest isKindOfClass:NSString.class] || digest.length!=71 || ![digest hasPrefix:@"sha256:"])continue;
            best=@{@"version":version,@"asset":asset,@"notes":[release[@"body"] isKindOfClass:NSString.class]?release[@"body"]:@""};
            installed=build;
        }
    }
    return best;
}
inline bool VerifyDownload(NSURL *file,NSDictionary *asset) {
    NSData *data=[NSData dataWithContentsOfURL:file options:NSDataReadingMappedAlways error:nil];
    if(!data || data.length!=[asset[@"size"] unsignedLongLongValue] || data.length>512*1024*1024)return false;
    unsigned char hash[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(data.bytes,CC_LONG(data.length),hash);
    NSMutableString *digest=[NSMutableString stringWithString:@"sha256:"];
    for(auto byte:hash)[digest appendFormat:@"%02x",byte];
    return [digest isEqual:asset[@"digest"]];
}
}
