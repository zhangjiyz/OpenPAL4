#pragma once
#include "core/base/random_number_generator.h"
#include <filesystem>
#include <optional>

namespace pal4::portable {
// Process-independent values only. No engine pointers, object dumps, or OS handles.
struct RecoveryRuntime {
    RandomNumberGenerator::Snapshot mt;
    std::uint32_t crt{};
    float distance{};
    bool operator==(const RecoveryRuntime&) const = default;
};
std::optional<RecoveryRuntime> ReadRecoveryRuntime(const std::filesystem::path& game_root) noexcept;
}
