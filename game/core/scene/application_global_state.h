#pragma once
#include "core/effects/dialog_manager_lifecycle.h"
#include "core/effects/dialog_manager_settings.h"
#include "core/resources/game_config_initializer.h"
#include <cstdint>
#include <functional>

namespace pal4::portable {
// The application supplies its actual render/debug and global settings
// consumers. They must use these same objects for the whole binding lifetime.
// Bind must leave no registration behind if it throws.
class IChapterGlobalStateBinding {
public:
    virtual ~IChapterGlobalStateBinding()=default;
    virtual void Bind(GameRenderState&,GameConfigWords&,DialogManagerState&)=0;
    virtual void Unbind(GameRenderState&,GameConfigWords&,DialogManagerState&)=0;
    virtual bool Uses(const GameRenderState&,const GameConfigWords&,const DialogManagerState&)const=0;
};

// All runtime services, tree globals and the binding must outlive this owner.
// The application retains responsibility for GameConfigInitializer's platform
// timer shutdown as part of its normal render-system shutdown.
class ChapterApplicationGlobalState final {
public:
    ChapterApplicationGlobalState(std::uint32_t game_address,std::uint32_t config_source,
        std::uint8_t constructor_scratch,IGameConfigRuntime&,IDialogManagerLifecycleRuntime&,
        IDialogManagerSettingsReadRuntime&,IDialogManagerCleanupRuntime&,
        DialogManagerPrimaryTreeGlobals& collection_globals,DialogManagerPrimaryTreeGlobals& primary_globals,
        IChapterGlobalStateBinding&,
        std::function<void(const SettingsDataError&)> preserve_corrupt_settings = {});
    ~ChapterApplicationGlobalState();
    ChapterApplicationGlobalState(const ChapterApplicationGlobalState&)=delete;
    ChapterApplicationGlobalState& operator=(const ChapterApplicationGlobalState&)=delete;
    GameRenderState& Game() noexcept{return game_;}
    GameConfigWords& Config() noexcept{return config_;}
    DialogManagerState& Settings() noexcept{return settings_;}
    void Close();
private:
    GameRenderState game_;GameConfigWords config_{};DialogManagerState settings_{};
    IDialogManagerCleanupRuntime& cleanup_;DialogManagerPrimaryTreeGlobals& collection_globals_;
    DialogManagerPrimaryTreeGlobals& primary_globals_;IChapterGlobalStateBinding& binding_;
    bool constructed_{},bound_{};
};
}
