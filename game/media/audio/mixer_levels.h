#pragma once
#include <SDL_mixer.h>
#include <cmath>

namespace pal4::sdl_game {
// Settings outlive the title and chapter mixers. A closed SDL_mixer can
// retain the channel count after freeing its channel storage.
inline bool ApplyActiveMixerLevels(float music,float sound){
    if(Mix_QuerySpec(nullptr,nullptr,nullptr)<=0)return false;
    Mix_VolumeMusic(int(std::lround(music*MIX_MAX_VOLUME)));
    Mix_Volume(-1,int(std::lround(sound*MIX_MAX_VOLUME)));
    return true;
}
}
