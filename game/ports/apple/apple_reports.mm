#import <Foundation/Foundation.h>
#include "apple_player.h"
#include "feedback_upload.h"
#include "ui/game/loading_diagnostics.h"
#include <mach/mach.h>
#include <sys/sysctl.h>
#if TARGET_OS_IOS
#include <os/proc.h>
#endif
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

namespace {
using portable::LoadingDiagnostics;
constexpr auto checkpointName = ".playing.json";

NSDictionary *DeviceInfo() {
    char hardware[128]{};
    size_t size = sizeof hardware;
    const char *key = TARGET_OS_IOS ? "hw.machine" : "hw.model";
    NSString *model = sysctlbyname(key,hardware,&size,nullptr,0) == 0 ? @(hardware) : @"unknown";
#if TARGET_OS_SIMULATOR
    model = NSProcessInfo.processInfo.environment[@"SIMULATOR_MODEL_IDENTIFIER"] ?: model;
#endif
    return @{@"model":model, @"simulator":@(bool(TARGET_OS_SIMULATOR)),
             @"physical_memory_bytes":@(NSProcessInfo.processInfo.physicalMemory)};
}

NSDictionary *MemorySample() {
    NSMutableDictionary *sample = [NSMutableDictionary dictionary];
    sample[@"timestamp_ms"] = @((int64_t)(NSDate.date.timeIntervalSince1970 * 1000));
    task_vm_info_data_t vm{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&vm), &count) == KERN_SUCCESS) {
        if (count >= TASK_VM_INFO_REV1_COUNT) sample[@"footprint_bytes"] = @(vm.phys_footprint);
        if (count >= TASK_VM_INFO_REV3_COUNT && vm.ledger_phys_footprint_peak > 0)
            sample[@"peak_footprint_bytes"] = @(vm.ledger_phys_footprint_peak);
    }
#if TARGET_OS_IOS
    // Headroom for this app. A zero reading is meaningful and must be preserved.
    sample[@"app_available_bytes"] = @(os_proc_available_memory());
#else
    // macOS has no iOS-style app limit API. Keep free pages explicitly separate.
    vm_statistics64_data_t stats{};
    count = HOST_VM_INFO64_COUNT;
    auto host = mach_host_self();
    if (host_statistics64(host, HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&stats), &count) == KERN_SUCCESS)
        sample[@"system_free_bytes"] = @(uint64_t(stats.free_count) * vm_page_size);
    mach_port_deallocate(mach_task_self(), host);
#endif
    return sample;
}

// Keep one atomic checkpoint separate from .playing: its mtime must continue
// to identify logs created after the start of this session.
struct Checkpoint {
    NSString *path;
    NSMutableDictionary *data;
    dispatch_queue_t queue = dispatch_queue_create("org.openpal4.diagnostics", DISPATCH_QUEUE_SERIAL);
    dispatch_source_t timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, queue);
    static thread_local Checkpoint *active;

    Checkpoint(const fs::path& root, NSString *session)
        :path(@((root / checkpointName).c_str())),
         data([@{@"session":session, @"device":DeviceInfo()} mutableCopy]) {
        Write({});
        // A synchronous resource read can block the game thread for seconds.
        // The timer only touches copies of the latest snapshot on this queue.
        dispatch_source_set_event_handler(timer, ^{ Write({}); });
        SetInterval(false);
        dispatch_activate(timer);
        active = this;
        LoadingDiagnostics::on_snapshot = [](std::string_view json) noexcept {
            auto *recorder = active;
            dispatch_sync(recorder->queue, ^{ recorder->Write(json); });
        };
    }
    ~Checkpoint() {
        LoadingDiagnostics::on_snapshot = nullptr;
        active = nullptr;
        dispatch_source_cancel(timer);
        dispatch_sync(queue, ^{}); // Finish any in-flight write before removing the marker.
    }
    void SetInterval(bool loading) {
        const auto interval = (loading ? 250 : 2000) * NSEC_PER_MSEC;
        dispatch_source_set_timer(timer, dispatch_time(DISPATCH_TIME_NOW, interval), interval, interval / 10);
    }
    void Write(std::string_view loading) noexcept {
        @autoreleasepool {
            NSDictionary *memory = MemorySample();
            data[@"memory"] = memory;
            if (!loading.empty()) {
                NSData *bytes = [NSData dataWithBytes:loading.data() length:loading.size()];
                NSDictionary *snapshot = [NSJSONSerialization JSONObjectWithData:bytes options:0 error:nil];
                if ([snapshot isKindOfClass:NSDictionary.class]) {
                    bool inProgress = [snapshot[@"state"] isEqual:@"loading"];
                    if (inProgress != bool([data[@"loading"][@"state"] isEqual:@"loading"]))
                        SetInterval(inProgress);
                    if (![snapshot[@"generation"] isEqual:data[@"loading"][@"generation"]] ||
                        (inProgress && ![snapshot[@"phase"] length]))
                        data[@"phase_memory"] = [NSMutableArray array];
                    data[@"loading"] = snapshot;
                    NSMutableArray *history = data[@"phase_memory"];
                    if (history.count >= 32) [history removeObjectAtIndex:0];
                    [history addObject:@{@"state":snapshot[@"state"], @"phase":snapshot[@"phase"],
                                         @"memory":memory}];
                }
            }
            NSData *bytes = [NSJSONSerialization dataWithJSONObject:data options:0 error:nil];
            [bytes writeToFile:path options:NSDataWritingAtomic error:nil];
        }
    }
};
thread_local Checkpoint *Checkpoint::active = nullptr;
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
    NSString *checkpoint = @((root / checkpointName).c_str());
    NSData *bytes = [NSData dataWithContentsOfFile:checkpoint];
    if (bytes.length && bytes.length <= 65536) {
        NSDictionary *saved = [NSJSONSerialization JSONObjectWithData:bytes options:0 error:nil];
        if ([saved isKindOfClass:NSDictionary.class] && [saved[@"session"] isEqual:report[@"session"]])
            for (NSString *key in @[@"device", @"memory", @"loading", @"phase_memory"])
                report[key] = saved[key];
    }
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
    if ([data writeToFile:@((reports / "last-interruption.json").c_str()) atomically:YES]) {
        fs::remove(marker);
        [NSFileManager.defaultManager removeItemAtPath:checkpoint error:nil];
    }
}

int RunAppleGame(int argc,char** argv,PlayerHost& host,RunPlayer run) {
    auto root = host.Defaults().saves;
    const auto marker = root / ".playing";
    NSString *session = [NSString stringWithFormat:@"%s %@", appleSettings.version.c_str(), NSDate.date];
    std::ofstream(marker) << session.UTF8String;
    int result;
    {
        Checkpoint checkpoint(root,session);
        result = run(argc,argv,host);
    }
    std::error_code ec;
    if (!result) {
        fs::remove(marker,ec);
        fs::remove(root / checkpointName,ec);
    }
    return result;
}
}
