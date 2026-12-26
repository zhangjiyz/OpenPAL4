#pragma once

#include <cstdint>
#include <filesystem>

namespace pal4::portable {

// The game thread writes both siblings, closes and validates them before Commit.
// A staged file must never have a numeric slot name or live in a subdirectory:
// Android emulated storage can reject even local cross-directory moves with EXDEV.
class SlotPublication final {
public:
    SlotPublication(const std::filesystem::path& saveDirectory,std::int32_t slot);
    ~SlotPublication();
    SlotPublication(const SlotPublication&)=delete;
    SlotPublication& operator=(const SlotPublication&)=delete;
    const std::filesystem::path& Archive() const noexcept {return stagedArchive_;}
    const std::filesystem::path& Preview() const noexcept {return stagedPreview_;}
    void Commit();
private:
    std::filesystem::path archive_,preview_,stagedArchive_,stagedPreview_,oldPreview_;
#ifdef __SWITCH__
    std::filesystem::path oldArchive_;
#endif
};
}
