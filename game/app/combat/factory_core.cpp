#include "factory_core.h"
#include "core/resources/gameplay_database.h"
#include "core/session/game_session.h"
#include "core/resources/game_path.h"
#include <stdexcept>

namespace pal4::sdl_game {
namespace {
portable::GameCameraSystem& Camera(portable::ChapterHost& host){
    if(!host.game_camera)throw std::logic_error("Combat factory requires the live game camera");
    return *host.game_camera;
}
portable::SoundServices& Sound(portable::ChapterHost& host){
    if(!host.sound_services)throw std::logic_error("Combat factory requires the live sound service");
    return *host.sound_services;
}
portable::CombatSkillSystemOwner::TimeSource Seed(std::optional<std::uint32_t> seed){
    if(seed)return [value=*seed]{return value;};
    return {};
}
}
ChapterCombatSkillContext::ChapterCombatSkillContext(portable::ChapterHost& host,
    std::optional<std::uint32_t> seed)
    :database(portable::ReadGameplayDatabasePackage(host.game_data)),
     combat(portable::ReadOriginalCombatData(database)),
     skills(combat,host.game_random,host.directory,Seed(seed)){}

ChapterCombatFactoryCore::ChapterCombatFactoryCore(portable::ChapterHost& h,portable::RenderBackend& b,
    SDL_Window* w,std::optional<std::uint32_t> seed,bool widescreen,
    std::shared_ptr<ChapterCombatSkillContext> context)
    :host(h),backend(b),window(w),
     skill_context(context ? std::move(context) : std::make_shared<ChapterCombatSkillContext>(h,seed)),
     database(skill_context->database),combat(skill_context->combat),
     formulas(portable::CombatFormulaCatalog::ReadFromGameData(h.game_data)),
     random(h.game_random),skills(skill_context->skills),timers(system),stats(system,combat,router),player_events(router),
     camera(Camera(h)),scheduling(system,skills,[&h]{
         if(!h.global_game || !h.global_settings || !h.global_snapshot)
             throw std::logic_error("Combat global state is not bound");
     }),hands(b),activation(hands,[&h]{return h.game_globals[0];}),callback_slot(system,w,widescreen),
     effect_stream(portable::ResolveOriginalPath(std::filesystem::path(h.game_data)/"effect.cpk"),std::ios::binary),
     effect_package(effect_stream),
     documents([this](auto name)->std::optional<std::vector<std::uint8_t>>{if(!effect_package.Find(name))return {};return effect_package.Read(name);}),
     textures([this](auto name)->std::optional<std::vector<std::uint8_t>>{if(!effect_package.Find(name))return {};return effect_package.Read(name);}),
     effect_audio(Sound(h)),geometry(b){
    hands.BindHefServices(textures,[this](std::string_view name)->std::optional<std::vector<std::uint8_t>>{
        if(!effect_package.Find(name))return {};return effect_package.Read(name);
    },&h.crt_random);
}
}
