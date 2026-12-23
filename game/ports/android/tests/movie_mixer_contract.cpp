#define SDL_MAIN_HANDLED
#include "../../../media/video/ffmpeg/movie_player.h"
#include <SDL_mixer.h>
#include <algorithm>
#include <atomic>
#include <iostream>
#include <stdexcept>

// Host regression for the Android player's single-output path. No window,
// Android device, or speakers required; pass the original VideoB.cpk.
namespace {
std::atomic<unsigned> nonSilent{};
void SDLCALL Observe(void*,Uint8* data,int len){
    if(std::any_of(data,data+len,[](Uint8 x){return x!=0;}))++nonSilent;
}
void Check(bool ok,const char* message){
    if(!ok)throw std::runtime_error(message);
}
void Play(const char* archive,const char* member){
    nonSilent=0;
    pal4::ffmpeg::MoviePlayer movie(archive,member,true);
    const auto start=SDL_GetTicks64();
    bool paused=false,changed=false;
    while(!movie.ended && SDL_GetTicks64()-start<90000){
        movie.Poll(std::cout);
        if(movie.position>.35 && !paused){
            movie.Pause(true);
            const auto held=movie.position;
            SDL_Delay(80);
            movie.Poll(std::cout);
            Check(movie.position==held,"movie advanced while paused");
            movie.Pause(false);
            paused=true;
        }
        if(movie.position>1 && !changed){movie.SetSpeed(2);changed=true;}
        SDL_Delay(4);
    }
    if(!movie.error.empty())throw std::runtime_error(movie.error);
    Check(movie.ended && movie.loaded && changed && nonSilent>0,"movie did not finish with audio");
    std::cout<<member<<" seconds="<<movie.position<<" nonSilent="<<nonSilent<<std::endl;
}
}
int main(int argc,char** argv)try{
    Check(argc==2,"expected path to VideoB.cpk");
    SDL_SetMainReady();
    SDL_setenv("SDL_AUDIODRIVER","dummy",1);
    if(SDL_Init(SDL_INIT_AUDIO|SDL_INIT_TIMER)!=0 || Mix_OpenAudio(48000,AUDIO_S16SYS,2,1024)!=0)
        throw std::runtime_error(SDL_GetError());
    Mix_SetPostMix(Observe,nullptr);
    Mix_VolumeMusic(0);
    Mix_Volume(-1,0);
    for(const auto* member:{"1L.bik","2L.bik"}){
        Play(argv[1],member);
        Check(Mix_QuerySpec(nullptr,nullptr,nullptr)==1,"movie changed game mixer ownership");
    }
    Mix_SetPostMix(nullptr,nullptr);
    Mix_CloseAudio();
    SDL_Quit();
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
