#pragma once
#include <curl/curl.h>
#include "launcher/core/update/update_sources.h"
#include <algorithm>
#include <cctype>
#include <memory>
#include <string>
#include <string_view>

namespace pal4::switch_update::urls {
// Check each hop, including the initial URL, before opening the connection.
inline bool Trusted(std::string_view url, size_t source, std::string_view tag, std::string_view file,
                    bool index) {
    std::unique_ptr<CURLU, decltype(&curl_url_cleanup)> u(curl_url(), curl_url_cleanup);
    if (!u || url.find('#') != url.npos || url.find('\0') != url.npos ||
        curl_url_set(u.get(), CURLUPART_URL, std::string(url).c_str(),
                     CURLU_DISALLOW_USER | CURLU_PATH_AS_IS) != CURLUE_OK)
        return false;
    auto get = [&](CURLUPart p) {
        char *v = nullptr;
        std::string s;
        if (curl_url_get(u.get(), p, &v, 0) == CURLUE_OK) {
            s = v;
            curl_free(v);
        }
        return s;
    };
    const auto scheme = get(CURLUPART_SCHEME), host = get(CURLUPART_HOST), path = get(CURLUPART_PATH),
               port = get(CURLUPART_PORT);
    if (scheme != "https" || (!port.empty() && port != "443"))
        return false;
    const auto routes = index ? launcher::updates::Manifests("switch-release") : launcher::updates::Assets(tag, file);
    if (source >= routes.size())
        return false;
    if (url == routes[source])
        return true;
    // A manifest must stay on its exact repository, branch and platform.
    // CDN object names are opaque; verify the payload identity separately.
    if (index || path.find("..") != path.npos || path.find('%') != path.npos)
        return false;
    if (source == 0)
        return host == "asset.cnb.cool" && path.starts_with("/assets/") && path.size() > 8;
    return (host == "release-assets.githubusercontent.com" || host == "objects.githubusercontent.com") &&
           path.starts_with("/github-production-release-asset/");
}
} // namespace pal4::switch_update::urls
