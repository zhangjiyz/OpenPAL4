#include "vulkan_host_memory.h"
#include "scene_sampling.h"
#include "../../core/base/low_memory.h"
#include "atomic_raster.h"
#include "atomic_pipeline_retry.h"
#include "atomic_pipeline_variants.h"
#include "skin_cpu_fallback.h"
#include <cstdio>
#include "scene_command_stream.h"
#include "skin_cutout_group.h"
#include "skin_vertex_upload.h"
#ifdef PAL4_VULKAN_MATERIAL_STUDY
#include "material_study.h"
#endif
#if defined(__SWITCH__) || defined(__ANDROID__)
#include "static_buffer_pages.h"
#include "static_trim_schedule.h"
#include "core/base/frame_profile.h"
#endif
#include "librw_vulkan_device.h"
#include "vulkan_render_texture.h"
#include <algorithm>
#include <cstddef>
#include <bit>
#include <chrono>
#include <cstring>
#include <fstream>
#include <map>
#include <limits>
#include <optional>
#include <tuple>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace pal4::vulkan {
namespace {
constexpr std::size_t kAtomicPushConstantBytes=128;
constexpr std::uint32_t skinCode[]{
#include "atomic_skin_spirv.inc"
};
constexpr std::uint32_t particleCode[]{
#include "atomic_particle_spirv.inc"
};
using Variants=AtomicPipelineVariants;
bool SkinCompilerFailure(VkResult result){
    return result==VK_ERROR_UNKNOWN || result==VK_ERROR_INVALID_SHADER_NV;
}
thread_local std::uint64_t activeBspScope{},nextBspScope{};
thread_local std::unique_ptr<SceneCommandStream> sceneCommands;
void FinishSceneCommands() noexcept {
    if(sceneCommands)sceneCommands->Drain();
}
SceneCommandStream* RecordingStream(bool allowed,VkCommandBuffer command){
#if defined(PAL4_VULKAN_MATERIAL_STUDY)
    // The study pass issues custom bindings outside the normal state cache.
    allowed=false;
#endif
    if(!allowed || !portable::FrameWorker::Enabled()){
        FinishSceneCommands();
        return nullptr;
    }
    if(!sceneCommands)sceneCommands=std::make_unique<SceneCommandStream>();
    sceneCommands->Begin(command);
    return sceneCommands.get();
}
void Check(VkResult result,const char* name) {if(result!=VK_SUCCESS)throw std::runtime_error(std::string(name)+": "+std::to_string(result));}
std::vector<std::uint32_t> Shader(const std::filesystem::path& path) {
    std::ifstream input(path,std::ios::binary|std::ios::ate);
    if(!input)throw std::runtime_error("cannot open Vulkan shader: "+path.string());
    const auto size=static_cast<std::streamoff>(input.tellg());
    if(size<=0 || size%4)throw std::runtime_error("invalid SPIR-V size");
    std::vector<std::uint32_t> words(static_cast<std::size_t>(size)/4);
    input.seekg(0); input.read(reinterpret_cast<char*>(words.data()),static_cast<std::streamsize>(size));
    if(!input)throw std::runtime_error("cannot read Vulkan shader"); return words;
}
struct Buffer {VkBuffer buffer{};VkDeviceMemory memory{};void* mapped{};VkDeviceSize capacity{},allocationBytes{},offset{};VkBufferUsageFlags usage{};bool coherent{};};
// Return the next aligned upload range, or request a new
// page. Check remaining space before adding padding (including at UINT64_MAX).
constexpr std::optional<VkDeviceSize> UploadOffset(VkDeviceSize used,VkDeviceSize capacity,VkDeviceSize bytes,VkDeviceSize alignment=16){
    const VkDeviceSize padding=(alignment-(used%alignment))%alignment;
    if(used>capacity || padding>capacity-used || bytes>capacity-used-padding)return std::nullopt;
    return used+padding;
}
static_assert(UploadOffset(0,64,64)==0 && UploadOffset(17,64,32)==32);
static_assert(!UploadOffset(17,64,33) && !UploadOffset(64,64,1) && !UploadOffset(UINT64_MAX,UINT64_MAX,4));
static_assert(UploadOffset(17,512,256,256)==256 && !UploadOffset(17,511,256,256));
struct Texture {
    bool hasCutout{};
    VkImage image{};
    VkDeviceMemory memory{};
    VkImageView view{};
    VkSampler sampler{};
    VkDeviceSize allocationBytes{};
    VkFence uploadFence{};VkCommandPool uploadPool{};VkBuffer uploadBuffer{};VkDeviceMemory uploadMemory{};
};
struct ProfileScope {double* target{};std::chrono::steady_clock::time_point start;
    explicit ProfileScope(double* value):target(value),start(value?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{}){}
    ~ProfileScope(){if(target)*target+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();}};
}
ScopedSceneRasterState::ScopedSceneRasterState(bool enabled)noexcept:previous_(activeBspScope),enabled_(enabled){
    if(previous_)FinishSceneCommands();
    if(enabled_){
        if(++nextBspScope==0)++nextBspScope;
        activeBspScope=nextBspScope;
    }else activeBspScope=0;
}
ScopedSceneRasterState::~ScopedSceneRasterState(){
    if(enabled_)FinishSceneCommands();
    if(previous_){
        if(++nextBspScope==0)++nextBspScope;
        activeBspScope=nextBspScope;
    }else activeBspScope=0;
}
struct AtomicRaster::Impl {
    Host& host; portable::RenderDevice& renderDevice;
    const bool lowMemory=LowMemoryMode();
#ifdef __ANDROID__
    static constexpr bool pagedUploads=true;
#else
    const bool pagedUploads=lowMemory;
#endif
    bool ui{},profiling{};AtomicRasterMetrics metrics{};
    bool particleInstances{};
    AtomicMesh particleBatch;
    std::optional<portable::EffectRenderState> effect;
    std::vector<std::uint32_t> vertex,fragment;
    struct PipelineSet {
        Variants ordinary,skin;
        unsigned readySkinMask{};
        bool shadow{};
    };
    // Device owns its cached passes for our lifetime. Matching formats alone
    // don't cover the different external dependencies of queued offscreen work.
    using PipelineKey=std::pair<VkRenderPass,bool>;
    std::map<PipelineKey,std::unique_ptr<PipelineSet>> pipelines;
    PipelineSet* activeSet{};
    VkPipelineLayout layout{};
    VkShaderModule vertexModule{},fragmentModule{},skinModule{};
    PFN_vkCreateGraphicsPipelines createPipelines;
    bool skinUnavailable{};
    std::vector<AtomicVertex> cpuSkin;
    void BuildPipelines(PipelineSet& p,VkRenderPass pass,VkSampleCountFlagBits samples,unsigned skinMask);
    bool PrepareSkin(const AtomicMesh& mesh);
    VkDescriptorSetLayout textureLayout{},paletteLayout{};
#if defined(__SWITCH__) || defined(__ANDROID__)
    VkDescriptorPool persistentDescriptorPool{};
    static constexpr std::uint32_t persistentLimit=4096;
    std::uint32_t persistentCount{};
    // Owned by the pool; only completed frame slots may return a set.
    std::array<VkDescriptorSet,persistentLimit> spareSets{};
    std::uint32_t spareCount{};
    bool persistentPoolUnavailable{};
#endif
    struct CachedState {std::uint64_t scope{};VkCommandBuffer command{};VkPipeline pipeline{};VkPipelineLayout layout{};VkRect2D viewport{},scissor{};VkDescriptorSet descriptors[2]{};std::array<std::byte,kAtomicPushConstantBytes> constants{};bool viewportSet{},scissorSet{},constantsSet{};};
    CachedState state;
#if defined(__SWITCH__) || defined(__ANDROID__)
    static constexpr VkDeviceSize staticBlockBytes=256,staticPageBytes=1024ull*1024ull;
    struct StaticPage {Buffer storage;StaticPageBlocks blocks;explicit StaticPage(std::size_t n):blocks(n){}};
    std::vector<std::unique_ptr<StaticPage>> staticPages;
    std::size_t staticPageLimit{};
#endif
    struct StaticBuffers {std::weak_ptr<void> lease;Buffer vertices,indices;
#if defined(__SWITCH__) || defined(__ANDROID__)
        StaticPage* page{};std::size_t firstBlock{},blockCount{};
        std::uint64_t lastFrame{};
        bool prepared{};
#endif
    };
    std::map<const void*,StaticBuffers> staticBuffers;
#if defined(__SWITCH__) || defined(__ANDROID__)
    std::size_t staticBufferEntryLimit{};
    static constexpr VkDeviceSize staticByteLimit=96ull*1024ull*1024ull;
    VkDeviceSize staticBytes{};std::uint64_t staticFrame{};bool staticPressure{};
    StaticTrimSchedule staticTrimSchedule;
    void RemoveStatic(std::map<const void*,StaticBuffers>::iterator entry) noexcept {
        auto& item=entry->second;item.page->blocks.Free(item.firstBlock,item.blockCount);staticBuffers.erase(entry);
        if(profiling)++metrics.staticBufferEvictions;
    }
    void TrimStatic(){
        portable::profile::Scope timing("vulkan.static.gpu_trim");
        ++staticFrame;
        const auto protectedSlots=std::max(2u,host.frameSlotCount());
        if(staticTrimSchedule.NeedsScan(staticFrame)){
            staticTrimSchedule.BeginScan();
            for(auto it=staticBuffers.begin();it!=staticBuffers.end();){
                auto next=std::next(it);
                // The other command slots can still read this region.
                const auto age=staticFrame-it->second.lastFrame;
                if(age>=protectedSlots && (it->second.lease.expired() || (!it->second.prepared && age>120u)))RemoveStatic(it);
                else staticTrimSchedule.Kept(it->second.lease,it->second.prepared,it->second.lastFrame,staticFrame,protectedSlots);
                it=next;
            }
        }
        CollectEmptyStaticPages();
        if(!staticPressure && staticBuffers.size()<staticBufferEntryLimit && staticBytes<staticByteLimit)return;
        const bool pressure=staticPressure;staticPressure=false;
        while(!staticBuffers.empty() && (staticBuffers.size()>staticBufferEntryLimit*3/4 || staticBytes>staticByteLimit*3/4 ||
              (pressure && staticPages.size()>staticPageLimit*3/4))){
            auto oldest=staticBuffers.end();
            for(auto it=staticBuffers.begin();it!=staticBuffers.end();++it)
                if(!it->second.prepared && (oldest==staticBuffers.end() || it->second.lastFrame<oldest->second.lastFrame))oldest=it;
            // Preserve the previous frame's working set. In views with more
            // draws than cache slots, those draws can reuse transient buffers.
            if(oldest==staticBuffers.end() || staticFrame-oldest->second.lastFrame<protectedSlots)break;
            RemoveStatic(oldest);CollectEmptyStaticPages();
        }
        CollectEmptyStaticPages();
    }
    void CollectEmptyStaticPages() noexcept {
        for(auto it=staticPages.begin();it!=staticPages.end();) {
            if((*it)->blocks.Empty()){staticBytes-=(*it)->storage.allocationBytes;DestroyBuffer((*it)->storage);it=staticPages.erase(it);}
            else ++it;
        }
    }
#endif
    using TextureKey=std::tuple<std::uint64_t,std::uint64_t,std::uint32_t>;
    struct CachedTexture {
        Texture texture;
        std::optional<SkinOpaqueTiles> opaqueTiles;
        std::weak_ptr<const RasterTextureStamp> stamp;
        std::uint64_t lastFrame{};
#if defined(__SWITCH__) || defined(__ANDROID__)
        VkDescriptorSet descriptor{};
#endif
    };
    using TextureMap=std::map<TextureKey,CachedTexture>;
    TextureMap cachedTextures;
    // A map node survives insertions. Validate the entire stamp and sampling
    // state on a hit and invalidate the single possible alias before erasure.
    using TextureNode=TextureMap::value_type;
    std::array<TextureNode*,512> recentTextures{};
    TextureNode*& Recent(const TextureKey& key) noexcept {
        return recentTextures[std::get<0>(key)%recentTextures.size()];
    }
    CachedTexture* FindTexture(const TextureKey& key) {
        auto& slot=Recent(key);
        if(slot && slot->first==key)return &slot->second;
        auto it=cachedTextures.find(key);
        if(it==cachedTextures.end())return nullptr;
        slot=&*it;
        return &slot->second;
    }
    std::uint64_t textureFrame{};
    VkDeviceSize cachedTextureBytes{};
    struct FrameResources {
        VkDescriptorPool descriptorPool{};
        std::vector<Buffer> buffers;
        std::size_t bufferCursor{};
        VkDeviceSize pageUsed{};
        VkDeviceSize bufferPoolBytes{};
        std::vector<Texture> textures;
        std::unordered_map<VkImageView,VkDescriptorSet> textureSets;
        std::unordered_map<VkImageView,VkDescriptorSet> renderTextureSets;
        VkSampler renderTextureSampler{};
    };
    std::vector<FrameResources> frameResources;
    FrameResources* activeFrame;
    FrameResources& Frame() noexcept {return *activeFrame;}
    Impl(Host& h,portable::RenderDevice& d,const std::filesystem::path& v,const std::filesystem::path& f,bool u,const portable::EffectRenderState* e,
         bool particles,PFN_vkCreateGraphicsPipelines create)
        :host(h),renderDevice(d),ui(u),particleInstances(particles),effect(e?std::optional(*e):std::nullopt),
         vertex(particles?std::vector<std::uint32_t>{}:Shader(v)),fragment(Shader(f)),createPipelines(create),
         frameResources(h.frameSlotCount()),activeFrame(&frameResources.at(h.frameSlot())) {
#if defined(__SWITCH__) || defined(__ANDROID__)
        VkPhysicalDeviceProperties properties{};vkGetPhysicalDeviceProperties(host.physicalDevice(),&properties);
        staticBufferEntryLimit=8192;
        staticPageLimit=std::min<std::size_t>(96,properties.limits.maxMemoryAllocationCount/16);
#endif
    }
    void DestroyPipelines(PipelineSet& p) noexcept {
        for(auto* table:{&p.ordinary,&p.skin})
            for(auto value:table->handles)if(value)vkDestroyPipeline(host.device(),value,nullptr);
        p={};
    }
    void DestroyBuffer(Buffer& buffer) noexcept {
        if(buffer.mapped)vkUnmapMemory(host.device(),buffer.memory);
        if(buffer.buffer)vkDestroyBuffer(host.device(),buffer.buffer,nullptr);
        if(buffer.memory)vkFreeMemory(host.device(),buffer.memory,nullptr);
        buffer={};
    }
    ~Impl(){try{host.WaitIdle();}catch(...){}
        for(auto& frame:frameResources){
            ClearFrame(frame);
            if(frame.descriptorPool)vkDestroyDescriptorPool(host.device(),frame.descriptorPool,nullptr);
            for(auto& buffer:frame.buffers)DestroyBuffer(buffer);
        }
#if defined(__SWITCH__) || defined(__ANDROID__)
        if(persistentDescriptorPool)vkDestroyDescriptorPool(host.device(),persistentDescriptorPool,nullptr);
#endif
        for(auto& [key,value]:cachedTextures)DestroyTexture(value.texture);
#if defined(__SWITCH__) || defined(__ANDROID__)
        staticBuffers.clear();for(auto& page:staticPages)DestroyBuffer(page->storage);staticPages.clear();
#else
        for(auto& entry:staticBuffers){DestroyBuffer(entry.second.vertices);DestroyBuffer(entry.second.indices);}staticBuffers.clear();
#endif
        for(auto& entry:pipelines)DestroyPipelines(*entry.second);
        if(layout)vkDestroyPipelineLayout(host.device(),layout,nullptr);
        if(paletteLayout)vkDestroyDescriptorSetLayout(host.device(),paletteLayout,nullptr);
        if(textureLayout)vkDestroyDescriptorSetLayout(host.device(),textureLayout,nullptr);
        if(fragmentModule)vkDestroyShaderModule(host.device(),fragmentModule,nullptr);
        if(skinModule)vkDestroyShaderModule(host.device(),skinModule,nullptr);
        if(vertexModule)vkDestroyShaderModule(host.device(),vertexModule,nullptr);}
    // Upload is queued before the first sampling draw on the same queue. The
    // fence protects staging and command-pool lifetime, independently of the
    // scene frame slots and descriptor/image lifetime.
    void RetireTextureUpload(Texture& t,bool wait) {
        if(!t.uploadFence)return;
        const auto result=wait?vkWaitForFences(host.device(),1,&t.uploadFence,VK_TRUE,UINT64_MAX)
                              :vkWaitForFences(host.device(),1,&t.uploadFence,VK_TRUE,0);
        if(!wait && result==VK_TIMEOUT)return;
        Check(result,"wait sampled texture upload");
        vkDestroyFence(host.device(),t.uploadFence,nullptr);
        if(t.uploadPool)vkDestroyCommandPool(host.device(),t.uploadPool,nullptr);
        if(t.uploadBuffer)vkDestroyBuffer(host.device(),t.uploadBuffer,nullptr);
        if(t.uploadMemory)vkFreeMemory(host.device(),t.uploadMemory,nullptr);
        t.uploadFence=VK_NULL_HANDLE;t.uploadPool=VK_NULL_HANDLE;t.uploadBuffer=VK_NULL_HANDLE;t.uploadMemory=VK_NULL_HANDLE;
    }
    void DestroyTexture(Texture& t) noexcept {
        try{RetireTextureUpload(t,true);}catch(...){
            // Device loss/fatal submission errors cannot make destruction throw.
            if(t.uploadFence)vkDestroyFence(host.device(),t.uploadFence,nullptr);
            if(t.uploadPool)vkDestroyCommandPool(host.device(),t.uploadPool,nullptr);
            if(t.uploadBuffer)vkDestroyBuffer(host.device(),t.uploadBuffer,nullptr);
            if(t.uploadMemory)vkFreeMemory(host.device(),t.uploadMemory,nullptr);
        }
        if(t.sampler)vkDestroySampler(host.device(),t.sampler,nullptr);
        if(t.view)vkDestroyImageView(host.device(),t.view,nullptr);
        if(t.image)vkDestroyImage(host.device(),t.image,nullptr);
        if(t.memory)vkFreeMemory(host.device(),t.memory,nullptr);
        t={};
    }
    void EvictTexture(TextureMap::iterator& entry) noexcept {
        auto& slot=Recent(entry->first);
        if(slot==&*entry)slot=nullptr;
        cachedTextureBytes-=entry->second.texture.allocationBytes;
#if defined(__SWITCH__) || defined(__ANDROID__)
        if(entry->second.descriptor)spareSets[spareCount++]=entry->second.descriptor;
#endif
        DestroyTexture(entry->second.texture);
        entry=cachedTextures.erase(entry);
    }
    void TrimTextureCache() {
        const VkDeviceSize maxRetained=(lowMemory?(ui || effect?4ull:24ull):256ull)*1024*1024;
        const auto protectedSlots=host.frameSlotCount();
        // Cold images often reach age 121 together after a camera cut.
        // Spread driver work unless the byte budget needs immediate relief.
        unsigned retired=0;
        for(auto entry=cachedTextures.begin();entry!=cachedTextures.end();){
            RetireTextureUpload(entry->second.texture,false);
            if(!lowMemory && retired>=4 && cachedTextureBytes<=maxRetained){++entry;continue;}
            const auto stamp=entry->second.stamp.lock();
            const auto identity=std::get<0>(entry->first);
            const auto revision=std::get<1>(entry->first);
            const auto age=textureFrame-entry->second.lastFrame;
            const bool stale=identity && (!stamp || revision!=stamp->revision);
            // textureFrame increments *after* trim, unlike staticFrame.
            if(age+1>=protectedSlots && (stale || age>(lowMemory?8u:120u))){EvictTexture(entry);++retired;}
            else ++entry;
        }
        if(cachedTextureBytes<=maxRetained)return;
        std::vector<TextureMap::iterator> order;
        order.reserve(cachedTextures.size());
        for(auto it=cachedTextures.begin();it!=cachedTextures.end();++it)
            if(textureFrame-it->second.lastFrame+1>=std::max(2u,protectedSlots))order.push_back(it);
        std::sort(order.begin(),order.end(),[](auto a,auto b){
            return a->second.lastFrame<b->second.lastFrame;
        });
        for(auto entry:order){
            if(cachedTextureBytes<=maxRetained)break;
            EvictTexture(entry);
        }
    }
    void ClearFrame(FrameResources& frame) noexcept {
        // Recycle only resources belonging to the completed command slot.
        const VkDeviceSize maxRetained=(lowMemory?(ui || effect?1ull:8ull):128ull)*1024*1024;
        while((frame.bufferPoolBytes>maxRetained
#ifdef __SWITCH__
               || frame.buffers.size()>1024
#endif
              ) && !frame.buffers.empty()){
            auto& buffer=frame.buffers.back();
            frame.bufferPoolBytes-=buffer.allocationBytes;
            DestroyBuffer(buffer);
            frame.buffers.pop_back();
        }
        frame.bufferCursor=0;
        frame.pageUsed=0;
        for(auto& texture:frame.textures)DestroyTexture(texture);
        if(frame.renderTextureSampler)vkDestroySampler(host.device(),frame.renderTextureSampler,nullptr);
        frame.renderTextureSampler=VK_NULL_HANDLE;
        frame.renderTextureSets.clear();
        frame.textures.clear();
        frame.textureSets.clear();
    }
    VkDescriptorSet BindRenderTexture(const VulkanRenderTexture& source) {
        if(&source.owner()!=&renderDevice || !source.hasColorContents() || IsActiveTarget(renderDevice,source))
            throw std::invalid_argument("Vulkan sampled render texture requires completed same-device color outside the active target");
        auto& frame=Frame();
        const auto view=source.sampledView();
        if(const auto found=frame.renderTextureSets.find(view);found!=frame.renderTextureSets.end())return found->second;
        if(!frame.renderTextureSampler){
            VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
            sampler.magFilter=sampler.minFilter=VK_FILTER_LINEAR;
            sampler.addressModeU=sampler.addressModeV=sampler.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            Check(vkCreateSampler(host.device(),&sampler,nullptr,&frame.renderTextureSampler),"create render texture sampler");
        }
        VkDescriptorSetAllocateInfo allocation{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        allocation.descriptorPool=frame.descriptorPool;allocation.descriptorSetCount=1;allocation.pSetLayouts=&textureLayout;
        VkDescriptorSet set{};Check(vkAllocateDescriptorSets(host.device(),&allocation,&set),"allocate render texture descriptor");
        const VkDescriptorImageInfo image{frame.renderTextureSampler,view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};write.dstSet=set;write.descriptorCount=1;
        write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;write.pImageInfo=&image;
        vkUpdateDescriptorSets(host.device(),1,&write,0,nullptr);
        frame.renderTextureSets.emplace(view,set);
        return set;
    }
    VkDescriptorSet UploadTexture(rw::Texture* source,bool* hasCutout=nullptr,CachedTexture** cached=nullptr) {
        const auto sampling=source?source->filterAddressing:0;
        const auto* raster=source?source->raster:nullptr;
        if(source && !raster)throw std::invalid_argument("Vulkan texture has no CPU raster");
        if(raster && (raster->privateFlags & rw::Raster::PRIVATELOCK_WRITE))
            throw std::logic_error("cannot sample a write-locked Vulkan raster");
        const auto stamp=raster?GetRasterTextureStamp(*raster):nullptr;
        const TextureKey key{stamp?stamp->identity:0,stamp?stamp->revision:0,sampling};
        const bool cacheable=!source || bool(stamp);
        if(cacheable)if(auto* found=FindTexture(key)){
            if(cached)*cached=found;
            if(hasCutout)*hasCutout=found->texture.hasCutout;
            found->lastFrame=textureFrame;
            if(profiling)++metrics.textureCacheHits;
#if defined(__SWITCH__) || defined(__ANDROID__)
            if(found->descriptor){if(profiling)++metrics.descriptorCacheHits;return found->descriptor;}
#endif
            return BindTexture(found->texture);
        }
        ProfileScope timer(profiling?&metrics.textureMs:nullptr);if(profiling)++metrics.textureUploads;
        Texture* texture{};
        if(cacheable){
            auto [entry,inserted]=cachedTextures.try_emplace(key);
            if(!inserted)throw std::logic_error("duplicate Vulkan texture cache entry");
            entry->second.stamp=stamp;
            entry->second.lastFrame=textureFrame;
            if(cached)*cached=&entry->second;
            texture=&entry->second.texture;
        }else{
            Frame().textures.emplace_back();
            texture=&Frame().textures.back();
        }
        try {
            CreateTexture(source,*texture,cacheable);
            if(hasCutout)*hasCutout=texture->hasCutout;
#if defined(__SWITCH__) || defined(__ANDROID__)
            VkDescriptorSet set{};
            if(cacheable){auto& entry=cachedTextures.at(key);set=BindPersistentTexture(*texture);entry.descriptor=set;}
            if(!set)set=BindTexture(*texture);
#else
            const auto set=BindTexture(*texture);
#endif
            if(cacheable)cachedTextureBytes+=texture->allocationBytes;
            return set;
        } catch (...) {
            DestroyTexture(*texture);
            if(cacheable)cachedTextures.erase(key);
            else Frame().textures.pop_back();
            throw;
        }
    }
    // Upload sampled images through a transfer buffer. Switching the image
    // layout does not change the source texels or sampler addressing.
    void CreateOptimalSampledImage(Texture& t,const std::uint8_t* pixels,std::uint32_t width,std::uint32_t height,std::uint32_t stride){
        const VkDeviceSize rowBytes=VkDeviceSize(width)*4,bytes=rowBytes*height;
        if(!width || !height || bytes/height!=rowBytes || stride<rowBytes)throw std::invalid_argument("invalid sampled texture dimensions");
        VkBuffer staging{};VkDeviceMemory memory{};VkCommandPool pool{};VkFence fence{};void* mapped{};
        const auto cleanup=[&]{if(mapped)vkUnmapMemory(host.device(),memory);if(fence)vkDestroyFence(host.device(),fence,nullptr);if(pool)vkDestroyCommandPool(host.device(),pool,nullptr);if(staging)vkDestroyBuffer(host.device(),staging,nullptr);if(memory)vkFreeMemory(host.device(),memory,nullptr);};
        try{
            VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};image.imageType=VK_IMAGE_TYPE_2D;image.format=VK_FORMAT_R8G8B8A8_UNORM;
            image.extent={width,height,1};image.mipLevels=image.arrayLayers=1;image.samples=VK_SAMPLE_COUNT_1_BIT;image.tiling=VK_IMAGE_TILING_OPTIMAL;
            image.usage=VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;image.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;
            Check(vkCreateImage(host.device(),&image,nullptr,&t.image),"create optimal sampled image");
            VkMemoryRequirements req{};vkGetImageMemoryRequirements(host.device(),t.image,&req);VkPhysicalDeviceMemoryProperties props{};vkGetPhysicalDeviceMemoryProperties(host.physicalDevice(),&props);
            std::uint32_t imageType=props.memoryTypeCount;for(std::uint32_t i=0;i<props.memoryTypeCount;++i)if((req.memoryTypeBits&(1u<<i))&&(props.memoryTypes[i].propertyFlags&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)){imageType=i;break;}
            if(imageType==props.memoryTypeCount)for(std::uint32_t i=0;i<props.memoryTypeCount;++i)if(req.memoryTypeBits&(1u<<i)){imageType=i;break;}
            if(imageType==props.memoryTypeCount)throw std::runtime_error("no optimal sampled image memory");
            VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};alloc.allocationSize=req.size;alloc.memoryTypeIndex=imageType;
            Check(vkAllocateMemory(host.device(),&alloc,nullptr,&t.memory),"allocate optimal sampled image");Check(vkBindImageMemory(host.device(),t.image,t.memory,0),"bind optimal sampled image");t.allocationBytes=req.size;
            VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};bi.size=bytes;bi.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT;bi.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
            Check(vkCreateBuffer(host.device(),&bi,nullptr,&staging),"create UI staging buffer");vkGetBufferMemoryRequirements(host.device(),staging,&req);
            const auto stagingType=HostVisibleMemoryType(props,req.memoryTypeBits);alloc.allocationSize=req.size;alloc.memoryTypeIndex=stagingType;
            Check(vkAllocateMemory(host.device(),&alloc,nullptr,&memory),"allocate UI staging memory");Check(vkBindBufferMemory(host.device(),staging,memory,0),"bind UI staging memory");
            Check(vkMapMemory(host.device(),memory,0,VK_WHOLE_SIZE,0,&mapped),"map UI staging memory");
            for(std::uint32_t y=0;y<height;++y)std::memcpy(static_cast<std::uint8_t*>(mapped)+std::size_t(y)*rowBytes,pixels+std::size_t(y)*stride,static_cast<std::size_t>(rowBytes));
            if(!(props.memoryTypes[stagingType].propertyFlags&VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))FlushHostMemory(host.device(),memory);
            vkUnmapMemory(host.device(),memory);mapped=nullptr;
            VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};pc.queueFamilyIndex=host.queueFamily();Check(vkCreateCommandPool(host.device(),&pc,nullptr,&pool),"create UI staging command pool");
            VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};ca.commandPool=pool;ca.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;ca.commandBufferCount=1;VkCommandBuffer command{};Check(vkAllocateCommandBuffers(host.device(),&ca,&command),"allocate UI staging command");
            VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;Check(vkBeginCommandBuffer(command,&begin),"begin UI staging command");
            VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};barrier.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            barrier.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.image=t.image;barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
            vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
            VkBufferImageCopy copy{};copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={width,height,1};
            vkCmdCopyBufferToImage(command,staging,t.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
            barrier.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;barrier.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
            Check(vkEndCommandBuffer(command),"end UI staging command");VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;
            VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
            Check(vkCreateFence(host.device(),&fenceInfo,nullptr,&fence),"create UI upload fence");
            Check(vkQueueSubmit(host.queue(),1,&submit,fence),"submit UI staging upload");
            // Hand ownership over only after a successful submission. No draw
            // can sample this image before the earlier same-queue upload.
            t.uploadFence=fence;t.uploadPool=pool;t.uploadBuffer=staging;t.uploadMemory=memory;
            fence=VK_NULL_HANDLE;pool=VK_NULL_HANDLE;staging=VK_NULL_HANDLE;memory=VK_NULL_HANDLE;
        }catch(...){try{host.WaitIdle();}catch(...){}cleanup();throw;}
    }
    void CreateTexture(rw::Texture* source,Texture& t,[[maybe_unused]] bool cacheable) {
        const std::uint8_t white[]={255,255,255,255}; const std::uint8_t* pixels=white;
        std::uint32_t width=1,height=1,stride=4;
        if(source) {
            const auto* r=source->raster;
            if(!r || r->depth!=32 || r->format!=rw::Raster::C8888 || !r->pixels || r->width<=0 || r->height<=0 || r->stride<r->width*4)
                throw std::invalid_argument("Vulkan texture requires an RGBA8 CPU raster");
            pixels=r->pixels;width=static_cast<std::uint32_t>(r->width);height=static_cast<std::uint32_t>(r->height);stride=static_cast<std::uint32_t>(r->stride);
        }
        // Classify once per raster revision. Opaque skins need only one draw.
        if(!ui && !effect && source){
            for(std::size_t y=0;y<height && !t.hasCutout;++y){
                const auto* row=pixels+y*stride;
                for(std::size_t x=0;x<width;++x)if(row[4*x+3]==0){t.hasCutout=true;break;}
            }
        }
        VkFormatProperties support{}; vkGetPhysicalDeviceFormatProperties(host.physicalDevice(),VK_FORMAT_R8G8B8A8_UNORM,&support);
        const auto filtering=source?source->getFilter():rw::Texture::NEAREST;
        const bool linear=ui || filtering==rw::Texture::LINEAR || filtering==rw::Texture::MIPLINEAR || filtering==rw::Texture::LINEARMIPLINEAR;
        VkFormatFeatureFlags requiredSampled=VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
        if(linear)requiredSampled|=VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
        const auto requiredOptimal=requiredSampled|VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
        const bool supportsLinearTiling=(support.linearTilingFeatures&requiredSampled)==requiredSampled;
        const bool supportsOptimalTiling=(support.optimalTilingFeatures&requiredOptimal)==requiredOptimal;
#if defined(__ANDROID__)
        // Effect layers also benefit from tiled sampling. Use the existing
        // fenced upload path instead of draining the graphics queue per image.
        const bool prefersOptimalTiling=cacheable && !ui;
#elif defined(__SWITCH__)
        const bool prefersOptimalTiling=ui || cacheable;
#else
        constexpr bool prefersOptimalTiling=false;
#endif
        // Some Android GPUs support the requested filter only on optimal
        // images. Preserve the sampler and stage the same texels in that case.
        const bool optimal=supportsOptimalTiling && (prefersOptimalTiling || !supportsLinearTiling);
        if(!optimal && !supportsLinearTiling)throw std::runtime_error(linear
            ? "linear filtering of RGBA8 sampled images unsupported for available tilings"
            : "RGBA8 sampled images unsupported for available tilings");
        if(optimal){
            CreateOptimalSampledImage(t,pixels,width,height,stride);
            // Do not pin a second full set of scene pixels until the next frame.
            if(lowMemory)RetireTextureUpload(t,true);
        }
        else {
        VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};image.imageType=VK_IMAGE_TYPE_2D;image.format=VK_FORMAT_R8G8B8A8_UNORM;
        image.extent={width,height,1};image.mipLevels=1;image.arrayLayers=1;image.samples=VK_SAMPLE_COUNT_1_BIT;image.tiling=VK_IMAGE_TILING_LINEAR;
        image.usage=VK_IMAGE_USAGE_SAMPLED_BIT;image.initialLayout=VK_IMAGE_LAYOUT_PREINITIALIZED;
        Check(vkCreateImage(host.device(),&image,nullptr,&t.image),"create texture image");
        VkMemoryRequirements req{};vkGetImageMemoryRequirements(host.device(),t.image,&req);VkPhysicalDeviceMemoryProperties props{};
        vkGetPhysicalDeviceMemoryProperties(host.physicalDevice(),&props);const auto index=HostVisibleMemoryType(props,req.memoryTypeBits);
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};allocation.allocationSize=req.size;allocation.memoryTypeIndex=index;
        Check(vkAllocateMemory(host.device(),&allocation,nullptr,&t.memory),"allocate texture memory");Check(vkBindImageMemory(host.device(),t.image,t.memory,0),"bind texture memory");
        t.allocationBytes=req.size;
        VkImageSubresource sub{VK_IMAGE_ASPECT_COLOR_BIT,0,0};VkSubresourceLayout layout{};vkGetImageSubresourceLayout(host.device(),t.image,&sub,&layout);
        void* mapped{};Check(vkMapMemory(host.device(),t.memory,0,VK_WHOLE_SIZE,0,&mapped),"map texture memory");
        for(std::uint32_t y=0;y<height;++y)std::memcpy(static_cast<std::uint8_t*>(mapped)+layout.offset+y*layout.rowPitch,pixels+std::size_t(y)*stride,std::size_t(width)*4);
        if(!(props.memoryTypes[index].propertyFlags&VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))FlushHostMemory(host.device(),t.memory);
        vkUnmapMemory(host.device(),t.memory);
        VkCommandPool pool{};VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};pc.queueFamilyIndex=host.queueFamily();
        Check(vkCreateCommandPool(host.device(),&pc,nullptr,&pool),"create texture transition pool");
        try {
            VkCommandBuffer command{};VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};ca.commandPool=pool;ca.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;ca.commandBufferCount=1;
            Check(vkAllocateCommandBuffers(host.device(),&ca,&command),"allocate texture transition");VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;Check(vkBeginCommandBuffer(command,&begin),"begin texture transition");
            VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_HOST_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
            barrier.oldLayout=VK_IMAGE_LAYOUT_PREINITIALIZED;barrier.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
            barrier.image=t.image;barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
            vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_HOST_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
            Check(vkEndCommandBuffer(command),"end texture transition");VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;
            Check(vkQueueSubmit(host.queue(),1,&submit,VK_NULL_HANDLE),"submit texture transition");Check(vkQueueWaitIdle(host.queue()),"wait texture transition");
        }catch(...){vkDestroyCommandPool(host.device(),pool,nullptr);throw;}vkDestroyCommandPool(host.device(),pool,nullptr);
        }
        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};view.image=t.image;view.viewType=VK_IMAGE_VIEW_TYPE_2D;view.format=VK_FORMAT_R8G8B8A8_UNORM;
        view.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};Check(vkCreateImageView(host.device(),&view,nullptr,&t.view),"create texture view");
        const auto addressing=[](rw::Texture::Addressing value){switch(value){case rw::Texture::WRAP:return VK_SAMPLER_ADDRESS_MODE_REPEAT;
            case rw::Texture::MIRROR:return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;case rw::Texture::CLAMP:return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            case rw::Texture::BORDER:return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;default:throw std::invalid_argument("unsupported Vulkan texture address mode");}};
        VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};sampler.magFilter=sampler.minFilter=linear?VK_FILTER_LINEAR:VK_FILTER_NEAREST;
        sampler.mipmapMode=VK_SAMPLER_MIPMAP_MODE_NEAREST;sampler.maxLod=0;
        ApplySceneAnisotropy(sampler,host.sceneAnisotropy(),ui,effect.has_value());
        sampler.addressModeU=ui?VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE:(source?addressing(source->getAddressU()):VK_SAMPLER_ADDRESS_MODE_REPEAT);
        sampler.addressModeV=ui?VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE:(source?addressing(source->getAddressV()):VK_SAMPLER_ADDRESS_MODE_REPEAT);
        sampler.addressModeW=VK_SAMPLER_ADDRESS_MODE_REPEAT;Check(vkCreateSampler(host.device(),&sampler,nullptr,&t.sampler),"create texture sampler");
    }
