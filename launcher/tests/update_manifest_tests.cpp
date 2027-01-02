#include "launcher/core/update/update_manifest.h"
#include <stdexcept>
#include <string>
#include <utility>
using namespace pal4::launcher;
int main() {
    const std::string sha(64, 'a');
    const auto json = [&](std::string platform, std::string version, std::string file, std::string tag) {
        return "{\"platform\":\"" + platform + "\",\"versionName\":\"" + version + "\",\"file\":\"" + file +
               "\",\"tag\":\"" + tag + "\",\"size\":12,\"sha256\":\"" + sha +
               "\",\"releaseNotes\":\"修复\\n更新\"}";
    };
    const auto good = json("switch", "0.1.2", "OpenPAL4-Switch-0.1.2.nro", "switch-v0.1.2");
    auto m = ParseManifest(good, Platform::switch_nro);
    if (!m.coreVersion.empty() || m.releaseNotes != "修复\n更新" || !NewerVersion(m.version, "0.1.1") ||
        NewerVersion(m.version, "0.1.2") || !VerifiedPayload(m, 12, sha) || VerifiedPayload(m, 11, sha) ||
        VerifiedPayload(m, 12, std::string(64, 'b')))
        throw std::runtime_error("switch update contract");
    const auto addFields = [](std::string value, const std::string &fields) {
        value.insert(value.size() - 1, "," + fields);
        return value;
    };
    const auto split = ParseManifest(
        addFields(good, R"("coreVersion":"1.9.0","portVersion":"0.1.2")"), Platform::switch_nro);
    if (split.coreVersion != "1.9.0" || split.version != m.version ||
        NewerVersion(split.version, "0.1.2") || !NewerVersion(split.version, "0.1.1"))
        throw std::runtime_error("core metadata must not trigger port updates");
    for (const auto &bad :
         {json("android", "0.1.2", "OpenPAL4-Switch-0.1.2.nro", "switch-v0.1.2"),
          json("switch", "0.1.2", "../evil.nro", "switch-v0.1.2"),
          json("switch", "0.1.2", "OpenPAL4-Switch-0.1.2.nro", "android-v0.1.2-c1"), std::string(4097, 'x')}) {
        bool rejected = false;
        try {
            (void)ParseManifest(bad, Platform::switch_nro);
        } catch (const std::invalid_argument &) {
            rejected = true;
        }
        if (!rejected)
            throw std::runtime_error("unsafe update manifest accepted");
    }
    auto w =
        ParseManifest(json("windows", "0.1.2", "OpenPAL4-Windows.zip", "windows-v0.1.2"), Platform::windows);
    if (w.platform != "windows")
        throw std::runtime_error("windows channel");
    const auto armWindows = json("windows-arm64", "0.1.2",
                                 "OpenPAL4-Windows-VK-0.1.2-arm64.zip", "windows-arm64-v0.1.2");
    if (ParseManifest(armWindows, Platform::windows_arm64).platform != "windows-arm64")
        throw std::runtime_error("Windows ARM64 channel");
    for (const auto &[value, expected] : {
             std::pair{armWindows, Platform::windows},
             std::pair{json("windows", "0.1.2", "OpenPAL4-Windows.zip", "windows-v0.1.2"),
                       Platform::windows_arm64},
             std::pair{json("windows", "0.1.2", "OpenPAL4-Windows-VK-0.1.2-arm64.zip", "windows-v0.1.2"),
                       Platform::windows},
             std::pair{json("windows-arm64", "0.1.2", "OpenPAL4-Windows-VK-0.1.2-x64.zip", "windows-arm64-v0.1.2"),
                       Platform::windows_arm64},
             std::pair{json("windows-arm64", "0.1.2", "OpenPAL4-Windows-VK-0.1.2-arm64.zip", "windows-v0.1.2"),
                       Platform::windows_arm64}}) {
        bool rejected = false;
        try { (void)ParseManifest(value, expected); }
        catch (const std::invalid_argument &) { rejected = true; }
        if (!rejected)
            throw std::runtime_error("Windows cross-architecture update accepted");
    }
    const auto win = ParseManifest(
        addFields(json("windows", "0.1.3", "OpenPAL4-Windows.zip", "windows-v0.1.3"),
                  R"("coreVersion":"1.9.0","portVersion":"0.1.3")"), Platform::windows);
    if (win.coreVersion != split.coreVersion || !NewerVersion(win.version, "0.1.2"))
        throw std::runtime_error("port-only update missed");
    struct UnifiedCase { Platform target; const char *platform; const char *file; bool code; };
    for (const auto &c : {
        UnifiedCase{Platform::windows, "windows", "OpenPAL4-Windows-x64-C1.2.3-P2.3.4.zip", false},
        UnifiedCase{Platform::windows_arm64, "windows-arm64", "OpenPAL4-Windows-arm64-C1.2.3-P2.3.4.zip", false},
        UnifiedCase{Platform::switch_nro, "switch", "OpenPAL4-Switch-arm64-C1.2.3-P2.3.4.nro", false},
        UnifiedCase{Platform::android, "android", "OpenPAL4-Android-arm64-C1.2.3-P2.3.4.apk", true},
        UnifiedCase{Platform::ios, "ios", "OpenPAL4-iOS-arm64-unsigned-C1.2.3-P2.3.4.ipa", true},
        UnifiedCase{Platform::macos_arm64, "macos-arm64", "OpenPAL4-macOS-arm64-C1.2.3-P2.3.4.zip", true},
        UnifiedCase{Platform::macos_x86_64, "macos-x86_64", "OpenPAL4-macOS-x64-C1.2.3-P2.3.4.zip", true}}) {
        auto feed = [&](std::string platform, std::string file, std::string tag, std::string extra) {
            return addFields(json(platform, "2.3.4", file, tag), extra);
        };
        const auto fields = std::string(R"("coreVersion":"1.2.3","portVersion":"2.3.4")") +
                            (c.code ? R"(,"versionCode":42)" : "");
        auto parsed = ParseManifest(feed(c.platform, c.file, "R2147483647", fields), c.target);
        if (parsed.coreVersion != "1.2.3" || (c.code && parsed.versionCode != 42) ||
            !UpdateAvailable(parsed, "2.3.4", "1.2.2") ||
            !UpdateAvailable(parsed, "2.3.3", "1.2.3") ||
            UpdateAvailable(parsed, "2.3.4", "1.2.3") ||
            UpdateAvailable(parsed, "2.3.5", "1.2.2") ||
            UpdateAvailable(parsed, "2.3.3", "1.2.4"))
            throw std::runtime_error("unified release version ordering");
        for (const auto &bad : {
                feed(c.platform, c.file, "R0", fields),
                feed(c.platform, c.file, "R01", fields),
                feed(c.platform, c.file, "R2147483648", fields),
                feed(c.platform, c.file, "R1", R"("coreVersion":"1.2.3")"),
                feed(c.platform, c.file, "R1", R"("coreVersion":"1.2.3","portVersion":"2.3.5")"),
                feed(c.platform, std::string(c.file) + ".zip", "R1", fields),
                feed("incorrect", c.file, "R1", fields)}) {
            bool rejected = false;
            try { (void)ParseManifest(bad, c.target); }
            catch (const std::invalid_argument &) { rejected = true; }
            if (!rejected) throw std::runtime_error("invalid unified release accepted");
        }
        if (c.code) {
            bool rejected = false;
            try { (void)ParseManifest(feed(c.platform, c.file, "R1",
                    R"("coreVersion":"1.2.3","portVersion":"2.3.4")"), c.target); }
            catch (const std::invalid_argument &) { rejected = true; }
            if (!rejected) throw std::runtime_error("unified code missing");
        }
    }
    const auto android = "{\"versionName\":\"0.1.5\",\"versionCode\":6,\"file\":\"OpenPAL4-Android-0.1.5-arm64-"
                         "update.apk\",\"size\":12,\"sha256\":\"" +
                         sha + "\",\"tag\":\"android-v0.1.5-c6\"}";
    const auto a = ParseManifest(android, Platform::android);
    if (a.versionCode != 6 || !a.releaseNotes.empty())
        throw std::runtime_error("legacy Android manifest");
    // Apple code-based feeds omit platform; tag and filename still bind each architecture.
    const auto appleFeed = [&](const std::string &channel, const std::string &file) {
        return addFields(json(channel, "0.1.27", file, channel + "-v0.1.27-c28"),
                         R"("versionCode":28,"coreVersion":"0.1.28","portVersion":"0.1.27")");
    };
    const auto ios = appleFeed("ios", "OpenPAL4-0.1.27-28-iOS-arm64-unsigned.ipa");
    const auto arm = appleFeed("macos-arm64", "OpenPAL4-macOS-AppleSilicon.zip");
    const auto intel = appleFeed("macos-x86_64", "OpenPAL4-macOS-Intel.zip");
    const auto checkApple = [](std::string feed, Platform target, Platform other) {
        feed.erase(1, feed.find(','));
        const auto parsed = ParseManifest(feed, target);
        if (parsed.version != "0.1.27" || parsed.versionCode != 28 || parsed.coreVersion != "0.1.28")
            throw std::runtime_error("Apple port/core mismatch");
        try {
            (void)ParseManifest(feed, other);
        } catch (const std::invalid_argument &) {
            return;
        }
        throw std::runtime_error("Apple update accepted on a different channel");
    };
    checkApple(ios, Platform::ios, Platform::android);
    checkApple(arm, Platform::macos_arm64, Platform::macos_x86_64);
    checkApple(intel, Platform::macos_x86_64, Platform::macos_arm64);
    const auto checkBad = [](const std::string &json, Platform target = Platform::android) {
        bool rejected = false;
        try {
            (void)ParseManifest(json, target);
        } catch (const std::invalid_argument &) {
            rejected = true;
        }
        if (!rejected)
            throw std::runtime_error("invalid Android manifest accepted");
    };
    const auto apk = ParseManifest(addFields(android, R"("portVersion":"0.1.5","coreVersion":"2.0.0")"),
                                   Platform::android);
    if (apk.versionCode != a.versionCode || apk.version != a.version || apk.coreVersion != "2.0.0")
        throw std::runtime_error("Android versionCode must be independent of the core");
    for (auto field : {R"("coreVersion":"1.02.3")", R"("coreVersion":1)", R"("coreVersion":"")",
                       R"("portVersion":"0.1.6")", R"("portVersion":1)", R"("platform":"windows")",
                       R"("platform":android)"})
        checkBad(addFields(android, field));
    auto dual = android;
    dual.insert(dual.find("-v0.1.5"), "-ds");
    checkBad(dual, Platform::android_ds); // DS tag with standard APK
    const auto file = dual.find("0.1.5-arm64-update");
    dual.replace(file, dual.find(".apk") - file, "DS-0.1.5-c6");
    if (ParseManifest(dual, Platform::android_ds).platform != "android-ds")
        throw std::runtime_error("Android DS channel");
    checkBad(android, Platform::android_ds);
    checkBad(dual);
    dual.erase(dual.find("-ds-v"), 3);
    checkBad(dual); // Standard tag with DS APK
    checkBad(dual, Platform::android_ds);
    const auto notes = [&](const std::string &value) {
        auto j = android;
        j.insert(j.size() - 1, ",\"releaseNotes\":" + value);
        return j;
    };
    const auto unicode = ParseManifest(notes("\"修复\\n\\ud83d\\ude80\""), Platform::android);
    if (unicode.releaseNotes != "修复\n🚀")
        throw std::runtime_error("Unicode release notes");
    if (ParseManifest(notes("\"" + std::string(1200, 'x') + "\""), Platform::android).releaseNotes.size() !=
        1200)
        throw std::runtime_error("release notes boundary");
    for (const auto &value : {"null", "12", "true", "{}", "\"bad\\u0000text\"", "\"bad\\ud800\""})
        checkBad(notes(value));
    checkBad(notes("\"" + std::string(1201, 'x') + "\""));
    auto bad = android;
    bad.replace(bad.find("-c6"), 3, "-c7");
    checkBad(bad);
    bad = android;
    bad.replace(bad.find(".apk"), 4, ".zip");
    checkBad(bad);
    bad = android;
    bad.replace(bad.find("\"size\":12"), 9, "\"size\":0");
    checkBad(bad);
    bad = android;
    bad.replace(bad.find(sha), sha.size(), "bad");
    checkBad(bad);
    bad = android;
    bad.replace(bad.find("0.1.5-arm64-update"), 18, "");
    checkBad(bad);
    bad = android;
    bad.replace(bad.find("0.1.5-arm64-update"), 18, std::string(81, 'x'));
    checkBad(bad);
    bad = android;
    bad.replace(bad.find("0.1.5\""), 5, "-bad");
    bad.replace(bad.find("android-v0.1.5-c6"), 17, "android-v-bad-c6");
    checkBad(bad);
    bool cross = false;
    try {
        (void)ParseManifest(android, Platform::switch_nro);
    } catch (const std::invalid_argument &) {
        cross = true;
    }
    if (!cross)
        throw std::runtime_error("Android manifest accepted by Switch");
}
