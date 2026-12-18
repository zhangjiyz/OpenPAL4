#import <Foundation/Foundation.h>
#include "apple_player.h"
#include "feedback_upload.h"
#include <fstream>

// Never forward an annotated screenshot to a redirect target.
@interface PAL4FeedbackDelegate : NSObject <NSURLSessionTaskDelegate>
@end
@implementation PAL4FeedbackDelegate
- (void)URLSession:(NSURLSession *)session task:(NSURLSessionTask *)task
    willPerformHTTPRedirection:(NSHTTPURLResponse *)response newRequest:(NSURLRequest *)request
    completionHandler:(void (^)(NSURLRequest *))completion {
    completion(nil);
}
@end

namespace pal4::sdl_game {
namespace fs = std::filesystem;
std::string FeedbackDeviceId() { return {}; } // GameFeedback persists its random, app-local UUID.

FeedbackUploadResult UploadGameFeedback(std::string_view body) {
    @autoreleasepool {
        NSData *bytes = [NSData dataWithBytes:body.data() length:body.size()];
        NSDictionary *draft = [NSJSONSerialization JSONObjectWithData:bytes options:0 error:nil];
        NSString *identifier = draft[@"reportId"];
        if (![[NSUUID alloc] initWithUUIDString:identifier]) return {false, "报告编号无效"};
        if (body.size() > 8 * 1024 * 1024) return {false, "报告超过 8 MB"};
        NSURL *url = [NSURL URLWithString:@"https://pal4.pal4funs.top/v1/game-feedback"];
        NSMutableURLRequest *request = [NSMutableURLRequest requestWithURL:url];
        request.HTTPMethod = @"POST";
        request.HTTPBody = bytes;
        [request setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
        NSURLSessionConfiguration *config = NSURLSessionConfiguration.ephemeralSessionConfiguration;
        config.timeoutIntervalForResource = 30;
        NSURLSession *session = [NSURLSession sessionWithConfiguration:config
            delegate:[PAL4FeedbackDelegate new] delegateQueue:nil];
        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        __block BOOL ok = NO;
        // Only called by GameFeedback's background worker.
        [[session dataTaskWithRequest:request completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
            NSInteger code = [(NSHTTPURLResponse *)response statusCode];
            if (!error && (code == 200 || code == 201) && data.length && data.length <= 4096) {
                id reply = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
                ok = [reply isKindOfClass:NSDictionary.class] && [identifier isEqual:reply[@"reportId"]];
            }
            dispatch_semaphore_signal(done);
        }] resume];
        dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
        [session finishTasksAndInvalidate];
        return {bool(ok), ok ? identifier.UTF8String : "网络异常或未收到有效回执"};
    }
}

// The marker records an interrupted session, not a proven crash. iOS may also
// terminate a background process normally. Preserve bounded log tails locally.
void PrepareAppleReports(const fs::path& root) {
    const auto reports = root / "reports";
    const auto marker = root / ".playing";
    if (!fs::exists(marker)) return;
    NSMutableDictionary *report = [NSMutableDictionary dictionary];
    report[@"session"] = [NSString stringWithContentsOfFile:@(marker.c_str())
        encoding:NSUTF8StringEncoding error:nil] ?: @"上次运行未正常结束";
    report[@"system"] = NSProcessInfo.processInfo.operatingSystemVersionString;
    for (auto file : {"runtime.log", "status.json", "first-runtime-error.txt", "CombatNSkill.log"}) {
        auto path = root / "logs" / file;
        if (!fs::is_regular_file(path) || fs::last_write_time(path)<fs::last_write_time(marker)) continue;
        std::ifstream input(path,std::ios::binary);
        auto size = fs::file_size(path);
        if (size>65536) input.seekg(size-65536);
        std::string tail(65536,'\0');
        input.read(tail.data(),tail.size());
        tail.resize(input.gcount());
        for (size_t i=0;i<4 && i<tail.size();++i) {
            NSString *text = [[NSString alloc] initWithBytes:tail.data()+i length:tail.size()-i encoding:NSUTF8StringEncoding];
            if (text) { report[@(file)]=text; break; }
        }
    }
    fs::create_directories(reports);
    NSData *data = [NSJSONSerialization dataWithJSONObject:report options:NSJSONWritingPrettyPrinted error:nil];
    if ([data writeToFile:@((reports / "last-interruption.json").c_str()) atomically:YES])
        fs::remove(marker);
}

int RunAppleGame(int argc,char** argv,PlayerHost& host,RunPlayer run) {
    auto root = host.Defaults().saves;
    const auto marker = root / ".playing";
    std::ofstream(marker) << appleSettings.version << " " << NSDate.date.description.UTF8String;
    int result = run(argc,argv,host);
    std::error_code ec;
    if (!result) fs::remove(marker,ec);
    return result;
}
}
