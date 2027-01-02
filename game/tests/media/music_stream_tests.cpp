#include "../../media/audio/music_stream.h"
#include "media/audio/mixer_levels.h"
#include "media/media.h"

#include <SDL.h>
#include <SDL_mixer.h>

#include <bit>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace pal4::portable;
namespace {
void Check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
struct Missing final:IScriptContextServices {
    ScriptResponse Invoke(const ScriptRequest&) override {throw std::logic_error("unexpected fallback");}
};
void Put(std::vector<std::uint8_t>& bytes,std::uint32_t value,unsigned count){
    for(unsigned i=0;i<count;++i)bytes.push_back(static_cast<std::uint8_t>(value>>(i*8u)));
}
std::vector<std::uint8_t> Wave(){
    constexpr std::uint32_t samples=22050,data_bytes=samples*2u;
    std::vector<std::uint8_t> bytes;bytes.reserve(44u+data_bytes);
    const auto tag=[&](const char* value){bytes.insert(bytes.end(),value,value+4);};
    tag("RIFF");Put(bytes,36u+data_bytes,4);tag("WAVE");tag("fmt ");Put(bytes,16,4);
    Put(bytes,1,2);Put(bytes,1,2);Put(bytes,22050,4);Put(bytes,44100,4);Put(bytes,2,2);Put(bytes,16,2);
    tag("data");Put(bytes,data_bytes,4);bytes.resize(44u+data_bytes,0);return bytes;
}
void Run(){
    Check(SDL_setenv("SDL_AUDIODRIVER","dummy",1)==0,"could not select SDL dummy audio");
    Check(SDL_InitSubSystem(SDL_INIT_AUDIO)==0,SDL_GetError());
    using pal4::sdl_game::ApplyActiveMixerLevels;
    Check(!ApplyActiveMixerLevels(.25f,.5f),"unopened mixer accepted a settings update");
    if(Mix_OpenAudio(22050,AUDIO_S16SYS,1,512)!=0){SDL_QuitSubSystem(SDL_INIT_AUDIO);throw std::runtime_error(Mix_GetError());}
    Check(ApplyActiveMixerLevels(.25f,.5f) && Mix_VolumeMusic(-1)==32 && Mix_Volume(0,-1)==64,
          "live music/sound volume was not updated");
    ApplyActiveMixerLevels(1.f,1.f);
    const auto bytes=Wave();auto* rw=SDL_RWFromConstMem(bytes.data(),static_cast<int>(bytes.size()));
    Check(rw!=nullptr,"WAV memory stream allocation failed");auto* music=Mix_LoadMUS_RW(rw,1);
    if(!music){const std::string error=Mix_GetError();Mix_CloseAudio();SDL_QuitSubSystem(SDL_INIT_AUDIO);throw std::runtime_error(error);}
    try{
        Missing missing;MediaServices media(missing,71);media.BindMusicStopTransport(&media);
        const auto play=media.Invoke({{1,1},ScriptCall{127,0,{std::string("P23"),std::int32_t(2),0.0f,2.5f}}});
        Check(play.suspend,"script music play did not preserve its asynchronous wait");
        const auto play_command=*media.TakeCommand();Check(play_command.music.on_script_finish,"script callback was not requested by the original music path");
        pal4::sdl_game::MusicStream* stream{};unsigned callbacks{},fade_commands{};
        pal4::sdl_game::MusicStream owner(music,play_command.id,true,true,[&](std::uint64_t operation){
            ++callbacks;media.MusicTrackFinished(71,operation);
            while(const auto control=media.TakeCommand()){
                Check(control->kind==MediaKind::stop_music && !control->requires_completion &&
                      control->target_music_operation==play_command.id,"threshold callback lost its music owner");
                ++fade_commands;
                if(control->music_stop_seconds>0.1f)stream->FadeOut(control->music_stop_seconds);
                else stream->StopImmediately();
            }
        });stream=&owner;
        Check(owner.Owns(play_command.id)&&!owner.Owns(play_command.id+1u),"SDL stream owner identity mismatch");
        Check(!owner.SetRemainingThreshold(std::bit_cast<std::uint32_t>(10.0f)),
              "pending music position must reject threshold updates");
        Check(Mix_PlayMusic(music,-1)==0,Mix_GetError());
        owner.Update(0.005f);
        Check(callbacks==0,"rejected pending threshold must not trigger a synthetic completion");
        Check(owner.SetRemainingThreshold(0u),
              "valid WAV timing must accept a threshold update");
        Check(media.Complete(71,play_command.id,true).has_value(),"script play acknowledgement was lost");

        Check(!media.Invoke({{1,2},ScriptCall{128,0,{std::int32_t(1),0.2f}}}).suspend,
              "native music stop incorrectly suspended its caller");
        const auto threshold=*media.TakeCommand();
        Check(threshold.kind==MediaKind::stop_music && !threshold.requires_completion &&
              threshold.target_music_operation==play_command.id,"threshold command did not target the active stream");
        Check(owner.SetRemainingThreshold(threshold.music_stop_threshold_bits),
              "active WAV timing must accept the native threshold");
        Check(!media.Complete(71,threshold.id,true),"fire-and-forget stop resumed a nonexistent script token");

        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(4);
        while(!fade_commands && std::chrono::steady_clock::now()<deadline){owner.Update(0.005f);SDL_Delay(5);}
        Check(fade_commands==1,"real SDL stream did not deliver one threshold callback");
        while(owner.Playing() && std::chrono::steady_clock::now()<deadline){owner.Update(0.005f);SDL_Delay(5);}
        Check(!owner.Playing() && callbacks>=1,"shared AudioStream fade/release did not stop the SDL owner");
        Check(!media.Waiting() && media.MusicOperation()==play_command.id,
              "music completion changed asynchronous script ownership");
        Check(!media.Complete(71,threshold.id,true),"callback control acquired a script completion token");
        // SDL_mixer shares the music volume across all tracks. A script fade
        // belongs only to the retiring track, including when it is replaced.
        for(int level : {91,0}) {
            Mix_VolumeMusic(level);
            Check(Mix_PlayMusic(music,-1)==0,Mix_GetError());
            pal4::sdl_game::MusicStream fading(music,100,true,false,{});
            fading.FadeOut(1.0f);
            fading.Update(.999f);
            Check(Mix_VolumeMusic(-1)==0,"script fade did not reach its quiet tail");
            fading.Update(.01f);
            Check(!fading.Playing() && Mix_VolumeMusic(-1)==level,"fade leaked volume to next BGM");
        }
        Mix_VolumeMusic(80);
        Check(Mix_PlayMusic(music,-1)==0,Mix_GetError());
        {
            pal4::sdl_game::MusicStream replaced(music,101,true,false,{});
            replaced.FadeOut(1.f);
            replaced.Update(.5f);
            Check(Mix_VolumeMusic(-1)==40,"interrupted fade did not attenuate music");
        }
        Check(Mix_VolumeMusic(-1)==80,"replacement inherited a partial fade");
        {
            pal4::sdl_game::MusicStream adjusted(music,102,true,false,{});
            adjusted.FadeOut(1.f);
            adjusted.Update(.5f);
            Mix_VolumeMusic(73);
            adjusted.StopImmediately();
            Check(Mix_VolumeMusic(-1)==73,"stream release undid a settings change");
        }
        Mix_HaltMusic();
    }catch(...){Mix_FreeMusic(music);Mix_CloseAudio();SDL_QuitSubSystem(SDL_INIT_AUDIO);throw;}
    Mix_FreeMusic(music);Mix_CloseAudio();
    Check(!ApplyActiveMixerLevels(.75f,.25f),"retired mixer accepted a settings update");
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
}
}
int main(){try{Run();std::cout<<"SDL music owner, shared threshold callback, fade/release and script-token contract passed\n";return 0;}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
