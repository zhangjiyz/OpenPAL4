#include "data_import.h"
#include "data_manifest.h"
#include "launcher/core/integrity/data_sha256.h"
#include "data_zip.h"

#include <chrono>
#include <cstdio>
#include <fstream>
#include <memory>
#include <mutex>
#if defined(__linux__)
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace pal4::launcher {
namespace {
using namespace data_detail;
std::mutex importMutex;
constexpr auto pending = ".openpal4-data-import-pending";
constexpr auto staging = ".openpal4-data-stage";

fs::path Path(Text s) {
    return fs::path(std::u8string_view(reinterpret_cast<const char8_t *>(s.data()), s.size()));
}
std::string Filename(const fs::path &p) {
    const auto s = p.filename().u8string();
    return std::string(reinterpret_cast<const char *>(s.data()), s.size());
}
fs::file_status Status(const fs::path &path) {
    const auto status = fs::symlink_status(path);
    Check(!fs::is_symlink(status), "导入路径不能使用链接");
    return status;
}
bool Directory(const fs::path &path) {
    const auto status = Status(path);
    Check(!fs::exists(status) || fs::is_directory(status), "导入目录被同名文件占用");
    return fs::is_directory(status);
}
void EnsureDirectory(const fs::path &path) {
    if (Directory(path))
        return;
    fs::create_directories(path);
    Check(Directory(path), "无法创建数据目录");
}

// Resolve case variants left by an existing PC installation, enumerating each
// directory at most once. Do not follow directory links or choose an alias.
class Lookup {
    const DataLocations &locations;
    using Names = std::map<std::string, fs::path>;
    std::map<fs::path, Names> cache;

  public:
    explicit Lookup(const DataLocations &where) : locations(where) {}
    fs::path Child(const fs::path &dir, Text name) {
        auto [folder, newFolder] = cache.try_emplace(dir);
        auto &names = folder->second;
        if (newFolder && Directory(dir))
            for (const auto &entry : fs::directory_iterator(dir)) {
                const auto actual = Filename(entry.path());
                std::string key;
                try {
                    key = ComponentKey(locations, actual, true);
                } catch (const std::runtime_error &) {
                    continue;
                } // unrelated names outside the portable set
                auto [it, inserted] = names.emplace(key, entry.path());
                if (!inserted)
                    it->second.clear();
            }
        const auto found = names.find(ComponentKey(locations, name));
        if (found == names.end())
            return dir / Path(name);
        Check(!found->second.empty(), "已有资源路径大小写重复");
        Status(found->second);
        return found->second;
    }
    fs::path Resolve(Text name) {
        auto dir = locations.root;
        for (;;) {
            auto slash = name.find('/');
            dir = Child(dir, name.substr(0, slash));
            if (slash == Text::npos)
                return dir;
            name.remove_prefix(slash + 1);
        }
    }
};
bool Nonempty(const fs::path &p) {
    return fs::is_regular_file(Status(p)) && fs::file_size(p) > 0;
}
bool HasFile(const fs::path &dir) {
    if (!Directory(dir))
        return false;
    for (const auto &item : fs::recursive_directory_iterator(dir))
        if (fs::is_regular_file(Status(item.path())))
            return true;
    return false;
}
// Older Android launchers pre-created gamedata/{Music,PALWorld,PALSound}
// even before the first import. Saves, empty directories and unrelated files
// are not evidence of installed game data. A zero-byte CPK is evidence.
bool HasGameResources(Lookup &lookup, const fs::path &data) {
    for (auto name : cpks)
        if (fs::exists(Status(lookup.Child(data, name))))
            return true;
    if (fs::exists(Status(lookup.Child(data, "PALSound.cpk"))))
        return true;
    for (auto name : folders)
        if (HasFile(lookup.Child(data, name)))
            return true;
    return HasFile(lookup.Child(data, "PALSound"));
}
std::string UiError(const fs::path &root) {
    auto base = root;
    for (auto part : {"mods", "openpal4", "gamedatas", "ui"}) {
        base /= part;
        if (!Directory(base))
            break;
    }
    if (!Directory(base) || !Directory(base / "layouts") ||
        !fs::is_regular_file(Status(base / "layouts/MainWindow.rml"))) {
        if (!Directory(root / "ui"))
            return "缺少界面 layouts/MainWindow.rml，请导入含界面的新版数据包";
        base = root / "ui/rmlui";
        if (!Directory(base) || !Directory(base / "layouts"))
            return "缺少界面 layouts/MainWindow.rml，请导入含界面的新版数据包";
    }
    for (const auto name : markers) {
        auto member = base / Path(name);
        if (!fs::is_regular_file(Status(member)) || (name != "font-metrics.txt" && !fs::file_size(member)))
            return "界面文件缺失或为空：" + std::string(name) + "，请重新导入含界面的数据包";
    }
    return {};
}
std::set<unsigned> Occupied(const fs::path &dir) {
    std::set<unsigned> result;
    if (Directory(dir))
        for (const auto &file : fs::directory_iterator(dir))
            if (auto slot = Slot(Lower(Filename(file.path()))))
                result.insert(*slot);
    return result;
}
void ResetStage(const fs::path &dir) {
    if (!Directory(dir))
        return;
    for (const auto &file : fs::directory_iterator(dir)) {
        const auto name = Filename(file.path());
        Check(name.size() <= 6 && Digits(name) && fs::is_regular_file(Status(file.path())),
              "暂存目录含意外文件，未清理");
        fs::remove(file.path());
    }
    fs::remove(dir);
}
struct Stage {
    fs::path dir;
    explicit Stage(const fs::path &root, const char *name = staging) : dir(root / name) {
        ResetStage(dir);
        Check(fs::create_directory(dir), "不能创建暂存目录");
    }
    ~Stage() {
        try {
            ResetStage(dir);
        } catch (...) { /* a later import retries cleanup */
        }
    }
};
using Output = std::unique_ptr<std::FILE, decltype(&std::fclose)>;
Output CreateExclusive(const fs::path &path) {
#ifdef _WIN32
    Output out(_wfopen(path.c_str(), L"wbx"), std::fclose);
#else
    Output out(std::fopen(path.c_str(), "wbx"), std::fclose);
#endif
    Check(bool(out), "无法创建导入文件，请检查剩余空间和写入权限");
    return out;
}
void Publish(const DataLocations &locations, const Entry &file) {
    EnsureDirectory(file.target.parent_path());
    Check(!fs::exists(Status(file.target)), "已有同名文件，不会覆盖");
    if (locations.publish)
        return locations.publish(file.stage, file.target);
    // No replacing rename. Windows CRT and libnx reject an occupied target.
#ifdef _WIN32
    Check(_wrename(file.stage.c_str(), file.target.c_str()) == 0, "无法安装资源，未覆盖已有文件");
#elif defined(__SWITCH__)
    fs::rename(file.stage, file.target);
#else
#if defined(__linux__) && defined(SYS_renameat2)
    if (syscall(SYS_renameat2, AT_FDCWD, file.stage.c_str(), AT_FDCWD, file.target.c_str(), 1u) == 0)
        return;
#endif
    // POSIX link creates the destination only when absent; Stage unlinks its
    // private name later. Do not fall back to an overwriting POSIX rename.
    fs::create_hard_link(file.stage, file.target);
#endif
}
struct Meter {
    const DataProgress &progress;
    std::uint64_t done{}, total{};
    void Advance(std::uint64_t count) {
        done += count;
        if (progress && !progress(done, total))
            throw std::runtime_error("已取消导入");
    }
};

// Track only destinations created by this commit. If publication fails, an
// earlier, usable installation must not become hidden behind a new marker.
class Publication {
    const DataLocations &locations;
    std::vector<const Entry *> installed;
    std::size_t moves;

  public:
    Publication(const DataLocations &where, std::size_t capacity) : locations(where), moves(capacity) {
        installed.reserve(capacity);
        if (moves && locations.publishing)
            locations.publishing(0, moves);
    }
    void Add(const Entry &e) {
        Publish(locations, e);
        installed.push_back(&e);
        if (locations.publishing)
            locations.publishing(installed.size(), moves);
    }
    void AddSlot(const std::vector<Entry *> &files) {
        // A slot becomes visible to the game only after its previews.
        for (const auto *entry : files)
            if (entry->target.extension() != ".dat")
                Add(*entry);
        for (const auto *entry : files)
            if (entry->target.extension() == ".dat")
                Add(*entry);
    }
    bool Rollback() noexcept {
        bool clean = true;
        for (auto it = installed.rbegin(); it != installed.rend(); ++it) {
            std::error_code ec;
            const auto &e = **it;
            if (e.directory) {
                // Undo the no-replace directory move, never recursively delete a live folder.
                if (fs::exists(e.stage, ec) || ec) {
                    clean = false;
                    continue;
                }
                fs::rename(e.target, e.stage, ec);
            } else {
                fs::remove(e.target, ec);
            }
            if (ec)
                clean = false;
        }
        return clean;
    }
};

Manifest ReadIndex(StoredZip &zip, const DataLocations &locations, PackageKind kind) {
    Check(zip.Next() == "manifest.tsv" && zip.Size() <= 8u << 20, "不是支持的 PAL4 数据包");
    std::string document(static_cast<std::size_t>(zip.Size()), '\0');
    zip.Payload(document.data(), document.size());
    return ParseManifest(document, locations, kind);
}

void CheckSpace(const fs::path &root, std::uint64_t required) {
    std::error_code spaceError;
    const auto space = fs::space(root, spaceError);
    if (!spaceError && space.available < required)
        throw std::runtime_error("空间不足，还需要约 " +
                                 std::to_string((required - space.available + 1048575) / 1048576) + " MB");
}

void VerifyMembers(StoredZip &zip, Manifest &manifest, const Stage &stage, Meter &meter, PackageKind kind) {
    std::vector<char> buffer(256 * 1024);
    meter.Advance(0);
    unsigned nextFile = 0;
    std::set<fs::path> prepared;
    for (std::size_t i = 0; i < manifest.entries.size(); ++i) {
        const auto &name = zip.Next();
        const auto found = manifest.entries.find(name);
        Check(found != manifest.entries.end() && !found->second.seen && zip.Size() == found->second.size,
              "数据包内容与清单不符");
        auto &e = found->second;
        e.seen = true;
        Output out(nullptr, std::fclose);
        if (!e.target.empty()) {
            if (kind == PackageKind::data && !e.grouped && fs::exists(Status(e.target))) {
                Check(!e.slot && fs::is_regular_file(Status(e.target)) && fs::file_size(e.target) == e.size,
                      "已有文件不同，不会覆盖：" + name);
                std::ifstream installed(e.target, std::ios::binary);
                DataSha256 hash;
                for (auto left = e.size; left;) {
                    const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(left, buffer.size()));
                    Check(bool(installed.read(buffer.data(), count)), "无法读取已有资源：" + name);
                    hash.Update(buffer.data(), count);
                    meter.Advance(count);
                    left -= count;
                }
                Check(installed && hash.Finish() == e.digest, "已有资源不同，不会覆盖：" + name);
            } else {
                if (e.stage.empty())
                    e.stage = stage.dir / std::to_string(++nextFile);
                else if (prepared.insert(e.stage.parent_path()).second)
                    EnsureDirectory(e.stage.parent_path());
                out = CreateExclusive(e.stage);
            }
        }
        DataSha256 hash;
        while (zip.Size()) {
            auto count = static_cast<std::size_t>(std::min<std::uint64_t>(zip.Size(), buffer.size()));
            zip.Payload(buffer.data(), count);
            hash.Update(buffer.data(), count);
            if (out)
                Check(std::fwrite(buffer.data(), 1, count, out.get()) == count, "写入失败，请检查可用空间");
            meter.Advance(count);
        }
        if (out)
            Check(std::fclose(out.release()) == 0, "数据写入失败");
        Check(hash.Finish() == e.digest, "资源哈希校验失败：" + name + "，请检查原文件并重新打包");
    }
    zip.Finish();
    meter.Advance(0); // last cancellation point before publication
}

// On removable Android storage, moving thousands of files out of one flat
// directory can take longer than writing the payload. Build *new* trees in
// their final layout, still using VerifyMembers for every CRC and SHA-256.
// Existing trees stay on the ordinary per-file, conflict-checked merge path.
std::vector<Entry> PlanTrees(const DataLocations &locations, Lookup &lookup, Manifest &manifest) {
    std::vector<Entry> groups;
    if (locations.treeStage.empty() || !locations.publish)
        return groups;
    Check(Directory(locations.treeStage) && fs::is_empty(locations.treeStage), "导入暂存目录必须为空");
    for (const Text prefix : {Text("gamedata/"), ui}) {
        const auto first = manifest.entries.lower_bound(prefix);
        if (first == manifest.entries.end() || !first->first.starts_with(prefix))
            continue;
        Entry group;
        group.target = lookup.Resolve(prefix.substr(0, prefix.size() - 1));
        if (Directory(group.target))
            continue;
        group.directory = true;
        group.stage = locations.treeStage / group.target.filename();
        Check(fs::create_directory(group.stage), "无法暂存游戏目录");
        for (auto it = first; it != manifest.entries.end() && it->first.starts_with(prefix); ++it) {
            auto &member = it->second;
            const auto relative = Path(Text(it->first).substr(prefix.size()));
            member.stage = group.stage / relative;
            member.target = group.target / relative;
            member.grouped = true;
        }
        groups.push_back(std::move(group));
    }
    return groups;
}

DataImportResult Install(const DataLocations &locations, std::istream &stream, bool wantSaves,
                         const DataProgress &progress) {
    StoredZip zip(stream);
    auto manifest = ReadIndex(zip, locations, PackageKind::data);
    const auto &root = locations.root;
    Check(!root.empty(), "导入位置为空");
    EnsureDirectory(root);
    if (!manifest.hasUi) {
        const auto error = UiError(root);
        Check(error.empty(), error);
    }
    const auto marker = root / pending;
    const bool interrupted = fs::exists(Status(marker));
    if (interrupted)
        Check(fs::is_regular_file(Status(marker)), "导入标记无效");
    DataImportResult result;
    std::map<unsigned, std::vector<Entry *>> saves;
    std::vector<Entry> groups;
    std::uint64_t required = 0;
    Meter meter{progress, 0, manifest.total};
    {
        Lookup lookup(locations);
        groups = PlanTrees(locations, lookup, manifest);
        for (auto &[name, e] : manifest.entries) {
            if (e.grouped) {
                required += e.size;
                continue;
            }
            if (e.slot) {
                if (wantSaves) {
                    e.target = Path(name);
                    saves[*e.slot].push_back(&e);
                }
                continue;
            }
            e.target = lookup.Resolve(name);
            const auto state = Status(e.target);
            if (!fs::exists(state))
                required += e.size;
            else {
                Check(fs::is_regular_file(state) && fs::file_size(e.target) == e.size,
                      "已有资源不同，不会覆盖：" + name);
                meter.total += e.size;
            }
        }
        if (!saves.empty()) {
            Check(!locations.saveDirectory.empty(), "存档位置为空");
            const auto dir =
                lookup.Child(locations.saveDirectory.parent_path(), Filename(locations.saveDirectory));
            const auto occupied = Occupied(dir);
            for (auto &[id, files] : saves) {
                bool dat = false;
                for (const auto *e : files)
                    if (e->target.extension() == ".dat")
                        dat = true;
                if (occupied.contains(id) || !dat) {
                    ++result.skippedSlots;
                    for (auto *e : files)
                        e->target.clear();
                    files.clear();
                    continue;
                }
                for (auto *e : files) {
                    e->target = dir / (std::to_string(id) + e->target.extension().string());
                    required += e->size;
                }
            }
        }
    }
    Stage stage(root);
    CheckSpace(root, required);
    VerifyMembers(zip, manifest, stage, meter, PackageKind::data);
    auto moves = groups.size();
    for (const auto &[name, e] : manifest.entries)
        if (!e.grouped && !e.stage.empty())
            ++moves;
    Publication installed(locations, moves);
    if (!interrupted)
        CreateExclusive(marker);
    try {
        for (const auto &group : groups)
            installed.Add(group);
        for (const auto &[name, e] : manifest.entries)
            if (!e.slot && !e.grouped && !e.stage.empty())
                installed.Add(e);
        // One package is one publication. A failure installing a late save
        // must roll back earlier new slots and resources, not existing files.
        std::optional<std::set<unsigned>> occupied;
        for (const auto &[id, files] : saves) {
            if (files.empty())
                continue;
            if (!occupied)
                occupied = Occupied(files.front()->target.parent_path());
            if (occupied->contains(id)) {
                ++result.skippedSlots;
                continue;
            }
            installed.AddSlot(files);
            ++result.savedSlots;
        }
        // Power loss leaves a marker. A retry hashes published members, skips
        // matching files and completes the missing ones before removing it.
        Check(fs::remove(marker), "无法完成数据导入");
    } catch (...) {
        if (installed.Rollback() && !interrupted) {
            std::error_code ignored;
            fs::remove(marker, ignored);
        }
        throw;
    }
    return result;
}

// A slot includes every native save/preview alias, including legacy zero padding.
// Never enumerate subdirectories, unrelated files, or the game data root.
using SlotPlan = std::map<unsigned, std::vector<Entry *>>;
using Originals = std::map<fs::path, std::pair<std::uintmax_t, fs::file_time_type>>;
Originals SelectedFiles(const fs::path &dir, const SlotPlan &plan) {
    Originals result;
    for (const auto &item : fs::directory_iterator(dir)) {
        const auto slot = Slot(Lower(Filename(item.path())));
        if (!slot || !plan.contains(*slot))
            continue;
        Check(fs::is_regular_file(Status(item.path())), "已有存档不是普通文件，不能覆盖");
        result.emplace(item.path(), std::make_pair(item.file_size(), item.last_write_time()));
    }
    return result;
}
fs::path BackupDirectory(const fs::path &dir) {
    const auto base = dir / ".openpal4-save-backups";
    EnsureDirectory(base);
    auto id =
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
            .count();
    for (unsigned attempt = 0; attempt < 10000; ++attempt) {
        auto backup = base / std::to_string(id + attempt);
        if (fs::create_directory(backup))
            return backup;
    }
    throw std::runtime_error("无法创建独立存档备份目录");
}

// Keep the original files in a fresh backup directory. Make and verify a
// separate rollback copy before moving any originals. Rollback then needs no
// allocation on a full SD card and no JNI calls with a pending Java exception.
struct SaveBackup {
    fs::path original, rollback, backup;
};
std::string CopyDigest(const fs::path &path, std::uint64_t length, std::FILE *copy, std::vector<char> &buffer,
                       Meter &meter) {
    std::ifstream in(path, std::ios::binary);
    Check(bool(in), "无法读取已有存档");
    DataSha256 hash;
    while (length) {
        const auto n = static_cast<std::size_t>(std::min<std::uint64_t>(length, buffer.size()));
        Check(bool(in.read(buffer.data(), n)), "存档备份读取失败");
        if (copy)
            Check(std::fwrite(buffer.data(), 1, n, copy) == n, "存档备份写入失败");
        hash.Update(buffer.data(), n);
        meter.Advance(n);
        length -= n;
    }
    Check(in.peek() == std::char_traits<char>::eof() && !in.bad(), "备份时存档已变化");
    return hash.Finish();
}
DataImportResult InstallSaves(const DataLocations &locations, std::istream &stream, bool overwrite,
                              const DataProgress &progress) {
    StoredZip zip(stream);
    auto manifest = ReadIndex(zip, locations, PackageKind::saves);
    const auto &dir = locations.saveDirectory;
    Check(!dir.empty(), "存档位置为空");
    EnsureDirectory(dir);
    Stage stage(dir, ".openpal4-save-stage");
    SlotPlan plan;
    for (auto &[name, e] : manifest.entries)
        plan[*e.slot].push_back(&e);
    DataImportResult result;
    auto skipOccupied = [&] {
        for (auto id : Occupied(dir))
            if (plan.erase(id))
                ++result.skippedSlots;
    };
    if (!overwrite)
        skipOccupied();
    std::uint64_t required = 0;
    for (auto &[name, e] : manifest.entries) {
        if (!plan.contains(*e.slot))
            continue;
        e.target = dir / (std::to_string(*e.slot) + Path(name).extension().string());
        required += e.size;
    }
    const auto originals = overwrite ? SelectedFiles(dir, plan) : Originals{};
    Meter meter{progress, 0, manifest.total};
    for (const auto &[file, stamp] : originals) {
        Check(stamp.first <= (UINT64_MAX - meter.total) / 2, "已有存档过大");
        required += stamp.first;
        meter.total += stamp.first * 2;
    }
    CheckSpace(dir, required);
    VerifyMembers(zip, manifest, stage, meter, PackageKind::saves);
    std::vector<SaveBackup> copies;
    if (!originals.empty()) {
        std::vector<char> buffer(256 * 1024);
        for (const auto &[file, stamp] : originals) {
            Check(fs::is_regular_file(Status(file)), "已有存档已变化");
            const auto rollback = stage.dir / std::to_string(manifest.entries.size() + copies.size() + 1);
            auto output = CreateExclusive(rollback);
            const auto digest = CopyDigest(file, stamp.first, output.get(), buffer, meter);
            Check(std::fclose(output.release()) == 0 &&
                      digest == CopyDigest(rollback, stamp.first, nullptr, buffer, meter),
                  "存档备份校验失败");
            copies.push_back({file, rollback, {}});
        }
    }
    if (!overwrite)
        skipOccupied();
    else
        Check(SelectedFiles(dir, plan) == originals, "存档在导入中发生变化，请重试");

    std::size_t moves = 0;
    for (const auto &[id, files] : plan)
        moves += files.size();
    Publication installed(locations, moves);
    if (!copies.empty()) {
        const auto backup = BackupDirectory(dir);
        for (auto &item : copies)
            item.backup = backup / item.original.filename();
    }
    std::size_t moved = 0;
    try {
        for (const auto &item : copies) {
            Check(!fs::exists(Status(item.backup)), "存档备份目标已存在");
            fs::rename(item.original, item.backup);
            ++moved;
        }
        // Publish previews before their DAT. All selected slots form one commit.
        for (const auto &[id, files] : plan) {
            installed.AddSlot(files);
            ++result.savedSlots;
        }
    } catch (...) {
        bool clean = installed.Rollback();
        while (moved) {
            const auto &item = copies[--moved];
            std::error_code error;
            const auto status = fs::symlink_status(item.original, error);
            if (status.type() == fs::file_type::not_found) {
                error.clear();
                fs::rename(item.rollback, item.original, error);
                if (!error)
                    continue;
            }
            clean = false;
        }
        Check(clean, "导入未完成，旧存档已保留在 save/.openpal4-save-backups，请检查目录");
        throw;
    }
    return result;
}
} // namespace
std::string DataReadinessError(const DataLocations &locations) {
    constexpr auto notImported = "尚未导入游戏数据，请选择「导入游戏数据」并打开 .pal4data 文件";
    Text checking = "gamedata";
    try {
        const auto &root = locations.root;
        if (root.empty() || !Directory(root))
            return notImported;
        if (fs::exists(Status(root / pending)))
            return "上次导入中断，请重新导入同一份 .pal4data";
        Lookup lookup(locations);
        const auto data = lookup.Child(root, "gamedata");
        if (!Directory(data))
            return notImported;
        for (auto name : cpks) {
            checking = name;
            if (!Nonempty(lookup.Child(data, name))) {
                if (name == cpks[0] && !HasGameResources(lookup, data))
                    return notImported;
                return "游戏数据不完整：gamedata/" + std::string(name) + " 缺失或为空，请检查并重新导入完整数据";
            }
        }
        for (auto name : folders) {
            checking = name;
            if (!HasFile(lookup.Child(data, name)))
                return "缺少或空目录 gamedata/" + std::string(name) + "，请重新导入完整数据";
        }
        checking = "PALSound";
        if (!Nonempty(lookup.Child(data, "PALSound.cpk")) && !HasFile(lookup.Child(data, "PALSound")))
            return "缺少 PALSound.cpk 或 PALSound 声音目录，请重新导入完整数据";
        checking = "ui";
        return UiError(root);
    } catch (const fs::filesystem_error &) {
        return "无法读取 " + std::string(checking) + "，请检查路径和访问权限";
    } catch (const std::runtime_error &e) {
        return std::string(checking) + "：" + e.what();
    }
}
bool DataReady(const DataLocations &locations) noexcept {
    try {
        return DataReadinessError(locations).empty();
    } catch (...) {
        return false;
    }
}
DataImportResult ImportDataPackage(const DataLocations &locations, std::istream &package, bool wantSaves,
                                   const DataProgress &progress) {
    std::unique_lock guard(importMutex, std::try_to_lock);
    Check(guard.owns_lock(), "正在导入另一个数据包");
    try {
        return Install(locations, package, wantSaves, progress);
    } catch (const fs::filesystem_error &) {
        throw std::runtime_error("无法访问数据目录，请检查存储权限、文件名和剩余空间");
    }
}
DataImportResult ImportSavePackage(const DataLocations &locations, std::istream &package, bool overwrite,
                                   const DataProgress &progress) {
    std::unique_lock guard(importMutex, std::try_to_lock);
    Check(guard.owns_lock(), "正在导入另一个数据包");
    try {
        return InstallSaves(locations, package, overwrite, progress);
    } catch (const fs::filesystem_error &) {
        throw std::runtime_error("无法访问存档目录，请检查存储权限、文件名和剩余空间");
    }
}
} // namespace pal4::launcher