#if defined(__SWITCH__) || defined(__ANDROID__)
    VkDescriptorSet BindPersistentTexture(const Texture& t) {
        VkDescriptorSet set{};
        if(spareCount){
            set=spareSets[--spareCount];
            if(profiling)++metrics.descriptorCacheHits;
        }else{
            // Check capacity even on Vulkan 1.0; fall back to frame-local sets.
            if(!persistentDescriptorPool || persistentCount>=persistentLimit)return VK_NULL_HANDLE;
            VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            da.descriptorPool=persistentDescriptorPool;da.descriptorSetCount=1;da.pSetLayouts=&textureLayout;
            const auto result=vkAllocateDescriptorSets(host.device(),&da,&set);
            if(result==VK_ERROR_OUT_OF_POOL_MEMORY || result==VK_ERROR_FRAGMENTED_POOL)return VK_NULL_HANDLE;
            Check(result,"allocate persistent texture descriptor");
            ++persistentCount;
            if(profiling)++metrics.descriptorAllocations;
        }
        const VkDescriptorImageInfo di{t.sampler,t.view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet=set;write.dstBinding=0;write.descriptorCount=1;write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;write.pImageInfo=&di;
        vkUpdateDescriptorSets(host.device(),1,&write,0,nullptr);return set;
    }
#endif
    VkDescriptorSet BindTexture(const Texture& t) {
        auto& frame=Frame();
        if(const auto found=frame.textureSets.find(t.view);found!=frame.textureSets.end())return found->second;
        VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};da.descriptorPool=frame.descriptorPool;da.descriptorSetCount=1;da.pSetLayouts=&textureLayout;
        VkDescriptorSet set{};Check(vkAllocateDescriptorSets(host.device(),&da,&set),"allocate texture descriptor");
        VkDescriptorImageInfo di{t.sampler,t.view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet=set;write.dstBinding=0;write.descriptorCount=1;write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;write.pImageInfo=&di;
        vkUpdateDescriptorSets(host.device(),1,&write,0,nullptr);
        if(profiling)++metrics.descriptorAllocations;
        frame.textureSets.emplace(t.view,set);
        return set;
    }
    Buffer Upload(const void* data,VkDeviceSize payload,VkBufferUsageFlags usage,std::size_t tail=0) {
        ProfileScope timer(profiling?&metrics.bufferMs:nullptr);if(profiling)++metrics.bufferUploads;
        if(!data || !payload || payload>SIZE_MAX-tail || !(usage&(VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_INDEX_BUFFER_BIT|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)))
            throw std::invalid_argument("invalid Vulkan atomic buffer");
        const VkDeviceSize bytes=payload+tail;
        const auto copy=[&](void* dst){CopyAtomicUpload(dst,data,static_cast<std::size_t>(payload),tail);};
        auto& frame=Frame();
        auto& buffers=frame.buffers;
        auto& bufferCursor=frame.bufferCursor;
        auto& bufferPoolBytes=frame.bufferPoolBytes;
        if(pagedUploads){
            // Reuse mapped pages within this command slot. Per-draw buffers grew to
            // the largest mesh ever drawn at each ordinal as the camera moved.
            // Vulkan 1.0 caps minStorageBufferOffsetAlignment at 256 bytes.
            const VkDeviceSize alignment=usage==VK_BUFFER_USAGE_STORAGE_BUFFER_BIT?256:16;
            usage=VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_INDEX_BUFFER_BIT|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
            if(bufferCursor){
                auto page=buffers[bufferCursor-1];
                if(const auto offset=UploadOffset(frame.pageUsed,page.capacity,bytes,alignment)){
                    copy(static_cast<std::byte*>(page.mapped)+*offset);
                    if(!page.coherent)FlushHostMemory(host.device(),page.memory);
                    page.offset=*offset;
                    frame.pageUsed=*offset+bytes;
                    if(profiling){++metrics.bufferReuses;metrics.bufferPoolBytes=bufferPoolBytes;}
                    return page;
                }
            }
            frame.pageUsed=bytes;
        }
        const auto slot=bufferCursor;
        if(slot<buffers.size() && buffers[slot].capacity>=bytes && buffers[slot].usage==usage){
            auto& target=buffers[slot];copy(target.mapped);if(!target.coherent)FlushHostMemory(host.device(),target.memory);++bufferCursor;
            if(profiling){++metrics.bufferReuses;metrics.bufferPoolBytes=bufferPoolBytes;}return target;
        }
        Buffer candidate{};VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size=pagedUploads?std::max<VkDeviceSize>(bytes,ui || effect ? 64u*1024u : 512u*1024u):bytes;
        if(!pagedUploads && slot<buffers.size() && buffers[slot].usage==usage && buffers[slot].capacity<=32ull*1024ull*1024ull)
            info.size=std::max(bytes,buffers[slot].capacity*2);
        info.usage=usage;info.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
        try {
            VkPhysicalDeviceMemoryProperties properties{};vkGetPhysicalDeviceMemoryProperties(host.physicalDevice(),&properties);
            VkMemoryRequirements requirements{};std::uint32_t index{};
            const auto allocate=[&](){
                Check(vkCreateBuffer(host.device(),&info,nullptr,&candidate.buffer),"create atomic buffer");
                vkGetBufferMemoryRequirements(host.device(),candidate.buffer,&requirements);
                index=HostVisibleMemoryType(properties,requirements.memoryTypeBits);
                VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};allocation.allocationSize=requirements.size;allocation.memoryTypeIndex=index;
                return vkAllocateMemory(host.device(),&allocation,nullptr,&candidate.memory);
            };
            auto allocationResult=allocate();
#ifdef __SWITCH__
            if(allocationResult==VK_ERROR_OUT_OF_DEVICE_MEMORY || allocationResult==VK_ERROR_OUT_OF_HOST_MEMORY){
                // Begin() waited for this command slot's previous submission.
                // Only the suffix has not been referenced by this recording;
                // other slots and the already-used prefix may still be in flight.
                DestroyBuffer(candidate);
                while(buffers.size()>slot){
                    bufferPoolBytes-=buffers.back().allocationBytes;
                    DestroyBuffer(buffers.back());buffers.pop_back();
                }
                // Capacity growth is optional. Retry only the actual payload.
                info.size=bytes;
                allocationResult=allocate();
            }
#endif
            Check(allocationResult,"allocate atomic buffer");
            Check(vkBindBufferMemory(host.device(),candidate.buffer,candidate.memory,0),"bind atomic buffer");
            Check(vkMapMemory(host.device(),candidate.memory,0,VK_WHOLE_SIZE,0,&candidate.mapped),"map atomic buffer");
            candidate.capacity=info.size;candidate.allocationBytes=requirements.size;candidate.usage=usage;candidate.coherent=(properties.memoryTypes[index].propertyFlags&VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)!=0;
            copy(candidate.mapped);
            if(!candidate.coherent)FlushHostMemory(host.device(),candidate.memory);
            if(slot==buffers.size())buffers.push_back(candidate);
            else {bufferPoolBytes-=buffers[slot].allocationBytes;DestroyBuffer(buffers[slot]);buffers[slot]=candidate;}
            bufferPoolBytes+=candidate.allocationBytes;++bufferCursor;
            if(profiling){++metrics.bufferAllocations;metrics.bufferPoolBytes=bufferPoolBytes;}
            return candidate;
        }catch(...){DestroyBuffer(candidate);throw;}
    }
    VkDescriptorSet Palette(std::span<const std::array<float,4>> rows){
        auto& frame=Frame();
        const auto buffer=Upload(rows.data(),rows.size_bytes(),VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        const VkDescriptorBufferInfo info{buffer.buffer,buffer.offset,rows.size_bytes()};
        VkDescriptorSetAllocateInfo allocation{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        allocation.descriptorPool=frame.descriptorPool;allocation.descriptorSetCount=1;allocation.pSetLayouts=&paletteLayout;
        VkDescriptorSet set{};Check(vkAllocateDescriptorSets(host.device(),&allocation,&set),"allocate skin palette");
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};write.dstSet=set;write.descriptorCount=1;
        write.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;write.pBufferInfo=&info;
        vkUpdateDescriptorSets(host.device(),1,&write,0,nullptr);
        if(profiling)++metrics.paletteDescriptorAllocations;
        return set;
    }
    std::optional<Buffer> UploadStatic(const void* data,VkDeviceSize bytes,VkBufferUsageFlags usage,VkDeviceSize budget=std::numeric_limits<VkDeviceSize>::max()){
        Buffer candidate{};VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};info.size=bytes;info.usage=usage;info.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
        const auto create=vkCreateBuffer(host.device(),&info,nullptr,&candidate.buffer);
#if defined(__SWITCH__) || defined(__ANDROID__)
        if(create==VK_ERROR_OUT_OF_DEVICE_MEMORY || create==VK_ERROR_OUT_OF_HOST_MEMORY)return std::nullopt;
#endif
        Check(create,"create static atomic buffer");
        try{VkMemoryRequirements req{};vkGetBufferMemoryRequirements(host.device(),candidate.buffer,&req);
            if(req.size>budget){DestroyBuffer(candidate);return std::nullopt;}
            VkPhysicalDeviceMemoryProperties props{};vkGetPhysicalDeviceMemoryProperties(host.physicalDevice(),&props);const auto index=HostVisibleMemoryType(props,req.memoryTypeBits);
            VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};allocation.allocationSize=req.size;allocation.memoryTypeIndex=index;
            const auto result=vkAllocateMemory(host.device(),&allocation,nullptr,&candidate.memory);
#if defined(__SWITCH__) || defined(__ANDROID__)
            if(result==VK_ERROR_OUT_OF_DEVICE_MEMORY || result==VK_ERROR_OUT_OF_HOST_MEMORY){DestroyBuffer(candidate);return std::nullopt;}
#endif
            Check(result,"allocate static atomic buffer");Check(vkBindBufferMemory(host.device(),candidate.buffer,candidate.memory,0),"bind static atomic buffer");Check(vkMapMemory(host.device(),candidate.memory,0,VK_WHOLE_SIZE,0,&candidate.mapped),"map static atomic buffer");
            candidate.capacity=bytes;candidate.allocationBytes=req.size;candidate.usage=usage;candidate.coherent=(props.memoryTypes[index].propertyFlags&VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)!=0;if(data){std::memcpy(candidate.mapped,data,static_cast<std::size_t>(bytes));if(!candidate.coherent)FlushHostMemory(host.device(),candidate.memory);}return candidate;
        }catch(...){DestroyBuffer(candidate);throw;}
    }
