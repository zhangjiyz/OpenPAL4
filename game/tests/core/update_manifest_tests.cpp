#include "core/launcher/update_manifest.h"
#include <stdexcept>
#include <string>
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
    if (m.releaseNotes != "修复\n更新" || !NewerVersion(m.version, "0.1.1") ||
        NewerVersion(m.version, "0.1.2") || !VerifiedPayload(m, 12, sha) || VerifiedPayload(m, 11, sha) ||
        VerifiedPayload(m, 12, std::string(64, 'b')))
        throw std::runtime_error("switch update contract");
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
    const auto android = "{\"versionName\":\"0.1.5\",\"versionCode\":6,\"file\":\"OpenPAL4-Android-0.1.5-arm64-"
                         "update.apk\",\"size\":12,\"sha256\":\"" +
                         sha + "\",\"tag\":\"android-v0.1.5-c6\"}";
    const auto a = ParseManifest(android, Platform::android);
    if (a.versionCode != 6 || !a.releaseNotes.empty())
        throw std::runtime_error("legacy Android manifest");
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
