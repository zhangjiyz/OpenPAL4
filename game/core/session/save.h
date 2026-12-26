#pragma once
#include "core/saves/recovery_runtime.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <vector>

namespace pal4::portable {
struct ChapterHost;

enum class ChapterSaveOrigin { normal, item };
bool CanSaveChapter(const ChapterHost&) noexcept;
bool CanSaveChapterWithItem(const ChapterHost&) noexcept;
// Game thread only. Observe caches a safe fallback in memory; only Save writes
// a file. Reset at game/session boundaries, not when changing scenes.
class ChapterRecovery final {
public:
    void Observe(ChapterHost&) noexcept;
    void Checkpoint(ChapterHost&) noexcept;
    bool Save(ChapterHost&,const std::filesystem::path& root) noexcept;
    void Load(ChapterHost&,const std::filesystem::path& root);
    void Reset() noexcept { *this=ChapterRecovery{}; }
private:
    std::chrono::steady_clock::time_point next_{};
    std::uint64_t generation_{};
    struct CheckpointData {
        std::vector<std::byte> archive;
        RecoveryRuntime runtime;
    };
    static CheckpointData Capture(ChapterHost&);
    CheckpointData fallback_;
};
struct ChapterSavePointPresentation {
    std::function<void()> open;
    std::function<bool()> visible;
    std::function<void()> render;
    std::function<void()> close;
};
class ChapterSavePointStateOwner final {
public:
    ChapterSavePointStateOwner(ChapterHost&,ChapterSavePointPresentation);
    ~ChapterSavePointStateOwner();
    ChapterSavePointStateOwner(const ChapterSavePointStateOwner&)=delete;
    ChapterSavePointStateOwner& operator=(const ChapterSavePointStateOwner&)=delete;
    bool OpenFromPoint();
    bool Active() const noexcept;
    void Close();
private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};
// Snapshot the outgoing scene before its live owners are retired.
void CaptureChapterArenaCache(ChapterHost&);
void RestoreChapterMonsterCache(ChapterHost&);

// Captures the current live chapter and publishes a validated archive and its
// 98x75 PNG together. Call on the game thread between frames.
void SaveChapter(ChapterHost&,const std::filesystem::path& root,std::int32_t slot,
                 std::span<const std::uint8_t> encodedThumbnailPng, ChapterSaveOrigin origin=ChapterSaveOrigin::normal);
}
