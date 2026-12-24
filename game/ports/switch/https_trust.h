#pragma once

#include <curl/curl.h>
#include <string>
#include <string_view>

namespace pal4::switch_https {
enum class Service { updates, feedback };

// PlayerHost owns sockets. The update check and an explicitly requested
// upload may overlap; neither worker tears down libcurl under the other.
inline bool Initialize() {
    static const auto initialized = curl_global_init(CURL_GLOBAL_DEFAULT);
    return initialized == CURLE_OK;
}

enum class Report { feedback, crash };
struct Response {
    long status{};
    std::string body;
};
Response PostReport(Report type, std::string_view body);

// libnx curl imports one server CA per PEM. Add the service root to the
// console's trust store for this connection only, including each redirect.
inline bool Configure(CURL *curl, Service service) {
    const char *root = service == Service::updates
        ? "romfs:/certs/TrustAsia_TLS_RSA_Root_CA.pem"
        : "romfs:/certs/ISRG_Root_X2.pem";
    return curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L) == CURLE_OK &&
           curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L) == CURLE_OK &&
           curl_easy_setopt(curl, CURLOPT_SSLVERSION, long(CURL_SSLVERSION_TLSv1_2)) == CURLE_OK &&
           curl_easy_setopt(curl, CURLOPT_CAINFO, root) == CURLE_OK;
}
} // namespace pal4::switch_https
