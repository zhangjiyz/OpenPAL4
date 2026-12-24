#pragma once
#include <cstdint>
#include <string>
#include <string_view>

namespace pal4::launcher {
// Exact schema and receipt for the launcher route. Android's existing detailed
// exit-info reports use their own schema and endpoint.
inline constexpr char crashRoute[] = "/openpal4/launcher/vk/crash-report";
inline constexpr char crashEndpoint[] = "https://pal4.pal4funs.top/openpal4/launcher/vk/crash-report";
inline bool CrashIdValid(std::string_view id) {
    return id.size() == 32 && id.find_first_not_of("0123456789abcdef") == id.npos;
}

inline std::string CrashPayload(const char *platform, std::string_view version, std::string_view reportId,
                                std::uint64_t crashTimeMs, std::string_view reason,
                                std::string_view description) {
    if (!CrashIdValid(reportId) || !platform || version.empty() || version.size() > 128 ||
        description.empty() || description.size() > 16384 || (reason != "native" && reason != "process"))
        return {};
    auto quote = [](std::string_view s) {
        std::string result = "\"";
        constexpr char digits[] = "0123456789abcdef";
        for (unsigned char c : s) {
            if (c < 32) {
                result += "\\u00";
                result += digits[c >> 4];
                result += digits[c & 15];
            } else {
                if (c == '"' || c == '\\')
                    result += '\\';
                result += static_cast<char>(c);
            }
        }
        return result + '"';
    };
    return "{\"schema\":1,\"platform\":" + quote(platform) + ",\"version\":" + quote(version) +
           ",\"reportId\":" + quote(reportId) + ",\"crashTimeMs\":" + std::to_string(crashTimeMs) +
           ",\"reason\":" + quote(reason) + ",\"description\":" + quote(description) + "}";
}

inline bool CrashAccepted(std::string_view response, std::string_view reportId) {
    if (!CrashIdValid(reportId))
        return false;
    auto consume = [&](std::string_view token) {
        const auto offset = response.find_first_not_of(" \n\r\t");
        if (offset == response.npos || !response.substr(offset).starts_with(token))
            return false;
        response.remove_prefix(offset + token.size());
        return true;
    };
    return consume("{") && consume("\"reportId\"") && consume(":") &&
           consume("\"" + std::string(reportId) + "\"") && consume("}") &&
           response.find_first_not_of(" \n\r\t") == response.npos;
}
} // namespace pal4::launcher