#if defined(__SWITCH__) || defined(__ANDROID__)
    StaticBuffers* CacheStatic(const AtomicMesh& mesh,const void* key,const std::weak_ptr<void>& lease,bool prepared){
        const auto vb=VkDeviceSize(mesh.vertices.size())*sizeof(AtomicVertex);
        const auto ib=VkDeviceSize(mesh.indices.size())*sizeof(std::uint32_t);
        const auto indexOffset=(vb+3u)&~VkDeviceSize{3};
        const auto required=indexOffset+ib;
        if(staticBuffers.size()>=staticBufferEntryLimit || indexOffset<vb || required<indexOffset || required>staticByteLimit || !required)
            return nullptr;
        const auto blocks=static_cast<std::size_t>((required+staticBlockBytes-1)/staticBlockBytes);
        StaticPage* page{};
        std::optional<std::size_t> first;
        for(auto& candidate:staticPages)if((first=candidate->blocks.Allocate(blocks))){page=candidate.get();break;}
        if(!page && !staticPressure && staticPages.size()<staticPageLimit && staticBytes<staticByteLimit){
            const auto requested=std::max(staticPageBytes,((required+staticPageBytes-1)/staticPageBytes)*staticPageBytes);
            if(requested<=staticByteLimit-staticBytes){
                auto pending=std::make_unique<StaticPage>(static_cast<std::size_t>(requested/staticBlockBytes));
                auto storage=UploadStatic(nullptr,requested,VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_INDEX_BUFFER_BIT|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,staticByteLimit-staticBytes);
                if(storage){
                    pending->storage=*storage;
                    try{staticPages.push_back(std::move(pending));}catch(...){DestroyBuffer(*storage);throw;}
                    page=staticPages.back().get();
                    staticBytes+=storage->allocationBytes;
                    first=page->blocks.Allocate(blocks);
                }
            }
        }
        if(!page || !first){staticPressure=true;return nullptr;}
        const auto base=VkDeviceSize(*first)*staticBlockBytes;
        try{
            // Whole-allocation flushes must not overlap a GPU reader.
            if(!page->storage.coherent && host.queuedShadowPasses())host.WaitFrameSubmission();
            auto* destination=static_cast<std::byte*>(page->storage.mapped)+base;
            std::memcpy(destination,mesh.vertices.data(),static_cast<std::size_t>(vb));
            std::memcpy(destination+indexOffset,mesh.indices.data(),static_cast<std::size_t>(ib));
            if(!page->storage.coherent)FlushHostMemory(host.device(),page->storage.memory);
            staticTrimSchedule.Added(lease,prepared,staticFrame);
            auto [it,inserted]=staticBuffers.try_emplace(key);
            if(!inserted)throw std::logic_error("duplicate static atomic cache key");
            auto& entry=it->second;
            entry.lease=lease;entry.page=page;entry.firstBlock=*first;entry.blockCount=blocks;
            entry.lastFrame=staticFrame;entry.prepared=prepared;
            entry.vertices.buffer=entry.indices.buffer=page->storage.buffer;
            entry.vertices.offset=base;entry.indices.offset=base+indexOffset;
            return &entry;
        }catch(...){page->blocks.Free(*first,blocks);throw;}
    }
