#include "resources.h"
#include "launcher/core/import/data_paths.h"
#include "launcher/core/import/data_sources.h"
#include "launcher/core/integrity/data_sha256.h"
#include <fstream>
#include <sstream>

namespace pal4::launcher::lan {
namespace {
using namespace data_detail;
constexpr std::size_t maxDocument = 8u << 20, block = 65536;
std::string hashText(Text text) {
    DataSha256 hash;
    hash.Update(text.data(), text.size());
    return hash.Finish();
}
struct Meter {
    Session &session;
    const Progress &progress;
    Clock::time_point last = Clock::now();
    std::uint64_t done{}, total{};
    void advance(const char *step, std::uint64_t amount = 0, bool heartbeat = false) {
        done += amount;
        progress(step, done, total);
        if (heartbeat && Clock::now() - last > std::chrono::seconds(3)) {
            session.send('W');
            last = Clock::now();
        }
    }
};
std::string awaitDocument(Session &s, char type) {
    for (;;) {
        auto [kind, doc] = s.next(maxDocument, 120);
        if (kind == 'W' && doc.empty())
            continue;
        if (kind == 'E')
            throw std::runtime_error("对方无法共享：请确认原版 CPK 和界面资源完整");
        Check(kind == type, "对方数据清单不可用");
        return doc;
    }
}
void readFile(const fs::path &file, std::uint64_t offset, std::uint64_t end, const auto &accept) {
    Check(offset <= end && fs::is_regular_file(Status(file)) && fs::file_size(file) == end,
          "共享期间资源发生变化，请重试");
    std::ifstream in(file, std::ios::binary);
    Check(bool(in.seekg(static_cast<std::streamoff>(offset))), "无法读取游戏资源");
    std::vector<char> buffer(static_cast<std::size_t>(std::min<std::uint64_t>(block, end - offset)));
    while (offset < end) {
        auto n = static_cast<std::size_t>(std::min<std::uint64_t>(end - offset, buffer.size()));
        Check(bool(in.read(buffer.data(), n)), "读取游戏资源失败");
        accept(Text(buffer.data(), n));
        offset += n;
    }
}
} // namespace
void cleanupAudioStages(const fs::path &parent) noexcept { data_sources::Cleanup(parent); }
#ifdef PAL4_LAN_TESTING
bool audioStageSurvivesConcurrentCleanup(const fs::path &parent) { return data_sources::TestLease(parent); }
#endif
void serveData(Session &session, const DataLocations &loc, const fs::path &privateDirectory, const Progress &progress) {
    data_sources::Prepared prepared;
    Meter meter{session, progress};
    const auto request = session.receive('U', 1);
    auto &files = prepared.files;
    std::string doc = "OPENPAL4-DATA-1\n";
    try {
        prepared = data_sources::Prepare(loc, privateDirectory, request != "0", data_sources::Purpose::sharing,
            [&](const char *label) { meter.advance(label, 0, true); });
        meter.total = prepared.total;
        for (auto &[name, file] : files) {
            DataSha256 digest;
            const auto length = fs::file_size(file);
            readFile(file, 0, length, [&](Text bytes) {
                digest.Update(bytes.data(), bytes.size());
                meter.advance("正在校验共享资源", bytes.size(), true);
            });
            doc += std::to_string(length) + "\t" + digest.Finish() + "\t" + name + "\n";
        }
        (void)data_sources::Validate(doc, loc, data_sources::Purpose::sharing);
    } catch (...) {
        try {
            session.send('E');
        } catch (...) {
        }
        throw;
    }
    session.send('M', doc);
    auto requestPlan = awaitDocument(session, 'R');
    Text plan = requestPlan;
    std::vector<std::pair<fs::path, std::uint64_t>> missing;
    meter.total = 0;
    meter.done = 0;
    for (auto &[name, file] : files) {
        auto end = plan.find('\n');
        Check(end != std::string::npos && end <= 12, "无效的数据传输请求");
        if (plan[0] != '-') {
            std::uint64_t offset{};
            const auto size = fs::file_size(file);
            auto result = std::from_chars(plan.data(), plan.data() + end, offset);
            Check(result.ec == std::errc{} && result.ptr == plan.data() + end && offset <= size,
                  "无效的续传位置");
            missing.emplace_back(file, offset);
            meter.total += size - offset;
        }
        plan.remove_prefix(end + 1);
    }
    Check(plan.empty(), "无效的数据传输计划");
    for (auto &[file, offset] : missing)
        readFile(file, offset, fs::file_size(file), [&](Text bytes) {
            session.send('B', bytes);
            meter.advance("正在发送游戏数据", bytes.size());
        });
    session.send('F');
    session.receive('K', 0, 300);
}
void receiveData(Session &session, const DataLocations &loc, const Progress &progress) {
    Check(!loc.root.empty(), "请先选择游戏目录");
    EnsureDirectory(loc.root);
    Lookup lookup(loc);
    const bool needUi = !CompleteUi(loc.standaloneUi) &&
                        !CompleteUi(lookup.Resolve(ui.substr(0, ui.size() - 1))) &&
                        !CompleteUi(lookup.Resolve("ui/rmlui"));
    session.send('U', needUi ? "1" : "0");
    progress("等待对方校验游戏资源", 0, 0);
    auto manifest = data_sources::Validate(awaitDocument(session, 'M'), loc, data_sources::Purpose::sharing);
    Check(needUi == manifest.hasUi, "缺少对应的游戏界面数据");
    const auto stage = loc.root / ".openpal4-lan-stage";
    EnsureDirectory(stage);
    Meter meter{session, progress};
    meter.total = manifest.total;
    std::string plan;
    std::uint64_t required = 0;
    for (auto &[name, e] : manifest.entries) {
        e.target = lookup.Resolve(name);
        if (fs::exists(Status(e.target))) {
            Check(fs::is_regular_file(Status(e.target)) && fs::file_size(e.target) == e.size,
                  "已有不同文件，未覆盖：" + name);
            DataSha256 digest;
            readFile(e.target, 0, e.size, [&](Text bytes) {
                digest.Update(bytes.data(), bytes.size());
                meter.advance("正在比对本机资源", bytes.size(), true);
            });
            Check(digest.Finish() == e.digest, "已有不同文件，未覆盖：" + name);
            plan += "-\n";
            continue;
        }
        e.stage = stage / hashText(name + ":" + e.digest);
        auto state = Status(e.stage);
        std::uint64_t offset = 0;
        if (fs::exists(state)) {
            Check(fs::is_regular_file(state), "续传目录异常");
            offset = fs::file_size(e.stage);
            Check(offset <= e.size, "续传片段过长");
        }
        plan += std::to_string(offset) + "\n";
        required += e.size - offset;
        meter.advance("正在比对本机资源", 0, true);
    }
    std::error_code ec;
    auto space = fs::space(stage, ec);
    Check(ec || space.available >= required, "游戏数据所需空间不足");
    session.send('R', plan);
    for (auto &[name, e] : manifest.entries) {
        if (e.stage.empty())
            continue;
        DataSha256 digest;
        auto received = fs::exists(Status(e.stage)) ? fs::file_size(e.stage) : 0;
        if (received)
            readFile(e.stage, 0, received, [&](Text bytes) {
                digest.Update(bytes.data(), bytes.size());
                meter.advance("校验续传片段", bytes.size());
            });
        std::ofstream out(e.stage, std::ios::binary | std::ios::app);
        Check(bool(out), "无法暂存游戏数据");
        while (received < e.size) {
            auto bytes = session.receive('B', block);
            Check(!bytes.empty() && bytes.size() <= e.size - received, "游戏资源长度不正确");
            Check(bool(out.write(bytes.data(), bytes.size())), "写入失败，请检查可用空间");
            digest.Update(bytes.data(), bytes.size());
            received += bytes.size();
            meter.advance("正在接收游戏数据", bytes.size());
        }
        out.close();
        Check(bool(out), "保存游戏资源失败");
        if (digest.Finish() != e.digest) {
            fs::remove(e.stage);
            throw std::runtime_error("资源校验失败，请重新获取：" + name);
        }
    }
    session.receive('F', 0);
    progress("正在安装已校验的游戏数据", manifest.total, manifest.total);
    PublishMissing(loc, manifest);
    for (auto &[name, e] : manifest.entries)
        if (!e.stage.empty())
            fs::remove(e.stage, ec);
    fs::remove(stage, ec);
    const auto failure = DataReadinessError(loc);
    Check(failure.empty(), failure);
    session.send('K');
}
} // namespace pal4::launcher::lan
