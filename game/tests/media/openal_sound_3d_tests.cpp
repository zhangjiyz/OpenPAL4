#include "media/audio/openal_sound_3d.h"
#include "../../media/audio/openal_pcm_repeat.h"
#include <AL/al.h>
#include <AL/alc.h>
#include <stdexcept>
#include <chrono>
#include <iostream>
#include <string_view>
#include <thread>
#include <vector>

using namespace pal4::portable;
namespace {
void Check(bool ok){if(!ok)throw std::runtime_error("OpenAL sound contract failed");}
std::vector<std::uint8_t> Wave(){return {'R','I','F','F',38,0,0,0,'W','A','V','E',
    'f','m','t',' ',16,0,0,0,1,0,1,0,0x40,0x1f,0,0,0x40,0x1f,0,0,1,0,8,0,
    'd','a','t','a',2,0,0,0,128,128};}
void NoPlaybackDevice(){
    // Separate process: OpenAL Soft selects its backend on first use.
    if(auto* device=alcOpenDevice(nullptr)){
        alcCloseDevice(device);
        throw std::runtime_error("expected no playback backend; set ALSOFT_DRIVERS=pal4-no-device");
    }
    OpenAlSound3d other(OpenAlDistanceModel::none,[](auto,auto,auto){},{48000,2});
    auto* current=alcGetCurrentContext();
    Check(current!=nullptr);
    Sound3dServices sound(11,[](std::string_view){return Wave();});
    std::vector<std::uint32_t> failed;
    {
        OpenAlSound3d backend(OpenAlDistanceModel::inverse_clamped,[&](auto generation,auto handle,auto event){
            Check(event=="failed" && sound.Event(generation,handle,event));
            failed.push_back(handle);
        });
        backend.SetListener({0,0,0},{0,0,-1},{0,1,0});
        backend.SetListenerPosition({1,2,3});
        const auto loop=sound.Play("gamedata\\PALSound\\loop.wav",{0,0,-1},0,100,1);
        const auto brief=sound.Play("gamedata\\PALSound\\step.wav",{0,0,-1},1,100,1);
        Check(sound.Suspend(loop) && sound.SetPosition(loop,{1,2,3}) && sound.Resume(loop));
        while(auto command=sound.TakeCommand())backend.Execute(*command);
        backend.Poll();
        Check(failed==std::vector{loop,brief} && !sound.Exists(loop) && !sound.Exists(brief));
        Sound3dCommand invalid{};
        invalid.kind=Sound3dCommandKind::play;invalid.generation=11;invalid.handle=3;
        invalid.bytes=Wave();invalid.bytes[22]=2;
        bool rejected=false;
        try{backend.Execute(invalid);}catch(const std::runtime_error&){rejected=true;}
        Check(rejected && failed.size()==2);
    }
    Check(alcGetCurrentContext()==current);
}
ALCint SourceCapacity(){
    auto* device=alcGetContextsDevice(alcGetCurrentContext());
    ALCint mono{},stereo{};
    alcGetIntegerv(device,ALC_MONO_SOURCES,1,&mono);
    alcGetIntegerv(device,ALC_STEREO_SOURCES,1,&stereo);
    Check(alcGetError(device)==ALC_NO_ERROR && mono+stereo>=3);
    return mono+stereo;
}
void FieldStepPressure(){
    Sound3dServices sound(12,[](std::string_view){return Wave();});
    unsigned completed{},failed{};
    OpenAlSound3d backend(OpenAlDistanceModel::inverse_clamped,[&](auto generation,auto handle,std::string_view event){
        Check(generation==12 && sound.Event(generation,handle,event));
        if(event=="completed")++completed;
        else {Check(event=="failed");++failed;}
    },{48000,2});
    const auto capacity=static_cast<unsigned>(SourceCapacity());
    const auto step=[&]{
        backend.SetListener({0,0,0},{0,0,-1},{0,1,0});
        const auto handle=sound.Play("gamedata\\PALSound\\step.wav",{1,0,-2},1,600,300);
        while(auto command=sound.TakeCommand())backend.Execute(*command);
        backend.Poll();
        return handle;
    };
    // One footstep per pump, not a combat burst. Simulate a stalled playback
    // device by withholding loopback renders while the field keeps advancing.
    for(unsigned i=0;i<capacity;++i)Check(sound.IsPlaying(step()));
    Check(!sound.Exists(step()) && failed==1 && completed==0);
    std::array<std::int16_t,8192> output{};
    backend.RenderLoopback(output.data(),4096);
    backend.Poll();
    Check(completed==capacity && failed==1);
    const auto next=step();
    Check(sound.IsPlaying(next));
    backend.RenderLoopback(output.data(),4096);
    backend.Poll();
    Check(!sound.Exists(next) && completed==capacity+1 && failed==1);
}
void SourcePressure(){
    Sound3dServices sound(9,[](std::string_view){return Wave();});
    std::vector<std::uint32_t> completed,failed;
    OpenAlSound3d backend(OpenAlDistanceModel::none,[&](auto generation,auto handle,std::string_view event){
        Check(generation==9 && sound.Event(generation,handle,event));
        Check(event=="completed" || event=="failed");
        (event=="completed"?completed:failed).push_back(handle);
    },{48000,2});
    auto drain=[&]{while(auto command=sound.TakeCommand())backend.Execute(*command);};
    auto play=[&](unsigned loops){return sound.Play("gamedata\\PALSound\\step.wav",{0,0,-1},loops,100,1);};
    const auto capacity=SourceCapacity();

    // The combat pump drains a burst before polling. Loopback advances only
    // when rendered, so even the final short sample still occupies a source.
    std::vector<std::uint32_t> loops;
    for(int i=0;i<capacity-1;++i)loops.push_back(play(0));
    Check(sound.Suspend(loops.front()));
    const auto brief=play(1);
    const auto overflow=play(1);
    Check(sound.SetPosition(overflow,{1,2,3}));
    drain();
    Check(failed==std::vector{overflow} && completed.empty() && !sound.Exists(overflow));
    Check(sound.Exists(loops.front()) && !sound.IsPlaying(loops.front()) && sound.IsPlaying(brief));

    // The short sample is now stopped but not polled. Reclaim it for the
    // next request, without stealing the paused voice or any live loop.
    std::array<std::int16_t,8192> output{};
    backend.RenderLoopback(output.data(),4096);
    const auto replacement=play(0);
    drain();
    Check(completed==std::vector{brief} && failed.size()==1 && sound.IsPlaying(replacement));
    Check(sound.Resume(loops.front()));
    for(auto handle:loops)Check(sound.Stop(handle));
    Check(sound.Stop(replacement));
    drain();backend.Poll();
    Check(completed.size()==1 && failed.size()==1);
    std::vector<ALuint> sources(capacity);
    alGenSources(capacity,sources.data());Check(alGetError()==AL_NO_ERROR);
    alDeleteSources(capacity,sources.data());Check(alGetError()==AL_NO_ERROR);
}
}
int main(int argc,char** argv) try {
    if(argc==2 && std::string_view(argv[1])=="--no-device"){NoPlaybackDevice();return 0;}
    Check(argc==1);
    FieldStepPressure();
    SourcePressure();
    const std::vector<std::uint8_t> sample{1,2,3,4,5,6};
    detail::PcmRepeat repeat(sample,3,2);std::array<std::uint8_t,20> output{};
    Check(repeat.Read(output.data(),4)==4);
    // No reads occur while paused; resuming continues at the prior cursor.
    Check(repeat.Read(output.data()+4,16)==14);
    for(std::size_t i=0;i<18;++i)Check(output[i]==sample[i%sample.size()]);
    Check(repeat.Read(output.data(),2)==0);
    unsigned completed{};OpenAlSound3d backend(OpenAlDistanceModel::inverse_clamped,[&](auto,auto,std::string_view event){if(event=="completed")++completed;});
    backend.SetListener({0,0,0},{0,0,-1},{0,1,0});
    Sound3dCommand command;command.kind=Sound3dCommandKind::play;command.generation=3;command.handle=7;command.loops=0;
    command.position={1,2,3};command.min_distance=10;command.max_distance=100;command.bytes=Wave();backend.Execute(command);
    command.kind=Sound3dCommandKind::suspend;backend.Execute(command);backend.Poll();Check(completed==0);
    command.kind=Sound3dCommandKind::position;command.position={2,3,4};backend.Execute(command);
    command.kind=Sound3dCommandKind::resume;backend.Execute(command);backend.Poll();Check(completed==0);
    command.kind=Sound3dCommandKind::stop;backend.Execute(command);backend.Poll();Check(completed==0);
    command.kind=Sound3dCommandKind::play;command.loops=2;backend.Execute(command);
    for(unsigned i=0;i<200 && !completed;++i){std::this_thread::sleep_for(std::chrono::milliseconds(5));backend.Poll();}
    Check(completed==1);
    backend.Execute(command);
    command.kind=Sound3dCommandKind::stop;backend.Execute(command);
    command.kind=Sound3dCommandKind::play;command.bytes=Wave();command.bytes[22]=2;bool rejected=false;
    try{backend.Execute(command);}catch(const std::runtime_error&){rejected=true;}Check(rejected);
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