#endif
    VkResult Module(std::span<const std::uint32_t> words,VkShaderModule& module){
        VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        info.codeSize=words.size_bytes();info.pCode=words.data();
        return vkCreateShaderModule(host.device(),&info,nullptr,&module);
    }
    void PrepareModules(){
        if(!vertexModule){
            const auto code=particleInstances?std::span<const std::uint32_t>(particleCode):std::span<const std::uint32_t>(vertex);
            Check(Module(code,vertexModule),"create atomic vertex module");
            std::vector<std::uint32_t>().swap(vertex);
        }
        if(!fragmentModule){
            Check(Module(fragment,fragmentModule),"create atomic fragment module");
            std::vector<std::uint32_t>().swap(fragment);
        }
    }
};
AtomicRaster::AtomicRaster(Host& h,portable::RenderDevice& d,const std::filesystem::path& v,const std::filesystem::path& f,
        bool ui,const portable::EffectRenderState* effect,bool particleInstances,PFN_vkCreateGraphicsPipelines create)
    :impl_(std::make_unique<Impl>(h,d,v,f,ui,effect,particleInstances,create)){
    if(!create)throw std::invalid_argument("missing graphics pipeline creation function");
    if(particleInstances && (!effect || ui))throw std::invalid_argument("particle raster requires effect state");
    if(particleInstances)impl_->particleBatch.batches.push_back({0,4,{1,1,1,1},nullptr});
}
AtomicRaster::~AtomicRaster()=default;
std::size_t AtomicRaster::PipelineCacheSize() const noexcept{return impl_->pipelines.size();}
void AtomicRaster::SetProfiling(bool enabled){if(!impl_->renderDevice.resourceChangesAllowed())throw std::logic_error("atomic profiling requires idle device");impl_->profiling=enabled;impl_->metrics={};}
AtomicRasterMetrics AtomicRaster::Metrics()const noexcept{return impl_->metrics;}
void AtomicRaster::PrepareShaders() {
    auto& s=*impl_;
    if(!s.renderDevice.resourceChangesAllowed())throw std::logic_error("Vulkan shader lease requires an idle device");
    s.PrepareModules();
}
#ifdef __SWITCH__
void AtomicRaster::BeginStaticPreparation(){
    auto& s=*impl_;
    if(!s.renderDevice.resourceChangesAllowed())throw std::logic_error("static scene preparation requires an idle frame");
    s.host.WaitFrameSubmission();
    s.TrimStatic();
}
bool AtomicRaster::PrimeStaticMesh(const AtomicMesh& mesh,const void* key,const std::shared_ptr<void>& lease){
    auto& s=*impl_;
    if(!s.renderDevice.resourceChangesAllowed() || !key || !lease || mesh.vertices.empty() || mesh.indices.empty())
        throw std::invalid_argument("invalid static scene mesh preparation");
    if(auto it=s.staticBuffers.find(key);it!=s.staticBuffers.end()){
        if(it->second.lease.lock()!=lease)return false;
        it->second.prepared=true;
        return true;
    }
    return s.CacheStatic(mesh,key,lease,true)!=nullptr;
}
#endif
void AtomicRaster::Begin() {
    auto& s=*impl_;s.metrics={};ProfileScope timer(s.profiling?&s.metrics.beginMs:nullptr);const auto pass=ActiveRenderPass(s.renderDevice);
    s.activeFrame=&s.frameResources.at(s.host.frameSlot());
#if defined(__SWITCH__) || defined(__ANDROID__)
    // BeginFrame or BeginOffscreen already completed this slot's prior GPU use.
    s.TrimStatic();
#else
    if(!s.host.queuedShadowPasses() || !s.staticBuffers.empty())s.host.WaitFrameSubmission();
    for(auto it=s.staticBuffers.begin();it!=s.staticBuffers.end();)if(it->second.lease.expired()){s.DestroyBuffer(it->second.vertices);s.DestroyBuffer(it->second.indices);it=s.staticBuffers.erase(it);}else ++it;
#endif
    auto& frame=s.Frame();
    if(frame.descriptorPool)Check(vkResetDescriptorPool(s.host.device(),frame.descriptorPool,0),"reset texture descriptor pool");
    s.ClearFrame(frame);
    s.activeSet=nullptr;
    s.TrimTextureCache();++s.textureFrame;
    VkDescriptorSetLayoutBinding textureBinding{};textureBinding.binding=0;textureBinding.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    textureBinding.descriptorCount=1;textureBinding.stageFlags=VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo descriptorLayout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};descriptorLayout.bindingCount=1;descriptorLayout.pBindings=&textureBinding;
    if(!s.textureLayout)Check(vkCreateDescriptorSetLayout(s.host.device(),&descriptorLayout,nullptr,&s.textureLayout),"create texture descriptor layout");
    const VkDescriptorSetLayoutBinding paletteBinding{0,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_VERTEX_BIT,nullptr};
    descriptorLayout.pBindings=&paletteBinding;
    if(!s.paletteLayout)Check(vkCreateDescriptorSetLayout(s.host.device(),&descriptorLayout,nullptr,&s.paletteLayout),"create skin palette layout");
    const VkDescriptorPoolSize poolSizes[]={{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,4096},{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,4096}};
    VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool.maxSets=8192;pool.poolSizeCount=2;pool.pPoolSizes=poolSizes;
    if(!frame.descriptorPool)Check(vkCreateDescriptorPool(s.host.device(),&pool,nullptr,&frame.descriptorPool),"create texture descriptor pool");
