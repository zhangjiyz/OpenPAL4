#include "bink_decoder.h"
#include "core/resources/package.h"
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
}
#include <cerrno>
#include <cstdio>
#include <fstream>
#include <stdexcept>

namespace pal4::ffmpeg {
namespace {
void Check(int value,const char* message){if(value<0)throw std::runtime_error(message);}
}
struct BinkDecoder::Impl {
    std::ifstream input;portable::PackageReader package;portable::PackageMemberStream source;
    AVFormatContext* format{};AVIOContext* io{};AVCodecContext *video{},*audio{},*active{};
    AVPacket* packet{};AVFrame* frame{};SwsContext* scaler{};SwrContext* resampler{};
    int video_index{-1},audio_index{-1};bool eof{},video_flushed{},audio_flushed{};
    Impl(const std::string& path,const std::string& name):input(path,std::ios::binary),package(input),source(package,name){}
    ~Impl(){swr_free(&resampler);sws_freeContext(scaler);av_frame_free(&frame);av_packet_free(&packet);avcodec_free_context(&video);avcodec_free_context(&audio);avformat_close_input(&format);if(io){av_freep(&io->buffer);avio_context_free(&io);}}
    static int Read(void* opaque,std::uint8_t* data,int size){try{auto& self=*static_cast<Impl*>(opaque);const auto n=self.source.Read({data,static_cast<std::size_t>(size)});return n?static_cast<int>(n):AVERROR_EOF;}catch(...){return AVERROR(EIO);}}
    static std::int64_t Seek(void* opaque,std::int64_t offset,int whence){
        auto& source=static_cast<Impl*>(opaque)->source;if(whence==AVSEEK_SIZE)return static_cast<std::int64_t>(source.Size());
        whence&=~AVSEEK_FORCE;std::int64_t base=0;if(whence==SEEK_CUR)base=static_cast<std::int64_t>(source.Position());else if(whence==SEEK_END)base=static_cast<std::int64_t>(source.Size());else if(whence!=SEEK_SET)return AVERROR(EINVAL);
        if(offset < -base || offset > static_cast<std::int64_t>(source.Size())-base)return AVERROR(EINVAL);
        source.Seek(static_cast<std::uint64_t>(base+offset));return static_cast<std::int64_t>(source.Position());
    }
    AVCodecContext* Open(int index){
        const auto* decoder=avcodec_find_decoder(format->streams[index]->codecpar->codec_id);if(!decoder)throw std::runtime_error("Bink decoder unavailable");
        auto* context=avcodec_alloc_context3(decoder);if(!context)throw std::runtime_error("Bink decoder allocation failed");
        if(avcodec_parameters_to_context(context,format->streams[index]->codecpar)<0 || avcodec_open2(context,decoder,nullptr)<0){avcodec_free_context(&context);throw std::runtime_error("Bink decoder open failed");}return context;
    }
    void Initialize(){
        auto* buffer=static_cast<std::uint8_t*>(av_malloc(65536));if(!buffer)throw std::runtime_error("Bink input allocation failed");
        io=avio_alloc_context(buffer,65536,0,this,Read,nullptr,Seek);if(!io){av_free(buffer);throw std::runtime_error("Bink IO allocation failed");}
        format=avformat_alloc_context();if(!format)throw std::runtime_error("Bink format allocation failed");format->pb=io;format->flags|=AVFMT_FLAG_CUSTOM_IO;
        Check(avformat_open_input(&format,nullptr,nullptr,nullptr),"Bink input open failed");Check(avformat_find_stream_info(format,nullptr),"Bink stream info failed");
        video_index=av_find_best_stream(format,AVMEDIA_TYPE_VIDEO,-1,-1,nullptr,0);audio_index=av_find_best_stream(format,AVMEDIA_TYPE_AUDIO,-1,-1,nullptr,0);
        if(video_index<0 || audio_index<0)throw std::runtime_error("Bink video or audio missing");video=Open(video_index);audio=Open(audio_index);
        packet=av_packet_alloc();frame=av_frame_alloc();if(!packet || !frame)throw std::runtime_error("Bink frame allocation failed");
        if(video->width<=0 || video->height<=0 || video->width>4096 || video->height>4096 || audio->sample_rate<=0)throw std::runtime_error("unsupported Bink dimensions or sample rate");
        AVChannelLayout stereo=AV_CHANNEL_LAYOUT_STEREO;
        Check(swr_alloc_set_opts2(&resampler,&stereo,AV_SAMPLE_FMT_S16,audio->sample_rate,&audio->ch_layout,audio->sample_fmt,audio->sample_rate,0,nullptr),"Bink audio setup failed");
        Check(swr_init(resampler),"Bink audio resampler failed");
    }
    void Convert(MovieFrame& output){
        const bool is_video=active==video;output.kind=is_video?MovieFrame::Kind::video:MovieFrame::Kind::audio;
        const auto stamp=frame->best_effort_timestamp;const auto index=is_video?video_index:audio_index;
        output.time=stamp==AV_NOPTS_VALUE?0:stamp*av_q2d(format->streams[index]->time_base);
        if(is_video){output.width=frame->width;output.height=frame->height;output.sample_rate=0;
            if(output.width!=video->width || output.height!=video->height)throw std::runtime_error("Bink dimensions changed");
            scaler=sws_getCachedContext(scaler,output.width,output.height,static_cast<AVPixelFormat>(frame->format),output.width,output.height,AV_PIX_FMT_RGBA,SWS_BILINEAR,nullptr,nullptr,nullptr);if(!scaler)throw std::runtime_error("Bink scaler unavailable");
            output.bytes.resize(static_cast<std::size_t>(output.width)*output.height*4);std::uint8_t* pixels[]={output.bytes.data()};int stride[]={output.width*4};
            if(sws_scale(scaler,frame->data,frame->linesize,0,output.height,pixels,stride)!=output.height)throw std::runtime_error("Bink frame conversion failed");
        }else{output.width=output.height=0;output.sample_rate=audio->sample_rate;const int capacity=swr_get_out_samples(resampler,frame->nb_samples);if(capacity<0 || capacity>audio->sample_rate*10)throw std::runtime_error("invalid Bink audio frame size");
            output.bytes.resize(static_cast<std::size_t>(capacity)*4);std::uint8_t* target[]={output.bytes.data()};
            const int samples=swr_convert(resampler,target,capacity,const_cast<const std::uint8_t**>(frame->extended_data),frame->nb_samples);Check(samples,"Bink audio conversion failed");output.bytes.resize(static_cast<std::size_t>(samples)*4);
        }
    }
    bool Next(MovieFrame& output){
        for(;;){
            if(active){const int status=avcodec_receive_frame(active,frame);if(status==0){Convert(output);av_frame_unref(frame);return true;}if(status!=AVERROR(EAGAIN) && status!=AVERROR_EOF)throw std::runtime_error("Bink decoding failed");active=nullptr;}
            if(eof){if(!video_flushed){video_flushed=true;Check(avcodec_send_packet(video,nullptr),"Bink video flush failed");active=video;continue;}if(!audio_flushed){audio_flushed=true;Check(avcodec_send_packet(audio,nullptr),"Bink audio flush failed");active=audio;continue;}return false;}
            const int status=av_read_frame(format,packet);if(status==AVERROR_EOF){eof=true;continue;}Check(status,"Bink packet read failed");
            auto* codec=packet->stream_index==video_index?video:packet->stream_index==audio_index?audio:nullptr;
            if(codec){const int sent=avcodec_send_packet(codec,packet);av_packet_unref(packet);Check(sent,"Bink packet decode failed");active=codec;}else av_packet_unref(packet);
        }
    }
};
BinkDecoder::BinkDecoder(const std::string& package,const std::string& member):impl_(std::make_unique<Impl>(package,member)){impl_->Initialize();}
BinkDecoder::~BinkDecoder()=default;
bool BinkDecoder::Next(MovieFrame& frame){return impl_->Next(frame);}
}
