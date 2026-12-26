#include "core/saves/slot_publication.h"
#include <chrono>
#include <stdexcept>
#include <string>

namespace pal4::portable {
namespace fs=std::filesystem;
namespace {
bool Present(const fs::path& file) {
    return fs::exists(fs::symlink_status(file));
}
bool RegularOrMissing(const fs::path& file) {
    const auto status=fs::symlink_status(file);
    if(!fs::exists(status))return false;
    if(!fs::is_regular_file(status))throw std::runtime_error("refusing to replace a non-file save target");
    return true;
}
}

SlotPublication::SlotPublication(const fs::path& dir,std::int32_t slot) {
    if(dir.empty() || slot<0 || slot>99)throw std::invalid_argument("invalid save destination");
    fs::create_directories(dir);
    const auto number=std::to_string(slot);
    archive_=dir/(number+".dat");
    preview_=dir/(number+".png");
    const auto seed=std::chrono::steady_clock::now().time_since_epoch().count();
    for(unsigned i=0;i<64;++i) {
        const auto prefix=".pal4-"+number+"-"+std::to_string(seed)+"-"+std::to_string(i);
        stagedArchive_=dir/(prefix+".dat.tmp");
        stagedPreview_=dir/(prefix+".png.tmp");
        oldPreview_=dir/(prefix+".png.bak");
#ifdef __SWITCH__
        oldArchive_=dir/(prefix+".dat.bak");
        if(Present(oldArchive_))continue;
#endif
        if(!Present(stagedArchive_) && !Present(stagedPreview_) && !Present(oldPreview_))return;
    }
    throw std::runtime_error("could not reserve save staging paths");
}

SlotPublication::~SlotPublication() {
    std::error_code ignored;
    fs::remove(stagedPreview_,ignored);
    fs::remove(stagedArchive_,ignored);
    // Never remove an old file here: if rollback failed it is the only backup.
}

void SlotPublication::Commit() {
    [[maybe_unused]] const bool hadArchive=RegularOrMissing(archive_);
    const bool hadPreview=RegularOrMissing(preview_);
    if(hadPreview)fs::rename(preview_,oldPreview_);
    bool installedPreview=false;
#ifdef __SWITCH__
    bool movedArchive=false;
#endif
    try {
        fs::rename(stagedPreview_,preview_);
        installedPreview=true;
        // Commit the DAT last. On POSIX/Windows the old slot remains readable
        // until the successful atomic replacement, even if the process dies.
#ifdef __SWITCH__
        // The Switch filesystem does not support rename over an existing file.
        if(hadArchive){fs::rename(archive_,oldArchive_);movedArchive=true;}
#endif
        fs::rename(stagedArchive_,archive_);
    } catch(...) {
        std::error_code previewError;
#ifdef __SWITCH__
        std::error_code archiveError;
        if(movedArchive)fs::rename(oldArchive_,archive_,archiveError);
        if(installedPreview)fs::remove(preview_,previewError);
#else
        if(installedPreview && !hadPreview)fs::remove(preview_,previewError);
#endif
        if(hadPreview && !previewError)fs::rename(oldPreview_,preview_,previewError);
#ifdef __SWITCH__
        if(archiveError)throw fs::filesystem_error("save rollback failed; retained backup",oldArchive_,archiveError);
#endif
        if(previewError)throw fs::filesystem_error("preview rollback failed",oldPreview_,previewError);
        throw;
    }
    std::error_code ignored;
    if(hadPreview)fs::remove(oldPreview_,ignored);
#ifdef __SWITCH__
    if(movedArchive)fs::remove(oldArchive_,ignored);
#endif
}
}
