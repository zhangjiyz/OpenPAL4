#pragma once
#include "game_config_runtime.h"
#include "core/saves/native_dialog_settings_file_reader.h"
#include "core/saves/native_dialog_settings_file_writer.h"
#include "core/saves/native_dialog_settings_snapshot.h"
#include "core/scene/application_global_state.h"
#include "core/session/settings_tree_runtime.h"
#include <filesystem>
#include <memory>
#include <optional>

namespace pal4::portable { struct ChapterHost; }
namespace pal4::sdl_game {
// Single application-owned settings/config source. Borrowers must retire before
// this owner. Save is explicit and writes the configured game root's pal4.set.
class ChapterSdlGlobalState final {
public:
    ChapterSdlGlobalState(const std::filesystem::path& game_root,std::ostream& log);
    ~ChapterSdlGlobalState();
    ChapterSdlGlobalState(const ChapterSdlGlobalState&)=delete;
    ChapterSdlGlobalState& operator=(const ChapterSdlGlobalState&)=delete;
    GameRenderState& Game();
    GameConfigWords& Config();
    DialogManagerState& Settings();
    NativeDialogSettingsSnapshot& Snapshot();
    // Set only after a corrupt file was backed up and defaults were loaded.
    const std::optional<std::filesystem::path>& SettingsRecoveryBackup() const noexcept { return recovery_backup_; }
    // Bind the actual application owners used by Scene, System and Combat.
    // The host must outlive this owner; Close removes its borrowed pointers.
    void BindHost(portable::ChapterHost&);
    void Save();
    void Close();
private:
    class Binding final : public portable::IChapterGlobalStateBinding {
    public:
        void Bind(GameRenderState&,GameConfigWords&,DialogManagerState&) override;
        void Unbind(GameRenderState&,GameConfigWords&,DialogManagerState&) override;
        bool Uses(const GameRenderState&,const GameConfigWords&,const DialogManagerState&)const override;
    private:GameRenderState* game_{};GameConfigWords* config_{};DialogManagerState* settings_{};
    };
    ChapterGameConfigRuntime config_runtime_;
    NativeDialogSettingsSnapshot snapshot_;
    NativeDialogSettingsFileReader reader_;
    NativeDialogSettingsFileWriter writer_;
    portable::ChapterSettingsTreeRuntime trees_;
    Binding binding_;
    std::unique_ptr<portable::ChapterApplicationGlobalState> state_;
    portable::ChapterHost* host_{};
    std::optional<std::filesystem::path> recovery_backup_;
};
}
