#include "media/audio/openal_sound_3d.h"
#include <AL/al.h>
#include <AL/alc.h>
#include <AL/alext.h>
#include "openal_pcm_repeat.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <stdexcept>
#include <utility>

namespace pal4::portable {
namespace {
void Require(bool valid,const char* message){if(!valid)throw std::runtime_error(message);}
bool Finite(const std::array<float,3>& p){return std::all_of(p.begin(),p.end(),[](float v){return std::isfinite(v);});}
std::uint32_t Word(std::span<const std::uint8_t> data,std::size_t pos,unsigned count){Require(pos<=data.size() && count<=data.size()-pos,"truncated WAV");std::uint32_t value=0;for(unsigned i=0;i<count;++i)value|=std::uint32_t(data[pos+i])<<(8*i);return value;}
struct Pcm { ALenum format;ALsizei rate;std::span<const std::uint8_t> data; };
Pcm Decode(std::span<const std::uint8_t> bytes){
    const auto info=InspectWave(bytes);Require(info.codec==1 && info.channels==1 && (info.bits==8 || info.bits==16),"3D WAV requires mono PCM8 or PCM16");
    Require(info.sample_rate<=std::uint32_t(std::numeric_limits<ALsizei>::max()),"invalid 3D WAV sample rate");
    for(std::size_t pos=12;pos+8<=bytes.size();){const auto size=Word(bytes,pos+4,4);Require(size<=bytes.size()-pos-8,"truncated WAV chunk");
        if(bytes[pos]=='d' && bytes[pos+1]=='a' && bytes[pos+2]=='t' && bytes[pos+3]=='a'){
            Require(size<=std::uint32_t(std::numeric_limits<ALsizei>::max()),"3D WAV too large");
            return {info.bits==8?AL_FORMAT_MONO8:AL_FORMAT_MONO16,static_cast<ALsizei>(info.sample_rate),bytes.subspan(pos+8,size)};
        }pos+=8+size+(size&1u);
    }throw std::runtime_error("3D WAV data missing");
}
void CheckAl(){Require(alGetError()==AL_NO_ERROR,"OpenAL operation failed");}
}
struct OpenAlSound3d::Impl {
    struct Voice {ALuint source{},buffer{};std::unique_ptr<detail::PcmRepeat> repeat;bool suspended{};};
    ALCdevice* device{};ALCcontext* context{};Result result;
    LPALBUFFERCALLBACKSOFT buffer_callback{};
    LPALCRENDERSAMPLESSOFT render_samples{};
    std::map<std::pair<std::uint64_t,std::uint32_t>,Voice> voices;
    explicit Impl(Result r):result(std::move(r)){}
    void Current(){Require(alcMakeContextCurrent(context)==ALC_TRUE,"OpenAL context unavailable");}
    void Release(Voice& v) noexcept {if(v.source){alSourceStop(v.source);alDeleteSources(1,&v.source);}if(v.buffer)alDeleteBuffers(1,&v.buffer);}
    static ALsizei AL_APIENTRY Fill(ALvoid* user,ALvoid* output,ALsizei bytes) noexcept {
        if(bytes<=0)return 0;
        return static_cast<ALsizei>(static_cast<detail::PcmRepeat*>(user)->Read(output,static_cast<std::size_t>(bytes)));
    }
    ~Impl(){if(context){alcMakeContextCurrent(context);for(auto& item:voices)Release(item.second);alcMakeContextCurrent(nullptr);alcDestroyContext(context);}if(device)alcCloseDevice(device);}
};
namespace {
void InitializeOpenAl(OpenAlDistanceModel model,LPALBUFFERCALLBACKSOFT& buffer_callback){
    Require(alIsExtensionPresent("AL_SOFT_callback_buffer")==AL_TRUE,"OpenAL callback buffer unavailable");
    buffer_callback=reinterpret_cast<LPALBUFFERCALLBACKSOFT>(alGetProcAddress("alBufferCallbackSOFT"));
    Require(buffer_callback!=nullptr,"OpenAL callback buffer entry unavailable");
    ALenum selected=AL_NONE;switch(model){case OpenAlDistanceModel::none:selected=AL_NONE;break;case OpenAlDistanceModel::inverse_clamped:selected=AL_INVERSE_DISTANCE_CLAMPED;break;case OpenAlDistanceModel::linear_clamped:selected=AL_LINEAR_DISTANCE_CLAMPED;break;case OpenAlDistanceModel::exponent_clamped:selected=AL_EXPONENT_DISTANCE_CLAMPED;break;}
    alDistanceModel(selected);CheckAl();
}
}
OpenAlSound3d::OpenAlSound3d(OpenAlDistanceModel model,Result result):impl_(std::make_unique<Impl>(std::move(result))){
    Require(bool(impl_->result),"OpenAL result callback missing");impl_->device=alcOpenDevice(nullptr);Require(impl_->device,"OpenAL device unavailable");
    impl_->context=alcCreateContext(impl_->device,nullptr);Require(impl_->context,"OpenAL context unavailable");impl_->Current();
    InitializeOpenAl(model,impl_->buffer_callback);
}
OpenAlSound3d::OpenAlSound3d(OpenAlDistanceModel model,Result result,OpenAlLoopbackFormat format):impl_(std::make_unique<Impl>(std::move(result))){
    Require(bool(impl_->result),"OpenAL result callback missing");
    Require(format.sample_rate>0 && (format.channels==1 || format.channels==2),"invalid OpenAL loopback format");
    Require(alcIsExtensionPresent(nullptr,"ALC_SOFT_loopback")==ALC_TRUE,"OpenAL loopback unavailable");
    const auto open=reinterpret_cast<LPALCLOOPBACKOPENDEVICESOFT>(alcGetProcAddress(nullptr,"alcLoopbackOpenDeviceSOFT"));
    Require(open!=nullptr,"OpenAL loopback entry unavailable");impl_->device=open(nullptr);Require(impl_->device,"OpenAL loopback device unavailable");
    const auto supported=reinterpret_cast<LPALCISRENDERFORMATSUPPORTEDSOFT>(alcGetProcAddress(impl_->device,"alcIsRenderFormatSupportedSOFT"));
    impl_->render_samples=reinterpret_cast<LPALCRENDERSAMPLESSOFT>(alcGetProcAddress(impl_->device,"alcRenderSamplesSOFT"));
    const ALCenum channels=format.channels==1?ALC_MONO_SOFT:ALC_STEREO_SOFT;
    Require(supported && impl_->render_samples && supported(impl_->device,format.sample_rate,channels,ALC_SHORT_SOFT),"OpenAL loopback format unavailable");
    const ALCint attributes[]{ALC_FORMAT_CHANNELS_SOFT,channels,ALC_FORMAT_TYPE_SOFT,ALC_SHORT_SOFT,ALC_FREQUENCY,format.sample_rate,0};
    impl_->context=alcCreateContext(impl_->device,attributes);Require(impl_->context,"OpenAL loopback context unavailable");impl_->Current();
    InitializeOpenAl(model,impl_->buffer_callback);
}
void OpenAlSound3d::RenderLoopback(std::int16_t* output,int frames) noexcept{impl_->render_samples(impl_->device,output,frames);}
OpenAlSound3d::~OpenAlSound3d()=default;
void OpenAlSound3d::SetListener(const std::array<float,3>& p,const std::array<float,3>& f,const std::array<float,3>& u,float gain){
    Require(std::isfinite(gain) && gain>=0.f,"invalid OpenAL listener gain");
    Require(Finite(p)&&Finite(f)&&Finite(u),"invalid OpenAL listener");impl_->Current();const ALfloat orientation[]{f[0],f[1],f[2],u[0],u[1],u[2]};alListener3f(AL_POSITION,p[0],p[1],p[2]);alListenerfv(AL_ORIENTATION,orientation);alListenerf(AL_GAIN,gain);CheckAl();
}
void OpenAlSound3d::SetListenerPosition(const std::array<float,3>& position){
    Require(Finite(position),"invalid OpenAL listener position");impl_->Current();
    alListener3f(AL_POSITION,position[0],position[1],position[2]);CheckAl();
}
void OpenAlSound3d::Execute(const Sound3dCommand& c){
    auto& p=*impl_;p.Current();const auto key=std::make_pair(c.generation,c.handle);auto found=p.voices.find(key);
    if(c.kind==Sound3dCommandKind::play){
        Require(c.generation && c.handle && found==p.voices.end() && Finite(c.position) && std::isfinite(c.min_distance) && std::isfinite(c.max_distance) && c.min_distance>=0 && c.max_distance>=0,"invalid OpenAL voice");
        const auto pcm=Decode(c.bytes);Impl::Voice v;
        try{alGenBuffers(1,&v.buffer);CheckAl();
            if(c.loops){v.repeat=std::make_unique<detail::PcmRepeat>(pcm.data,c.loops,pcm.format==AL_FORMAT_MONO16?2:1);p.buffer_callback(v.buffer,pcm.format,pcm.rate,&Impl::Fill,v.repeat.get());}
            else alBufferData(v.buffer,pcm.format,pcm.data.data(),static_cast<ALsizei>(pcm.data.size()),pcm.rate);
            CheckAl();alGenSources(1,&v.source);CheckAl();
            alSourcei(v.source,AL_BUFFER,static_cast<ALint>(v.buffer));alSourcei(v.source,AL_LOOPING,c.loops==0?AL_TRUE:AL_FALSE);
            alSource3f(v.source,AL_POSITION,c.position[0],c.position[1],c.position[2]);alSourcef(v.source,AL_REFERENCE_DISTANCE,c.min_distance);alSourcef(v.source,AL_MAX_DISTANCE,c.max_distance);CheckAl();
            alSourcePlay(v.source);CheckAl();auto inserted=p.voices.emplace(key,std::move(v));Require(inserted.second,"duplicate OpenAL voice");
        }catch(...){p.voices.erase(key);p.Release(v);throw;}
        return;
    }
    if(found==p.voices.end())return;auto& v=found->second;
    switch(c.kind){case Sound3dCommandKind::suspend:alSourcePause(v.source);CheckAl();v.suspended=true;break;
        case Sound3dCommandKind::resume:alSourcePlay(v.source);CheckAl();v.suspended=false;break;
        case Sound3dCommandKind::position:Require(Finite(c.position),"invalid OpenAL source position");alSource3f(v.source,AL_POSITION,c.position[0],c.position[1],c.position[2]);CheckAl();break;
        case Sound3dCommandKind::stop:p.Release(v);p.voices.erase(found);break;case Sound3dCommandKind::play:break;}
}
void OpenAlSound3d::Poll(){auto& p=*impl_;p.Current();for(auto it=p.voices.begin();it!=p.voices.end();){auto& v=it->second;ALint state{};alGetSourcei(v.source,AL_SOURCE_STATE,&state);CheckAl();
    if(!v.suspended && state==AL_STOPPED){const auto key=it->first;p.Release(v);it=p.voices.erase(it);p.result(key.first,key.second,"completed");}else ++it;}}
}
