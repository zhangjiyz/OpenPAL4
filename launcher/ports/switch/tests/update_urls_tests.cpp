// Exercise the same libcurl URL parser and allowlist as the NRO, without I/O.
#include "launcher/ports/switch/update_urls.h"
#include <cassert>

using namespace pal4::switch_update::urls;

int main() {
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) return 1;
    constexpr auto repo = "betesla/OpenPAL4";
    const auto manifest = ManifestUrl(repo);
    assert(manifest == "https://gitee.com/betesla/OpenPAL4/raw/updates/switch.json");
    assert(ManifestUrl("owner/project") == "https://gitee.com/owner/project/raw/updates/switch.json");
    auto index = [&](std::string_view url) { return Trusted(url, repo, "", "", true); };
    assert(index(manifest));
    assert(index("https://raw.giteeusercontent.com/betesla/OpenPAL4/raw/updates/switch.json?signature=one"));
    assert(index("https://gitee.com:443/betesla/OpenPAL4/raw/updates/switch.json"));
    for (const auto *url : {
             "http://gitee.com/betesla/OpenPAL4/raw/updates/switch.json",
             "https://gitee.com:8443/betesla/OpenPAL4/raw/updates/switch.json",
             "https://user@gitee.com/betesla/OpenPAL4/raw/updates/switch.json",
             "https://gitee.com.example.org/betesla/OpenPAL4/raw/updates/switch.json",
             "https://raw.giteeusercontent.com/other/OpenPAL4/raw/updates/switch.json",
             "https://gitee.com/betesla/OpenPAL4/raw/switch-update/latest.json",
             "https://raw.giteeusercontent.com/betesla/OpenPAL4/raw/updates/latest.json",
             "https://gitee.com/betesla/OpenPAL4/raw/updates/android.json",
             "https://gitee.com/betesla/OpenPAL4/raw/updates/a/../switch.json",
             "https://gitee.com/betesla/OpenPAL4/raw/updates/switch.json#other",
             "https://gitee.com/betesla/OpenPAL4/raw/updates/switch.json?ref=main"})
        assert(!index(url));
    auto asset = [&](std::string_view url) {
        return Trusted(url, repo, "switch-v0.1.4", "OpenPAL4-Switch-0.1.4.nro", false);
    };
    const auto nro = "https://gitee.com/betesla/OpenPAL4/releases/download/switch-v0.1.4/OpenPAL4-Switch-0.1.4.nro";
    assert(asset(nro) && !index(nro) && !asset(manifest));
    assert(asset("https://gitee.com/betesla/OpenPAL4/attach_files/123/download/OpenPAL4-Switch-0.1.4.nro"));
    assert(asset("https://foruda.gitee.com/attach_file/123/openpal4-switch-0.1.4.nro?sig=abc"));
    assert(!asset("https://foruda.gitee.com/attach_file/123/openpal4-switch-0.1.5.nro"));
    assert(!asset("https://gitee.com/betesla/OpenPAL4/releases/download/switch-v0.1.4/latest.json"));
    curl_global_cleanup();
}
