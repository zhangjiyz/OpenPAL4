#pragma once
#include "media/audio/audio.h"
#include "media/audio/sound_asset.h"
#include "ui/game/ui_sound_event.h"
#include <SDL_mixer.h>
#include <climits>
#include <filesystem>
#include <memory>
#include <ostream>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

namespace pal4::sdl_game {
// The title has no chapter sound owner. Reuse its existing mixer and SFX
// volume, and retire the cached button sample before closing that mixer.
class TitleAudio {
public:
    explicit TitleAudio(AudioBindings bindings):mixer(std::move(bindings)){}
    Audio mixer;

    void Click(const std::filesystem::path& gameData,std::ostream& trace){
        if(paused_)return;
        if(!loaded_){
            loaded_=true;
            try{
                const auto file=std::string(portable::kOriginalSoundPrefix)+
                    std::string(DefaultUiSoundFile(SoundEvent::Clicked));
                const auto archive=portable::OpenOriginalSoundArchive(gameData);
                const auto bytes=archive?archive(file):portable::ReadOriginalSound(gameData,file);
                click_.Load(bytes);
            }catch(const std::exception& error){
                trace<<"title button sound unavailable: "<<error.what()<<std::endl;
            }
        }
        click_.Play();
    }
    void PlayQuiz(std::span<const std::uint8_t> bytes){
        if(paused_)return;
        quiz_.Load(bytes);
        quiz_.Play();
    }
    void Pause(bool paused){
        mixer.Pause(paused);
        paused_=paused;
        if(paused){click_.Stop();quiz_.Stop();}
    }
private:
    struct Sample {
        std::unique_ptr<Mix_Chunk,decltype(&Mix_FreeChunk)> chunk{nullptr,Mix_FreeChunk};
        int channel{-1};
        void Stop(){
            if(channel>=0 && Mix_GetChunk(channel)==chunk.get())Mix_HaltChannel(channel);
            channel=-1;
        }
        void Load(std::span<const std::uint8_t> bytes){
            if(bytes.empty() || bytes.size()>INT_MAX)throw std::runtime_error("invalid menu sound");
            auto* stream=SDL_RWFromConstMem(bytes.data(),static_cast<int>(bytes.size()));
            if(!stream)throw std::runtime_error(SDL_GetError());
            Stop();
            chunk.reset(Mix_LoadWAV_RW(stream,1));
            if(!chunk)throw std::runtime_error(Mix_GetError());
        }
        void Play(){
            if(!chunk)return;
            Stop();
            channel=Mix_PlayChannel(-1,chunk.get(),0);
        }
    } click_,quiz_;
    bool loaded_{},paused_{};
};
}
