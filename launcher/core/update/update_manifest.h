#pragma once
#include <cstdint>
#include <string>
#include <string_view>
namespace pal4::launcher {
enum class Platform { android, switch_nro, windows, ios, macos_arm64, macos_x86_64, android_ds };
struct UpdateManifest {
    // version is the target port's versionName, never a global release number.
    std::string platform, version, file, tag, sha256, releaseNotes;
    std::uint64_t size{};
    std::uint32_t versionCode{};
    std::string coreVersion; // Informational only. Empty on older releases.
};
// Input is a bounded UTF-8 JSON object with scalar values.
UpdateManifest ParseManifest(std::string_view json, Platform platform);
bool NewerVersion(std::string_view candidate, std::string_view current);
bool VerifiedPayload(const UpdateManifest &, std::uint64_t bytes, std::string_view lowercaseSha256);
} // namespace pal4::launcher
