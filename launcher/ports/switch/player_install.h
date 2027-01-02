#pragma once
#include "player_identity.h"
#include "launcher/core/integrity/data_sha256.h"
#include "launcher/core/update/update_manifest.h"
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <fcntl.h>
#include <stdexcept>

namespace pal4::switch_update {
inline bool PlayerMatches(const std::string &path, const std::string &version) {
    char display[16]{};
    if (version.size() >= sizeof display) return false;
    std::memcpy(display, version.data(), version.size());
    const int fd = open(path.c_str(), O_RDONLY);
    if (fd < 0) return false;
    std::uint64_t expected{}, actual{};
    const bool matches = player_version(display, &expected) && inspect_player(fd, &actual) && actual == expected;
    close(fd);
    return matches;
}

// Recheck the staged bytes after any UI delay, then publish on the same SD
// volume. Both stream handles must be closed before libnx can rename a file.
inline void InstallVerifiedPlayer(const std::string &target, const std::string &current,
                                  const std::string &temporary, const launcher::UpdateManifest &manifest,
                                  std::string_view currentCore = {}) {
    namespace fs = std::filesystem;
    if (!launcher::UpdateAvailable(manifest, current, currentCore) || !PlayerMatches(temporary, manifest.version))
        throw std::runtime_error("更新文件不是对应版本的正式主程序");
    if (!PlayerMatches(target, current))
        throw std::runtime_error("原主程序不存在或已变更，未替换");
    std::string backup;
    for (unsigned i = 0; i < 1000; ++i) {
        auto candidate = target + ".previous." + std::to_string(i);
        if (!fs::exists(candidate)) {
            backup = std::move(candidate);
            break;
        }
    }
    if (backup.empty())
        throw std::runtime_error("没有可用的更新备份文件名");
    std::ifstream input(temporary, std::ios::binary);
    if (!input)
        throw std::runtime_error("更新暂存文件不存在");
    launcher::DataSha256 hash;
    std::array<char, 65536> buffer{};
    std::uint64_t count{};
    while (input) {
        input.read(buffer.data(), buffer.size());
        const auto n = input.gcount();
        if (n > 0) {
            count += static_cast<std::uint64_t>(n);
            if (count > manifest.size)
                throw std::runtime_error("更新暂存文件大小不匹配");
            hash.Update(buffer.data(), static_cast<std::size_t>(n));
        }
    }
    if (!input.eof() || !launcher::VerifiedPayload(manifest, count, hash.Finish()))
        throw std::runtime_error("更新暂存文件校验失败");
    input.close();
    fs::rename(target, backup);
    try {
        fs::rename(temporary, target);
    } catch (...) {
        fs::rename(backup, target);
        throw;
    }
}
} // namespace pal4::switch_update
