#include "core/characters/actor_playback.h"
#include "core/objects/game_object_animation_switch.h"
#include "core/objects/game_object_animation_event_loader.h"
#include "core/objects/game_object_animation_event_dispatcher.h"
#include "core/characters/animation_string_table_collection.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <limits>
#include <ostream>
#include <stdexcept>
#include <type_traits>
namespace pal4::portable {
namespace {
[[noreturn]] void Missing(){throw std::logic_error("animation blend/next-action endpoint is not bound");}
void Check(bool value,const char* error){if(!value)throw std::logic_error(error);}
bool Same(std::string_view a,std::string_view b) {
    if(a.size()!=b.size())return false;
    for(std::size_t i=0;i<a.size();++i) {
        const auto fold=[](char c){return c>='A' && c<='Z'?static_cast<char>(c+'a'-'A'):c;};
        if(fold(a[i])!=fold(b[i]))return false;
    }return true;
}
std::uint32_t Word(const pal4::AnimationEventData& bytes,unsigned offset) {std::uint32_t value;std::memcpy(&value,bytes.data()+offset,4);return value;}
std::string_view Text(const pal4::AnimationEventData& bytes,unsigned offset) {
    const auto* begin=reinterpret_cast<const char*>(bytes.data()+offset);
    const auto* end=std::find(begin,begin+64,'\0');Check(end!=begin+64,"unterminated animation message");return {begin,static_cast<std::size_t>(end-begin)};
}
}
struct ActorPlayback::Impl final:pal4::IGameObjectInterpolatorRuntime,pal4::IGameObjectAnimationSwitchRuntime,
    pal4::IGameObjectAnimationEventDispatchRuntime,pal4::IGameObjectAnimationEventRuntime {
    struct Messages {bool loaded{};std::string member;std::size_t source_bytes{};std::vector<std::uint8_t> source;std::vector<pal4::AnimationEventData> events;std::vector<pal4::AnimationStringTableData> tables;};
    const Actor& actor;std::string model;ActorMemberReader read;ActorMessageCallback message_callback;std::vector<std::pair<const void*,ActorMessageCallback>> message_subscribers;bool retain_source{};ActorClipLoader clip_loader;std::vector<std::shared_ptr<const AnimationClip>> loaded_clips;unsigned fallback_calls{};
    pal4::GameObjectEmbeddedAnimationState state;
    std::span<std::uint32_t> bound_image;std::array<std::uint32_t,31> published{},previous_image{};
    std::uint64_t binding{},next_binding{1};unsigned operations{};std::uint32_t bound_clump{};
    bool ImageIntact() const{return bound_image.empty() || std::equal(bound_image.begin(),bound_image.end(),published.begin());}
    // Only a selection can populate a clip or message slot. Track it before
    // calling either loader so a failed load is also cleaned up by Run's
    // outermost guard. Preserve the original catalog-order release sequence.
    std::vector<std::size_t> resident;
    void ReleaseInactiveMessages() noexcept {
        const auto active=state.words[3];
        std::erase_if(resident,[&](std::size_t i){
            const auto token=records+static_cast<unsigned>(i)*0x44u;
            const bool retained=token==active || (clip>=0 && i==static_cast<std::size_t>(clip)) ||
                (state.words[15] && (blend_clips[0]==static_cast<int>(i) || blend_clips[1]==static_cast<int>(i)));
            if(!retained){messages[i]=Messages{};loaded_clips[i].reset();}
            return !retained;
        });
    }
    void PublishImage() noexcept {
        if(bound_image.empty())return;
        for(unsigned i=1;i<state.words.size();++i)if(i!=20)bound_image[i]=state.words[i];
        bound_image[1]=state.words[1]?bound_clump:0;
        std::copy(bound_image.begin(),bound_image.end(),published.begin());
    }
    template<class F>decltype(auto) Run(F operation){
        Check(!pose_consumer_required || bool(pose_consumer),"animation pose consumer is detached");
        Check(!pose_inflight,"animation mutation during pose publication");
        Check(ImageIntact(),"owned animation image was modified externally");
        ++operations;struct Guard{Impl& owner;~Guard(){if(!--owner.operations)owner.ReleaseInactiveMessages();}} guard{*this};
        try {
            if constexpr(std::is_void_v<decltype(operation())>){operation();Check(ImageIntact(),"animation callback overwrote the owned image");PublishImage();return;}
            else{auto result=operation();Check(ImageIntact(),"animation callback overwrote the owned image");PublishImage();return result;}
        }catch(...){if(ImageIntact())PublishImage();throw;}
    }
    std::vector<Messages> messages;
    std::optional<std::vector<std::uint8_t>> stream;std::size_t cursor{},loading{};
    ActorPoseConsumer pose_consumer;bool pose_inflight{},pose_consumer_required{};
    ActorTimeSource* timeSource{};
    const ActorTimeJob* prepared{};
    int clip{-1};std::array<int,2> blend_clips{-1,-1};float blend_weight{};bool blend_pose{};unsigned blend_frames{};float time{};unsigned frames{},holds{};bool pose_dirty{true},vertices_dirty{true};std::vector<Vertex> pose;std::vector<Matrix> pose_frames;
    static constexpr unsigned records=0x10000,events=0x20000,hold=0x50000,fallback=0x50001,
                              leftFoot=0x50002,rightFoot=0x50003,slot=0x60000;
    std::function<void(unsigned)> footstep;
    void SetListeners(bool withHold){
        // Contiguous original listener range: [HOLD] [FL FR].
        state.words[7]=withHold?slot:(footstep?slot+4u:0u);
        state.words[8]=footstep?slot+12u:(withHold?slot+4u:0u);
    }
    Impl(const Actor& a,std::string m,ActorMemberReader r,ActorMessageCallback callback,bool retain,ActorClipLoader loader,ActorPoseConsumer consumer):actor(a),model(std::move(m)),read(std::move(r)),message_callback(std::move(callback)),retain_source(retain),clip_loader(std::move(loader)),loaded_clips(a.clips.size()),messages(a.clips.size()),pose_consumer(std::move(consumer)) {
        Check(!model.empty() && model.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")==std::string::npos,"invalid actor message model");
        Check(bool(read) && !actor.clips.empty(),"actor playback requires clips and reader");
        state.words[1]=1;state.words[2]=records;state.words[4]=4;state.words[5]=5;state.words[12]=std::bit_cast<unsigned>(1.f);
        // IDA668E04 initializes the default callback to null. Only an owner
        // that actually supplies a fallback may register one (66A17D).
        state.words[11]=message_callback?fallback:0;
        if(pose_consumer){
            pose_consumer_required=true;
            SampleActorClipFrames(actor,nullptr,0,AnimationTimeMode::clamp,pose_frames);
            pose_dirty=false;
        }
    }
    ActorPoseResult Consume(const ActorPoseEvent& event){
        Check(!pose_inflight,"recursive pose event");
        pose_inflight=true;struct Guard{bool& active;~Guard(){active=false;}} guard{pose_inflight};
        auto result=pose_consumer(event);
        if(event.operation!=ActorPoseOperation::update_matrices)Check(result.frames.empty(),"non-matrix event returned a pose");
        return result;
    }
    ActorPoseResult Emit(const ActorPoseEvent& event){return pose_consumer?Consume(event):ActorPoseResult{};}
    float ConsumerTime(const ActorPoseResult& result,float fallback_time) const{
        if(!pose_consumer)return fallback_time;
        Check(result.time&&std::isfinite(*result.time)&&*result.time>=0,"pose consumer did not return a valid interpolator clock");
        return *result.time;
    }
    void PrepareSelection(std::size_t index){
        const auto it=std::lower_bound(resident.begin(),resident.end(),index);
        if(it==resident.end() || *it!=index)resident.insert(it,index);
        LoadClip(index);
        LoadMessages(index);
    }
    void LoadClip(std::size_t index){
        if(!clip_loader || loaded_clips.at(index))return;
        auto value=clip_loader(actor.clips.at(index).name);
        Check(value && value->name==actor.clips[index].name && std::isfinite(value->duration) && value->duration>0,"invalid loaded animation");
        for(const auto& track:value->tracks)Check(track.frame<actor.frames.size() && !track.keys.empty(),"invalid loaded animation track");
        loaded_clips[index]=std::move(value);
    }
    const AnimationClip& ClipData(std::size_t index) const {
        if(!clip_loader)return actor.clips.at(index);
        const auto& value=loaded_clips.at(index);Check(bool(value),"animation is not loaded");return *value;
    }
    std::size_t RecordIndex(unsigned record) const {
        Check(record>=records && (record-records)%0x44==0,"invalid animation record token");
        const auto i=(record-records)/0x44;Check(i<actor.clips.size(),"animation record outside table");return i;
    }
    pal4::AnimationEventData& Event(unsigned address) {
        Check(clip>=0 && address>=events && (address-events)%0x14c==0,"invalid animation event token");
        return messages.at(static_cast<std::size_t>(clip)).events.at((address-events)/0x14c);
    }
    void LoadMessages(std::size_t index) {
        auto& record=messages.at(index);if(record.loaded)return;loading=index;
        try {(void)pal4::GameObjectAnimationEventLoader::Load(1,*this);record.loaded=true;}
        catch(...){stream.reset();cursor=0;record=Messages{};throw;}
    }
    std::string_view RecordBasePath(unsigned record) override{Check(record==1,"invalid load record");return base;}
    std::string base;
    std::string_view RecordName(unsigned record) override{Check(record==1,"invalid load record");return actor.clips.at(loading).name;}
    unsigned OpenStream(unsigned mode,unsigned flags,std::string_view path) override {
        Check(mode==2 && flags==1,"invalid AMF stream mode");stream=read(path);cursor=0;
        auto& record=messages.at(loading);record.member=path;record.source_bytes=stream?stream->size():0;std::vector<std::uint8_t>().swap(record.source);if(retain_source && stream && stream->size()<=4096)record.source=*stream;return stream?1u:0u;
    }
    void ReadStream(unsigned handle,std::span<std::byte> output) override {
        Check(handle==1 && stream && cursor<=stream->size() && output.size()<=stream->size()-cursor,"truncated AMF stream");
        std::memcpy(output.data(),stream->data()+cursor,output.size());cursor+=output.size();
    }
    void CloseStream(unsigned handle,unsigned flags) override{Check(handle==1 && !flags && stream.has_value(),"invalid AMF close");stream.reset();cursor=0;}
    void ClearEvents(unsigned record) override{Check(record==1,"invalid AMF event owner");messages.at(loading).events.clear();}
    void InsertEvent(unsigned record,const pal4::AnimationEventData& event) override {
        Check(record==1 && messages.at(loading).events.size()<65536,"AMF event budget exceeded");
        Check(std::isfinite(std::bit_cast<float>(Word(event,192))),"non-finite AMF trigger");messages.at(loading).events.push_back(event);
    }
    bool LoadSidecar(unsigned record,std::string_view path) override {
        Check(record==1,"invalid AMD owner");const auto data=read(path);
        if(!data)return false;
        Check(pal4::AnimationStringTableCollection::LoadFromBytes(messages.at(loading).tables,*data),"invalid AMD tables");return true;
    }
    void InitializeAnimationData(pal4::GameObjectEmbeddedAnimationState&) override{Missing();}
    void CleanupAnimationData(pal4::GameObjectEmbeddedAnimationState&) override{Missing();}
    void CleanupAnimationDataRange(pal4::GameObjectEmbeddedAnimationState&) override{Missing();}
    unsigned AnimationArrayCount(unsigned) override{Missing();}
    void DestructAnimationArray(unsigned,unsigned,unsigned) override{Missing();}
    unsigned FreeMemory(unsigned) override{Missing();}
    void FreeWrappedMemory(unsigned) override{Missing();}
    unsigned FindHierarchy(unsigned clump) override{Check(clump==1,"invalid playback clump");return 2;}
    void ProcessAnimationData(pal4::GameObjectEmbeddedAnimationState&,unsigned,int) override{Missing();}
    unsigned HierarchyInterpolator(unsigned hierarchy) override{Check(hierarchy==2,"invalid playback hierarchy");return 3;}
    unsigned CurrentAnimation(unsigned interpolator) override{Check(interpolator==3,"invalid playback interpolator");return clip<0?0:static_cast<unsigned>(clip)+1;}
    float AnimationDuration(unsigned animation) override{Check(animation>0 && animation<=actor.clips.size(),"invalid playback animation");return ClipData(animation-1).duration;}
    unsigned RecordAnimationPointer(unsigned record) override{return RecordAnimation(record);}
    float InterpolatorTime(unsigned interpolator) override{Check(interpolator==3,"invalid playback time");return time;}
    void SetInterpolatorTime(unsigned interpolator,float value) override{SetCurrentTime(interpolator,value);}
    void AddInterpolatorTime(unsigned interpolator,float delta) override{
        const float next=time+delta;
        Check(interpolator==3 && clip>=0 && std::isfinite(delta) && delta>=0 && std::isfinite(next) && next<=ClipData(clip).duration+.001f,"invalid playback delta");
        const auto result=Emit({ActorPoseOperation::add_time,ActorPoseInterpolator::target,nullptr,delta,prepared});
        time=ConsumerTime(result,next);pose_dirty=true;
    }
    void UpdateAnimationTime(pal4::GameObjectEmbeddedAnimationState& current,float value) override {
        Check(&current==&state,"invalid event playback state");(void)pal4::GameObjectAnimationEventDispatcher::UpdateTime(state,value,*this);
    }
    void CleanupCurrentRecord(unsigned record) override {
        if(!record)return;
        for(auto& event:messages.at(RecordIndex(record)).events)(void)pal4::GameObjectAnimationEventData::NormalizeTime(event);
    }
    unsigned NextActionName(unsigned) override{Missing();}
    unsigned EmptyActionName() override{Missing();}
    void DispatchNextAction(pal4::GameObjectEmbeddedAnimationState&,unsigned,float) override{Missing();}
    void BlendAnimations(unsigned target,unsigned from,unsigned to,float weight) override {
        Check(target==3 && from==4 && to==5 && blend_clips[0]>=0 && blend_clips[1]>=0,"invalid blend interpolators");
        Emit({ActorPoseOperation::blend,ActorPoseInterpolator::target,nullptr,weight});
        blend_weight=weight;blend_pose=true;pose_dirty=true;++blend_frames;
    }
    unsigned AnimationFromInterpolator(unsigned source) override{Check(source==5 && blend_clips[1]>=0,"invalid blend source");return static_cast<unsigned>(blend_clips[1])+1;}
    void SetInterpolatorAnimation(unsigned target,unsigned animation) override{SetCurrentAnimation(target,animation);}
    void UpdateHierarchyMatrices(unsigned hierarchy) override{
        Check(hierarchy==2,"invalid matrix hierarchy");
        if(!pose_consumer){pose_dirty=true;return;}
        auto result=Consume({ActorPoseOperation::update_matrices});auto& next=result.frames;
        const float actual=ConsumerTime(result,time);
        Check(next.size()==ActorSkinFrameCount(actor),"pose consumer returned an incomplete hierarchy");
        for(const auto& matrix:next){
            for(float value:matrix)Check(std::isfinite(value),"pose consumer returned a nonfinite matrix");
            Check(matrix[3]==0&&matrix[7]==0&&matrix[11]==0&&matrix[15]==1,"pose consumer returned a non-affine matrix");
        }
        timeSource=result.timeSource;
        pose_frames=std::move(next);time=actual;pose_dirty=false;vertices_dirty=true;
    }
    void SetHierarchyFlags(unsigned,unsigned) override{Missing();}
    void AttachHierarchy(unsigned) override{Missing();}
    void AttachSkinAtomics(unsigned,unsigned) override{Missing();}
    int AnimationCount(pal4::GameObjectEmbeddedAnimationState& current) override{Check(&current==&state,"invalid clip table");return static_cast<int>(actor.clips.size());}
    std::string_view ActionName(pal4::GameObjectEmbeddedAnimationState&,int index) override{return actor.clips.at(static_cast<std::size_t>(index)).name;}
    int CompareActionNames(std::string_view a,std::string_view b) override{return a==b?0:1;}
    unsigned RecordAnimation(unsigned record) override{return static_cast<unsigned>(RecordIndex(record))+1;}
    void SetCurrentAnimation(unsigned interpolator,unsigned animation) override {
        Check(interpolator>=3 && interpolator<=5 && animation>0 && animation<=actor.clips.size(),"invalid animation selection");
        const auto role=interpolator==3?ActorPoseInterpolator::target:interpolator==4?ActorPoseInterpolator::from:ActorPoseInterpolator::to;
        Emit({ActorPoseOperation::select,role,&ClipData(animation-1)});
        if(interpolator==3){clip=static_cast<int>(animation)-1;blend_pose=false;pose_dirty=true;}
        else blend_clips[interpolator-4]=static_cast<int>(animation)-1;
    }
    void SetCurrentTime(unsigned interpolator,float value) override {
        Check(interpolator==3 && clip>=0 && std::isfinite(value) && value>=0 && value<=ClipData(clip).duration+.001f,"invalid playback time");
        const auto result=Emit({ActorPoseOperation::set_time,ActorPoseInterpolator::target,nullptr,value});time=ConsumerTime(result,value);pose_dirty=true;
    }
    void UpdateMatrices(unsigned hierarchy) override{UpdateHierarchyMatrices(hierarchy);}
    unsigned EventBegin(unsigned record) override{Check(record==state.words[3],"invalid active event record");return events;}
    unsigned EventEnd(unsigned record) override{Check(record==state.words[3] && clip>=0,"invalid event end");return events+static_cast<unsigned>(messages.at(clip).events.size())*0x14c;}
    float TriggerTime(unsigned address) override{return std::bit_cast<float>(Word(Event(address),192));}
    unsigned FiredFlag(unsigned address) override{return Word(Event(address),196);}
    void SetFiredFlag(unsigned address,unsigned value) override{auto& event=Event(address);std::memcpy(event.data()+196,&value,4);}
    unsigned ListenerAt(unsigned address) override{
        if(address==slot)return hold;
        Check(footstep && (address==slot+4u || address==slot+8u),"invalid animation listener slot");
        return address==slot+4u?leftFoot:rightFoot;
    }
    static std::string_view ListenerName(unsigned listener){
        switch(listener){
        case hold:return "hold";
        case leftFoot:return "FL";
        case rightFoot:return "FR";
        default:return {};
        }
    }
    bool MatchesMessage(unsigned listener,unsigned message) override{
        Check(message>=0x80,"invalid animation message");
        return Same(Text(Event(message-0x80),128),ListenerName(listener));
    }
    void Dispatch(unsigned listener,pal4::GameObjectEmbeddedAnimationState& current,unsigned address) override {
        Check(&current==&state,"invalid animation dispatch state");
        if(listener==leftFoot || listener==rightFoot){footstep(listener==leftFoot?0u:1u);return;}
        if(listener==fallback && (message_callback || !message_subscribers.empty())){
            ++fallback_calls;const auto event=Event(address);
            if(message_callback)message_callback(event);
            for(auto& subscriber:message_subscribers)subscriber.second(event);
            return;
        }
        if(listener!=hold)throw std::logic_error("unbound animation message "+std::string(Text(Event(address),128)));
        (void)pal4::GameObjectEmbeddedAnimation::SetPauseFlag(state,1);++holds;
    }
};
ActorPlayback::ActorPlayback(const Actor& actor,std::string model,ActorMemberReader read,ActorMessageCallback fallback,bool retain_source,ActorClipLoader loader,ActorPoseConsumer consumer):impl_(std::make_unique<Impl>(actor,std::move(model),std::move(read),std::move(fallback),retain_source,loader?std::move(loader):actor.clip_loader,std::move(consumer))){impl_->base=impl_->model+"\\";}
std::string_view ActorPlayback::ModelName() const noexcept{return impl_->model;}
ActorPlayback::~ActorPlayback()=default;
std::uint64_t ActorPlayback::BindAnimationImage(std::span<std::uint32_t,31> image,std::uint32_t address,std::uint32_t clump){
    auto& s=*impl_;Check(clump && !s.operations && s.bound_image.empty() && address && address%4==0 && address<=std::numeric_limits<std::uint32_t>::max()-sizeof(s.state),"invalid or duplicate animation image binding");
    Check(!image[21] && !image[22] && !image[23],"animation script record collection is not bound");
    Check(s.next_binding<std::numeric_limits<std::uint64_t>::max(),"animation image binding exhausted");
    std::copy(image.begin(),image.end(),s.previous_image.begin());
    s.bound_image=image;s.bound_clump=clump;s.binding=s.next_binding++;s.PublishImage();return s.binding;
}
bool ActorPlayback::UnbindAnimationImage(std::uint64_t binding){
    auto& s=*impl_;Check(!s.operations && binding && s.binding==binding && !s.bound_image.empty(),"invalid animation image binding release");
    const bool intact=s.ImageIntact();if(intact)std::copy(s.previous_image.begin(),s.previous_image.end(),s.bound_image.begin());
    s.bound_image={};s.binding=0;s.bound_clump=0;return intact;
}
bool ActorPlayback::OwnsAnimationImage(std::uint64_t binding) const{return binding && impl_->binding==binding && !impl_->bound_image.empty();}
void ActorPlayback::DetachPoseConsumer(){
    auto& s=*impl_;
    Check(!s.operations && !s.pose_inflight,"cannot detach an active pose consumer");
    Check(s.pose_consumer_required && bool(s.pose_consumer),"no native pose consumer to detach");
    Check(s.ImageIntact(),"owned animation image was modified externally");
    s.timeSource=nullptr;s.pose_consumer={};
}
void ActorPlayback::RebindPoseConsumer(ActorPoseConsumer consumer){
    auto& s=*impl_;
    Check(!s.operations && !s.pose_inflight,"cannot rebind an active pose consumer");
    Check(s.pose_consumer_required && !s.pose_consumer && bool(consumer),"invalid pose consumer rebind");
    Check(s.ImageIntact(),"owned animation image was modified externally");
    s.pose_consumer=std::move(consumer);
}
bool ActorPlayback::PoseConsumerRequired() const noexcept{return impl_->pose_consumer_required;}
bool ActorPlayback::PoseConsumerDetached() const noexcept{return impl_->pose_consumer_required && !impl_->pose_consumer;}
bool ActorPlayback::CanDetachPoseConsumer() const noexcept{const auto& s=*impl_;return !s.operations&&!s.pose_inflight&&s.pose_consumer_required&&bool(s.pose_consumer)&&s.ImageIntact();}
bool ActorPlayback::CanRebindPoseConsumer() const noexcept{const auto& s=*impl_;return !s.operations&&!s.pose_inflight&&s.pose_consumer_required&&!s.pose_consumer&&s.ImageIntact();}
bool ActorPlayback::Select(std::string_view action) {
    return impl_->Run([&]{for(std::size_t i=0;i<impl_->actor.clips.size();++i)if(impl_->actor.clips[i].name==action){impl_->PrepareSelection(i);return pal4::GameObjectAnimationSwitch::SetCurrentAnimation(impl_->state,action,*impl_);}return false;});
}
bool ActorPlayback::SelectCaseInsensitive(std::string_view action) {
    return impl_->Run([&]{
        for(std::size_t i=0;i<impl_->actor.clips.size();++i) {
            const auto& name=impl_->actor.clips[i].name;
            if(!Same(name,action))continue;
            impl_->PrepareSelection(i);
            return pal4::GameObjectAnimationSwitch::SetCurrentAnimation(impl_->state,name,*impl_);
        }
        return false;
    });
}
bool ActorPlayback::SelectBlended(std::string_view action,float seconds) {
    return impl_->Run([&]{
        Check(std::isfinite(seconds) && seconds>0,"invalid animation blend duration");
        Check(impl_->clip>=0,"blend requires a current animation");
        for(std::size_t i=0;i<impl_->actor.clips.size();++i)if(impl_->actor.clips[i].name==action){impl_->PrepareSelection(i);return pal4::GameObjectAnimationSwitch::SetCurrentAnimationBlended(impl_->state,action,seconds,*impl_);}
        return false;
    });
}
void ActorPlayback::Advance(float elapsed) {
    AdvancePrepared(elapsed,nullptr);
}
ActorTimeSnapshot ActorPlayback::PrepareAdvance(float elapsed) const{
    const auto& s=*impl_;
    if(!s.timeSource || s.operations || !s.ImageIntact() || s.clip<0 ||
       !s.state.words[1] || !s.state.words[3] || s.state.words[15] || s.state.words[19])return {};
    const float delta=elapsed*std::bit_cast<float>(s.state.words[12]);
    if(!(delta>0.f && s.time+delta<s.ClipData(s.clip).duration))return {};
    return s.timeSource->Snapshot(delta);
}
void ActorPlayback::AdvancePrepared(float elapsed,const ActorTimeJob* prepared) {
    impl_->Run([&]{
        Check(std::isfinite(elapsed) && elapsed>=0,"invalid animation elapsed");
        struct Restore{Impl& s;const ActorTimeJob* previous;~Restore(){s.prepared=previous;}} restore{*impl_,impl_->prepared};
        impl_->prepared=prepared;
        const bool updated=pal4::GameObjectEmbeddedAnimation::UpdateInterpolator(impl_->state,elapsed,*impl_);
        // Original 669010 returns zero before an action is selected. The
        // BaseObject motion caller ignores that return and still updates its
        // collision actor; this is not an interpolator failure.
        Check(updated || !impl_->state.words[3],"animation interpolator cannot advance");
        ++impl_->frames;
    });
}
bool ActorPlayback::ProcessRenderAnimation(std::uint32_t camera) {
    return impl_->Run([&]{return pal4::GameObjectEmbeddedAnimation::ProcessAnimation(impl_->state,camera,*impl_);});
}
void ActorPlayback::SetRestart(bool enabled){SetRestartFlagBits(enabled?1u:0u);}
std::uint32_t ActorPlayback::RestartFlag() const{
    const auto& s=*impl_;
    Check(!s.operations&&!s.pose_inflight,"animation restart flag read during callback");
    Check(s.ImageIntact(),"owned animation image was modified externally");
    return s.state.words[17];
}
void ActorPlayback::SetRestartFlagBits(std::uint32_t value){
    impl_->Run([&]{(void)pal4::GameObjectEmbeddedAnimation::SetRestartFlag(impl_->state,value);});
}
void ActorPlayback::SetPause(bool enabled){impl_->Run([&]{(void)pal4::GameObjectEmbeddedAnimation::SetPauseFlag(impl_->state,enabled);});}
void ActorPlayback::BindMessageCallback(ActorMessageCallback callback){
    auto& s=*impl_;
    Check(bool(callback) && !s.operations && !s.message_callback,
          "animation message callback is already bound or playback is active");
    Check(s.ImageIntact(),"owned animation image was modified externally");
    s.message_callback=std::move(callback);
    s.state.words[11]=Impl::fallback;
    s.PublishImage();
}
void ActorPlayback::UnbindMessageCallback(){
    auto& s=*impl_;
    Check(!s.operations && bool(s.message_callback),
          "animation message callback is not bound or playback is active");
    Check(s.ImageIntact(),"owned animation image was modified externally");
    s.message_callback={};
    s.state.words[11]=s.message_subscribers.empty()?0u:Impl::fallback;
    s.PublishImage();
}
void ActorPlayback::SubscribeMessageCallback(const void* owner,ActorMessageCallback callback){
    auto& s=*impl_;Check(owner && bool(callback) && !s.operations,"invalid or active animation message subscription");
    Check(s.ImageIntact(),"owned animation image was modified externally");
    Check(std::none_of(s.message_subscribers.begin(),s.message_subscribers.end(),[owner](const auto& value){return value.first==owner;}),"duplicate animation message subscriber");
    s.message_subscribers.emplace_back(owner,std::move(callback));s.state.words[11]=Impl::fallback;s.PublishImage();
}
void ActorPlayback::UnsubscribeMessageCallback(const void* owner){
    auto& s=*impl_;Check(owner && !s.operations,"invalid or active animation message unsubscription");
    Check(s.ImageIntact(),"owned animation image was modified externally");
    const auto it=std::find_if(s.message_subscribers.begin(),s.message_subscribers.end(),[owner](const auto& value){return value.first==owner;});
    Check(it!=s.message_subscribers.end(),"unknown animation message subscriber");s.message_subscribers.erase(it);
    s.state.words[11]=(s.message_callback || !s.message_subscribers.empty())?Impl::fallback:0u;s.PublishImage();
}
void ActorPlayback::Seek(float seconds) {
    impl_->Run([&]{Check(std::isfinite(seconds) && !impl_->state.words[15],"invalid seek during animation blend");Check(pal4::GameObjectEmbeddedAnimation::SetTime(impl_->state,seconds,*impl_),"invalid animation seek");});
}
float ActorPlayback::Duration() const{return impl_->clip<0?0:impl_->ClipData(impl_->clip).duration;}
bool ActorPlayback::Completed() const{return pal4::GameObjectEmbeddedAnimation::CompletedFlag(impl_->state)!=0;}
void ActorPlayback::BindFootsteps(std::function<void(unsigned)> callback){
    impl_->Run([&]{
        Check(callback && !impl_->footstep,"invalid or duplicate footstep binding");
        impl_->footstep=std::move(callback);
        impl_->SetListeners(impl_->state.words[7]==Impl::slot);
    });
}
void ActorPlayback::AttachHoldListener(){impl_->Run([&]{impl_->SetListeners(true);});}
void ActorPlayback::RemoveHoldListener(){impl_->Run([&]{impl_->SetListeners(false);});}
std::string_view ActorPlayback::MessageName() const{return Impl::ListenerName(impl_->state.words[10]);}
std::string_view ActorPlayback::Action() const{return impl_->clip<0?std::string_view{}:impl_->actor.clips[impl_->clip].name;}
std::optional<pal4::AnimationStringTableData> ActorPlayback::MessageParameters(std::string_view name) const {
    if(impl_->clip<0)return {};
    const auto& tables=impl_->messages.at(static_cast<std::size_t>(impl_->clip)).tables;
    const auto it=std::find_if(tables.begin(),tables.end(),[&](const auto& table){return table.name==name;});
    if(it==tables.end())return {};
    return *it;
}
int ActorPlayback::Clip() const{return impl_->clip;}
float ActorPlayback::Time() const{return impl_->time;}
void ActorPlayback::SampleFrames(std::vector<Matrix>& frames) {
    if(impl_->pose_dirty && !impl_->pose_consumer_required) {
        if(impl_->blend_pose)SampleBlendedActorClipFrames(impl_->actor,impl_->ClipData(impl_->blend_clips[0]),impl_->ClipData(impl_->blend_clips[1]),impl_->blend_weight,impl_->pose_frames);
        else SampleActorClipFrames(impl_->actor,impl_->clip<0?nullptr:&impl_->ClipData(impl_->clip),impl_->time,AnimationTimeMode::clamp,impl_->pose_frames);
        impl_->pose_dirty=false;impl_->vertices_dirty=true;
    }
    frames=impl_->pose_frames;
}
void ActorPlayback::Sample(std::vector<Vertex>& output,std::vector<Matrix>* frames) {
    SampleFrames(frames?*frames:impl_->pose_frames);
    if(impl_->vertices_dirty){SkinActorFrames(impl_->actor,impl_->pose_frames,impl_->pose);impl_->vertices_dirty=false;}
    output=impl_->pose;
}
void ActorPlayback::WriteReport(std::ostream& output,bool include_source) const {
    const auto& s=*impl_;output<<std::setprecision(9)<<"{\"action\":"<<std::quoted(std::string(Action()))<<",\"time\":"<<s.time
        <<",\"restart\":"<<(s.state.words[17]?"true":"false")<<",\"blending\":"<<(s.state.words[15]?"true":"false")<<",\"blend_frames\":"<<s.blend_frames<<",\"blend_weight\":"<<s.blend_weight<<",\"frames\":"<<s.frames<<",\"hold_events\":"<<s.holds<<",\"default_handler\":"<<(s.message_callback?"true":"false")<<",\"fallback_calls\":"<<s.fallback_calls<<",\"paused\":"<<(s.state.words[19]?"true":"false")
        <<",\"message\":"<<std::quoted(std::string(MessageName()))<<",\"duration\":"<<(s.clip<0?0:s.ClipData(s.clip).duration)<<",\"amf\":";
    if(s.clip<0){output<<"null}";return;}
    const auto& record=s.messages.at(s.clip);output<<"{\"member\":"<<std::quoted(record.member)<<",\"bytes\":"<<record.source_bytes<<",\"events\":[";
    bool first=true;for(const auto& event:record.events){if(!first)output<<',';first=false;output<<"{\"model\":"<<std::quoted(std::string(Text(event,0)))<<",\"action\":"<<std::quoted(std::string(Text(event,64)))<<",\"message\":"<<std::quoted(std::string(Text(event,128)))<<",\"trigger\":"<<std::bit_cast<float>(Word(event,192))<<",\"fired\":"<<Word(event,196)<<'}';}
    output<<"],\"source_hex\":\"";if(include_source && record.source.size()<=4096)for(const auto byte:record.source){constexpr char hex[]="0123456789abcdef";output<<hex[byte>>4]<<hex[byte&15];}output<<"\"}}";
}
}
