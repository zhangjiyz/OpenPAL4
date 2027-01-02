#include "core/scene/application_global_state.h"
#include <exception>
#include <stdexcept>

namespace pal4::portable {
ChapterApplicationGlobalState::ChapterApplicationGlobalState(std::uint32_t game_address,std::uint32_t config_source,
    std::uint8_t scratch,IGameConfigRuntime& config_runtime,IDialogManagerLifecycleRuntime& lifecycle,
    IDialogManagerSettingsReadRuntime& settings_runtime,IDialogManagerCleanupRuntime& cleanup,
    DialogManagerPrimaryTreeGlobals& collection,DialogManagerPrimaryTreeGlobals& primary,IChapterGlobalStateBinding& binding,
    std::function<void(const SettingsDataError&)> preserve_corrupt_settings)
    :game_(game_address),cleanup_(cleanup),collection_globals_(collection),primary_globals_(primary),binding_(binding){
    if(!game_address)throw std::invalid_argument("application global game identity is absent");
    (void)GameConfigInitializer(config_,game_).Initialize(config_source,config_runtime);
    (void)DialogManagerLifecycle::Construct(settings_,scratch,lifecycle);constructed_=true;
    try{
        try {
            DialogManagerSettings::Load(settings_,settings_runtime);
        } catch(const SettingsDataError& error) {
            // Load has already closed the archive. Recover only if the owner
            // successfully preserved it, without initializing the timer twice.
            if(!preserve_corrupt_settings)throw;
            preserve_corrupt_settings(error);
            settings_runtime.Reset(settings_);
        }
        binding_.Bind(game_,config_,settings_);bound_=true;
        if(!binding_.Uses(game_,config_,settings_))throw std::logic_error("application global states are not used by their platform consumers");
    }catch(...){
        try{Close();}catch(...){std::terminate();}
        throw;
    }
}
ChapterApplicationGlobalState::~ChapterApplicationGlobalState(){try{Close();}catch(...){std::terminate();}}
void ChapterApplicationGlobalState::Close(){
    if(bound_){binding_.Unbind(game_,config_,settings_);bound_=false;}
    if(constructed_){(void)DialogManagerLifecycle::Cleanup(settings_,collection_globals_,primary_globals_,cleanup_);constructed_=false;}
}
}
