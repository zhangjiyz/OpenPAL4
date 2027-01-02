#include "update_manifest.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>
#include <map>
#include <stdexcept>

namespace pal4::launcher {
namespace {
[[noreturn]] void Bad() {
    throw std::invalid_argument("invalid update manifest");
}
bool Safe(std::string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
               c == '_' || c == '-';
    }) && s.find("..") == s.npos;
}
void Notes(std::string_view s) {
    std::size_t units = 0;
    for (std::size_t i = 0; i < s.size();) {
        unsigned char c = s[i++];
        unsigned n{}, v{};
        if (c < 0x80) {
            if (c < 32 && c != '\n' && c != '\r' && c != '\t')
                Bad();
            if (c == 127)
                Bad();
            v = c;
        } else if (c >= 0xc2 && c <= 0xdf) {
            n = 1;
            v = c & 31;
        } else if (c >= 0xe0 && c <= 0xef) {
            n = 2;
            v = c & 15;
        } else if (c >= 0xf0 && c <= 0xf4) {
            n = 3;
            v = c & 7;
        } else
            Bad();
        for (unsigned j = 0; j < n; ++j) {
            if (i == s.size() || ((unsigned char)s[i] & 0xc0) != 0x80)
                Bad();
            v = (v << 6) | ((unsigned char)s[i++] & 63);
        }
        if ((n == 2 && v < 0x800) || (n == 3 && v < 0x10000) || v > 0x10ffff || (v >= 0xd800 && v <= 0xdfff) ||
            (v >= 0x80 && v <= 0x9f))
            Bad();
        units += v > 0xffff ? 2 : 1;
        if (units > 1200)
            Bad();
    }
}
std::array<unsigned, 3> Version(std::string_view s) {
    std::array<unsigned, 3> out{};
    for (unsigned i = 0; i < 3; i++) {
        const auto dot = s.find('.');
        const auto part = s.substr(0, dot);
        if (part.empty() || part.size() > 6 || (part.size() > 1 && part[0] == '0'))
            Bad();
        const auto r = std::from_chars(part.data(), part.data() + part.size(), out[i]);
        if (r.ec != std::errc{} || r.ptr != part.data() + part.size() || ((i < 2) != (dot != s.npos)))
            Bad();
        s = dot == s.npos ? std::string_view{} : s.substr(dot + 1);
    }
    return out;
}
struct Reader {
    std::string_view s;
    std::size_t p{};
    void ws() {
        while (p < s.size() && (s[p] == ' ' || s[p] == '\n' || s[p] == '\r' || s[p] == '\t'))
            ++p;
    }
    bool eat(char c) {
        ws();
        if (p < s.size() && s[p] == c) {
            ++p;
            return true;
        }
        return false;
    }
    unsigned hex() {
        if (p >= s.size())
            Bad();
        char c = s[p++];
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        if (c >= 'A' && c <= 'F')
            return c - 'A' + 10;
        Bad();
    }
    unsigned unit() {
        unsigned n = 0;
        for (int i = 0; i < 4; i++)
            n = (n << 4) | hex();
        return n;
    }
    void utf8(std::string &v, unsigned n) {
        if (n < 0x80)
            v += char(n);
        else if (n < 0x800) {
            v += char(0xc0 | (n >> 6));
            v += char(0x80 | (n & 63));
        } else if (n < 0x10000) {
            v += char(0xe0 | (n >> 12));
            v += char(0x80 | ((n >> 6) & 63));
            v += char(0x80 | (n & 63));
        } else {
            v += char(0xf0 | (n >> 18));
            v += char(0x80 | ((n >> 12) & 63));
            v += char(0x80 | ((n >> 6) & 63));
            v += char(0x80 | (n & 63));
        }
    }
    std::string str() {
        if (!eat('"'))
            Bad();
        std::string v;
        while (p < s.size()) {
            unsigned char c = s[p++];
            if (c == '"')
                return v;
            if (c < 32)
                Bad();
            if (c != '\\') {
                v += char(c);
                continue;
            }
            if (p == s.size())
                Bad();
            c = s[p++];
            switch (c) {
            case '"':
            case '\\':
            case '/':
                v += char(c);
                break;
            case 'n':
                v += '\n';
                break;
            case 'r':
                v += '\r';
                break;
            case 't':
                v += '\t';
                break;
            case 'b':
                v += '\b';
                break;
            case 'f':
                v += '\f';
                break;
            case 'u': {
                unsigned n = unit();
                if (n >= 0xd800 && n <= 0xdbff) {
                    if (p + 2 > s.size() || s[p++] != '\\' || s[p++] != 'u')
                        Bad();
                    unsigned lo = unit();
                    if (lo < 0xdc00 || lo > 0xdfff)
                        Bad();
                    n = 0x10000 + ((n - 0xd800) << 10) + (lo - 0xdc00);
                } else if (n >= 0xdc00 && n <= 0xdfff)
                    Bad();
                utf8(v, n);
                break;
            }
            default:
                Bad();
            }
        }
        Bad();
    }
    std::string scalar() {
        ws();
        if (p < s.size() && s[p] == '"')
            return str();
        const auto start = p;
        while (p < s.size() && s[p] != ',' && s[p] != '}' && !std::isspace((unsigned char)s[p]))
            ++p;
        if (start == p)
            Bad();
        return std::string(s.substr(start, p - start));
    }
};
} // namespace
UpdateManifest ParseManifest(std::string_view json, Platform platform) {
    if (json.size() > 4096)
        Bad();
    Reader r{json};
    if (!r.eat('{'))
        Bad();
    std::map<std::string, std::string> f;
    std::map<std::string, bool> stringValue;
    if (!r.eat('}'))
        for (;;) {
            auto k = r.str();
            if (!r.eat(':'))
                Bad();
            r.ws();
            bool isString = r.p < json.size() && json[r.p] == '"';
            auto value = r.scalar();
            if (!f.emplace(k, value).second)
                Bad();
            stringValue[k] = isString;
            if (r.eat('}'))
                break;
            if (!r.eat(','))
                Bad();
        }
    r.ws();
    if (r.p != json.size())
        Bad();
    for (auto key : {"versionName", "file", "tag", "sha256"})
        if (!f.contains(key) || !stringValue[key])
            Bad();
    if (!f.contains("size") || stringValue["size"])
        Bad();
    // Code-based channels identify the platform through the expected tag and filename.
    // Android's latest.json omits "platform". Apple uses the same wire format.
    const std::string channel = platform == Platform::android ? "android" :
                                platform == Platform::android_ds ? "android-ds" :
                                platform == Platform::ios ? "ios" :
                                platform == Platform::macos_arm64 ? "macos-arm64" :
                                platform == Platform::macos_x86_64 ? "macos-x86_64" : "";
    if (f.contains("platform") ? !stringValue["platform"] : channel.empty())
        Bad();
    UpdateManifest m{f.contains("platform") ? f["platform"] : channel,
                     f["versionName"],
                     f["file"],
                     f["tag"],
                     f["sha256"],
                     f.contains("releaseNotes") ? f["releaseNotes"] : "",
                     0,
                     0,
                     {}};
    if (f.contains("releaseNotes") && !stringValue["releaseNotes"])
        Bad();
    Notes(m.releaseNotes);
    auto size = f["size"];
    auto result = std::from_chars(size.data(), size.data() + size.size(), m.size);
    if (result.ec != std::errc{} || result.ptr != size.data() + size.size() || !m.size ||
        m.size > 512ull * 1024 * 1024)
        Bad();
    if (platform != Platform::android && platform != Platform::android_ds)
        (void)Version(m.version);
    else if (!Safe(m.version) || m.version.size() > 40 ||
             !std::isalnum(static_cast<unsigned char>(m.version.front())))
        Bad();
    if (f.contains("portVersion") && (!stringValue["portVersion"] || f["portVersion"] != m.version))
        Bad();
    if (f.contains("coreVersion")) {
        if (!stringValue["coreVersion"])
            Bad();
        (void)Version(f["coreVersion"]);
        m.coreVersion = f["coreVersion"];
    }
    if (!Safe(m.file) || m.file.size() > 120 || m.sha256.size() != 64 ||
        !std::all_of(m.sha256.begin(), m.sha256.end(), [](unsigned char c) { return std::isxdigit(c) != 0; }))
        Bad();
    if (m.tag.starts_with("R")) {
        if (platform == Platform::android_ds) Bad();
        auto release = std::string_view(m.tag).substr(1);
        std::uint32_t number{};
        const auto parsed = std::from_chars(release.data(), release.data() + release.size(), number);
        if (release.empty() || release.front() == '0' || parsed.ec != std::errc{} ||
            parsed.ptr != release.data() + release.size() || number > 2147483647u ||
            !f.contains("platform") || !f.contains("coreVersion") || !f.contains("portVersion"))
            Bad();
        (void)Version(m.version);
        const std::string target =
            platform == Platform::windows ? "Windows-x64" :
            platform == Platform::windows_arm64 ? "Windows-arm64" :
            platform == Platform::switch_nro ? "Switch-arm64" :
            platform == Platform::android ? "Android-arm64" :
            platform == Platform::ios ? "iOS-arm64-unsigned" :
            platform == Platform::macos_arm64 ? "macOS-arm64" : "macOS-x64";
        const std::string expectedPlatform =
            platform == Platform::switch_nro ? "switch" :
            platform == Platform::windows ? "windows" :
            platform == Platform::windows_arm64 ? "windows-arm64" : channel;
        const std::string ext = platform == Platform::switch_nro ? ".nro" :
                                platform == Platform::android ? ".apk" :
                                platform == Platform::ios ? ".ipa" : ".zip";
        if (m.platform != expectedPlatform ||
            m.file != "OpenPAL4-" + target + "-C" + m.coreVersion + "-P" + m.version + ext)
            Bad();
        if (platform == Platform::android || platform == Platform::ios ||
            platform == Platform::macos_arm64 || platform == Platform::macos_x86_64) {
            if (!f.contains("versionCode") || stringValue["versionCode"])
                Bad();
            auto code = f["versionCode"];
            if (code.empty() || code.front() == '0')
                Bad();
            const auto parsedCode = std::from_chars(code.data(), code.data() + code.size(), m.versionCode);
            if (parsedCode.ec != std::errc{} || parsedCode.ptr != code.data() + code.size() ||
                !m.versionCode || m.versionCode > 2100000000u)
                Bad();
        }
    } else if (platform == Platform::switch_nro) {
        if (m.platform != "switch" || m.file != "OpenPAL4-Switch-" + m.version + ".nro" ||
            m.tag != "switch-v" + m.version)
            Bad();
    } else if (platform == Platform::windows) {
        if (m.platform != "windows" || !m.file.starts_with("OpenPAL4-") || !m.file.ends_with(".zip") ||
            m.file.ends_with("-arm64.zip") || m.tag != "windows-v" + m.version)
            Bad();
    } else if (platform == Platform::windows_arm64) {
        if (m.platform != "windows-arm64" ||
            m.file != "OpenPAL4-Windows-VK-" + m.version + "-arm64.zip" ||
            m.tag != "windows-arm64-v" + m.version)
            Bad();
    } else {
        if (channel.empty() || m.platform != channel || !f.contains("versionCode") || stringValue["versionCode"])
            Bad();
        auto code = f["versionCode"];
        if (code.empty() || code[0] == '0')
            Bad();
        auto c = std::from_chars(code.data(), code.data() + code.size(), m.versionCode);
        if (c.ec != std::errc{} || c.ptr != code.data() + code.size() || !m.versionCode ||
            m.versionCode > 2100000000u || m.tag != channel + "-v" + m.version + "-c" + code)
            Bad();
        if (platform == Platform::android) {
            constexpr std::string_view prefix = "OpenPAL4-Android-", suffix = ".apk";
            if (!m.file.starts_with(prefix) || m.file.starts_with("OpenPAL4-Android-DS-") || !m.file.ends_with(suffix) ||
                m.file.size() <= prefix.size() + suffix.size() ||
                m.file.size() > prefix.size() + suffix.size() + 80)
                Bad();
        } else if (platform == Platform::android_ds) {
            if (m.file != "OpenPAL4-Android-DS-" + m.version + "-c" + code + ".apk")
                Bad();
        } else {
            const std::string expected = platform == Platform::ios
                ? "OpenPAL4-" + m.version + "-" + code + "-iOS-arm64-unsigned.ipa"
                : platform == Platform::macos_arm64 ? "OpenPAL4-macOS-AppleSilicon.zip"
                                                    : "OpenPAL4-macOS-Intel.zip";
            if (m.file != expected)
                Bad();
        }
    }
    std::transform(m.sha256.begin(), m.sha256.end(), m.sha256.begin(),
                   [](unsigned char c) { return char(std::tolower(c)); });
    return m;
}
bool NewerVersion(std::string_view candidate, std::string_view current) {
    return Version(candidate) > Version(current);
}
bool UpdateAvailable(const UpdateManifest &manifest, std::string_view currentPort, std::string_view currentCore) {
    if (!manifest.tag.starts_with("R"))
        return NewerVersion(manifest.version, currentPort);
    const auto port = Version(manifest.version), oldPort = Version(currentPort);
    const auto core = Version(manifest.coreVersion), oldCore = Version(currentCore);
    return port >= oldPort && core >= oldCore && (port > oldPort || core > oldCore);
}
bool VerifiedPayload(const UpdateManifest &m, std::uint64_t bytes, std::string_view hash) {
    return bytes == m.size && hash == m.sha256;
}
} // namespace pal4::launcher
