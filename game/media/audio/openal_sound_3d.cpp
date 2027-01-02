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
#include <sstream>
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
using VoiceKey=std::pair<std::uint64_t,std::uint32_t>;
const char* AlErrorName(ALenum error){
    switch(error){
    case AL_INVALID_NAME:return "AL_INVALID_NAME";
    case AL_INVALID_ENUM:return "AL_INVALID_ENUM";
    case AL_INVALID_VALUE:return "AL_INVALID_VALUE";
    case AL_INVALID_OPERATION:return "AL_INVALID_OPERATION";
    case AL_OUT_OF_MEMORY:return "AL_OUT_OF_MEMORY";
    default:return "unknown";
    }
}
void CheckAl(const char* operation, std::size_t voices, VoiceKey key={}, std::string_view member={},
             ALenum error=alGetError()){
    if(error==AL_NO_ERROR)return;
    std::ostringstream message;
    message<<"OpenAL operation failed: "<<operation<<" "<<AlErrorName(error)
           <<" (0x"<<std::hex<<std::uppercase<<error<<std::dec<<") voices="<<voices;
    if(key.second)message<<" generation="<<key.first<<" handle="<<key.second<<" member="<<member;
    throw std::runtime_error(message.str());
}
}
struct OpenAlSound3d::Impl {
    struct Voice {ALuint source{},buffer{};std::unique_ptr<detail::PcmRepeat> repeat;bool suspended{};std::string member;};
    ALCdevice* device{};ALCcontext* context{};Result result;
    LPALBUFFERCALLBACKSOFT buffer_callback{};
    LPALCRENDERSAMPLESSOFT render_samples{};
    std::map<VoiceKey,Voice> voices;
    explicit Impl(Result r):result(std::move(r)){}
    bool Current(){
        // Never clear another owner's current context when playback is unavailable.
        if(!device)return false;
        Require(alcMakeContextCurrent(context)==ALC_TRUE,"OpenAL context unavailable");
        return true;
    }
    void Release(Voice& v) noexcept {if(v.source){alSourceStop(v.source);alDeleteSources(1,&v.source);}if(v.buffer)alDeleteBuffers(1,&v.buffer);}
    void Retire(std::map<VoiceKey,Voice>::iterator it){
        auto node=voices.extract(it);
        Release(node.mapped());
        // Release must finish before reporting an error, even if stopping failed.
        CheckAl("release(stop/delete source/delete buffer)",voices.size(),node.key(),node.mapped().member);
    }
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
    alDistanceModel(selected);CheckAl("alDistanceModel",0);
}
}
OpenAlSound3d::OpenAlSound3d(OpenAlDistanceModel model,Result result):impl_(std::make_unique<Impl>(std::move(result))){
    Require(bool(impl_->result),"OpenAL result callback missing");
    impl_->device=alcOpenDevice(nullptr);
    // A field or combat owner can outlive a failed output open. Keep the
    // independent SDL mixer intact; the next owner will try opening again.
    if(!impl_->device)return;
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
    // The loopback device mixes into SDL_mixer on its own audio thread, where
    // OpenAL Soft's integer-output limiter (a full dynamic-range compressor)
    // costs ~6% of total CPU cycles. Disable it explicitly and apply a small
    // fixed listener gain so peaks stay below 0 dBFS without clipping.
    const ALCint attributes[]{ALC_FORMAT_CHANNELS_SOFT,channels,ALC_FORMAT_TYPE_SOFT,ALC_SHORT_SOFT,
                              ALC_FREQUENCY,format.sample_rate,
                              ALC_OUTPUT_LIMITER_SOFT,ALC_FALSE,0};
    impl_->context=alcCreateContext(impl_->device,attributes);Require(impl_->context,"OpenAL loopback context unavailable");impl_->Current();
    InitializeOpenAl(model,impl_->buffer_callback);
    alListenerf(AL_GAIN,0.9f);CheckAl("alListenerf(gain)",0);
}
void OpenAlSound3d::RenderLoopback(std::int16_t* output,int frames) noexcept{impl_->render_samples(impl_->device,output,frames);}
OpenAlSound3d::~OpenAlSound3d()=default;
void OpenAlSound3d::SetListener(const std::array<float,3>& p,const std::array<float,3>& f,const std::array<float,3>& u,float gain){
    Require(std::isfinite(gain) && gain>=0.f,"invalid OpenAL listener gain");
    Require(Finite(p)&&Finite(f)&&Finite(u),"invalid OpenAL listener");
    if(!impl_->Current())return;
    const ALfloat orientation[]{f[0],f[1],f[2],u[0],u[1],u[2]};
    alListener3f(AL_POSITION,p[0],p[1],p[2]);CheckAl("alListener3f(position)",impl_->voices.size());
    alListenerfv(AL_ORIENTATION,orientation);CheckAl("alListenerfv(orientation)",impl_->voices.size());
    alListenerf(AL_GAIN,gain);CheckAl("alListenerf(gain)",impl_->voices.size());
}
void OpenAlSound3d::SetListenerPosition(const std::array<float,3>& position){
    Require(Finite(position),"invalid OpenAL listener position");
    if(!impl_->Current())return;
    alListener3f(AL_POSITION,position[0],position[1],position[2]);CheckAl("alListener3f(position)",impl_->voices.size());
}
void OpenAlSound3d::Execute(const Sound3dCommand& c){
    auto& p=*impl_;const bool available=p.Current();const auto key=std::make_pair(c.generation,c.handle);auto found=p.voices.find(key);
    const auto check=[&](const char* operation){
        CheckAl(operation,p.voices.size(),key,found==p.voices.end()?c.member:found->second.member);
    };
    if(c.kind==Sound3dCommandKind::play){
        Require(c.generation && c.handle && found==p.voices.end() && Finite(c.position) && std::isfinite(c.min_distance) && std::isfinite(c.max_distance) && c.min_distance>=0 && c.max_distance>=0,"invalid OpenAL voice");
        const auto pcm=Decode(c.bytes);
        if(!available){
            // Even looping sounds must release the gameplay handle this pump.
            p.result(c.generation,c.handle,"failed");
            return;
        }
        Impl::Voice v;v.member=c.member;
        // The combat pump may enqueue a whole burst before its next Poll.
        // Retry only if completed voices freed slots. Never steal a paused
        // or playing source; like a null Miles handle this fails one play.
        const auto acquire=[&]{
            alGenSources(1,&v.source);
            const auto error=alGetError();
            if(error==AL_OUT_OF_MEMORY)return false;
            CheckAl("alGenSources",p.voices.size(),key,c.member,error);
            return true;
        };
        check("before alGenSources");
        if(!acquire()){
            const auto before=p.voices.size();
            Poll();
            if(p.voices.size()==before || !acquire()){
                p.result(c.generation,c.handle,"failed");
                return;
            }
        }
        try{alGenBuffers(1,&v.buffer);check("alGenBuffers");
            if(c.loops){v.repeat=std::make_unique<detail::PcmRepeat>(pcm.data,c.loops,pcm.format==AL_FORMAT_MONO16?2:1);p.buffer_callback(v.buffer,pcm.format,pcm.rate,&Impl::Fill,v.repeat.get());}
            else alBufferData(v.buffer,pcm.format,pcm.data.data(),static_cast<ALsizei>(pcm.data.size()),pcm.rate);
            check(c.loops?"alBufferCallbackSOFT":"alBufferData");
            alSourcei(v.source,AL_BUFFER,static_cast<ALint>(v.buffer));check("alSourcei(buffer)");
            alSourcei(v.source,AL_LOOPING,c.loops==0?AL_TRUE:AL_FALSE);check("alSourcei(looping)");
            alSource3f(v.source,AL_POSITION,c.position[0],c.position[1],c.position[2]);check("alSource3f(position)");
            alSourcef(v.source,AL_REFERENCE_DISTANCE,c.min_distance);check("alSourcef(reference distance)");
            alSourcef(v.source,AL_MAX_DISTANCE,c.max_distance);check("alSourcef(max distance)");
            alSourcePlay(v.source);check("alSourcePlay");auto inserted=p.voices.emplace(key,std::move(v));Require(inserted.second,"duplicate OpenAL voice");
        }catch(...){p.voices.erase(key);p.Release(v);throw;}
        return;
    }
    if(found==p.voices.end())return;auto& v=found->second;
    switch(c.kind){case Sound3dCommandKind::suspend:alSourcePause(v.source);check("alSourcePause");v.suspended=true;break;
        case Sound3dCommandKind::resume:alSourcePlay(v.source);check("alSourcePlay(resume)");v.suspended=false;break;
        case Sound3dCommandKind::position:Require(Finite(c.position),"invalid OpenAL source position");alSource3f(v.source,AL_POSITION,c.position[0],c.position[1],c.position[2]);check("alSource3f(position)");break;
        case Sound3dCommandKind::stop:p.Retire(found);break;case Sound3dCommandKind::play:break;}
}
void OpenAlSound3d::Poll(){
    auto& p=*impl_;if(!p.Current())return;
    for(auto it=p.voices.begin();it!=p.voices.end();){
        auto& v=it->second;ALint state{};
        alGetSourcei(v.source,AL_SOURCE_STATE,&state);
        CheckAl("alGetSourcei(state)",p.voices.size(),it->first,v.member);
        if(!v.suspended && state==AL_STOPPED){
            const auto key=it->first;
            p.Retire(it++);
            p.result(key.first,key.second,"completed");
        }else ++it;
    }
}
}
