#include "save_export.h"
#include "package_writer.h"
#include "data_manifest.h"
#include "data_zip.h"
#include "launcher/core/integrity/data_sha256.h"
#include <fstream>
#include <vector>

namespace pal4::launcher {
namespace {
using namespace data_detail;
using U64 = std::uint64_t;
using U32 = std::uint32_t;
struct Member {
    fs::path source;
    U64 size{};
    U32 crc{};
    std::string digest{};
};

// The importer consumes local STORED headers without seeking. Each member
// fits a 32-bit size, but its position may require a ZIP64 offset.
class PackageZip {
    std::ostream &out;
    std::string directory;
    U64 position{}, count{};
    static void Put(std::string &dest, U64 value, int bytes) {
        for (; bytes; --bytes, value >>= 8)
            dest.push_back(static_cast<char>(value & 255));
    }
  public:
    explicit PackageZip(std::ostream &stream) : out(stream) {}
    void Write(Text bytes) {
        Check(bool(out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()))),
              "无法写入数据包，请检查剩余空间。");
        position += bytes.size();
    }
    void Begin(Text name, U64 size, U32 crc) {
        std::string local;
        for (bool central : {false, true}) {
            auto &header = central ? directory : local;
            const bool wide = central && position >= 0xffffffffu;
            Put(header, central ? 0x02014b50 : 0x04034b50, 4);
            if (central)
                Put(header, 45, 2);
            Put(header, wide ? 45 : 20, 2);
            Put(header, 0x800, 2); // UTF-8, no data descriptor
            Put(header, 0, 4);     // STORED, midnight
            Put(header, 33, 2);    // 1980-01-01
            Put(header, crc, 4);
            Put(header, size, 4);
            Put(header, size, 4);
            Put(header, name.size(), 2);
            Put(header, wide ? 12 : 0, 2);
            if (central) {
                Put(header, 0, 10); // no comment, disk or attributes
                Put(header, wide ? 0xffffffffu : position, 4);
            }
            header += name;
            if (wide) {
                Put(header, 1, 2);
                Put(header, 8, 2);
                Put(header, position, 8);
            }
        }
        Write(local);
        ++count;
    }
    void Finish() {
        const auto start = position;
        Write(directory);
        std::string tail;
        if (start >= 0xffffffffu) {
            Put(tail, 0x06064b50, 4);
            Put(tail, 44, 8);
            Put(tail, 45, 2);
            Put(tail, 45, 2);
            Put(tail, 0, 8);
            Put(tail, count, 8);
            Put(tail, count, 8);
            Put(tail, directory.size(), 8);
            Put(tail, start, 8);
            Put(tail, 0x07064b50, 4);
            Put(tail, 0, 4);
            Put(tail, position, 8);
            Put(tail, 1, 4);
        }
        Put(tail, 0x06054b50, 4);
        Put(tail, 0, 4);
        Put(tail, count, 2);
        Put(tail, count, 2);
        Put(tail, directory.size(), 4);
        Put(tail, start >= 0xffffffffu ? 0xffffffffu : start, 4);
        Put(tail, 0, 2);
        Write(tail);
    }
};

using Files = std::map<std::string, Member>;
Files CollectSaves(const fs::path &dir) {
    U64 total{};
    Files files;
    constexpr auto empty = "当前存储位置没有可导出的存档。";
    Check(!dir.empty() && fs::exists(fs::symlink_status(dir)), empty);
    Check(fs::is_directory(fs::symlink_status(dir)), "无法读取存档目录。");
    for (const auto &item : fs::directory_iterator(dir)) {
        const auto raw = item.path().filename().u8string();
        const auto name = Lower(Text(reinterpret_cast<const char *>(raw.data()), raw.size()));
        const auto slot = Slot(name);
        if (!slot || !fs::is_regular_file(item.symlink_status()))
            continue;
        const auto suffix = name.substr(name.find('.'));
        const auto size = item.file_size();
        if (!size && suffix != ".dat")
            continue;
        const auto key = "save/" + std::to_string(*slot) + suffix;
        Check(files.emplace(key, Member{item.path(), size, 0, {}}).second,
              "同一槽位存在多个同类文件：" + key);
    }
    std::erase_if(files, [&](const auto &pair) {
        return !files.contains(pair.first.substr(0, pair.first.find('.')) + ".dat");
    });
    Check(!files.empty(), empty);
    for (const auto &[name, member] : files) {
        Check(member.size && member.size <= 64ull << 20, "存档为空或超过 64 MB：" + name);
        total += member.size;
        Check(total <= maxPayload, "存档包超过导入器限制。");
    }
    return files;
}

