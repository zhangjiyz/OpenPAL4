#pragma once

#include <system_error>

namespace pal4::sdl_game {

// A list refresh is not part of the archive transaction. In particular, a
// refresh failure must never be handled as a reason to retry the write.
struct ManualSaveResult {
    enum class Stage { thumbnail, archive, refresh, complete };
    Stage stage{Stage::thumbnail};
    int error{};

    const char* StageName() const noexcept {
        switch(stage) {
        case Stage::thumbnail: return "thumbnail";
        case Stage::archive: return "archive";
        case Stage::refresh: return "refresh";
        case Stage::complete: return "complete";
        }
        return "unknown";
    }
};

template<class Capture,class Store,class Refresh>
ManualSaveResult RunManualSave(Capture capture,Store store,Refresh refresh) {
    ManualSaveResult result;
    try {
        const auto thumbnail=capture();
        result.stage=ManualSaveResult::Stage::archive;
        store(thumbnail);
        result.stage=ManualSaveResult::Stage::refresh;
        refresh();
        result.stage=ManualSaveResult::Stage::complete;
    } catch(const std::system_error& error) {
        // filesystem_error::what() can include both private paths.
        result.error=error.code().value();
    } catch(const std::exception&) {
        // Validation and image codec errors have no system error code.
    }
    return result;
}

} // namespace pal4::sdl_game
