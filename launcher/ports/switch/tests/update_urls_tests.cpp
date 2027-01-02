// Same URL parser and redirect policy as the player; no network required.
#include "launcher/ports/switch/update_urls.h"
#include <cassert>

using namespace pal4::switch_update::urls;
int main() {
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) return 1;
    const auto manifests = pal4::launcher::updates::Manifests("switch-release");
    const auto files = pal4::launcher::updates::Assets("switch-v0.1.10", "OpenPAL4-Switch-0.1.10.nro");
    assert(manifests[0] == "https://cnb.cool/OpenPAL4/OpenPAL4/-/git/raw/updates/switch-release.json");
    assert(manifests[1] == "https://raw.githubusercontent.com/betesla/OpenPAL4/updates/switch-release.json");
    auto index = [](auto url, size_t i) { return Trusted(url, i, "", "", true); };
    auto asset = [](auto url, size_t i) {
        return Trusted(url, i, "switch-v0.1.10", "OpenPAL4-Switch-0.1.10.nro", false);
    };
    for (size_t i = 0; i < 2; ++i) {
        assert(index(manifests[i], i) && asset(files[i], i));
        assert(!index(manifests[i], 1-i) && !asset(files[i], 1-i));
        assert(!index(manifests[i] + "#test", i) && !index(manifests[i] + "?ref=main", i));
        assert(!asset(files[i] + ".exe", i) && !asset(manifests[i], i));
    }
    assert(asset("https://asset.cnb.cool/assets/t/xyz?signature=a", 0));
    assert(asset("https://release-assets.githubusercontent.com/github-production-release-asset/1/xyz?s=a", 1));
    assert(!asset("https://asset.cnb.cool/assets/t/xyz", 1));
    assert(!asset("https://user@asset.cnb.cool/assets/t/xyz", 0));
    assert(!asset("https://asset.cnb.cool:8080/assets/t/xyz", 0));
    assert(!asset("https://asset.cnb.cool.example.org/assets/t/xyz", 0));
    assert(!asset("http://asset.cnb.cool/assets/t/xyz", 0));
    assert(!index("https://cnb.cool/other/OpenPAL4/-/git/raw/updates/switch.json", 0));
    assert(!index("https://cnb.cool/OpenPAL4/OpenPAL4/-/git/raw/updates/android.json", 0));
    curl_global_cleanup();
}
