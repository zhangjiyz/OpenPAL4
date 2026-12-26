#include "jump_audio.h"
#include "../combat/battle_audio.h"
#include "media/audio/openal_combat_listener.h"
#include "media/audio/sound_3d.h"
#include <stdexcept>
#include <utility>
namespace pal4::sdl_game {
ChapterJumpAudioBinding::ChapterJumpAudioBinding(portable::ChapterJumpAudio& target,ChapterCombatAudio& audio){
    if(target.listener||target.spatial_sample||target.field_listener)throw std::logic_error("field audio already bound");
    target.listener=[&audio](portable::Point3 point){audio.Listener().SetPosition(point);};
    try{
        target.field_listener=[&audio](portable::Point3 position,portable::Point3 forward,float gain){
            audio.Listener().SetFieldListener(position,forward,gain);
        };
        target.spatial_sample=[&audio](std::string_view path,portable::Point3 point,std::uint32_t count,float maximum,float minimum){(void)audio.Spatial().Play(path,point,count,maximum,minimum);};
        target_=&target;
    }catch(...){target.listener={};target.field_listener={};throw;}
}
ChapterJumpAudioBinding::~ChapterJumpAudioBinding(){Close();}
void ChapterJumpAudioBinding::Close()noexcept{if(target_){target_->listener={};target_->spatial_sample={};target_->field_listener={};target_=nullptr;}}
struct ChapterJumpAudioOwner::Impl {
    portable::ChapterJumpAudio& target;ChapterCombatAudio audio;ChapterJumpAudioBinding binding;
    static portable::ChapterJumpAudio& CheckTarget(portable::ChapterJumpAudio& target){
        if(target.listener||target.spatial_sample||target.field_listener)throw std::logic_error("field audio already bound");
        return target;
    }
    // Keep a single small sample across consecutive steps, never an open file
    // or a voice from a previous scene audio owner.
    static portable::SoundReader CachedFloorReader(portable::SoundReader read){
        if(!read)throw std::invalid_argument("missing field sound reader");
        return [read=std::move(read),name=std::string{},bytes=std::vector<std::uint8_t>{}](std::string_view path)mutable{
            if(!bytes.empty() && name==path)return bytes;
            auto sample=read(path);
            if(sample.size()<=256*1024){name=path;bytes=sample;}
            return sample;
        };
    }
    Impl(portable::ChapterJumpAudio& output,portable::SoundReader reader,std::uint64_t generation,portable::OpenAlDistanceModel model)
        :target(CheckTarget(output)),audio(CachedFloorReader(std::move(reader)),generation,model),binding(target,audio){}
};
ChapterJumpAudioOwner::ChapterJumpAudioOwner(portable::ChapterJumpAudio& target,portable::SoundReader reader,std::uint64_t generation,portable::OpenAlDistanceModel model)
    :impl_(std::make_unique<Impl>(target,std::move(reader),generation,model)){}
ChapterJumpAudioOwner::~ChapterJumpAudioOwner()=default;
void ChapterJumpAudioOwner::Pump(){if(!impl_)throw std::logic_error("jump audio retired");impl_->audio.Pump();}
void ChapterJumpAudioOwner::Pause(bool value)noexcept{if(impl_)impl_->audio.Pause(value);}
void ChapterJumpAudioOwner::Close()noexcept{impl_.reset();}
}
