#pragma once
#include "data_import.h"
#include <algorithm>
#include <charconv>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <vector>

namespace pal4::launcher::data_detail {
namespace fs = std::filesystem;
using Text = std::string_view;
inline constexpr Text cpks[]{"2d.cpk",       "database.cpk",  "effect.cpk",    "matfx.cpk",
                             "palactor.cpk", "palobject.cpk", "palweapon.cpk", "scenedata.cpk",
                             "script.cpk",   "ui.cpk",        "videoa.cpk",    "videob.cpk"};
inline constexpr Text folders[]{"Common", "cursor", "Music", "PALWorld"};
inline constexpr Text ui = "mods/openpal4/gamedatas/ui/";
inline constexpr Text markers[]{"manifest.json", "pal4.rcss",        "catalog.txt",           "sprites.txt",
                                "sequences.txt", "font-metrics.txt", "layouts/MainWindow.rml"};
inline constexpr Text uiFolders[]{"layouts", "templates", "sprites", "sequences",
                                  "fonts",   "buttons",   "skins",   "toolbar"};
inline constexpr Text uiSuffixes[]{".json", ".txt", ".xml", ".rcss", ".rml", ".tga", ".ttf", ".seqimage"};
inline constexpr Text scripts[]{".exe", ".dll", ".bat", ".cmd", ".ps1", ".sh", ".apk", ".lnk"};
inline constexpr Text saveSuffixes[]{".dat", ".png", ".bmp", ".jpg", ".jpeg"};
inline constexpr std::uint64_t maxPayload = 32ull << 30;
inline void Check(bool ok, Text message) {
    if (!ok)
        throw std::runtime_error(std::string(message));
}
template <std::size_t N> bool Has(const Text (&set)[N], Text item) {
    return std::find(std::begin(set), std::end(set), item) != std::end(set);
}
inline std::string Lower(Text text) {
    std::string out(text);
    for (char &c : out)
        if (c >= 'A' && c <= 'Z')
            c = char(c + 32);
    return out;
}
inline bool Digits(Text s) {
    return !s.empty() && s.find_first_not_of("0123456789") == Text::npos;
}
inline std::optional<unsigned> Slot(Text name) {
    auto dot = name.find('.');
    if (dot > 4 || !Digits(name.substr(0, dot)) || !Has(saveSuffixes, name.substr(dot)))
        return {};
    unsigned n{};
    std::from_chars(name.data(), name.data() + dot, n);
    return n;
}

// No platform Unicode library is required for stock data. Decode strict UTF-8;
// without a platform normalizer admit only stable, non-combining name ranges.
inline std::string ComponentKey(const DataLocations &locations, Text part, bool fromDisk = false) {
    std::string key = Lower(part);
    bool extended = false;
    for (std::size_t i = 0; i < part.size();) {
        const auto first = static_cast<unsigned char>(part[i++]);
        if (first < 128)
            continue;
        extended = true;
        Check(first >= 0xc2 && first <= 0xf4, "数据包路径不是有效 UTF-8");
        const int more = first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
        unsigned point = first & (0x3fu >> more);
        for (int j = 0; j < more; ++j) {
            Check(i < part.size() && (part[i] & 0xc0) == 0x80, "数据包路径不是有效 UTF-8");
            point = (point << 6) | (part[i++] & 63);
        }
        Check(point >= 0xa0 && (more != 2 || point >= 0x800) && (more != 3 || point >= 0x10000) &&
                  point <= 0x10ffff && !(point >= 0xd800 && point <= 0xdfff),
              "数据包路径编码无效");
        if (!locations.pathKey) {
            const bool stable =
                (point >= 0x3400 && point <= 0x9fff) || (point >= 0x20000 && point <= 0x2a6df) ||
                (point >= 0x3000 && point <= 0x303f) || (point >= 0x3041 && point <= 0x3096) ||
                (point >= 0x30a0 && point <= 0x30ff) || (point >= 0xac00 && point <= 0xd7a3) ||
                (point >= 0x2010 && point <= 0x2027) || point == 0xb7 || (point >= 0xff01 && point <= 0xff60);
            Check(stable, "数据包路径不是支持的规范化文件名");
            if (point >= 0xff21 && point <= 0xff3a) {
                point += 32;
                key[i - 2] = char(0x80 | ((point >> 6) & 63));
                key[i - 1] = char(0x80 | (point & 63));
            }
        }
    }
    if (extended && locations.pathKey) {
        key = locations.pathKey(part, fromDisk);
        Check(!key.empty(), "数据包路径不是规范化文件名");
    }
    return key;
}
inline void ValidatePart(Text p) {
    Check(!p.empty() && p.size() <= 255 && p.back() != '.' && p.back() != ' ' &&
              p.find_first_of("\\:*?\"<>|") == Text::npos &&
              std::none_of(p.begin(), p.end(), [](unsigned char c) { return c < 32 || c == 127; }),
          "数据包路径无效");
    const auto base = Lower(p.substr(0, p.find('.')));
    bool reserved = base == "aux" || base == "con" || base == "nul" || base == "prn";
    if (base.starts_with("com") || base.starts_with("lpt")) {
        const auto n = base.substr(3);
        reserved = (n.size() == 1 && n[0] >= '1' && n[0] <= '9') || n == "¹" || n == "²" || n == "³";
    }
    Check(!reserved, "数据包使用了保留文件名");
}
struct Entry {
    std::uint64_t size{};
    std::string digest;
    std::optional<unsigned> slot;
    fs::path target, stage;
    bool seen{}, grouped{}, directory{};
};
struct Manifest {
    std::map<std::string, Entry, std::less<>> entries;
    std::uint64_t total{};
    bool hasUi{};
};
enum class PackageKind { data, saves };
inline Manifest ParseManifest(Text doc, const DataLocations &locations, PackageKind packageKind) {
    const Text header = packageKind == PackageKind::saves ? "OPENPAL4-SAVE-1\n" : "OPENPAL4-DATA-1\n";
    Check(doc.starts_with(header) && doc.ends_with('\n'), "数据包版本或清单格式不正确");
    doc.remove_prefix(header.size());
    Manifest manifest;
    std::set<Text> kinds;
    std::set<std::string> saves;
    struct Component {
        Text original;
        std::size_t index;
        bool file;
    };
    std::map<std::pair<std::size_t, std::string>, Component> components;
    while (!doc.empty()) {
        const auto line = doc.substr(0, doc.find('\n'));
        doc.remove_prefix(line.size() + 1);
        const auto tab = line.find('\t');
        Check(tab > 0 && tab <= 19 && (tab == 1 || line.front() != '0') && Digits(line.substr(0, tab)) &&
                  line.size() > tab + 66 && line[tab + 65] == '\t' && manifest.entries.size() < 50000,
              "数据包清单格式或数量无效");
        const auto hash = line.substr(tab + 1, 64), path = line.substr(tab + 66);
        Check(hash.find_first_not_of("0123456789abcdef") == Text::npos && path.size() <= 1024,
              "数据包清单哈希或路径无效");
        Entry e;
        e.digest = hash;
        Check(std::from_chars(line.data(), line.data() + tab, e.size).ec == std::errc{} &&
                  e.size <= maxPayload - manifest.total,
              "数据包超过大小限制");
        manifest.total += e.size;
        std::size_t parent = 0;
        Text rest = path;
        for (;;) {
            const auto slash = rest.find('/');
            const auto part = rest.substr(0, slash);
            ValidatePart(part);
            const bool file = slash == Text::npos;
            const auto [it, inserted] = components.try_emplace({parent, ComponentKey(locations, part)},
                                                               Component{part, components.size() + 1, file});
            Check(inserted || (!file && !it->second.file && it->second.original == part),
                  "数据包条目重复、大小写或文件夹冲突");
            if (file)
                break;
            parent = it->second.index;
            rest.remove_prefix(slash + 1);
        }
        const auto dot = rest.rfind('.');
        const auto ext = dot == Text::npos ? std::string{} : Lower(rest.substr(dot));
        if (packageKind == PackageKind::saves)
            Check(path.starts_with("save/") && e.size != 0, "存档包只能包含非空的存档和同槽预览图");
        if (path.starts_with("save/")) {
            e.slot = Slot(path.substr(5));
            Check(e.slot && e.size <= 64ull << 20 && saves.insert(std::to_string(*e.slot) + ext).second,
                  "存档路径、大小或槽位不正确");
        } else if (path.starts_with("gamedata/")) {
            const auto member = path.substr(9);
            const auto slash = member.find('/');
            const auto kind = member.substr(0, slash);
            Check(slash == Text::npos ? (Has(cpks, kind) || kind == "PALSound.cpk")
                                      : ((Has(folders, kind) || kind == "PALSound") && !Has(scripts, ext)),
                  "游戏资源路径不正确");
            Check(ext != ".cpk" || e.size, "资源文件为空：" + std::string(path));
            kinds.insert(kind);
        } else if (path.starts_with(ui)) {
            manifest.hasUi = true;
            const auto member = path.substr(ui.size());
            const auto slash = member.find('/');
            Check((slash == Text::npos || Has(uiFolders, member.substr(0, slash))) && Has(uiSuffixes, ext) &&
                      member.size() > ext.size() &&
                      (e.size || !Has(markers, member) || member == "font-metrics.txt"),
                  "界面文件路径或大小不正确");
        } else
            throw std::runtime_error("数据包包含未知目录");
        manifest.entries.emplace(path, std::move(e));
    }
    if (packageKind == PackageKind::saves) {
        Check(!manifest.entries.empty(), "存档包中没有存档");
        for (const auto &[name, e] : manifest.entries)
            Check(saves.contains(std::to_string(*e.slot) + ".dat"), "存档包中有未配对的预览图");
        return manifest;
    }
    for (auto name : cpks)
        Check(kinds.contains(name), "数据包缺少 gamedata/" + std::string(name) + "，请验证原版文件后重新打包");
    for (auto name : folders)
        Check(kinds.contains(name), "数据包缺少目录 gamedata/" + std::string(name));
    Check(kinds.contains("PALSound") || kinds.contains("PALSound.cpk"), "数据包缺少 PALSound 或 PALSound.cpk");
    if (manifest.hasUi)
        for (auto name : markers)
            Check(manifest.entries.contains(std::string(ui) + std::string(name)),
                  "数据包缺少界面文件：" + std::string(name));
    return manifest;
}
} // namespace pal4::launcher::data_detail
