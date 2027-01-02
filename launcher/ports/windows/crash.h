#pragma once
#include <filesystem>
#include <optional>
#include <string>

namespace pal4::sdl_game::windows {
std::filesystem::path ReportDirectory();

class CrashCapture {
  public:
    CrashCapture(bool enabled, const char *version, const std::filesystem::path &directory = {}) noexcept;
    ~CrashCapture();
    CrashCapture(const CrashCapture &) = delete;
    CrashCapture &operator=(const CrashCapture &) = delete;
    void RuntimeFailure(const char *error = nullptr, bool presented = false, int code = 4) const noexcept;

  private:
    bool active_{};
};

struct PendingCrash {
    std::filesystem::path file;
    std::string id, body;
};
std::optional<PendingCrash> FindCrash(const std::filesystem::path &directory);
bool Acknowledge(const PendingCrash &report, std::string_view receipt);
bool UploadCrash(const PendingCrash &report);
} // namespace pal4::sdl_game::windows
