#include "../../app/sdl/jump_audio.h"
#include "../../app/combat/battle_audio.h"
#include "media/audio/openal_sound_3d.h"
#include "core/scene/floor_color_sounds.h"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <stdexcept>
#include <iostream>
using namespace pal4::portable;using namespace pal4::sdl_game;
namespace {
void CheckFloorMix(const SoundReader& reader,float gain){
    Sound3dServices samples(1,reader);
    OpenAlSound3d device(OpenAlDistanceModel::inverse_clamped,
        [&](auto g,auto h,auto event){samples.Event(g,h,event);},OpenAlLoopbackFormat{48000,2});
    device.SetListener({100,0,-3400},{0,0,-1},{0,1,0},gain);
    for(const auto& entry:pal4::kColorSounds){
        const auto handle=samples.Play(entry.path,{110,0,-3400},1,600,300);
        device.Execute(*samples.TakeCommand());
        std::array<std::int16_t,4096> stereo{};
        int peak=0;
        for(unsigned i=0;i<48;++i){
            device.RenderLoopback(stereo.data(),static_cast<int>(stereo.size()/2));
            for(auto value:stereo)peak=std::max(peak,std::abs(int(value)));
            device.Poll();
        }
        // An inactive OpenAL Soft mix can still contain output dithering.
        if((peak>8)!=(gain>0) || samples.Exists(handle))
            throw std::logic_error("floor sample volume or one-shot lifetime mismatch: "+std::string(entry.path));
    }
}
}
int main(int argc,char** argv)try{
 if(argc!=2)throw std::invalid_argument("usage: chapter-jump-audio-contract ORIGINAL-gamedata");
 auto read=OpenOriginalSoundArchive(argv[1]);
 if(!read)read=[root=std::filesystem::path(argv[1])](std::string_view path){return ReadOriginalSound(root,path);};
 CheckFloorMix(read,1.f);CheckFloorMix(read,0.f);
 ChapterJumpAudio binding;
 unsigned reads{};
 {ChapterJumpAudioOwner owner(binding,[&](std::string_view path){++reads;return read(path);},1,OpenAlDistanceModel::inverse_clamped);
  if(!binding.listener||!binding.spatial_sample||!binding.field_listener)throw std::logic_error("field callbacks not bound");
  binding.field_listener({10,20,-30},{0,0,-1},.5f);
  for(int i=0;i<2;++i)binding.spatial_sample("gamedata\\palSound\\WF017.wav",{11,20,-30},1,600,300);
  binding.listener({10,20,-30});binding.spatial_sample("gamedata\\palSound\\WF021.wav",{11,20,30},1,600,300);owner.Pump();
  if(reads!=2)throw std::logic_error("expected a cache hit followed by a floor change");
  bool rejected=false;try{ChapterJumpAudioOwner duplicate(binding,read,2,OpenAlDistanceModel::inverse_clamped);}catch(const std::logic_error&){rejected=true;}if(!rejected)throw std::logic_error("duplicate jump binding");
  owner.Pause(true);owner.Pause(false);owner.Close();if(binding.listener||binding.spatial_sample||binding.field_listener)throw std::logic_error("retired field callbacks");}
 {ChapterJumpAudioOwner next(binding,read,3,OpenAlDistanceModel::inverse_clamped);next.Close();}
 {ChapterCombatAudio audio(read,4,OpenAlDistanceModel::inverse_clamped);
  {ChapterJumpAudioBinding lease(binding,audio);binding.listener({1,2,-3});binding.spatial_sample("gamedata\\PALSound\\WA14.wav",{1,2,3},1,600,300);audio.Pump();}
  if(binding.listener||binding.spatial_sample||binding.field_listener)throw std::logic_error("borrowed audio callbacks survived lease");
  {ChapterJumpAudioBinding again(binding,audio);again.Close();}}
 std::cout<<"jump spatial actual sound binding, pump and handoff passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
