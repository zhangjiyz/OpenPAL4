#include "launcher/core/import/data_import.h"
#include "launcher/core/integrity/data_sha256.h"

#include <chrono>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace {
namespace fs = std::filesystem;
using namespace pal4::launcher;
using Files = std::map<std::string, std::string>;
void Expect(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
std::string Hash(const std::string &bytes) {
    DataSha256 h;
    for (std::size_t i = 0; i < bytes.size(); i += 37)
        h.Update(bytes.data() + i, std::min<std::size_t>(37, bytes.size() - i));
    return h.Finish();
}
std::uint32_t Crc(const std::string &s) {
    std::uint32_t crc = ~0u;
    for (unsigned char ch : s) {
        crc ^= ch;
        for (int i = 0; i < 8; ++i)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
    }
    return ~crc;
}
void Write(std::string &out, std::uint64_t number, int length) {
    for (int i = 0; i < length; ++i)
        out.push_back(char((number >> (8 * i)) & 255));
}
// Synthetic ZIP and ZIP64 fixtures, no redistributed game data.
std::string Package(Files files, bool zip64 = false, const std::string &corrupt = {}, bool standalone = false) {
    std::string index = standalone ? "OPENPAL4-SAVE-1\n" : "OPENPAL4-DATA-1\n";
    for (const auto &[name, data] : files)
        index += std::to_string(data.size()) + '\t' + Hash(data) + '\t' + name + '\n';
    if (!corrupt.empty())
        files.at(corrupt).at(0) ^= 1;
    std::string out, dir;
    auto entry = [&](const std::string &name, const std::string &value) {
        auto offset = out.size();
        const auto crc = Crc(value);
        for (bool central : {false, true}) {
            auto &dest = central ? dir : out;
            Write(dest, central ? 0x02014b50 : 0x04034b50, 4);
            if (central)
                Write(dest, 45, 2);
            Write(dest, 45, 2);
            Write(dest, 0x800, 2);
            Write(dest, 0, 6);
            Write(dest, crc, 4);
            for (int i = 0; i < 2; ++i)
                Write(dest, zip64 ? 0xffffffffu : value.size(), 4);
            Write(dest, name.size(), 2);
            Write(dest, zip64 ? (central ? 28 : 20) : 0, 2);
            if (central) {
                Write(dest, 0, 8);
                Write(dest, 0, 2);
                Write(dest, zip64 ? 0xffffffffu : offset, 4);
            }
            dest += name;
            if (zip64) {
                Write(dest, 1, 2);
                Write(dest, central ? 24 : 16, 2);
                Write(dest, value.size(), 8);
                Write(dest, value.size(), 8);
                if (central)
                    Write(dest, offset, 8);
            }
            if (!central)
                dest += value;
        }
    };
    entry("manifest.tsv", index);
    for (const auto &[name, value] : files)
        entry(name, value);
    auto start = out.size();
    out += dir;
    const auto count = files.size() + 1;
    if (zip64) {
        auto tail = out.size();
        Write(out, 0x06064b50, 4);
        Write(out, 44, 8);
        Write(out, 0, 4);
        Write(out, 0, 8);
        Write(out, count, 8);
        Write(out, count, 8);
        Write(out, dir.size(), 8);
        Write(out, start, 8);
        Write(out, 0x07064b50, 4);
        Write(out, 0, 4);
        Write(out, tail, 8);
        Write(out, 1, 4);
    }
    Write(out, 0x06054b50, 4);
    Write(out, 0, 4);
    Write(out, count, 2);
    Write(out, count, 2);
    Write(out, dir.size(), 4);
    Write(out, zip64 ? 0xffffffffu : start, 4);
    Write(out, 0, 2);
    return out;
}
Files Resources() {
    Files files;
    for (auto name : {"2d", "database", "effect", "matfx", "palactor", "palobject", "palweapon", "scenedata",
                      "script", "ui", "videoa", "videob", "PALSound"})
        files[std::string("gamedata/") + name + ".cpk"] = "data";
    for (auto dir : {"Common", "cursor", "Music", "PALWorld"})
        files[std::string("gamedata/") + dir + "/a"] = "x";
    files["gamedata/Music/青鸾峰.mp3"] = std::string(270000, 'm');
    for (auto marker : {"manifest.json", "pal4.rcss", "catalog.txt", "sprites.txt", "sequences.txt",
                        "font-metrics.txt", "layouts/MainWindow.rml"})
        files[std::string("mods/openpal4/gamedatas/ui/") + marker] =
            std::string_view(marker) == "font-metrics.txt" ? "" : "ui";
    files["save/001.dat"] = "new";
    files["save/1.png"] = "image";
    files["save/02.dat"] = "two";
    files["save/03.png"] = "orphan";
    return files;
}
void Put(const fs::path &path, const std::string &s) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out << s;
    Expect(bool(out), "write fixture");
}
std::string Read(const fs::path &p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
class Pipe : public std::streambuf {
  public:
    explicit Pipe(std::string &s) { setg(s.data(), s.data(), s.data() + s.size()); }
};
DataImportResult Run(const DataLocations &target, std::string package, bool saves,
                     const DataProgress &progress = {}) {
    Pipe source(package);
    std::istream in(&source);
    return ImportDataPackage(target, in, saves, progress);
}
void Reject(const DataLocations &target, const std::string &package, bool saves = true,
            const DataProgress &progress = {}) {
    try {
        Run(target, package, saves, progress);
    } catch (const std::runtime_error &) {
        Expect(!fs::exists(target.root / ".openpal4-data-stage"), "stage left behind");
        return;
    }
    throw std::runtime_error("unexpected import success");
}
DataImportResult RunSaves(const DataLocations &target, std::string package, bool overwrite,
                          const DataProgress &progress = {}) {
    Pipe source(package);
    std::istream in(&source);
    return ImportSavePackage(target, in, overwrite, progress);
}
void RejectSaves(const DataLocations &target, const std::string &zip, bool overwrite = true,
                 const DataProgress &progress = {}) {
    try {
        RunSaves(target, zip, overwrite, progress);
    } catch (const std::runtime_error &) {
        Expect(!fs::exists(target.saveDirectory / ".openpal4-save-stage"), "save stage left behind");
        return;
    }
    throw std::runtime_error("unexpected save import success");
}
void SaveImports(const fs::path &temp) {
    const auto dir = temp / "savesOnly/save";
    const auto backups = dir / ".openpal4-save-backups";
    DataLocations target{temp / "mustNotExist", dir};
    const Files slots{{"save/0001.dat", "one"}, {"save/1.png", "preview"}, {"save/02.dat", "two"}};
    const auto zip = Package(slots, true, {}, true);
    RejectSaves(target, Package(slots));
    RejectSaves(target, Package(Resources(), false, {}, true));
    for (const auto &name : {"save/3.jpg", "save/01.dat", "save/1/../../x.dat", "save/1.exe", "save/10000.dat",
                             "gamedata/2d.cpk", "save/.openpal4-save-stage/1"}) {
        auto invalid = slots;
        invalid[name] = "extra";
        RejectSaves(target, Package(invalid, false, {}, true));
    }
    RejectSaves(target, Package({{"save/0.dat", ""}}, false, {}, true));
    Expect(!fs::exists(dir), "invalid save package touched save directory");
    Put(dir / "001.DAT", "old");
    Put(dir / "1.JPG", "old image");
    Put(dir / "9.dat", "untouched");
    RejectSaves(target, Package(slots, false, "save/0001.dat", true), false);
    RejectSaves(target, zip, true, [](auto done, auto total) { return done < total; });
    Expect(!fs::exists(backups) && Read(dir / "001.DAT") == "old" && !fs::exists(dir / "2.dat"),
           "failed verification modified saves");
    auto first = RunSaves(target, zip, false);
    Expect(first.savedSlots == 1 && first.skippedSlots == 1 && Read(dir / "001.DAT") == "old" &&
               Read(dir / "1.JPG") == "old image" && !fs::exists(dir / "1.png") &&
               Read(dir / "2.dat") == "two" && !fs::exists(backups),
           "default overwrite policy");
    // A failing provider must restore every slot, even earlier successful moves.
    target.publish = [](const fs::path &source, const fs::path &dest) {
        if (dest.filename() == "2.dat")
            throw std::runtime_error("simulated storage failure");
        fs::rename(source, dest);
    };
    RejectSaves(target, zip);
    Expect(Read(dir / "001.DAT") == "old" && Read(dir / "1.JPG") == "old image" && !fs::exists(dir / "1.png") &&
               Read(dir / "2.dat") == "two",
           "save rollback");
    target.publish = {};
    const auto second = RunSaves(target, zip, true);
    Expect(second.savedSlots == 2 && !second.skippedSlots && Read(dir / "1.dat") == "one" &&
               Read(dir / "1.png") == "preview" && !fs::exists(dir / "1.JPG") && !fs::exists(dir / "001.DAT") &&
               Read(dir / "9.dat") == "untouched",
           "explicit save overwrite");
    unsigned count = 0;
    for (const auto &batch : fs::directory_iterator(backups)) {
        Expect(Read(batch.path() / "001.DAT") == "old" && Read(batch.path() / "1.JPG") == "old image" &&
                   Read(batch.path() / "2.dat") == "two" && !fs::exists(batch.path() / "9.dat"),
               "backup lost");
        ++count;
    }
    Expect(count == 2 && !fs::exists(target.root), "save-only backup isolation");
    const auto zero = Package({{"save/0.dat", "zero"}}, false, {}, true);
    const auto late = RunSaves(target, zero, false, [&](auto done, auto total) {
        if (done == total && !fs::exists(dir / "00.bmp"))
            Put(dir / "00.bmp", "new slot");
        return true;
    });
    Expect(late.skippedSlots == 1 && !fs::exists(dir / "0.dat") && Read(dir / "00.bmp") == "new slot",
           "late slot collision");
    fs::create_directory(dir / "4.dat");
    RejectSaves(target, Package({{"save/4.dat", "four"}}, false, {}, true));
    Expect(fs::is_directory(dir / "4.dat"), "non-regular slot replaced");
}
} // namespace
int main() try {
    Expect(Hash("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "SHA-256 empty");
    Expect(Hash(std::string(1000000, 'a')) ==
               "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0",
           "SHA-256 blocks");
    const auto temp =
        fs::temp_directory_path() /
        ("pal4-package-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Expect(fs::create_directory(temp), "private test directory");
    struct Cleanup {
        fs::path dir;
        ~Cleanup() {
            std::error_code ec;
            fs::remove_all(dir, ec);
        }
    } cleanup{temp};
    SaveImports(temp);
    const DataLocations target{temp / "PAL4", temp / "profile/save"};
    const auto files = Resources();
    const auto zip = Package(files);
    {
        DataLocations grouped{temp / "grouped", temp / "grouped/save"};
        grouped.treeStage = temp / "tree-stage";
        fs::create_directory(grouped.treeStage);
        Put(grouped.saveDirectory / "9.dat", "keep");
        unsigned calls = 0;
        grouped.publish = [&](const auto &from, const auto &to) {
            Expect(!fs::exists(to) && fs::is_directory(from), "not a fresh tree");
            fs::rename(from, to);
            ++calls;
        };
        grouped.publishing = [&](auto done, auto total) {
            Expect(total == 2 && done == calls, "tree publication progress mismatch");
        };
        Run(grouped, zip, false);
        Expect(calls == 2 && DataReady(grouped) && Read(grouped.saveDirectory / "9.dat") == "keep" &&
                   fs::is_empty(grouped.treeStage), "fresh install should publish two trees");
        Run(grouped, zip, false);
        Expect(calls == 2, "reinstall must not replace existing directories");
        auto changed = files;
        changed["gamedata/2d.cpk"] = "oops";
        Reject(grouped, Package(changed), false);
        Expect(Read(grouped.root / "gamedata/2d.cpk") == "data", "existing conflict was replaced");
    }
    {
        DataLocations failed{temp / "tree-failure", temp / "tree-failure/save"};
        failed.treeStage = temp / "tree-failure-stage";
        fs::create_directory(failed.treeStage);
        failed.publish = [](const auto &from, const auto &to) {
            if (to.filename() == "ui")
                throw std::runtime_error("late folder move failure");
            fs::rename(from, to);
        };
        Reject(failed, zip, false);
        Expect(!fs::exists(failed.root / "gamedata") && fs::is_directory(failed.treeStage / "gamedata") &&
                   !fs::exists(failed.root / ".openpal4-data-import-pending"), "group rollback");
    }
    {
        // A slot can fail at the final no-replace move (e.g. SD fills up).
        // The retry must not see a half-installed resource set or earlier slot.
        DataLocations failed{temp / "late-data", temp / "late-profile/save"};
        Put(failed.root / "gamedata/2d.cpk", "data");
        Put(failed.saveDirectory / "8.dat", "unrelated");
        bool injected = false;
        failed.publish = [&](const auto &from, const auto &to) {
            if (to == failed.saveDirectory / "2.dat") {
                injected = true;
                throw std::runtime_error("late save publication failed");
            }
            fs::rename(from, to);
        };
        Reject(failed, zip);
        Expect(injected && !fs::exists(failed.root / "gamedata/script.cpk") &&
                   !fs::exists(failed.root / ".openpal4-data-import-pending") &&
                   !fs::exists(failed.saveDirectory / "1.dat") && !fs::exists(failed.saveDirectory / "1.png") &&
                   Read(failed.saveDirectory / "8.dat") == "unrelated" && Read(failed.root / "gamedata/2d.cpk") == "data",
               "late save failure left a partial data package");
        failed.publish = {};
        Expect(Run(failed, zip, true).savedSlots == 2 && DataReady(failed), "retry after late save failure");
    }
    {
        const DataLocations fresh{temp / "fresh", temp / "fresh/save"};
        const auto empty = DataReadinessError(fresh);
        Expect(empty.find("尚未导入") != std::string::npos && empty.find(".pal4data") != std::string::npos &&
                   !fs::exists(fresh.root), "first launch should not create data");
        Put(fresh.saveDirectory / "0.dat", "save");
        Expect(DataReadinessError(fresh) == empty, "saves alone are not game data");
        const auto data = fresh.root / "gamedata";
        for (auto name : {"Music", "PALWorld", "PALSound"})
            fs::create_directories(data / name);
        Put(data / ".nomedia", "");
        Expect(DataReadinessError(fresh) == empty, "legacy Android empty folders");
        Put(fresh.root / ".openpal4-data-import-pending", "");
        Expect(DataReadinessError(fresh).find("中断") != std::string::npos, "pending precedes fresh state");
        fs::remove(fresh.root / ".openpal4-data-import-pending");
        const auto incomplete = [&] {
            const auto error = DataReadinessError(fresh);
            return error.find("不完整") != std::string::npos && error.find("gamedata/2d.cpk") != std::string::npos;
        };
        Put(data / "2d.cpk", "");
        Expect(incomplete(), "empty first CPK");
        fs::remove(data / "2d.cpk");
        Put(data / "SCRIPT.CPK", "data");
        Expect(incomplete(), "missing first CPK on partially populated installation");
        fs::remove(data / "SCRIPT.CPK");
        Put(data / "PALWorld/Q01/scene", "data");
        Expect(incomplete(), "only scene resources remain");
    }
    Expect(!DataReady(target), "empty root");
    for (auto name : {"gamedata/Common/../evil", "gamedata/Common/CON.txt", "gamedata/Common/a.exe",
                      "gamedata/Common/A", "gamedata/Common/a/child", "gamedata/Common/e\xcc\x81", "save/1.dat",
                      "save/1.cmd", "mods/openpal4/gamedatas/ui/x.sh", "../escape"}) {
        auto bad = files;
        bad[name] = "bad";
        Reject(target, Package(bad));
    }
    auto missing = files;
    missing.erase("gamedata/script.cpk");
    try {
        Run(target, Package(missing), false);
        throw std::logic_error("incomplete package accepted");
    } catch (const std::runtime_error &e) {
        Expect(std::string(e.what()).find("script.cpk") != std::string::npos, "missing CPK not identified");
    }
    auto badCrc = zip;
    // Damage only the local header's CRC, leaving the payload and its SHA-256 valid.
    const auto scriptHeader = badCrc.find("gamedata/script.cpk", badCrc.find("gamedata/script.cpk") + 1);
    Expect(scriptHeader != std::string::npos && scriptHeader >= 30, "missing script local header");
    badCrc[scriptHeader - 30 + 14] ^= 1;
    try {
        Run(target, badCrc, false);
        throw std::logic_error("bad local header CRC accepted");
    } catch (const std::runtime_error &e) {
        const std::string error = e.what();
        Expect(error.find("CRC") != std::string::npos && error.find("script.cpk") != std::string::npos,
               "CRC diagnostic lacks member name");
    }
    auto cut = zip;
    cut.pop_back();
    Reject(target, cut);
    Reject(target, Package(files, false, "save/02.dat"), false); // hash even ignored slots
    Reject(target, zip, true, [](auto done, auto) { return done < 100; });
    Expect(!fs::exists(target.root / "gamedata") && !fs::exists(target.saveDirectory),
           "failed package published");
    Put(target.root / ".openpal4-data-stage/17", "partial");
    Put(target.root / ".openpal4-data-import-pending", "");
    Put(target.root / "gamedata/Effect.cpk", "data");
    Put(target.saveDirectory / "0001.DAT", "old");
    std::uint64_t done = 0, total = 0;
    const auto result = Run(target, Package(files, true), true, [&](auto current, auto size) {
        Expect(current >= done && current <= size && (!total || size == total), "invalid progress");
        done = current;
        total = size;
        return true;
    });
    Expect(total > 0 && done == total && DataReady(target), "ZIP64 import or readiness");
    Expect(DataReadinessError(target).empty(), "unexpected data warning");
    const auto script = target.root / "gamedata/script.cpk";
    const auto content = Read(script);
    Put(script, "");
    Expect(!DataReady(target) && DataReadinessError(target).find("script.cpk") != std::string::npos,
           "missing installed CPK diagnostic");
    Put(script, content);
    const auto catalog = target.root / "mods/openpal4/gamedatas/ui/catalog.txt";
    const auto originalCatalog = Read(catalog);
    Put(catalog, "");
    Expect(DataReadinessError(target).find("catalog.txt") != std::string::npos, "missing UI diagnostic");
    Put(catalog, originalCatalog);
    Expect(DataReady(target), "readiness after repair");
    Expect(result.savedSlots == 1 && result.skippedSlots == 2 &&
               Read(target.saveDirectory / "0001.DAT") == "old" &&
               !fs::exists(target.saveDirectory / "1.png") && Read(target.saveDirectory / "2.dat") == "two" &&
               !fs::exists(target.saveDirectory / "3.png"),
           "save slot policy");
    Expect(Run(target, zip, true).skippedSlots == 3, "repeat import");
    auto conflict = files;
    conflict["gamedata/effect.cpk"] = "diff";
    Reject(target, Package(conflict));
    Expect(Read(target.root / "gamedata/Effect.cpk") == "data" && DataReady(target),
           "existing resource changed");
    auto additions = files;
    additions["gamedata/Common/b"] = "extra";
    additions["gamedata/Common/c"] = "extra";
    const auto late = target.root / "gamedata/Common/c";
    Reject(target, Package(additions), false, [&](auto current, auto size) {
        if (current == size && !fs::exists(late))
            Put(late, "external");
        return true;
    });
    Expect(DataReady(target) && Read(late) == "external" && !fs::exists(target.root / "gamedata/Common/b"),
           "failed publication rollback");
    auto legacy = files;
    std::erase_if(legacy, [](const auto &f) { return f.first.starts_with("mods/"); });
    const DataLocations other{temp / "other", temp / "other/save"};
    Reject(other, Package(legacy));
    Run(other, zip, false);
    Expect(!fs::exists(other.saveDirectory), "save opt-in");
    fs::create_directory(other.root / "ui");
    fs::rename(other.root / "mods/openpal4/gamedatas/ui", other.root / "ui/rmlui");
    Run(other, Package(legacy), false);
    Expect(DataReady(other), "legacy UI");
    Put(other.root / ".openpal4-data-import-pending", "");
    Expect(!DataReady(other), "pending import considered ready");
    std::cout << "PAL4 data import: ZIP/ZIP64, SHA-256, paths, slots, save backups, cancellation and recovery "
                 "passed\n";
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
