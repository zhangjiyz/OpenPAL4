#include "data_sources.h"
#include "launcher/core/import/data_paths.h"
#include "launcher/core/import/audio_cpk.h"
#include "launcher/core/integrity/data_sha256.h"
#include <chrono>
#include <fstream>
#include <mutex>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif !defined(__SWITCH__)
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace pal4::launcher::data_sources {
using namespace data_detail;
namespace {
using Clock = std::chrono::steady_clock;
constexpr std::size_t maxDocument = 8u << 20;
const std::map<Text, Text> original{
#include "stock_cpks.inc"
};
bool portable(Text path) {
    if (path.starts_with(ui)) {
        const auto member = path.substr(ui.size());
        auto slash = member.find('/');
        return (slash == Text::npos || Has(uiFolders, member.substr(0, slash))) &&
               Has(uiSuffixes,
                   Lower(member.substr(member.rfind('.') == Text::npos ? member.size() : member.rfind('.'))));
    }
    auto name = Lower(path);
    if (name.ends_with(".cpk"))
        return original.contains(name) || name == "gamedata/palsound.cpk" || name == "gamedata/music.cpk";
    if (name.starts_with("gamedata/music/"))
        return name.ends_with(".smp");
    if (name.starts_with("gamedata/palsound/"))
        return name.ends_with(".mp3") || name.ends_with(".wav");
    if (name.starts_with("gamedata/common/"))
        return name.ends_with(".hnt");
    if (name.starts_with("gamedata/cursor/"))
        return name.ends_with(".cur") || name.ends_with(".curx") || name.ends_with(".ico") ||
               name.ends_with(".ani");
    return false;
}
#ifdef PAL4_LAN_TESTING
std::string hashText(Text text) {
    DataSha256 hash;
    hash.Update(text.data(), text.size());
    return hash.Finish();
}
#endif
} // namespace
Manifest Validate(const std::string &doc, const DataLocations &loc, Purpose purpose) {
    Check(doc.size() <= maxDocument, "游戏数据清单过大");
    auto m = ParseManifest(doc, loc, PackageKind::data);
    std::size_t verified = 0;
    for (auto &[name, e] : m.entries) {
        if (e.slot && purpose == Purpose::package) continue;
        Check(!e.slot && portable(name), "资源清单包含非游戏资源：" + name);
        const auto key = Lower(name);
        if (!key.ends_with(".cpk"))
            continue;
        const auto stock = original.find(key);
        if (stock != original.end()) {
            bool valid = stock->second == e.digest;
#ifdef PAL4_LAN_TESTING
            valid = valid || hashText("test-only:" + key) == e.digest;
#endif
            Check(valid, "非原版 CPK，SHA-256 校验失败：" + name);
            ++verified;
        } else {
            const auto kind = key == "gamedata/palsound.cpk" ? audio_cpk::Kind::Sound : audio_cpk::Kind::Music;
            Check(e.digest == audio_cpk::ExpectedDigest(kind), "音频 CPK 校验失败：" + name);
        }
    }
    Check(verified == original.size(), "原版 CPK 不完整");
    return m;
}

namespace {
// Lock is never unlinked: unlinking a locked file permits another process to
// lock a different inode at the same path. Switch runs only one app process;
// the mutex there still protects simultaneous service instances.
std::mutex audioMapMutex;
std::map<fs::path, std::shared_ptr<std::mutex>> audioMutexes;
std::shared_ptr<std::mutex> audioMutexFor(const fs::path &parent) {
    std::lock_guard guard(audioMapMutex);
    auto &entry = audioMutexes[fs::absolute(parent).lexically_normal()];
    if (!entry) entry = std::make_shared<std::mutex>();
    return entry;
}
class AudioLease {
    std::shared_ptr<std::mutex> mutex;
    std::unique_lock<std::mutex> local;
#ifdef _WIN32
    HANDLE handle = INVALID_HANDLE_VALUE;
    OVERLAPPED overlap{};
#elif !defined(__SWITCH__)
    int handle = -1;
#endif
    bool locked = false;
public:
    explicit AudioLease(const fs::path &parent)
        : mutex(audioMutexFor(parent)), local(*mutex, std::try_to_lock) {
        if (!local.owns_lock() || !Directory(parent)) return;
        const auto lock = parent / "audio-stage-v2.lock";
        if (fs::is_symlink(fs::symlink_status(lock))) return;
#ifdef _WIN32
        handle = CreateFileW(lock.c_str(), GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (handle == INVALID_HANDLE_VALUE) return;
        FILE_ATTRIBUTE_TAG_INFO info{};
        if (!GetFileInformationByHandleEx(handle, FileAttributeTagInfo, &info, sizeof(info)) ||
            (info.FileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))) return;
        locked = LockFileEx(handle, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &overlap);
#elif defined(__SWITCH__)
        locked = true;
#else
        handle = open(lock.c_str(), O_CREAT | O_RDWR | O_NOFOLLOW, 0600);
        struct stat info{};
        if (handle >= 0 && fstat(handle, &info) == 0 && S_ISREG(info.st_mode))
            locked = flock(handle, LOCK_EX | LOCK_NB) == 0;
#endif
    }
    ~AudioLease() {
#ifdef _WIN32
        if (handle != INVALID_HANDLE_VALUE) { if (locked) UnlockFileEx(handle, 0, 1, 0, &overlap); CloseHandle(handle); }
#elif !defined(__SWITCH__)
        if (handle >= 0) { if (locked) flock(handle, LOCK_UN); close(handle); }
#endif
    }
    explicit operator bool() const { return locked; }
};
constexpr Text stageMarker = "OpenPAL4 LAN temporary audio v2\n";
constexpr Text markerName = ".openpal4-audio-stage";
bool stageName(Text name) {
    if (!name.starts_with("audio-stage-v2-")) return false;
    name.remove_prefix(15);
    auto split = name.find('-');
    return split != Text::npos && Digits(name.substr(0, split)) && Digits(name.substr(split + 1));
}
void reapAudioStages(const fs::path &parent) {
    for (const auto &entry : fs::directory_iterator(parent)) {
        const auto name = Filename(entry.path());
        if (!stageName(name) || !fs::is_directory(fs::symlink_status(entry.path()))) continue;
        bool safe = true, marked = false;
        for (const auto &child : fs::directory_iterator(entry.path())) {
            const auto filename = Filename(child.path());
            if (!fs::is_regular_file(fs::symlink_status(child.path()))) { safe = false; break; }
            if (filename == markerName) {
                if (fs::file_size(child.path()) != stageMarker.size()) { safe = false; break; }
                std::ifstream in(child.path(), std::ios::binary);
                std::string text((std::istreambuf_iterator<char>(in)), {});
                marked = text == stageMarker;
            } else if (filename != audio_cpk::ArchiveName(audio_cpk::Kind::Sound) &&
                       filename != audio_cpk::ArchiveName(audio_cpk::Kind::Music)) { safe = false; break; }
        }
        if (!safe || !marked) continue;
        std::error_code ec;
        for (auto kind : {audio_cpk::Kind::Sound, audio_cpk::Kind::Music})
            fs::remove(entry.path() / Path(audio_cpk::ArchiveName(kind)), ec);
        // Preserve the marker if an archive could not be removed.
        if (!fs::exists(entry.path() / Path(audio_cpk::ArchiveName(audio_cpk::Kind::Sound))) &&
            !fs::exists(entry.path() / Path(audio_cpk::ArchiveName(audio_cpk::Kind::Music)))) {
            fs::remove(entry.path() / Path(markerName), ec);
            fs::remove(entry.path(), ec);
        }
    }
}
} // namespace
struct AudioStage {
    fs::path parent, path;
    std::unique_ptr<AudioLease> lease;
    explicit AudioStage(fs::path directory) : parent(std::move(directory)) {}
    fs::path output(Text name) {
        if (path.empty()) {
            EnsureDirectory(parent);
            lease = std::make_unique<AudioLease>(parent);
            Check(bool(*lease), "其他任务正在打包音频，请稍后重试");
            try { reapAudioStages(parent); } catch (...) {} // Old unreadable entries must not block transfers.
            const auto tick = static_cast<std::uint64_t>(Clock::now().time_since_epoch().count());
            for (unsigned i = 0; i < 1024; ++i) {
                auto candidate = parent / ("audio-stage-v2-" + std::to_string(tick) + "-" + std::to_string(i));
                std::error_code ec;
                if (fs::create_directory(candidate, ec)) { path = std::move(candidate); break; }
                Check(!ec || ec == std::errc::file_exists, "无法创建音频暂存目录");
            }
            Check(!path.empty(), "无法创建音频暂存目录");
            std::ofstream marker(path / Path(markerName), std::ios::binary | std::ios::trunc);
            marker.write(stageMarker.data(), stageMarker.size()); marker.close();
            Check(bool(marker), "无法标记音频暂存目录");
        }
        return path / Path(name);
    }
    ~AudioStage() {
        if (!path.empty() && lease && *lease) {
            try { reapAudioStages(parent); } catch (...) {}
        }
    }
};

// Packaging rejects unexpected archives even outside the folders included in
// the ZIP. Sharing still sends only its established portable allowlist.
static void CheckStockPaths(const fs::path &base, const Checkpoint &checkpoint) {
    std::set<std::string> seen;
    for (const auto &entry : fs::recursive_directory_iterator(base)) {
        checkpoint("正在核对原版 CPK");
        if (!fs::is_regular_file(Status(entry.path())) || Lower(Filename(entry.path().extension())) != ".cpk")
            continue;
        const auto relative = entry.path().lexically_relative(base).generic_u8string();
        auto key = Lower("gamedata/" + std::string(reinterpret_cast<const char *>(relative.data()), relative.size()));
        Check(portable(key), "请移出非原版 CPK：" + key);
        Check(seen.insert(key).second, "CPK 路径重复：" + key);
    }
    for (const auto &[name, _] : original)
        Check(seen.contains(std::string(name)), "缺少原版 CPK：" + std::string(name));
}

Prepared Prepare(const DataLocations &loc, const fs::path &scratch, bool needUi,
                 Purpose purpose, const Checkpoint &checkpoint) {
    Prepared result;
    result.audio = std::make_shared<AudioStage>(scratch);
    Check(!loc.root.empty() && Directory(loc.root), "尚未选择游戏目录");
    Lookup lookup(loc);
    const auto base = lookup.Child(loc.root, "gamedata");
    if (purpose == Purpose::package) CheckStockPaths(base, checkpoint);
    auto &files = result.files;
    auto add = [&](const std::string &name, const fs::path &path) {
        if (!portable(name))
            return;
        Check(fs::is_regular_file(Status(path)), "缺少游戏资源：" + name);
        const auto size = fs::file_size(path);
        Check(files.size() < 50000 && size <= maxPayload - result.total, "游戏数据过多");
        Check(files.emplace(name, path).second, "游戏资源重名");
        result.total += size;
        checkpoint(purpose == Purpose::package ? "正在整理游戏数据" : "正在整理共享文件");
    };
    for (auto file : cpks)
        add("gamedata/" + std::string(file), lookup.Child(base, file));
    auto tree = [&](const std::string &prefix, const fs::path &dir) {
        Check(Directory(dir), "缺少游戏目录：" + prefix);
        for (auto &entry : fs::recursive_directory_iterator(dir)) {
            if (!fs::is_regular_file(Status(entry.path())))
                continue;
            const auto path = entry.path().lexically_relative(dir).generic_u8string();
            add(prefix + std::string(reinterpret_cast<const char *>(path.data()), path.size()), entry.path());
        }
    };
    for (Text folder : {"Common", "cursor", "PALWorld"})
        tree("gamedata/" + std::string(folder) + "/", lookup.Child(base, folder));
#ifdef PAL4_LAN_TESTING
    // Synthetic fixtures have no original audio and cannot produce a stock digest.
    bool synthetic = false;
    {
        auto marker = lookup.Child(base, "2d.cpk");
        constexpr Text sentinel = "test-only:gamedata/2d.cpk";
        std::string value;
        if (fs::is_regular_file(Status(marker)) && fs::file_size(marker) == sentinel.size()) {
            std::ifstream input(marker, std::ios::binary);
            value.assign(std::istreambuf_iterator<char>(input), {});
        }
        synthetic = value == sentinel &&
                    !fs::exists(Status(lookup.Child(base, audio_cpk::ArchiveName(audio_cpk::Kind::Sound)))) &&
                    !fs::exists(Status(lookup.Child(base, audio_cpk::ArchiveName(audio_cpk::Kind::Music))));
    }
    if (synthetic) {
        for (Text folder : {"Music", "PALSound"})
            tree("gamedata/" + std::string(folder) + "/", lookup.Child(base, folder));
    } else
#endif
    for (const auto kind : {audio_cpk::Kind::Sound, audio_cpk::Kind::Music}) {
        const auto name = audio_cpk::ArchiveName(kind);
        auto archive = lookup.Child(base, name);
        const auto archiveStatus = Status(archive);
        Check(!fs::exists(archiveStatus) || fs::is_regular_file(archiveStatus), "音频 CPK 路径无效");
        if (!fs::exists(archiveStatus)) {
            const Text folder = kind == audio_cpk::Kind::Sound ? "PALSound" : "Music";
            auto source = lookup.Child(base, folder);
            if (purpose == Purpose::package && kind == audio_cpk::Kind::Sound && !Directory(source))
                source = lookup.Resolve("gamepatch/gamedata/PALSound");
            Check(Directory(source), "缺少音频数据目录：" + std::string(folder));
            std::vector<fs::path> members;
            for (const auto &entry : fs::recursive_directory_iterator(source)) {
                if (!fs::is_regular_file(Status(entry.path()))) continue;
                const auto ext = Lower(Filename(entry.path().extension()));
                if ((kind == audio_cpk::Kind::Sound && (ext == ".wav" || ext == ".mp3")) ||
                    (kind == audio_cpk::Kind::Music && ext == ".smp")) members.push_back(entry.path());
                checkpoint("正在整理音频文件");
            }
            archive = result.audio->output(name);
            audio_cpk::Build(kind, members, archive, [&] {
                checkpoint(kind == audio_cpk::Kind::Sound ? "正在打包 PALSound.cpk" : "正在打包 Music.cpk");
                return true;
            });
        }
        add("gamedata/" + std::string(name), archive);
    }
    if (needUi) {
        auto dir = CompleteUi(loc.standaloneUi) ? loc.standaloneUi : lookup.Resolve(ui.substr(0, ui.size() - 1));
        if (!CompleteUi(dir))
            dir = lookup.Resolve("ui/rmlui");
        tree(std::string(ui), dir);
    }
    return result;
}
void Cleanup(const fs::path &parent) noexcept {
    try {
        if (parent.empty() || !fs::is_directory(fs::symlink_status(parent))) return;
        AudioLease lease(parent);
        if (lease) reapAudioStages(parent);
    } catch (...) {} // Cleanup must never prevent the launcher from starting.
}
#ifdef PAL4_LAN_TESTING
bool TestLease(const fs::path &parent) {
    AudioStage stage(parent);
    const auto file = stage.output("Music.cpk");
    std::ofstream(file, std::ios::binary) << "active";
    std::thread other([&] { Cleanup(parent); });
    other.join();
    return fs::exists(file);
}
#endif
} // namespace pal4::launcher::data_sources