#if defined(__SWITCH__) || defined(__ANDROID__)
    if(!s.persistentDescriptorPool && !s.persistentPoolUnavailable){
        pool.maxSets=Impl::persistentLimit;pool.poolSizeCount=1;pool.flags=0;
        VkDescriptorPool persistent{};
        const auto result=vkCreateDescriptorPool(s.host.device(),&pool,nullptr,&persistent);
        if(result==VK_ERROR_OUT_OF_DEVICE_MEMORY || result==VK_ERROR_OUT_OF_HOST_MEMORY)s.persistentPoolUnavailable=true;
        else{Check(result,"create persistent texture descriptor pool");s.persistentDescriptorPool=persistent;}
    }
#endif
    VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,kAtomicPushConstantBytes};
    VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};layout.pushConstantRangeCount=1;layout.pPushConstantRanges=&range;
    // Set 2 remains reserved for the optional material study.
    const VkDescriptorSetLayout layouts[]{s.textureLayout,s.textureLayout,s.textureLayout,s.paletteLayout};
    layout.setLayoutCount=4;
    layout.pSetLayouts=layouts;
    if(!s.layout)Check(vkCreatePipelineLayout(s.host.device(),&layout,nullptr,&s.layout),"create atomic pipeline layout");
    const auto samples=ActiveSampleCount(s.renderDevice);
    const Impl::PipelineKey key{pass,IsShadowMaskPass(s.renderDevice)};
    if(const auto found=s.pipelines.find(key);found!=s.pipelines.end()){s.activeSet=found->second.get();return;}
    s.PrepareModules();
    auto [created,inserted]=s.pipelines.try_emplace(key,std::make_unique<Impl::PipelineSet>());
    if(!inserted)throw std::logic_error("duplicate Vulkan pipeline cache key");
    auto& p=*created->second;
    p.shadow=key.second;
    try {s.BuildPipelines(p,pass,samples,0);}
    catch(...){s.DestroyPipelines(p);s.pipelines.erase(created);throw;}
    s.activeSet=&p;
}

