#include "sdl_global_state.h"
#include "core/session/game_session.h"
#include <stdexcept>

namespace pal4::sdl_game {
void ChapterSdlGlobalState::Binding::Bind(GameRenderState& game,GameConfigWords& config,DialogManagerState& settings){
    if(game_ || config_ || settings_)throw std::logic_error("SDL global state already bound");
    game_=&game;config_=&config;settings_=&settings;
}
void ChapterSdlGlobalState::Binding::Unbind(GameRenderState& game,GameConfigWords& config,DialogManagerState& settings){
    if(!Uses(game,config,settings))throw std::invalid_argument("foreign SDL global state");
    game_=nullptr;config_=nullptr;settings_=nullptr;
}
bool ChapterSdlGlobalState::Binding::Uses(const GameRenderState& game,const GameConfigWords& config,const DialogManagerState& settings)const{
    return game_==&game && config_==&config && settings_==&settings;
}
ChapterSdlGlobalState::ChapterSdlGlobalState(const std::filesystem::path& root,std::ostream& log)
    :config_runtime_(root,log),reader_(root,snapshot_),writer_(root,snapshot_),trees_(snapshot_) {
    const auto preserve=[&](const SettingsDataError& error) {
        recovery_backup_=reader_.BackupCorrupt();
        log << "PAL4 settings recovered with defaults: " << error.what()
            << "; original backup=" << recovery_backup_->filename().string() << std::endl;
    };
    state_=std::make_unique<portable::ChapterApplicationGlobalState>(1u,1u,0u,config_runtime_,trees_,reader_,trees_,
        trees_.CollectionGlobals(),trees_.PrimaryGlobals(),binding_,preserve);
    if(&snapshot_.State()!=&state_->Settings())throw std::logic_error("SDL settings snapshot owner mismatch");
}
ChapterSdlGlobalState::~ChapterSdlGlobalState(){Close();}
GameRenderState& ChapterSdlGlobalState::Game(){if(!state_)throw std::logic_error("SDL global state closed");return state_->Game();}
GameConfigWords& ChapterSdlGlobalState::Config(){if(!state_)throw std::logic_error("SDL global state closed");return state_->Config();}
DialogManagerState& ChapterSdlGlobalState::Settings(){if(!state_)throw std::logic_error("SDL global state closed");return state_->Settings();}
NativeDialogSettingsSnapshot& ChapterSdlGlobalState::Snapshot(){if(!state_)throw std::logic_error("SDL global state closed");return snapshot_;}
void ChapterSdlGlobalState::BindHost(portable::ChapterHost& host){
    if(!state_ || host_ || host.global_game || host.global_config || host.global_settings ||
       host.global_snapshot || host.save_global_settings)
        throw std::logic_error("SDL global host requires unbound live owners");
    // Install the potentially allocating callback before publishing pointers.
    host.save_global_settings=[this]{Save();};
    host.global_game=&Game();host.global_config=&Config();
    host.global_settings=&Settings();host.global_snapshot=&Snapshot();host_=&host;
}
void ChapterSdlGlobalState::Save(){if(!state_)throw std::logic_error("SDL global state closed");DialogManagerSettings::Save(state_->Settings(),writer_);}
void ChapterSdlGlobalState::Close(){
    if(host_){
        host_->save_global_settings={};host_->global_game=nullptr;host_->global_config=nullptr;
        host_->global_settings=nullptr;host_->global_snapshot=nullptr;host_=nullptr;
    }
    if(state_){state_->Close();state_.reset();}
}
}