void WritePackage(Files files, std::string index, std::ostream &out,
                  const DataProgress &progress,
                  const std::function<void(const std::string &, const std::string &)> &validateIndex) {
    U64 total{};
    for (auto &[name, member] : files) {
        Check(!name.empty() && name.size() <= 1024 && name.find_first_of("\\\r\n") == Text::npos,
              "数据包资源路径无效。");
        Check(fs::is_regular_file(fs::symlink_status(member.source)), "资源文件无法读取。");
        member.size = fs::file_size(member.source);
        Check(member.size < 0xffffffffu, "单个数据包条目不能达到 ZIP64 大小。");
        Check(member.size <= maxPayload - total, "数据包超过导入器限制。");
        total += member.size;
    }
    U64 done{};
    auto report = [&] { Check(!progress || progress(done, 2 * total), "已取消导出。"); };
    report();
    PackageZip zip(out);
    std::vector<char> buffer(65536);
    std::string uiIndex;
    const auto uiPrefix = Text(data_detail::ui);
    for (bool copying : {false, true}) {
        if (copying) {
            Check(index.size() <= 8u << 20, "数据包清单超过导入器限制。");
            validateIndex(index, uiIndex);
            zip.Begin("manifest.tsv", index.size(), ~UpdateCrc32(~0u, index.data(), index.size()));
            zip.Write(index);
        }
        for (auto &[name, member] : files) {
            constexpr auto changed = "资源文件已变化或无法读取，请重新导出。";
            Check(fs::is_regular_file(fs::symlink_status(member.source)), changed);
            Check(fs::file_size(member.source) == member.size, changed);
            std::ifstream input(member.source, std::ios::binary);
            Check(bool(input), changed);
            if (copying) zip.Begin(name, member.size, member.crc);
            DataSha256 hash;
            U32 crc = ~0u;
            for (U64 remaining = member.size; remaining;) {
                const auto n = std::min<U64>(remaining, buffer.size());
                Check(bool(input.read(buffer.data(), static_cast<std::streamsize>(n))), changed);
                hash.Update(buffer.data(), n);
                crc = UpdateCrc32(crc, buffer.data(), n);
                if (copying)
                    zip.Write(Text(buffer.data(), n));
                remaining -= n;
                done += n;
                report();
            }
            Check(input.peek() == std::char_traits<char>::eof() && !input.bad(), changed);
            if (copying)
                Check(member.crc == ~crc && member.digest == hash.Finish(), changed);
            else {
                member.crc = ~crc;
                member.digest = hash.Finish();
                index += std::to_string(member.size) + '\t' + member.digest + '\t' + name + '\n';
                if (name.starts_with(uiPrefix))
                    uiIndex += std::to_string(member.size) + '\t' + member.digest + '\t' +
                               std::to_string(member.crc) + '\t' + name.substr(uiPrefix.size()) + '\n';
            }
        }
    }
    zip.Finish();
}
}

void ExportSavePackage(const DataLocations &locations, std::ostream &out, const DataProgress &progress) {
    auto files = CollectSaves(locations.saveDirectory);
    auto validate = [&](const std::string &index, const std::string &) {
        ParseManifest(index, locations, PackageKind::saves);
    };
    WritePackage(std::move(files), "OPENPAL4-SAVE-1\n", out, progress, validate);
}

namespace package_writer {
void WriteData(const DataLocations &locations, Sources sources, bool includeSaves, std::ostream &out,
               const DataProgress &progress,
               const std::function<void(const std::string &, const std::string &)> &validateIndex) {
    Check(bool(validateIndex), "数据包索引验证器为空。");
    Files files;
    for (auto &[name, path] : sources)
        Check(files.emplace(name, Member{std::move(path)}).second, "数据包资源路径重复。");
    if (includeSaves) {
        auto saves = CollectSaves(locations.saveDirectory);
        for (auto &[name, member] : saves)
            Check(files.emplace(name, std::move(member)).second, "数据包资源和存档路径冲突：" + name);
    }
    WritePackage(std::move(files), "OPENPAL4-DATA-1\n", out, progress, validateIndex);
}
} // namespace package_writer
} // namespace pal4::launcher
