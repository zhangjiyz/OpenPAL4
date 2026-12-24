#include "../apple_crash_upload.h"
#include "launcher/core/crash/crash_report.h"
#import <TargetConditionals.h>
#include <cassert>

using namespace pal4::apple;

// Exercise the same read-only path as upload, never start a network session.
int main() {
    @autoreleasepool {
        NSFileManager *manager = NSFileManager.defaultManager;
        NSURL *dir = [manager.temporaryDirectory URLByAppendingPathComponent:NSUUID.UUID.UUIDString];
        assert([manager createDirectoryAtURL:dir withIntermediateDirectories:NO attributes:nil error:nil]);
        NSURL *file = [dir URLByAppendingPathComponent:@"last-interruption.json"];
        NSURL *receipt = [file URLByAppendingPathExtension:@"sent"];
        assert(!HasPendingReport(file));
        for (NSString *bad in @[@"", @"{", @"[]", @"{}", @"{\"session\":false,\"system\":\"test\"}"]) {
            assert([bad writeToURL:file atomically:YES encoding:NSUTF8StringEncoding error:nil]);
            assert(!HasPendingReport(file) && !PendingReportPayload(file, nullptr));
        }
        NSString *log = [@"discard-prefix" stringByPaddingToLength:6000 withString:@"测" startingAtIndex:0];
        NSDictionary *report = @{@"session":@"0.1.27-28 test", @"system":@"test",
            @"memory":@{@"timestamp_ms":@123}, @"extra":@"private-marker",
            @"runtime.log":[log stringByAppendingString:@"日志尾部"]};
        NSData *original = [NSJSONSerialization dataWithJSONObject:report options:0 error:nil];
        assert([original writeToURL:file atomically:YES]);
        assert(HasPendingReport(file));
        NSString *key = nil;
        NSData *payload = PendingReportPayload(file, &key);
        assert(payload && key && pal4::launcher::CrashIdValid(key.UTF8String));
        assert([payload isEqual:PendingReportPayload(file, nullptr)]);
        NSDictionary *body = [NSJSONSerialization JSONObjectWithData:payload options:0 error:nil];
        assert([body[@"reportId"] isEqual:key]);
        assert([body[@"platform"] isEqual:(TARGET_OS_IOS ? @"ios" : @"macos")]);
        assert([body[@"version"] isEqual:@"0.1.27-28"] && [body[@"reason"] isEqual:@"process"]);
        assert([body[@"crashTimeMs"] isEqual:@123]);
        NSString *text = body[@"description"];
        assert([text lengthOfBytesUsingEncoding:NSUTF8StringEncoding] <= 16384);
        assert([text hasSuffix:@"日志尾部"] && ![text containsString:@"discard-prefix"]);
        assert(![text containsString:@"private-marker"]);
        assert([key writeToURL:receipt atomically:YES encoding:NSASCIIStringEncoding error:nil]);
        assert(!HasPendingReport(file) && !PendingReportPayload(file, nullptr));
        assert([original isEqual:[NSData dataWithContentsOfURL:file]]);
        NSDictionary *next = @{@"session":@"0.1.28-29 test", @"system":@"test"};
        NSData *other = [NSJSONSerialization dataWithJSONObject:next options:0 error:nil];
        assert([other writeToURL:file atomically:YES] && HasPendingReport(file));
        NSString *newKey = nil;
        NSData *newPayload = PendingReportPayload(file, &newKey);
        assert(newPayload && ![key isEqual:newKey]);
        body = [NSJSONSerialization JSONObjectWithData:newPayload options:0 error:nil];
        assert([body[@"crashTimeMs"] isEqual:@0]);
        assert([manager removeItemAtURL:dir error:nil]);
    }
}
