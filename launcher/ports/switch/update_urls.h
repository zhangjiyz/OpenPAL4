#pragma once
#include <curl/curl.h>
#include <algorithm>
#include <cctype>
#include <memory>
#include <string>
#include <string_view>

namespace pal4::switch_update::urls {
inline std::string ManifestPath(std::string_view repo) {
    return "/" + std::string(repo) + "/raw/updates/switch.json";
}
inline std::string ManifestUrl(std::string_view repo) {
    return "https://gitee.com" + ManifestPath(repo);
}

// Check each hop, including the initial URL, before opening the connection.
inline bool Trusted(std::string_view url, std::string_view repo, std::string_view tag, std::string_view file,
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
    if (index) {
        // The raw CDN may append a signature. Neither it nor the repository
        // host may redirect to another platform, legacy tag or repository.
        return path == ManifestPath(repo) &&
               (host == "raw.giteeusercontent.com" || (host == "gitee.com" && get(CURLUPART_QUERY).empty()));
    }
    const auto canonical =
        "/" + std::string(repo) + "/releases/download/" + std::string(tag) + "/" + std::string(file);
    if (host == "gitee.com") {
        if (!get(CURLUPART_QUERY).empty())
            return false;
        if (path == canonical)
            return true;
        const auto prefix = "/" + std::string(repo) + "/attach_files/";
        const auto suffix = "/download/" + std::string(file);
        if (!path.starts_with(prefix) || !path.ends_with(suffix) ||
            path.size() <= prefix.size() + suffix.size())
            return false;
        return std::all_of(path.begin() + prefix.size(), path.end() - suffix.size(),
                           [](unsigned char c) { return c >= '0' && c <= '9'; });
    }
    if (host != "foruda.gitee.com")
        return false;
    const auto prefix = std::string("/attach_file/");
    if (!path.starts_with(prefix))
        return false;
    const auto slash = path.find('/', prefix.size());
    if (slash == path.npos || slash == prefix.size())
        return false;
    if (!std::all_of(path.begin() + prefix.size(), path.begin() + slash,
                     [](unsigned char c) { return c >= '0' && c <= '9'; }))
        return false;
    auto actual = path.substr(slash + 1), expected = std::string(file);
    std::transform(actual.begin(), actual.end(), actual.begin(),
                   [](unsigned char c) { return char(std::tolower(c)); });
    std::transform(expected.begin(), expected.end(), expected.begin(),
                   [](unsigned char c) { return char(std::tolower(c)); });
    return actual == expected;
}
} // namespace pal4::switch_update::urls