// Only compilation failures of the specialized skin path are recoverable.
// Keep earlier pipelines alive: submitted frames can still reference them.
bool AtomicRaster::Impl::PrepareSkin(const AtomicMesh& mesh){
    if(skinUnavailable)return false;
    auto& p=*activeSet;
    const auto missing=Variants::SkinMask(mesh,p.shadow)&~p.readySkinMask;
    if(!missing)return true;
    if(!skinModule){
        VkShaderModule module{};
        const auto result=Module(skinCode,module);
        if(SkinCompilerFailure(result)){
            std::fprintf(stderr,"Vulkan: skin module rejected (%d); using CPU skinning\n",int(result));
            skinUnavailable=true;
            return false;
        }
        Check(result,"create skin vertex module");
        skinModule=module;
    }
    BuildPipelines(p,ActiveRenderPass(renderDevice),ActiveSampleCount(renderDevice),missing);
    return !skinUnavailable;
}
void AtomicRaster::Impl::BuildPipelines(PipelineSet& p,VkRenderPass pass,VkSampleCountFlagBits samples,unsigned skinMask){
    auto& s=*this;
    const bool skin=skinMask!=0;
    VkPipelineShaderStageCreateInfo shaders[2]{};
    shaders[0].sType=shaders[1].sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    shaders[0].stage=VK_SHADER_STAGE_VERTEX_BIT;shaders[0].module=skin?s.skinModule:s.vertexModule;shaders[0].pName="main";
    shaders[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT;shaders[1].module=s.fragmentModule;shaders[1].pName="main";
    const VkBool32 shadowInvert=p.shadow?VK_TRUE:VK_FALSE;
    const VkSpecializationMapEntry shadowEntry{0,0,sizeof(shadowInvert)};
    const VkSpecializationInfo shadowSpecialization{1,&shadowEntry,sizeof(shadowInvert),&shadowInvert};
    shaders[1].pSpecializationInfo=&shadowSpecialization;
    VkVertexInputBindingDescription binding{0,sizeof(AtomicVertex),VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attributes[]={{0,0,VK_FORMAT_R32G32B32_SFLOAT,offsetof(AtomicVertex,position)},
        {1,0,VK_FORMAT_R32G32_SFLOAT,offsetof(AtomicVertex,uv)},{2,0,VK_FORMAT_R32G32B32A32_SFLOAT,offsetof(AtomicVertex,color)},
        {3,0,skin?VK_FORMAT_R32G32_UINT:VK_FORMAT_R32G32_SFLOAT,offsetof(AtomicVertex,lightUv)},
        {4,0,VK_FORMAT_R32G32B32A32_SFLOAT,offsetof(AtomicVertex,environmentColor)}};
    VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};input.vertexBindingDescriptionCount=1;input.pVertexBindingDescriptions=&binding;
    input.vertexAttributeDescriptionCount=5;input.pVertexAttributeDescriptions=attributes;
    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};assembly.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    if(s.particleInstances){
        using Sprite=portable::ParticleInstance;
        binding={0,sizeof(Sprite),VK_VERTEX_INPUT_RATE_INSTANCE};
        attributes[0]={0,0,VK_FORMAT_R32G32B32_SFLOAT,offsetof(Sprite,center)};
        attributes[1]={1,0,VK_FORMAT_R32G32B32_SFLOAT,offsetof(Sprite,halfRight)};
        attributes[2]={2,0,VK_FORMAT_R8G8B8A8_UNORM,offsetof(Sprite,color)};
        attributes[3]={3,0,VK_FORMAT_R32G32B32_SFLOAT,offsetof(Sprite,halfUp)};
        attributes[4]={4,0,VK_FORMAT_R32G32B32A32_SFLOAT,offsetof(Sprite,uv)};
        assembly.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    }
    VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};viewport.viewportCount=1;viewport.scissorCount=1;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};raster.polygonMode=VK_POLYGON_MODE_FILL;raster.cullMode=VK_CULL_MODE_NONE;raster.lineWidth=1;
    if (s.effect && s.effect->cull != portable::EffectCullMode::none) {
        // RW names the winding to discard. With Vulkan back-face culling
        // the opposite winding must be front-facing (notably glow quads).
        raster.cullMode = VK_CULL_MODE_BACK_BIT;
        raster.frontFace = s.effect->cull == portable::EffectCullMode::clockwise
            ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE;
    }
    VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};multisample.rasterizationSamples=samples;
    VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    const bool shadowMask=p.shadow;
    depth.depthTestEnable=s.effect?s.effect->depth_test:(!s.ui&&!shadowMask); depth.depthWriteEnable=s.effect?s.effect->depth_write:(!s.ui&&!shadowMask); depth.depthCompareOp=VK_COMPARE_OP_LESS_OR_EQUAL;
    VkPipelineColorBlendAttachmentState attachment{};attachment.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    if(!shadowMask)attachment.colorWriteMask|=VK_COLOR_COMPONENT_A_BIT;
    attachment.blendEnable=VK_TRUE;attachment.srcColorBlendFactor=s.ui?VK_BLEND_FACTOR_ONE:VK_BLEND_FACTOR_SRC_ALPHA;attachment.dstColorBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    attachment.colorBlendOp=VK_BLEND_OP_ADD;attachment.srcAlphaBlendFactor=VK_BLEND_FACTOR_ONE;attachment.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;attachment.alphaBlendOp=VK_BLEND_OP_ADD;
    if(s.effect){
        const auto factor=[](portable::EffectBlendFactor f){switch(f){
            case portable::EffectBlendFactor::zero:return VK_BLEND_FACTOR_ZERO;case portable::EffectBlendFactor::one:return VK_BLEND_FACTOR_ONE;
            case portable::EffectBlendFactor::source_color:return VK_BLEND_FACTOR_SRC_COLOR;case portable::EffectBlendFactor::inverse_source_color:return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
            case portable::EffectBlendFactor::source_alpha:return VK_BLEND_FACTOR_SRC_ALPHA;case portable::EffectBlendFactor::inverse_source_alpha:return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            case portable::EffectBlendFactor::destination_color:return VK_BLEND_FACTOR_DST_COLOR;case portable::EffectBlendFactor::inverse_destination_color:return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
            case portable::EffectBlendFactor::destination_alpha:return VK_BLEND_FACTOR_DST_ALPHA;case portable::EffectBlendFactor::inverse_destination_alpha:return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;}
            throw std::invalid_argument("unknown Vulkan effect blend factor");};
        attachment.blendEnable=s.effect->blend;attachment.srcColorBlendFactor=factor(s.effect->source);attachment.dstColorBlendFactor=factor(s.effect->destination);
        attachment.srcAlphaBlendFactor=attachment.srcColorBlendFactor;attachment.dstAlphaBlendFactor=attachment.dstColorBlendFactor;
    }
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};blend.attachmentCount=1;blend.pAttachments=&attachment;
    const VkDynamicState dynamicValues[]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};dynamic.dynamicStateCount=2;dynamic.pDynamicStates=dynamicValues;
    VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};info.stageCount=2;info.pStages=shaders;info.pVertexInputState=&input;
    info.pInputAssemblyState=&assembly;info.pViewportState=&viewport;info.pRasterizationState=&raster;info.pMultisampleState=&multisample;
    info.pColorBlendState=&blend;info.pDepthStencilState=&depth;info.pDynamicState=&dynamic;info.layout=s.layout;info.renderPass=pass;
    const auto createPipeline=[&](VkPipeline& output,const char* name){
        const auto attempt=CreateAtomicPipeline(info,[&](const VkGraphicsPipelineCreateInfo& request){
            return s.createPipelines(s.host.device(),VK_NULL_HANDLE,1,&request,nullptr,&output);
        });
        if(attempt.result==VK_SUCCESS)return;
        const auto formats=ActiveAttachmentFormats(s.renderDevice);
        VkPhysicalDeviceProperties gpu{};
        vkGetPhysicalDeviceProperties(s.host.physicalDevice(),&gpu);
        VkFormatProperties vertex{};
        vkGetPhysicalDeviceFormatProperties(s.host.physicalDevice(),attributes[3].format,&vertex);
        const char* kind=skin?"skin":s.particleInstances?"particle":s.effect?"effect":s.ui?"ui":"world";
        const auto message=std::string(name)+": "+std::to_string(attempt.result)
            +(attempt.retried?" first=-13 retry=no-opt":"")+" kind="+kind
            +" shadow="+std::to_string(shadowMask)
            +" offscreen="+std::to_string(SelectedRenderTarget(s.renderDevice)!=nullptr)
            +" formats="+std::to_string(formats[0])+","+std::to_string(formats[1])
            +" samples="+std::to_string(samples)+" loc3="+std::to_string(attributes[3].format)
            +" vertexOK="+std::to_string(bool(vertex.bufferFeatures&VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT))
            +" blend="+std::to_string(attachment.blendEnable)+","+std::to_string(attachment.srcColorBlendFactor)
            +","+std::to_string(attachment.dstColorBlendFactor)+" cull="+std::to_string(raster.cullMode)
            +" depth="+std::to_string(depth.depthTestEnable)+","+std::to_string(depth.depthWriteEnable)
            +" driver="+std::to_string(gpu.driverVersion)+" frame="+std::to_string(s.renderDevice.info().framesBegun);
        if(skin && SkinCompilerFailure(attempt.result)){
            std::fprintf(stderr,"Vulkan: %s; using CPU skinning\n",message.c_str());
            s.skinUnavailable=true;
            return;
        }
        throw std::runtime_error(message);
    };
    if(!skin){
        createPipeline(p.ordinary.handles[Variants::Index(Variants::blend,0)],"create atomic graphics pipeline");
        if(s.particleInstances)return;
        attachment.blendEnable=VK_FALSE;
        createPipeline(p.ordinary.handles[Variants::Index(Variants::opaque,0)],"create opaque atomic graphics pipeline");
        if(s.ui || s.effect)return;
    }
    raster.frontFace=VK_FRONT_FACE_COUNTER_CLOCKWISE;
    const auto normalDepthWrite=depth.depthWriteEnable;
    for(unsigned mode=0;mode<3;++mode){
        raster.cullMode=mode==0?VK_CULL_MODE_NONE:mode==1?VK_CULL_MODE_BACK_BIT:VK_CULL_MODE_FRONT_BIT;
        for(auto type:{Variants::blend,Variants::opaque,Variants::environment,Variants::readOnlyOpaque,Variants::fringe}){
            const auto index=Variants::Index(type,mode);
            const auto bit=1u<<index;
            if(skin && !(skinMask&bit))continue;
            auto& pipeline=(skin?p.skin:p.ordinary).handles[index];
            if(pipeline)continue;
            const bool environment=type==Variants::environment;
            const bool readOnly=type==Variants::readOnlyOpaque || type==Variants::fringe;
            depth.depthWriteEnable=readOnly?VK_FALSE:normalDepthWrite;
            attachment.blendEnable=type!=Variants::opaque && type!=Variants::readOnlyOpaque;
            attachment.srcColorBlendFactor=environment?VK_BLEND_FACTOR_ONE:VK_BLEND_FACTOR_SRC_ALPHA;
            createPipeline(pipeline,skin?"create skin graphics pipeline":environment?"create environment atomic graphics pipeline":
                readOnly?"create read-only depth atomic graphics pipeline":"create culled atomic graphics pipeline");
            if(s.skinUnavailable && skin)return;
            if(skin)p.readySkinMask|=bit;
        }
    }
}
void AtomicRaster::Draw(const AtomicMesh& mesh,const std::array<float,16>& matrix,const VkRect2D* requestedScissor) {
    Record(mesh,matrix,requestedScissor,VK_NULL_HANDLE);
}
void AtomicRaster::DrawParticles(std::span<const portable::ParticleInstance> particles,rw::Texture* texture,const std::array<float,16>& matrix){
    if(particles.empty())return;
    if(!impl_->particleInstances)throw std::logic_error("expected an instanced particle raster");
    auto& mesh=impl_->particleBatch;
    mesh.batches.front().texture=texture;
    Record(mesh,matrix,nullptr,VK_NULL_HANDLE,nullptr,{},particles);
}
void AtomicRaster::DrawStatic(const AtomicMesh& mesh,const std::array<float,16>& matrix,const void* key,std::weak_ptr<void> lease){
    if(!key || lease.expired())throw std::invalid_argument("static BSP cache requires live owner");
    Record(mesh,matrix,nullptr,VK_NULL_HANDLE,key,std::move(lease));
}
void AtomicRaster::DrawWithRenderTexture(const AtomicMesh& mesh,const std::array<float,16>& matrix,const VulkanRenderTexture& texture) {
    if(!impl_->activeSet || !IsFrameActive(impl_->renderDevice))throw std::logic_error("sampled render texture requires an active atomic raster");
    Record(mesh,matrix,nullptr,impl_->BindRenderTexture(texture));
}
void AtomicRaster::DrawSkinRanges(const AtomicMesh& mesh,std::span<const SkinTransform> transforms,std::span<const std::array<float,4>> rows){
    if(rows.size()%3 || rows.size()>3u*65536u)throw std::invalid_argument("invalid GPU skin palette");
    if(transforms.empty() || transforms.front().firstBatch!=0)throw std::invalid_argument("missing initial skin transform");
    for(std::size_t i=1;i<transforms.size();++i)
        if(transforms[i].firstBatch<=transforms[i-1].firstBatch || transforms[i].firstBatch>=mesh.batches.size())
            throw std::invalid_argument("invalid skin transform boundary");
    Record(mesh,transforms.front().mvp,nullptr,VK_NULL_HANDLE,nullptr,{},{},transforms,rows);
}
void AtomicRaster::Record(const AtomicMesh& mesh,const std::array<float,16>& initialMatrix,const VkRect2D* requestedScissor,VkDescriptorSet imageSet,const void* staticKey,std::weak_ptr<void> lease,std::span<const portable::ParticleInstance> particles,std::span<const SkinTransform> transforms,std::span<const std::array<float,4>> rows) {
    const bool skinRanges=!transforms.empty();
    auto& s=*impl_;if(!s.activeSet || !s.host.commandBuffer())throw std::logic_error("atomic raster requires an active frame");
    ProfileScope timer(s.profiling?&s.metrics.recordMs:nullptr);if(s.profiling)++s.metrics.drawCalls;
    if(s.particleInstances != (!particles.empty()))throw std::logic_error("atomic input layout mismatch");
    if(!s.particleInstances && (mesh.vertices.empty() || mesh.indices.empty()))throw std::invalid_argument("atomic raster has no triangles");
    Buffer vertices{},indices{};
    constexpr auto vertexUsage=VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    // Resolve all variants before recording any part of the run. A failed
    // second pass must never replay an already submitted first pass.
    const bool gpuSkin=!rows.empty() && s.PrepareSkin(mesh);
    const bool cpuSkin=!rows.empty() && !gpuSkin;
    if(cpuSkin)BuildCpuSkinVertices(mesh.vertices,rows,s.cpuSkin);
    if(s.profiling && !rows.empty())
        (gpuSkin?s.metrics.gpuSkinVertices:s.metrics.cpuSkinVertices)+=mesh.vertices.size();
    const auto transient=[&]{
        const auto tail=gpuSkin?SkinVertexTailBytes(mesh.vertices.size()):0;
        const auto& data=cpuSkin?s.cpuSkin:mesh.vertices;
        vertices=s.Upload(data.data(),data.size()*sizeof(AtomicVertex),vertexUsage,tail);
        indices=s.Upload(mesh.indices.data(),mesh.indices.size()*sizeof(std::uint32_t),VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    };
    if(s.particleInstances){
        vertices=s.Upload(particles.data(),particles.size_bytes(),vertexUsage);
    }else if(staticKey && !s.lowMemory){
        auto found=s.staticBuffers.find(staticKey);
        if(found!=s.staticBuffers.end() && found->second.lease.lock()!=lease.lock()){
            // A previous owner may still be referenced by this recording.
            transient();
        }else if(found!=s.staticBuffers.end()){
#if defined(__SWITCH__) || defined(__ANDROID__)
            found->second.lastFrame=s.staticFrame;
#endif
            vertices=found->second.vertices;indices=found->second.indices;
        }else{
#if defined(__SWITCH__) || defined(__ANDROID__)
#ifdef __SWITCH__
            // A new range may use the same mapped page as the other scene slot.
            s.host.WaitFrameSubmission();
#endif
            if(const auto* entry=s.CacheStatic(mesh,staticKey,lease,false)){
                vertices=entry->vertices;indices=entry->indices;
            }else{
                if(s.profiling)++s.metrics.staticBufferFallbacks;
                transient();
            }
#else
            auto [it,created]=s.staticBuffers.try_emplace(staticKey);
            if(!created)throw std::logic_error("duplicate static atomic cache key");
            it->second.lease=lease;
            try{it->second.vertices=*s.UploadStatic(mesh.vertices.data(),mesh.vertices.size()*sizeof(AtomicVertex),vertexUsage);
                it->second.indices=*s.UploadStatic(mesh.indices.data(),mesh.indices.size()*sizeof(std::uint32_t),VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
            }catch(...){s.DestroyBuffer(it->second.vertices);s.DestroyBuffer(it->second.indices);s.staticBuffers.erase(it);throw;}
            vertices=it->second.vertices;indices=it->second.indices;
#endif
        }
    }else transient();
#if defined(__SWITCH__) || defined(__ANDROID__)
    if(s.profiling){s.metrics.staticBufferEntries=s.staticBuffers.size();s.metrics.staticBufferBytes=s.staticBytes;s.metrics.staticBufferEntryLimit=s.staticBufferEntryLimit;s.metrics.staticBufferPages=s.staticPages.size();}
#endif
    auto& p=*s.activeSet;auto command=s.host.commandBuffer();
    const bool caching=activeBspScope!=0 && !s.ui && !s.effect;
    auto* stream=RecordingStream(caching && !s.particleInstances,command);
    if(stream){
        auto& packet=stream->Current();
        packet.changes=SceneCommand::buffers;
        packet.vertex=vertices.buffer;packet.vertexOffset=vertices.offset;
        packet.index=indices.buffer;packet.indexOffset=indices.offset;
    }else{
        vkCmdBindVertexBuffers(command,0,1,&vertices.buffer,&vertices.offset);
        if(!s.particleInstances)vkCmdBindIndexBuffer(command,indices.buffer,indices.offset,VK_INDEX_TYPE_UINT32);
    }
    const auto area=ActiveViewport(s.renderDevice);VkViewport viewport{static_cast<float>(area.offset.x),static_cast<float>(area.offset.y),
        static_cast<float>(area.extent.width),static_cast<float>(area.extent.height),0,1};
    VkRect2D scissor=requestedScissor?*requestedScissor:area;
    if(caching && (s.state.scope!=activeBspScope || s.state.command!=command)){s.state={};s.state.scope=activeBspScope;s.state.command=command;}
    const auto sameRect=[](const VkRect2D& a,const VkRect2D& b){return a.offset.x==b.offset.x && a.offset.y==b.offset.y && a.extent.width==b.extent.width && a.extent.height==b.extent.height;};
    const auto countState=[&](bool skipped){if(s.profiling){if(skipped)++s.metrics.stateBindingsAvoided;else ++s.metrics.stateBindings;}};
    if(gpuSkin){
        const auto palette=s.Palette(rows);
        if(stream){stream->Current().changes|=SceneCommand::skin;stream->Current().palette=palette;}
        else vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,s.layout,3,1,&palette,0,nullptr);
        countState(false);
    }
    if(!caching || !s.state.viewportSet || !sameRect(s.state.viewport,area)){
        if(stream){stream->Current().changes|=SceneCommand::view;stream->Current().viewport=viewport;}
        else vkCmdSetViewport(command,0,1,&viewport);
        if(caching){s.state.viewport=area;s.state.viewportSet=true;}countState(false);
    }else countState(true);
    if(!caching || !s.state.scissorSet || !sameRect(s.state.scissor,scissor)){
        if(stream){stream->Current().changes|=SceneCommand::clip;stream->Current().scissor=scissor;}
        else vkCmdSetScissor(command,0,1,&scissor);
        if(caching){s.state.scissor=scissor;s.state.scissorSet=true;}countState(false);
    }else countState(true);
    struct Constants {std::array<float,16> mvp;std::array<float,4> material;float alphaCutoff;float sky;
        float fogStart,fogEnd,fogDensity,fogFactor,fogR,fogG,fogB;std::int32_t fogMode,hasLightmap,environmentMode;};
    static_assert(sizeof(Constants)==kAtomicPushConstantBytes && offsetof(Constants,environmentMode)==124);
    const auto fog=s.renderDevice.sceneFogState();
    int fogMode=(!s.ui && !IsShadowMaskPass(s.renderDevice) && fog.enabled)?static_cast<int>(fog.mode):0;
    if(fogMode && CurrentCameraPerspective(s.renderDevice))fogMode+=8;
    std::size_t transform=0;
    for(std::size_t part=0;part<mesh.batches.size();++part){
        if(transform+1<transforms.size() && transforms[transform+1].firstBatch==part)++transform;
        const auto& matrix=skinRanges?transforms[transform].mvp:initialMatrix;
        const auto end=transform+1<transforms.size()?transforms[transform+1].firstBatch:mesh.batches.size();
        const auto& batch=mesh.batches[part];
        // DFF selection preserves material indices by zeroing sibling meshes.
        // Those slots have no primitives; do not bind their textures or pipelines.
        if(!batch.indexCount)continue;
        if(batch.culling<0 || batch.culling>2)throw std::invalid_argument("invalid atomic culling state");
        bool hasCutout=false;
        auto* baseTexture=batch.texture;
#ifdef PAL4_VULKAN_MATERIAL_STUDY
        auto* study=MaterialStudy::Current();
        rw::Texture* detail=nullptr;
        if(study && !imageSet && !batch.environment && !batch.sky && !s.ui && !s.effect){
            const auto layer=study->Select(batch.texture);
            baseTexture=layer.base;
            detail=layer.detail;
        }
#endif
        Impl::CachedTexture* cached=nullptr;
        const auto texture=imageSet?imageSet:s.UploadTexture(baseTexture,&hasCutout,&cached);
        const VkDescriptorSet textures[]{texture,s.UploadTexture(batch.environment?batch.environmentTexture:batch.lightTexture)};
        if(!caching || s.state.layout!=s.layout || s.state.descriptors[0]!=textures[0] || s.state.descriptors[1]!=textures[1]){
            if(stream){stream->Current().changes|=SceneCommand::images;std::copy_n(textures,2,stream->Current().textures);}
            else vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,s.layout,0,2,textures,0,nullptr);
            if(caching){s.state.layout=s.layout;s.state.descriptors[0]=textures[0];s.state.descriptors[1]=textures[1];}countState(false);
        }else countState(true);
#ifdef PAL4_VULKAN_MATERIAL_STUDY
        if(study){
            const auto surface=detail?s.UploadTexture(detail):texture;
            vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,s.layout,2,1,&surface,0,nullptr);
            if(detail)++study->matched;
        }
#endif
        // Low coverage contributes colour, but must not occlude later foliage
        // or additive particles. Keep the two alpha intervals disjoint.
        const bool split=hasCutout && Variants::MaySplit(batch,p.shadow);
        const SkinOpaqueTiles* opaque=nullptr;
        if(split && skinRanges && cached && !batch.lightTexture && ActiveSampleCount(s.renderDevice)==VK_SAMPLE_COUNT_1_BIT &&
           baseTexture->getAddressU()==rw::Texture::WRAP && baseTexture->getAddressV()==rw::Texture::WRAP){
            if(!cached->opaqueTiles){
                const auto* raster=baseTexture->raster;
                cached->opaqueTiles.emplace().Build(raster->pixels,raster->width,raster->height,raster->stride);
            }
            opaque=&*cached->opaqueTiles;
        }
        bool fringeNeeded=split && !(opaque && opaque->Covers(mesh,batch));
        auto indexCount=batch.indexCount;
        // Keep solid A, fringe A, solid B, fringe B wherever the two parts
        // could overlap. Non-overlapping pairs can share both passes.
        if(skinRanges && !batch.environment && !batch.lightTexture){
            SkinCutoutGroup coverage;
            bool seeded=false;
            while(part+1<end){
                const auto& next=mesh.batches[part+1];
                if(!AdjacentSkinMaterial(mesh.batches[part],next))break;
                if(fringeNeeded){
                    const float dx=2.f/viewport.width,dy=2.f/viewport.height;
                    if(!seeded && !coverage.Add(mesh,mesh.batches[part],matrix,dx,dy,rows))break;
                    seeded=true;
                    if(!coverage.Add(mesh,next,matrix,dx,dy,rows))break;
                }
                else if(split)fringeNeeded=!(opaque && opaque->Covers(mesh,next));
                indexCount+=next.indexCount;++part;
            }
        }
        const auto draw=[&](float cutoff,bool fringe){
            const auto selected=(gpuSkin?p.skin:p.ordinary).handles[Variants::Index(batch,fringe)];
            if(!selected)throw std::logic_error("culling is unavailable for this atomic renderer");
            if(!caching || s.state.pipeline!=selected){
                if(stream){stream->Current().changes|=SceneCommand::shader;stream->Current().pipeline=selected;}
                else vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,selected);
                if(caching)s.state.pipeline=selected;countState(false);
            }else countState(true);
            Constants constants{matrix,batch.color,cutoff,batch.sky?1.f:(fringe?-1.f:0.f),
                std::bit_cast<float>(fog.parameters[0]),std::bit_cast<float>(fog.parameters[1]),
                std::bit_cast<float>(fog.parameters[2]),std::bit_cast<float>(fog.parameters[3]),
                fog.color[0]/255.f,fog.color[1]/255.f,fog.color[2]/255.f,fogMode,batch.lightTexture?1:0,
                batch.environment?(batch.environmentFramebufferAlpha?2:1):0};
#ifdef PAL4_VULKAN_MATERIAL_STUDY
            if(detail){
                // Isolated static study only. Its shader uses the otherwise unused
                // fog range for view ray reconstruction; stay within 128 bytes.
                constants.fogStart=study->tangent[0];constants.fogEnd=study->tangent[1];
                constants.fogDensity=2.f/float(area.extent.width);constants.fogFactor=2.f/float(area.extent.height);
                constants.fogR=study->sunView[0];constants.fogG=study->sunView[1];constants.fogB=study->sunView[2];
                constants.fogMode=study->mode==MaterialStudy::Mode::flat?-1:-2;
            }
#endif
            if(!caching || !s.state.constantsSet || s.state.layout!=s.layout || std::memcmp(s.state.constants.data(),&constants,sizeof(constants))!=0){
                if(stream){stream->Current().changes|=SceneCommand::constants;std::memcpy(stream->Current().push.data(),&constants,sizeof(constants));}
                else vkCmdPushConstants(command,s.layout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(constants),&constants);
                if(caching){std::memcpy(s.state.constants.data(),&constants,sizeof(constants));s.state.constantsSet=true;}countState(false);
            }else countState(true);
            if(s.particleInstances)vkCmdDraw(command,4,static_cast<std::uint32_t>(particles.size()),0,0);
            else{
                if(stream)stream->Commit(s.layout,indexCount,batch.firstIndex);
                else vkCmdDrawIndexed(command,indexCount,1,batch.firstIndex,0,0);
                if(s.profiling)++s.metrics.indexedDraws;
            }

        };
        if(split){
            draw(.5f,false);
            if(fringeNeeded)draw(.5f,true);
        }else draw(batch.alphaCutoff,false);
    }
    if(stream && stream->Current().changes)stream->Commit(s.layout);
}
}
