#include "saves.h"
#include "launcher/core/import/data_manifest.h"
#include "launcher/core/import/save_export.h"
#include "launcher/core/integrity/data_sha256.h"

#include <chrono>
#include <cstring>
#include <fstream>
#include <vector>
#include <limits>

namespace pal4::launcher::lan {
namespace {
using namespace data_detail;
using Version = std::map<std::string, std::uint64_t>;
struct File {
    std::uint64_t size{};
    std::string digest;
    auto operator<=>(const File &) const = default;
};
using Files = std::map<std::string, File>; // fixed extensions, never paths
struct SlotInfo {
    Version clock;
    Files files;
    bool operator==(const SlotInfo &) const = default;
};
using Index = std::map<unsigned, SlotInfo>;
struct LocalFile {
    fs::path path;
    std::uint64_t size;
};
using Paths = std::map<unsigned, std::map<std::string, LocalFile>>;
constexpr unsigned slots = 100; // native save/load menu: 10 pages of 10
constexpr std::size_t maxIndex = 1u << 20;
constexpr std::uint64_t maxFile = 64ull << 20;
constexpr Text invalid = "局域网存档清单格式无效";
constexpr Text changed = "同步期间存档已变化，请重新同步";

bool Hex(Text value, std::size_t size) {
    return value.size() == size && value.find_first_not_of("0123456789abcdef") == Text::npos;
}
Text Take(Text &source, char delimiter) {
    const auto end = source.find(delimiter);
    Check(end != Text::npos && end > 0, invalid);
    const auto value = source.substr(0, end);
    source.remove_prefix(end + 1);
    return value;
}
std::uint64_t Number(Text value) {
    std::uint64_t result{};
    Check(Digits(value) && (value.size() == 1 || value.front() != '0') &&
              std::from_chars(value.data(), value.data() + value.size(), result).ec == std::errc{},
          invalid);
    return result;
}
// One row per slot. Device counters travel with the content, including edits
// made while disconnected. A missing local slot retains its clock privately.
std::string Encode(const Index &index, Text id, bool history) {
    std::string out = "PAL4-LAN-SAVES-1\t" + std::string(id) + "\n";
    for (const auto &[slot, entry] : index) {
        if (!history && entry.files.empty())
            continue;
        out += std::to_string(slot) + "\t";
        for (const auto &[device, value] : entry.clock)
            out += device + ":" + std::to_string(value) + ",";
        out += "\t";
        for (const auto &[ext, file] : entry.files)
            out += ext + ":" + std::to_string(file.size) + ":" + file.digest + ",";
        out += "\n";
        Check(out.size() <= maxIndex, "存档同步历史过大");
    }
    return out;
}
Index Decode(Text text, Text id, bool history) {
    Check(text.size() <= maxIndex && Hex(id, 32) && Take(text, '\t') == "PAL4-LAN-SAVES-1" &&
              Take(text, '\n') == id,
          invalid);
    Index result;
    while (!text.empty()) {
        auto line = Take(text, '\n');
        const auto number = Number(Take(line, '\t'));
        Check(number < slots && !result.contains(static_cast<unsigned>(number)), invalid);
        auto &entry = result[static_cast<unsigned>(number)];
        auto clocks = Take(line, '\t');
        while (!clocks.empty()) {
            auto pair = Take(clocks, ',');
            const auto device = Take(pair, ':');
            const auto count = Number(pair);
            Check(Hex(device, 32) && count && entry.clock.emplace(device, count).second, invalid);
        }
        while (!line.empty()) {
            auto field = Take(line, ',');
            const auto ext = Take(field, ':');
            const auto size = Number(Take(field, ':'));
            Check(Has(saveSuffixes, ext) && size && size <= maxFile && Hex(field, 64) &&
                      entry.files.emplace(ext, File{size, std::string(field)}).second,
                  invalid);
        }
        Check((history && entry.files.empty()) || entry.files.contains(".dat"), invalid);
    }
    return result;
}

Paths Collect(const fs::path &dir) {
    Paths paths;
    const auto status = fs::symlink_status(dir);
    if (!fs::exists(status))
        return paths;
    Check(fs::is_directory(status), "存档位置不是普通目录");
    for (const auto &item : fs::directory_iterator(dir)) {
        const auto raw = item.path().filename().u8string();
        const auto name = Lower(Text(reinterpret_cast<const char *>(raw.data()), raw.size()));
        const auto slot = Slot(name);
        if (!slot || *slot >= slots)
            continue;
        const auto ext = name.substr(name.find('.'));
        Check(fs::is_regular_file(item.symlink_status()) &&
                  paths[*slot].emplace(ext, LocalFile{item.path(), item.file_size()}).second,
              "存档槽内有链接或重复文件，无法安全同步");
    }
    std::erase_if(paths, [](const auto &pair) { return !pair.second.contains(".dat"); });
    return paths;
}

// Launcher-level envelope checks, not a replacement for the game's full
// decoder. Read the length-prefixed scene label without allocating from it.
void Validate(std::ifstream &in, Text ext, std::uint64_t size) {
    unsigned char bytes[32]{};
    auto read = [&](std::size_t n) {
        Check(bool(in.read(reinterpret_cast<char *>(bytes), n)), "存档或预览图已截断");
    };
    auto word = [&] {
        read(4);
        return std::uint32_t(bytes[0]) | std::uint32_t(bytes[1]) << 8 | std::uint32_t(bytes[2]) << 16 |
               std::uint32_t(bytes[3]) << 24;
    };
    if (ext == ".dat") {
        constexpr Text marker = "GA_SERIALIZE_FLAG";
        const auto offset = 4ull + word() + 52;
        Check(offset + 4 + marker.size() <= size && in.seekg(offset) && word() == marker.size(),
              "存档头无效");
        read(marker.size());
        Check(Text(reinterpret_cast<char *>(bytes), marker.size()) == marker, "存档标记无效");
    } else if (ext == ".png") {
        read(24);
        Check(size >= 33 && !std::memcmp(bytes, "\x89PNG\r\n\x1a\n\0\0\0\rIHDR", 16) &&
                  (bytes[16] || bytes[17] || bytes[18] || bytes[19]) &&
                  (bytes[20] || bytes[21] || bytes[22] || bytes[23]),
              "PNG 预览图无效");
    } else if (ext == ".bmp") {
        read(2);
        Check(size >= 26 && bytes[0] == 'B' && bytes[1] == 'M' && word() == size, "BMP 预览图无效");
    } else {
        read(3);
        Check(bytes[0] == 0xff && bytes[1] == 0xd8 && bytes[2] == 0xff, "JPEG 预览图无效");
        in.seekg(-2, std::ios::end);
        read(2);
        Check(bytes[0] == 0xff && bytes[1] == 0xd9, "JPEG 预览图已截断");
    }
    in.seekg(0);
}
File Inspect(const fs::path &path, Text ext, const Saves::Write &write = {}) {
    Check(fs::is_regular_file(fs::symlink_status(path)), changed);
    const auto size = fs::file_size(path);
    Check(size && size <= maxFile, "存档或预览图为空或超过 64 MiB");
    std::ifstream in(path, std::ios::binary);
    Validate(in, ext, size);
    DataSha256 hash;
    std::vector<char> buffer(65536);
    for (auto remaining = size; remaining;) {
        const auto count = static_cast<std::size_t>(std::min<std::uintmax_t>(buffer.size(), remaining));
        Check(bool(in.read(buffer.data(), count)), changed);
        hash.Update(buffer.data(), count);
        if (write)
            write(buffer.data(), count);
        remaining -= count;
    }
    Check(in.peek() == std::char_traits<char>::eof() && !in.bad(), changed);
    return {size, hash.Finish()};
}
fs::path Previous(const fs::path &file) {
    auto old = file;
    old += ".prev";
    return old;
}
Index ReadHistory(const fs::path &file, Text id) {
    // A no-replace filesystem can lose power between the two renames below.
    if (!fs::exists(fs::symlink_status(file)) && fs::is_regular_file(fs::symlink_status(Previous(file))))
        fs::rename(Previous(file), file);
    const auto status = fs::symlink_status(file);
    if (!fs::exists(status))
        return {};
    Check(fs::is_regular_file(status), "存档同步历史文件无效");
    const auto size = fs::file_size(file);
    Check(size <= maxIndex, "存档同步历史文件过大");
    std::string bytes(size, '\0');
    std::ifstream in(file, std::ios::binary);
    Check(bool(in.read(bytes.data(), bytes.size())), "存档同步历史读取失败");
    return Decode(bytes, id, true);
}
void SaveHistory(const fs::path &file, const std::string &data) {
    fs::create_directories(file.parent_path());
    auto tmp = file;
    tmp += ".tmp";
    Check(!fs::exists(fs::symlink_status(tmp)) || fs::is_regular_file(fs::symlink_status(tmp)),
          "存档历史暂存位置无效");
    fs::remove(tmp);
    std::ofstream out(tmp, std::ios::binary);
    out.write(data.data(), data.size());
    out.close();
    Check(bool(out), "存档同步历史写入失败");
    std::error_code error;
    fs::rename(tmp, file, error);
    if (!error)
        return;
    // libnx refuses rename over an existing file. Keep the old history
    // available for recovery until publication of the new one succeeds.
    Check(fs::is_regular_file(fs::symlink_status(file)), "无法发布存档同步历史");
    const auto old = Previous(file);
    if (fs::is_regular_file(fs::symlink_status(old)))
        fs::remove(old);
    fs::rename(file, old);
    fs::rename(tmp, file);
    fs::remove(old, error);
}
void Tick(Version &clock, const std::string &id) {
    auto &count = clock[id];
    Check(count < std::numeric_limits<std::uint64_t>::max(), invalid);
    ++count;
}
Index Scan(const Paths &paths, const fs::path &file, const std::string &id, const Progress &progress,
           const char *phase) {
    std::uint64_t done{}, total{};
    for (const auto &[slot, members] : paths)
        for (const auto &[ext, local] : members) {
            Check(local.size && local.size <= maxFile, "存档或预览图为空或超过 64 MiB");
            total += local.size;
        }
    progress(phase, 0, total);
    const auto previous = ReadHistory(file, id);
    auto index = previous;
    for (auto &[slot, entry] : index)
        if (!paths.contains(slot))
            entry.files.clear();
    for (const auto &[slot, members] : paths) {
        Files files;
        for (const auto &[ext, local] : members) {
            auto found = Inspect(local.path, ext, [&](const char *, std::size_t n) {
                Check(n <= total - done, changed);
                done += n;
                progress(phase, done, total);
            });
            Check(found.size == local.size, changed);
            files.emplace(ext, std::move(found));
        }
        auto &entry = index[slot];
        if (entry.files != files) {
            Tick(entry.clock, id);
            entry.files = std::move(files);
        }
    }
    if (index != previous)
        SaveHistory(file, Encode(index, id, true));
    return index;
}
// Strict comparison is per slot, not per connection or wall clock. A device
// can forward another device's version without turning it into a local edit.
void Merge(Version &into, const Version &from) {
    for (const auto &[id, n] : from)
        into[id] = std::max(into[id], n);
}
struct Transfer {
    unsigned source;
    bool local;
};
using Plan = std::map<unsigned, Transfer>;
Plan Reconcile(Index &next, const Index &remote, const std::string &id) {
    Plan plan;
    unsigned freeSlot{};
    for (const auto &[slot, incoming] : remote) {
        auto &current = next[slot];
        auto combined = current.clock;
        Merge(combined, incoming.clock);
        if (current.files == incoming.files) {
            current.clock = std::move(combined);
            continue;
        }
        if (current.files.empty() || (combined == incoming.clock && combined != current.clock)) {
            current = {std::move(combined), incoming.files};
            plan.emplace(slot, Transfer{slot, false});
            continue;
        }
        if (combined == current.clock && combined != incoming.clock)
            continue;
        // Concurrent edits (including first pairing). Both directions agree
        // on which version stays. Reserve only a slot empty on BOTH devices.
        while (freeSlot < slots &&
               (remote.contains(freeSlot) || (next.contains(freeSlot) && !next.at(freeSlot).files.empty())))
            ++freeSlot;
        Check(freeSlot < slots, "两端同槽存档有冲突，已无共同空槽，未覆盖任何存档");
        const bool keepLocal = current.files < incoming.files;
        auto &copy = next[freeSlot];
        copy.files = keepLocal ? incoming.files : current.files;
        Tick(copy.clock, id);
        plan.emplace(freeSlot, Transfer{slot, !keepLocal});
        if (!keepLocal) {
            current.files = incoming.files;
            plan.emplace(slot, Transfer{slot, false});
        }
        // The resolution supersedes both parents, even for equal counters
        // from a restored history. The reverse pull must not fork again.
        current.clock = std::move(combined);
        Tick(current.clock, id);
        ++freeSlot;
    }
    return plan;
}

struct Stage {
    fs::path dir;
    explicit Stage(const fs::path &root) {
        fs::create_directories(root);
        const auto start = std::chrono::steady_clock::now().time_since_epoch().count();
        for (unsigned i = 0; i < 64; ++i) {
            dir = root / ("lan-save-" + std::to_string(start) + "-" + std::to_string(i));
            if (fs::create_directory(dir))
                return;
        }
        throw std::runtime_error("无法创建存档同步暂存目录");
    }
    ~Stage() {
        std::error_code error;
        fs::remove_all(dir, error); // only the private directory just created above
    }
};
std::string FileKey(unsigned slot, const std::string &ext, const File &file) {
    return std::to_string(slot) + ext + ":" + file.digest;
}
void Receive(const fs::path &path, const File &file, const std::string &ext, const auto &transfer,
             const auto &advance) {
    std::ofstream out(path, std::ios::binary);
    std::uint64_t received{};
    transfer([&](const char *bytes, std::size_t n) {
        Check(n <= file.size - received && bool(out.write(bytes, n)), "存档文件超长或暂存失败");
        received += n;
        advance(n);
    });
    out.close();
    Check(received == file.size && out && Inspect(path, ext) == file, "存档或预览图校验失败");
}
} // namespace

Saves::Saves(const DataLocations &locations, const fs::path &stateDir, std::string localDeviceId,
             Progress progress)
    : progress_(std::move(progress)), locations_(locations), id_(std::move(localDeviceId)) {
    if (!progress_)
        progress_ = [](const char *, auto, auto) {};
    Check(Hex(id_, 32) && !stateDir.empty() && !locations.saveDirectory.empty(), "存档同步配置无效");
    // A launcher may switch between libraries without changing its identity.
    const auto directory = locations.saveDirectory.lexically_normal().generic_u8string();
    DataSha256 hash;
    hash.Update(directory.data(), directory.size());
    history_ = stateDir / ("saves-" + id_ + "-" + hash.Finish() + ".tsv");
}
std::string Saves::manifest() try {
    offers_.clear();
    progress_("正在列出存档", 0, 0);
    const auto paths = Collect(locations_.saveDirectory);
    const auto index = Scan(paths, history_, id_, progress_, "正在检查本机存档");
    auto manifest = Encode(index, id_, false);
    // Reuse only this session's local path lookup. Re-enumerating the SD card
    // for every DAT and preview makes a full exchange quadratic in file count.
    for (const auto &[slot, members] : paths)
        for (const auto &[ext, local] : members)
            offers_.emplace(FileKey(slot, ext, index.at(slot).files.at(ext)),
                            Offer{local.path, members.at(".dat").path, ext, local.size});
    return manifest;
} catch (const fs::filesystem_error &) {
    throw std::runtime_error("无法读取存档目录或更新同步记录，请检查存储权限");
}
void Saves::send(const std::string &key, const Write &write) try {
    const auto it = offers_.find(key);
    Check(it != offers_.end(), "请求的存档文件不存在或已变化");
    const auto &[path, dat, ext, size] = it->second;
    Check(fs::is_directory(fs::symlink_status(locations_.saveDirectory)) &&
              fs::is_regular_file(fs::symlink_status(dat)), changed);
    // A cached name never authorizes a changed file. Check the digest both
    // before transmitting the first byte and while streaming the file.
    std::uint64_t done{};
    const auto file = Inspect(path, ext, [&](const char *, std::size_t n) {
        Check(n <= size - done, changed);
        done += n;
        progress_("正在核对待发文件", done, size);
    });
    Check(file.size == size && key.ends_with(file.digest), changed);
    done = 0;
    Check(Inspect(path, ext, [&](const char *bytes, std::size_t n) {
              Check(n <= size - done, changed);
              write(bytes, n);
              done += n;
              progress_("正在发送存档文件", done, size);
          }) == file, changed);
} catch (const fs::filesystem_error &) {
    throw std::runtime_error("无法读取要发送的存档，请检查文件和存储权限");
}
unsigned Saves::pull(const std::string &peerId, const std::string &peerManifest, const Fetch &fetch) try {
    offers_.clear();
    Check(peerId != id_, "不能与本机同步存档");
    const auto remote = Decode(peerManifest, peerId, false);
    progress_("正在列出存档", 0, 0);
    const auto paths = Collect(locations_.saveDirectory);
    const auto before = Scan(paths, history_, id_, progress_, "正在比对存档");
    auto next = before;
    const auto plan = Reconcile(next, remote, id_);
    if (next == before)
        return 0;
    const auto history = Encode(next, id_, true);
    if (!plan.empty()) {
        std::uint64_t done{}, total{};
        bool copying{};
        for (const auto &[target, action] : plan) {
            copying |= action.local;
            for (const auto &[ext, file] : next.at(target).files)
                total += file.size;
        }
        const char *phase = copying ? "正在接收并保留冲突存档" : "正在接收存档";
        auto advance = [&](std::size_t n) {
            done += n;
            progress_(phase, done, total);
        };
        advance(0);
        Stage stage(history_.parent_path());
        DataLocations incoming;
        incoming.saveDirectory = stage.dir / "save";
        fs::create_directory(incoming.saveDirectory);
        for (const auto &[target, action] : plan) {
            for (const auto &[ext, file] : next.at(target).files) {
                Receive(incoming.saveDirectory / (std::to_string(target) + ext), file, ext,
                        [&](const Write &write) {
                            if (action.local)
                                Inspect(paths.at(action.source).at(ext).path, ext, write);
                            else
                                fetch(FileKey(action.source, ext, file), write);
                        }, advance);
            }
        }
        // Use the same checksum, backup, rollback and DAT-last publication
        // as manual import. Neither the network nor a remote ZIP names slots.
        const auto package = stage.dir / "incoming.pal4save";
        std::ofstream out(package, std::ios::binary);
        ExportSavePackage(incoming, out, [&](auto copied, auto bytes) {
            progress_("正在整理存档", copied, bytes);
            return true;
        });
        out.close();
        Check(bool(out), "无法暂存同步存档包");
        std::ifstream in(package, std::ios::binary);
        Check(Scan(Collect(locations_.saveDirectory), history_, id_, progress_, "正在复核本机存档") == before,
              changed);
        const auto result = ImportSavePackage(locations_, in, true, [&](auto copied, auto bytes) {
            progress_("正在校验并备份存档", copied, bytes);
            // No cancellation/progress callbacks during transactional publication.
            if (copied == bytes)
                progress_("正在写入存档", 0, 0);
            return true;
        });
        Check(result.savedSlots == plan.size(), "存档同步发布不完整");
    }
    SaveHistory(history_, history);
    unsigned count{};
    for (const auto &[target, action] : plan)
        if (!action.local)
            ++count;
    return count;
} catch (const fs::filesystem_error &) {
    throw std::runtime_error("无法访问同步目录，请检查存储权限和剩余空间");
}
} // namespace pal4::launcher::lan
