#include "../../app/sdl/feedback_upload_internal.h"
#include "https_trust.h"
#include "launcher/core/crash/crash_report.h"
#include <curl/curl.h>
#include <switch.h>
#include <memory>
namespace pal4::switch_https {
namespace {
size_t Write(char* data, size_t size, size_t count, void* user) {
    auto& receipt = *static_cast<std::string*>(user);
    if (size && count > (sdl_game::feedback_detail::kMaxReceipt - receipt.size()) / size) return 0;
    auto bytes = size * count; receipt.append(data, bytes); return bytes;
}
}
Response PostReport(Report type, std::string_view body) {
    if (body.empty() || body.size() > sdl_game::feedback_detail::kMaxBody) return {0, "Report exceeds size limit"};
    if (!Initialize()) return {0, "HTTPS initialization failed"};
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
    if (!curl) return {0, "HTTPS initialization failed"};
    auto headers = curl_slist_append(nullptr, "Content-Type: application/json");
    if (!headers) return {0, "HTTPS initialization failed"};
    struct Headers { curl_slist* p; ~Headers() { curl_slist_free_all(p); } } headerGuard{headers};
    std::string receipt;
    bool configured = true;
    auto set = [&](CURLoption option, auto value) { configured &= curl_easy_setopt(curl.get(), option, value) == CURLE_OK; };
    set(CURLOPT_URL, type == Report::crash
        ? launcher::crashEndpoint
        : "https://pal4.pal4funs.top/v1/game-feedback");
    set(CURLOPT_PROTOCOLS, static_cast<long>(CURLPROTO_HTTPS));
    set(CURLOPT_FOLLOWLOCATION, 0L); set(CURLOPT_PROXY, "");
    if (!switch_https::Configure(curl.get(), switch_https::Service::feedback))
        return {0, "HTTPS trust configuration failed"};
    set(CURLOPT_CONNECTTIMEOUT, 10L); set(CURLOPT_TIMEOUT, type == Report::crash ? 20L : 60L);
    set(CURLOPT_HTTPHEADER, headers); set(CURLOPT_POST, 1L);
    set(CURLOPT_POSTFIELDS, body.data()); set(CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(body.size()));
    set(CURLOPT_WRITEFUNCTION, &Write); set(CURLOPT_WRITEDATA, &receipt);
    if (!configured || curl_easy_perform(curl.get()) != CURLE_OK) return {0, "HTTPS request failed"};
    long status{};
    if (curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &status) != CURLE_OK) return {0, "No HTTP status"};
    return {status, std::move(receipt)};
}
}
namespace pal4::sdl_game {
FeedbackUploadResult UploadGameFeedback(std::string_view body) {
    auto response = switch_https::PostReport(switch_https::Report::feedback, body);
    if (!response.status) return {false, response.body};
    if (response.status != 200 && response.status != 201)
        return {false, "Report server HTTP " + std::to_string(response.status)};
    return feedback_detail::Receipt(response.body);
}
std::string FeedbackDeviceId() {
    if (R_FAILED(setsysInitialize())) return {};
    SetSysSerialNumber serial{};
    const auto rc = setsysGetSerialNumber(&serial);
    setsysExit();
    if (R_FAILED(rc)) return {};
    size_t length = 0;
    while (length < sizeof(serial.number) && serial.number[length]) ++length;
    if (!length || length == sizeof(serial.number)) return {};
    constexpr char domain[] = "PAL4-game-feedback-v1";
    unsigned char digest[32]{};
    Sha256Context context{};
    sha256ContextCreate(&context);
    sha256ContextUpdate(&context, domain, sizeof(domain));
    sha256ContextUpdate(&context, serial.number, length);
    sha256ContextGetHash(&context, digest);
    return feedback_detail::FormatDeviceId(digest);
}
}
