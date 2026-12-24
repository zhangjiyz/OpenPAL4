#include "apple_crash_upload.h"
#include "launcher/core/crash/crash_report.h"

#import <CommonCrypto/CommonDigest.h>
#import <TargetConditionals.h>

namespace {
using Completion = void (^)(BOOL, NSString *);

void Finish(Completion completion, BOOL ok, NSString *message) {
    dispatch_async(dispatch_get_main_queue(), ^{ completion(ok, message); });
}

NSURL *ReceiptPath(NSURL *file) { return [file URLByAppendingPathExtension:@"sent"]; }

NSDictionary *PendingReport(NSURL *file, NSString **identifier) {
    if (!file.isFileURL) return nil;
    NSDictionary *attrs = [NSFileManager.defaultManager attributesOfItemAtPath:file.path error:nil];
    // The local export has up to four 64 KiB log tails, possibly JSON-escaped.
    constexpr NSUInteger limit = 2 * 1024 * 1024;
    if (![attrs.fileType isEqual:NSFileTypeRegular] || !attrs.fileSize || attrs.fileSize > limit) return nil;
    NSData *bytes = [NSData dataWithContentsOfURL:file];
    if (!bytes.length || bytes.length > limit) return nil;

    // The same immutable export must retain its ID across restarts and lost receipts.
    unsigned char digest[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(bytes.bytes, static_cast<CC_LONG>(bytes.length), digest);
    NSMutableString *key = [NSMutableString stringWithCapacity:32];
    for (int i = 0; i < 16; ++i) [key appendFormat:@"%02x", digest[i]];
    NSString *sent = [NSString stringWithContentsOfURL:ReceiptPath(file) encoding:NSASCIIStringEncoding error:nil];
    if ([key isEqual:sent]) return nil;

    NSDictionary *report = [NSJSONSerialization JSONObjectWithData:bytes options:0 error:nil];
    if (![report isKindOfClass:NSDictionary.class] ||
        ![report[@"session"] isKindOfClass:NSString.class] || ![report[@"session"] length] ||
        ![report[@"system"] isKindOfClass:NSString.class]) return nil;
    if (identifier) *identifier = key;
    return report;
}

void AppendTail(std::string& text, NSDictionary *report, NSString *name, NSUInteger limit) {
    NSString *value = report[name];
    if (![value isKindOfClass:NSString.class]) return;
    NSData *data = [value dataUsingEncoding:NSUTF8StringEncoding];
    if (!data.length) return;
    std::string_view tail(static_cast<const char *>(data.bytes), data.length);
    if (tail.size() > limit) {
        tail.remove_prefix(tail.size() - limit);
        while (!tail.empty() && (static_cast<unsigned char>(tail.front()) & 0xc0) == 0x80)
            tail.remove_prefix(1);
    }
    text += "\n";
    text += name.UTF8String;
    text += ":\n";
    text += tail;
}

NSData *Payload(NSDictionary *report, NSString *identifier) {
    // Use the interrupted build, not the version installed at upload time.
    NSString *version = [report[@"session"] componentsSeparatedByString:@" "].firstObject;
    if (version.length > 128 || [version rangeOfString:@"^[0-9]+[.][0-9]+[.][0-9]+(-[0-9]+)?$"
                                               options:NSRegularExpressionSearch].location == NSNotFound)
        version = @"unknown";
    NSDictionary *memory = report[@"memory"];
    NSNumber *sample = [memory isKindOfClass:NSDictionary.class] ? memory[@"timestamp_ms"] : nil;
    auto time = [sample isKindOfClass:NSNumber.class] && sample.longLongValue > 0 ? sample.longLongValue : 0;

    // Only send explicitly selected diagnostics. Reserve space for log tails in
    // the shared 16 KiB description; the complete export stays on the device.
    NSMutableDictionary *summary = [NSMutableDictionary dictionary];
    for (NSString *key in @[@"session", @"system", @"device", @"memory", @"loading", @"phase_memory"])
        summary[key] = report[key];
    std::string text = "上次运行中断，原因未知。\n";
    for (NSString *key in @[@"phase_memory", @"loading", @"device", @"memory", @"session", @"system"]) {
        NSData *json = [NSJSONSerialization dataWithJSONObject:summary options:NSJSONWritingSortedKeys error:nil];
        if (json.length && json.length <= 8192) {
            text.append(static_cast<const char *>(json.bytes), json.length);
            break;
        }
        [summary removeObjectForKey:key];
    }
    AppendTail(text, report, @"runtime.log", 4096);
    AppendTail(text, report, @"first-runtime-error.txt", 2048);
    AppendTail(text, report, @"status.json", 1024);
    AppendTail(text, report, @"CombatNSkill.log", 512);
    auto body = pal4::launcher::CrashPayload(TARGET_OS_IOS ? "ios" : "macos", version.UTF8String,
                                            identifier.UTF8String, time, "process", text);
    return body.empty() ? nil : [NSData dataWithBytes:body.data() length:body.size()];
}
} // namespace

// Each ephemeral session has one task and a serial delegate queue. Do not
// forward diagnostic data to a redirect target or buffer a large response.
@interface PAL4CrashReceipt : NSObject <NSURLSessionDataDelegate>
@property(nonatomic, copy) Completion completion;
@property(nonatomic, copy) NSString *identifier;
@property(nonatomic, strong) NSURL *file;
@property(nonatomic, strong) NSMutableData *receipt;
@end

@implementation PAL4CrashReceipt
- (void)URLSession:(NSURLSession *)session task:(NSURLSessionTask *)task
    willPerformHTTPRedirection:(NSHTTPURLResponse *)response newRequest:(NSURLRequest *)request
    completionHandler:(void (^)(NSURLRequest *))completion {
    completion(nil);
}
- (void)URLSession:(NSURLSession *)session dataTask:(NSURLSessionDataTask *)task didReceiveData:(NSData *)data {
    if (data.length > 4096 - _receipt.length) {
        _receipt = nil;
        [task cancel];
    } else {
        [_receipt appendData:data];
    }
}
- (void)URLSession:(NSURLSession *)session task:(NSURLSessionTask *)task didCompleteWithError:(NSError *)error {
    NSInteger code = [(NSHTTPURLResponse *)task.response statusCode];
    if (error || code != 200 || !_receipt.length ||
        !pal4::launcher::CrashAccepted({static_cast<const char *>(_receipt.bytes), _receipt.length},
                                       _identifier.UTF8String)) {
        NSString *why = error.localizedDescription ?: (code == 200 ? @"回执无效" :
            [NSString stringWithFormat:@"HTTP %ld", (long)code]);
        Finish(_completion, NO, [NSString stringWithFormat:@"上传失败（%@）。报告已保留，可重试或导出。", why]);
    } else if (![_identifier writeToURL:ReceiptPath(_file) atomically:YES encoding:NSASCIIStringEncoding error:nil]) {
        Finish(_completion, YES, @"报告已上传，但本机无法保存回执，可能再次提示。");
    } else {
        Finish(_completion, YES, [@"报告已上传，编号：" stringByAppendingString:_identifier]);
    }
}
@end

namespace pal4::apple {
bool HasPendingReport(NSURL *file) { return PendingReport(file, nullptr) != nil; }

NSData *PendingReportPayload(NSURL *file, NSString **identifier) {
    NSString *key = nil;
    NSDictionary *report = PendingReport(file, &key);
    if (identifier) *identifier = key;
    return report ? Payload(report, key) : nil;
}

void UploadReport(NSURL *file, Completion completion) {
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        @autoreleasepool {
            NSString *identifier = nil;
            NSData *body = PendingReportPayload(file, &identifier);
            if (!body.length) {
                Finish(completion, NO, @"没有可上传的运行中断报告。");
                return;
            }
            NSURL *url = [NSURL URLWithString:[NSString stringWithUTF8String:pal4::launcher::crashEndpoint]];
            NSMutableURLRequest *request = [NSMutableURLRequest requestWithURL:url];
            request.HTTPMethod = @"POST";
            request.HTTPBody = body;
            [request setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
            PAL4CrashReceipt *delegate = [PAL4CrashReceipt new];
            delegate.identifier = identifier;
            delegate.file = file;
            delegate.completion = completion;
            delegate.receipt = [NSMutableData data];
            NSURLSessionConfiguration *config = NSURLSessionConfiguration.ephemeralSessionConfiguration;
            config.timeoutIntervalForResource = 30;
            NSURLSession *session = [NSURLSession sessionWithConfiguration:config delegate:delegate delegateQueue:nil];
            [[session dataTaskWithRequest:request] resume];
            [session finishTasksAndInvalidate];
        }
    });
}
} // namespace pal4::apple
