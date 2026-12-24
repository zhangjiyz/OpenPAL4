#pragma once
#include "launcher/core/crash/crash_report.h"
#include "launcher/core/integrity/data_sha256.h"
#include "ports/switch/recovery_record.h"
#include <fstream>
#include <optional>
#include <string>
#include <sys/stat.h>

namespace pal4::switch_game {
struct PendingCrash {
    std::string id, body, receiptPath;

    // A preallocated file, managed startup failure, probe or normal return
    // isn't a crash. Keep the binary for LAST_ERROR even after a valid receipt.
    static std::optional<PendingCrash> Read(const char *path = dev::recovery_path) {
        dev::RecoveryRecord record;
        struct stat info{};
        std::ifstream file(path, std::ios::binary);
        if (!file.read(reinterpret_cast<char *>(&record), sizeof(record)) ||
            !dev::ValidRecovery(record) || !record.tick || !record.build[0] ||
            std::string_view(record.build).starts_with("recovery-probe-") ||
            stat(path, &info) != 0 || info.st_size != sizeof(record))
            return {};
        if (record.kind != dev::RecoveryKind::terminate && record.kind != dev::RecoveryKind::abort_signal &&
            record.kind != dev::RecoveryKind::cpu_exception)
            return {};
        const auto description = dev::RecoveryJson(record);
        launcher::DataSha256 hash;
        hash.Update(description.data(), description.size());
        PendingCrash crash;
        crash.id = hash.Finish().substr(0, 32);
        crash.receiptPath = std::string(path) + ".sent";
        std::ifstream receipt(crash.receiptPath);
        char previous[32];
        if (receipt.read(previous, sizeof(previous)) && crash.id == std::string_view(previous, sizeof(previous)))
            return {};
        const auto timestamp = info.st_mtime > 0 ? static_cast<std::uint64_t>(info.st_mtime) * 1000 : 0;
        crash.body = launcher::CrashPayload("switch", record.build, crash.id, timestamp, "native", description);
        return crash;
    }

    std::string accept(long status, std::string_view response) const {
        if (status != 200)
            return status ? "上传失败，服务器返回 HTTP " + std::to_string(status) : "上传失败，请检查网络后重试";
        if (!launcher::CrashAccepted(response, id))
            return "服务器回执与崩溃报告不符，已保留报告";
        std::ofstream receipt(receiptPath, std::ios::trunc);
        receipt << id;
        receipt.close();
        return receipt ? "" : "上传成功，但无法保存回执，请检查 SD 卡";
    }
};
} // namespace pal4::switch_game
