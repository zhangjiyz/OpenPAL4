#include "../../render/vulkan/atomic_submission.h"
#include "../../render/vulkan/atomic_pipeline_retry.h"
#include "skin_cpu_fallback_test.h"
#include "../../render/vulkan/native_skin_template.h"
#include "../../render/vulkan/skin_vertex_upload.h"
#include "../../render/vulkan/librw_vulkan_device.h"
#include "../../render/vulkan/sdl_vulkan_host.h"
#include "../../render/vulkan/sdl_vulkan_surface.h"
#include "../../render/vulkan/vulkan_render_device.h"
#include "../../render/vulkan/vulkan_render_texture.h"
#include "core/characters/actor_renderer.h"
#include "core/scene/scene.h"
#include "core/effects/portable_shadow_light.h"
#include <bit>
#include <cstring>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

using namespace pal4::vulkan;
namespace {
void Check(bool ok, const char* message) { if(!ok) throw std::runtime_error(message); }
void CheckPipelineRetry(){
    VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    info.flags=VK_PIPELINE_CREATE_ALLOW_DERIVATIVES_BIT;
    const auto original=info.flags;
    for(auto first:{VK_SUCCESS,VK_ERROR_DEVICE_LOST,VK_ERROR_OUT_OF_DEVICE_MEMORY,VK_ERROR_OUT_OF_HOST_MEMORY}){
        int calls=0;
        const auto attempt=CreateAtomicPipeline(info,[&](const auto&){++calls;return first;});
        Check(calls==1 && !attempt.retried && attempt.result==first,"unexpected pipeline retry");
    }
    for(auto second:{VK_SUCCESS,VK_ERROR_UNKNOWN,VK_ERROR_DEVICE_LOST}){
        int calls=0;
        const auto attempt=CreateAtomicPipeline(info,[&](const auto& request){
            const auto flags=calls?original|VK_PIPELINE_CREATE_DISABLE_OPTIMIZATION_BIT:original;
            Check(request.flags==flags,"wrong pipeline optimization flags");
            return calls++?second:VK_ERROR_UNKNOWN;
        });
        Check(calls==2 && attempt.retried && attempt.result==second && info.flags==original,
              "retry changed siblings or hid the final failure");
    }
}
void CheckSkinUploadTail(){
    // Q01/N01 has a 14-vertex skin. Simulate a reused page full of adjacent
    // nonzero data and check all four final-group sizes and the next byte.
    std::array<AtomicVertex,16> source{};
    source[0].environmentColor[0]=1.f;
    std::array<unsigned char,sizeof(source)+1> page{};
    for(std::size_t count=13;count<=16;++count){
        page.fill(0xff);
        const auto bytes=count*sizeof(AtomicVertex),tail=SkinVertexTailBytes(count);
        Check(bytes+tail==sizeof(source),"skin upload final group size");
        CopyAtomicUpload(page.data(),source.data(),bytes,tail);
        Check(!std::memcmp(page.data(),source.data(),bytes),"skin upload changed valid vertices");
        for(auto i=bytes;i<sizeof(source);++i)Check(page[i]==0,"unsafe speculative skin lane");
        Check(page.back()==0xff,"skin upload overwrote next allocation");
    }
}
void CheckTextureSnapshots() {
    pal4::portable::Texture source{1,1,{11,22,33,255}};
    using RasterOwner=std::unique_ptr<rw::Raster,void(*)(rw::Raster*)>;
    const auto destroy=[](rw::Raster* raster){raster->destroy();};
    RasterOwner a(CreateTextureRaster(source),destroy), b(CreateTextureRaster(source),destroy);
    Check(a->pixels==source.rgba.data() && b->pixels==a->pixels,"texture snapshot duplicated");
    auto* read=a->lock(0,rw::Raster::LOCKREAD);
    Check(read==source.rgba.data(),"read lock detached shared texture");
    a->unlock(0);
    const auto stamp=GetRasterTextureStamp(*a);
    Check(bool(stamp),"shared raster has no stamp");
    const auto revision=stamp->revision;
    auto* write=a->lock(0,rw::Raster::LOCKWRITE);
    Check(write && write!=source.rgba.data() && write[0]==11,"write lock did not detach");
    write[0]=44;
    a->unlock(0);
    Check(stamp->revision==revision+1 && source.rgba[0]==11,"write invalidation or source isolation failed");
    source.rgba.Edit()[0]=55;
    Check(a->pixels[0]==44 && b->pixels[0]==11,"source edit changed snapshot");
    source={};
    Check(b->pixels[0]==11,"raster lost pixels after source destruction");
}
void VkCheck(VkResult result, const char* message) { Check(result==VK_SUCCESS,message); }
struct Readback {
    Host& host; VkBuffer buffer{}; VkDeviceMemory memory{};
    explicit Readback(Host& h):host(h) {
        const auto e=host.extent(); VkBufferCreateInfo b{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        b.size=VkDeviceSize(e.width)*e.height*4; b.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VkCheck(vkCreateBuffer(host.device(),&b,nullptr,&buffer),"readback buffer");
        VkMemoryRequirements r{};vkGetBufferMemoryRequirements(host.device(),buffer,&r);
        VkPhysicalDeviceMemoryProperties p{};vkGetPhysicalDeviceMemoryProperties(host.physicalDevice(),&p);
        std::uint32_t i=0;for(;i<p.memoryTypeCount;++i)if((r.memoryTypeBits&(1u<<i)) &&
            (p.memoryTypes[i].propertyFlags&(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))==
            (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))break;
        Check(i<p.memoryTypeCount,"readback memory type");VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        a.allocationSize=r.size;a.memoryTypeIndex=i;VkCheck(vkAllocateMemory(host.device(),&a,nullptr,&memory),"readback allocation");
        VkCheck(vkBindBufferMemory(host.device(),buffer,memory,0),"readback bind");
    }
    ~Readback(){if(buffer)vkDestroyBuffer(host.device(),buffer,nullptr);if(memory)vkFreeMemory(host.device(),memory,nullptr);}
    void Record() {
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        barrier.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;barrier.oldLayout=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.image=host.currentImage();
        barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        vkCmdPipelineBarrier(host.commandBuffer(),VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
        VkBufferImageCopy copy{};copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};const auto e=host.extent();copy.imageExtent={e.width,e.height,1};
        vkCmdCopyImageToBuffer(host.commandBuffer(),host.currentImage(),VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,buffer,1,&copy);
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT;barrier.dstAccessMask=0;barrier.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;barrier.newLayout=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        vkCmdPipelineBarrier(host.commandBuffer(),VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,0,0,nullptr,0,nullptr,1,&barrier);
    }
    void CheckCenter(bool green=false) {
        void* data{};const auto e=host.extent();VkCheck(vkMapMemory(host.device(),memory,0,VK_WHOLE_SIZE,0,&data),"readback map");
        const auto* pixel=static_cast<const unsigned char*>(data)+(std::size_t(e.height/2)*e.width+e.width/2)*4;
        const bool bgra=host.format()==VK_FORMAT_B8G8R8A8_UNORM || host.format()==VK_FORMAT_B8G8R8A8_SRGB;
        const bool rgba=host.format()==VK_FORMAT_R8G8B8A8_UNORM || host.format()==VK_FORMAT_R8G8B8A8_SRGB;
        const auto redChannel=bgra?2:0;
        const bool expected=(bgra||rgba) && pixel[green?1:redChannel]>200 &&
            pixel[green?redChannel:1]<30 && pixel[bgra?0:2]<30;
        vkUnmapMemory(host.device(),memory);Check(expected,"unexpected center pixel (draw, palette or depth failed)");
    }
};
struct Triangle {
    rw::Frame* frame{};rw::Atomic* atomic{};rw::HAnimHierarchy* hierarchy{};
    Triangle(float z, rw::RGBA color, bool textured=false) {
        auto* geo=rw::Geometry::create(3,1,rw::Geometry::POSITIONS | (textured?rw::Geometry::TEXTURED:0));Check(geo,"geometry");
        geo->morphTargets[0].vertices[0]={-0.8f,-0.8f,z};geo->morphTargets[0].vertices[1]={0.8f,-0.8f,z};geo->morphTargets[0].vertices[2]={0.0f,0.8f,z};
        auto* mat=rw::Material::create();Check(mat,"material");mat->color=color;
        if(textured) {
            auto* raster=rw::Raster::create(1,1,32,rw::Raster::TEXTURE | rw::Raster::C8888);Check(raster && raster->pixels,"texture raster");
            raster->pixels[0]=255;raster->pixels[1]=0;raster->pixels[2]=0;raster->pixels[3]=255;
            auto* texture=rw::Texture::create(raster);Check(texture,"texture");mat->setTexture(texture);texture->destroy();
            for(int i=0;i<3;++i)geo->texCoords[0][i]={0.0f,0.0f};
        }
        geo->matList.appendMaterial(mat);mat->destroy();
        geo->triangles[0].v[0]=0;geo->triangles[0].v[1]=1;geo->triangles[0].v[2]=2;geo->triangles[0].matId=0;geo->unlock();
        frame=rw::Frame::create();atomic=rw::Atomic::create();Check(frame && atomic,"atomic/frame");atomic->setFrame(frame);atomic->setGeometry(geo,0);geo->destroy();
    }
    void AddSkin() {
        auto* skin=static_cast<rw::Skin*>(rwMalloc(sizeof(rw::Skin),rw::MEMDUR_EVENT | rw::ID_SKIN));Check(skin,"skin allocation");
        std::memset(skin,0,sizeof(*skin));rw::Skin::set(atomic->geometry,skin);skin->init(1,1,3);Check(skin->data,"skin data");
        skin->usedBones[0]=0;rw::Matrix inverse;inverse.setIdentity();std::memcpy(skin->inverseMatrices,&inverse,sizeof(inverse));
        for(int i=0;i<12;++i){skin->indices[i]=0;skin->weights[i]=(i%4==0)?1.0f:0.0f;}
        hierarchy=rw::HAnimHierarchy::create(1,nullptr,nullptr,rw::HAnimHierarchy::LOCALSPACEMATRICES,sizeof(rw::HAnimKeyFrame));Check(hierarchy,"skin hierarchy");
        hierarchy->matrices[0].setIdentity();hierarchy->matrices[0].pos.x=0.1f;hierarchy->matrices[0].flags=0;
        rw::Skin::setHierarchy(atomic,hierarchy);rw::Skin::setPipeline(atomic,1);
        auto* sourceUv=atomic->geometry->texCoords[0];
        sourceUv[0].u=std::bit_cast<float>(0xffffffffu);sourceUv[0].v=std::numeric_limits<float>::infinity();
        auto upload=CopyStaticAtomic(*atomic);
        Check(PrepareFiniteUvs(upload)==2 && upload.vertices[0].uv[0]==0.f && upload.vertices[0].uv[1]==0.f,
            "non-finite upload UV fallback/count");
        Check(std::bit_cast<std::uint32_t>(sourceUv[0].u)==0xffffffffu && std::isinf(sourceUv[0].v),
            "source UV bits must remain unchanged");
        sourceUv[0]={0.f,0.f};
        const auto mesh=CopySkinnedAtomic(*atomic);Check(std::abs(mesh.vertices[0].position[0]+0.7f)<1e-5f,"skin vertex transform");
        SkinRows palette;
        AtomicMesh gpu;
        skin->indices[1]=255; // garbage in a zero-weight slot is legal
        PrepareSkinAtomic(*atomic,gpu,nullptr,nullptr,&palette);
        Check(palette.size()==3 && palette[0][3]==.1f && gpu.vertices[0].position[0]==-.8f,
              "GPU skin must keep the bind position and upload the active bone once");
        skin->weights[1]=.25f;
        bool rejected=false;
        try{PrepareSkinAtomic(*atomic,gpu,nullptr,nullptr,&palette);}
        catch(const std::invalid_argument&){rejected=true;}
        Check(rejected,"GPU skin accepted a live out-of-range influence");
        skin->indices[1]=0;skin->weights[1]=0.f;
        auto* material=atomic->geometry->meshHeader->getMeshes()[0].material;rw::Matrix uv;uv.setIdentity();uv.pos.x=0.25f;uv.pos.y=0.5f;
        NativeSkinTemplate cache;
        const std::array<std::uint8_t,1> order{0};
        ScopedNativeSkin source(*atomic,cache,order);
        Check(PrepareNativeSkin(source,palette),"prime native skin template");
        const auto* initial=cache.mesh.vertices.data();
        const auto oldColor=material->color;
        material->color.red=53;hierarchy->matrices[0].pos.x=0.2f;
        Check(PrepareNativeSkin(source,palette) && cache.mesh.vertices.data()==initial &&
              cache.mesh.batches[0].color[0]==53.f/255.f && palette[0][3]==0.2f,
              "native template must keep live pose and material");
        material->color=oldColor;hierarchy->matrices[0].pos.x=0.1f;
        rw::MatFX::setEffects(material,rw::MatFX::UVTRANSFORM);rw::MatFX::get(material)->setUVTransformMatrices(&uv,nullptr);
        Check(!PrepareNativeSkin(source,palette),"dynamic skin UV must bypass native cache");
        const auto transformed=CopySkinnedAtomic(*atomic);Check(std::abs(transformed.vertices[0].uv[0]-0.25f)<1e-5f &&
            std::abs(transformed.vertices[0].uv[1]-0.5f)<1e-5f,"skin UV transform");
        AtomicMesh scratch;CopySkinnedAtomic(*atomic,scratch);
        Check(scratch.indices==transformed.indices && scratch.vertices.size()==transformed.vertices.size() &&
              scratch.vertices[0].uv==transformed.vertices[0].uv,"reused skin first output");
        hierarchy->matrices[0].pos.x=0.3f;uv.pos.x=0.75f;
        CopySkinnedAtomic(*atomic,scratch);const auto fresh=CopySkinnedAtomic(*atomic);
        Check(scratch.indices==fresh.indices && scratch.vertices[0].uv==fresh.vertices[0].uv &&
              scratch.vertices[0].position==fresh.vertices[0].position &&
              std::abs(scratch.vertices[0].position[0]+0.5f)<1e-5f &&
              std::abs(scratch.vertices[0].uv[0]-0.75f)<1e-5f,"reused skin current pose and UV");
        hierarchy->matrices[0].pos.x=0.1f;
        rw::MatFX::setEffects(material,rw::MatFX::NOTHING);
    }
    ~Triangle(){if(atomic)atomic->destroy();if(hierarchy)hierarchy->destroy();if(frame)frame->destroy();}
};
class MaskTestActor final : public pal4::portable::ActorRenderer {
    AtomicRaster& raster_; pal4::portable::ActorRenderStats stats_{};
public:
    float cutoff{-1.f};
    explicit MaskTestActor(AtomicRaster& r):raster_(r){}
    void Build(const pal4::portable::Actor&) override {}
    void SetFrames(std::span<const pal4::portable::Matrix>) override {}
    void SetGeometryFlags(std::span<const std::uint32_t>) override {}
    void SetInstanceMatrix(const pal4::portable::Matrix&) override {}
    std::unique_ptr<pal4::portable::ShadowLight> CreateShadowLight() override {return {};}
    void Render(std::span<const pal4::portable::DrawAppearance>,const pal4::portable::ActorRenderOptions&) override {
        AtomicMesh mesh;
        mesh.vertices={{{-.8f,-.8f,0.f},{0,0},{1,1,1,1}},{{.8f,-.8f,0.f},{0,0},{1,1,1,1}},{{0.f,.8f,0.f},{0,0},{1,1,1,1}}};
        mesh.indices={0,1,2};mesh.batches.push_back({0,3,{.2f,.4f,.6f,.5f},nullptr,nullptr,cutoff,1});
        raster_.Begin();raster_.Draw(mesh,{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1});
    }
    const pal4::portable::ActorRenderStats& stats()const override{return stats_;}
};
// Fail only the specialized integer bone-index pipeline. All other pipelines
// and the eventual fallback draw use the real Vulkan device.
unsigned skinPipelineCalls{};
template<bool acceptRetry>
VKAPI_ATTR VkResult VKAPI_CALL RejectSkinPipeline(VkDevice device,VkPipelineCache cache,
        std::uint32_t count,const VkGraphicsPipelineCreateInfo* infos,
        const VkAllocationCallbacks* allocator,VkPipeline* out){
    const auto& input=*infos->pVertexInputState;
    if(count==1 && input.vertexAttributeDescriptionCount==5 &&
       input.pVertexAttributeDescriptions[3].format==VK_FORMAT_R32G32_UINT){
        ++skinPipelineCalls;
        if(!acceptRetry || !(infos->flags&VK_PIPELINE_CREATE_DISABLE_OPTIMIZATION_BIT)){
            *out=VK_NULL_HANDLE;
            return VK_ERROR_UNKNOWN;
        }
    }
    return vkCreateGraphicsPipelines(device,cache,count,infos,allocator,out);
}
void CheckRotatingSkinPages(Host& host,pal4::portable::RenderDevice& device,AtomicRaster& raster,bool cpu=false){
    // The Switch/Android upload path suballocates vertices, indices and skin
    // palettes in the same pages within a slot. Cross a page boundary and
    // reuse every slot before reading back any of these frames.
    raster.SetProfiling(true);
    const std::array<float,16> identity{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    const AtomicRaster::SkinTransform transform[]={{0,identity}};
    AtomicMesh triangle;
    triangle.vertices={{{-.7f,-.7f,.3f},{},{1,1,1,1}},{{.7f,-.7f,.3f},{},{1,1,1,1}},
                       {{0,.7f,.3f},{},{1,1,1,1}}};
    triangle.indices={0,1,2};triangle.batches={{0,3,{0,0,1,1}}};
    auto back=triangle;
    for(auto& v:back.vertices)v.position[2]=.8f;
    const auto owner=std::make_shared<int>(1);
    for(auto& v:triangle.vertices)v.environmentColor[0]=1.f;
    auto large=triangle;
    large.vertices.resize(8501);
    const std::array<float,4> away[]={{1,0,0,3},{0,1,0,0},{0,0,1,0}};
    std::vector<std::unique_ptr<Readback>> images;
    std::string error;
    const auto green=[slots=host.frameSlotCount()](std::size_t i){return (i+i/slots)%2!=0;};
    for(unsigned i=0;i<3*host.frameSlotCount()+1;++i){
        auto visible=triangle;
        visible.vertices.resize(13+i%4);
        visible.batches[0].color={1,1,1,1};
        const float shift=i%3?2.f:-2.f;
        for(auto& v:visible.vertices){
            v.position[0]+=shift;
            // Encode the frame in the upload itself, not a push constant.
            v.color=green(i)?std::array<float,4>{0,1,0,1}:std::array<float,4>{1,0,0,1};
        }
        const std::array<float,4> rows[]={{1,0,0,-shift},{0,1,0,0},{0,0,1,0}};
        Check(device.beginFrame({0,0,0,255},error),error.c_str());
        raster.Begin();
        {
            ScopedSceneRasterState record(i%2==0);
            raster.DrawSkinRanges(large,transform,away);
            raster.DrawSkinRanges(visible,transform,rows);
            raster.DrawSkinRanges(large,transform,away);
            raster.DrawStatic(back,identity,owner.get(),owner);
        }
        const auto metrics=raster.Metrics();
        const auto total=large.vertices.size()*2+visible.vertices.size();
        Check(metrics.cpuSkinVertices==(cpu?total:0) && metrics.gpuSkinVertices==(cpu?0:total),
              "wrong skin path for rotating frame");
        Check(metrics.paletteDescriptorAllocations==(cpu?0:3),"dummy or missing palette descriptor");
        Check(device.endFrame(error),error.c_str());
        images.push_back(std::make_unique<Readback>(host));
        images.back()->Record();
        Check(device.present(error),error.c_str());
    }
    host.WaitIdle();
    for(std::size_t i=0;i<images.size();++i)images[i]->CheckCenter(green(i));
}
void CheckQueuedCameras(SDL_Window* window,const char* vertex,const char* fragment){
#ifdef _WIN32
    constexpr auto version=VK_API_VERSION_1_2; // Match the desktop SPIR-V target.
#else
    constexpr auto version=VK_API_VERSION_1_1;
#endif
    auto host=CreateSdlSurfaceHost(window,HostPolicy{.apiVersion=version,.pipelineSceneSubmissions=true});
    auto device=CreateRenderDevice(*host);
    AtomicRaster raster(*host,*device,vertex,fragment);
    MaskTestActor actor(raster);
    std::string error;
    pal4::portable::RenderCamera camera;camera.nearPlane=.1f;camera.farPlane=10.f;
    Check(device->setCamera(camera,error),error.c_str());
    auto mask=CreateVulkanRenderTexture(*host,*device,{64,64,pal4::portable::RenderTextureFormat::rgb8},error);
    Check(bool(mask) && host->queuedShadowPasses(),"queued mask allocation");
    auto other=CreateVulkanRenderTexture(*host,*device,{64,64,pal4::portable::RenderTextureFormat::rgb8},error);
    Check(bool(other),"second queued mask allocation");
    unsigned slot=0;
    for(unsigned i=0;i<12;++i){
        for(unsigned j=0;j<i%4;++j){
            actor.cutoff=j==2?-1.f:.9f;
            Check(device->renderShadowMask(j==1?*other:*mask,actor,camera,error),error.c_str());
            Check(host->frameSlot()==slot++%host->frameSlotCount(),"shadow slot order");
        }
        Check(device->beginFrame({0,0,0,255},error),error.c_str());
        Check(host->frameSlot()==slot++%host->frameSlotCount(),"scene slot order");
        Check(device->endFrame(error),error.c_str());
        Check(device->present(error),error.c_str());
    }
    const auto pixels=mask->CapturePixels();
    Check(std::abs(int(pixels.rgba[4*(32*64+32)])-102)<=3,"queued mask was stale or overwritten");
    Check(other->CapturePixels().rgba[4*(32*64+32)]==0,"queued mask shared another target's framebuffer");
    for(auto* target:{static_cast<pal4::portable::RenderTexture*>(nullptr),static_cast<pal4::portable::RenderTexture*>(mask.get())}){
        Check(device->setRenderTarget(target,error),error.c_str());
        Check(device->beginFrame({0,0,0,255},error),error.c_str());
        actor.Render({},{});
        Check(device->endFrame(error),error.c_str());
        Check(device->present(error),error.c_str());
    }
    Check(device->setRenderTarget(nullptr,error),error.c_str());
    Check(raster.PipelineCacheSize()==3,"queued scene, offscreen and shadow pipelines must be distinct");
    host->WaitFrameSubmission();
    CheckRotatingSkinPages(*host,*device,raster);
    AtomicRaster fallback(*host,*device,vertex,fragment,false,nullptr,false,RejectSkinPipeline<false>);
    CheckRotatingSkinPages(*host,*device,fallback,true);
    Check(skinPipelineCalls==2,"skin failure must retry once, not once per draw or frame");
    skinPipelineCalls=0;
    AtomicRaster retry(*host,*device,vertex,fragment,false,nullptr,false,RejectSkinPipeline<true>);
    CheckRotatingSkinPages(*host,*device,retry);
    Check(skinPipelineCalls==2,"successful GPU retry must be cached");
    CheckRotatingSkinPages(*host,*device,raster);
    std::cout<<"Skin pipeline readback passed: GPU, persistent rejection -> CPU, retry -> GPU, GPU isolation\n";
}
}
int main(int argc,char** argv) {
    SDL_SetMainReady();if(SDL_Init(SDL_INIT_VIDEO)!=0){std::cerr<<SDL_GetError()<<'\n';return 1;}
    SDL_Window* window=SDL_CreateWindow("Vulkan atomic draw test",SDL_WINDOWPOS_UNDEFINED,SDL_WINDOWPOS_UNDEFINED,320,240,SDL_WINDOW_VULKAN|SDL_WINDOW_HIDDEN);
    if(!window){std::cerr<<SDL_GetError()<<'\n';SDL_Quit();return 1;}
    int result=0;bool initialized=false,opened=false,started=false;
    try {
        Check(argc==3,"expected vertex and fragment SPIR-V paths");
        CheckPipelineRetry();
        CheckCpuSkinFallback();
        CheckSkinUploadTail();
        CheckQueuedCameras(window,argv[1],argv[2]);
        auto host=CreateSdlHost(window);auto device=CreateRenderDevice(*host);
        { pal4::portable::RenderCamera camera;camera.nearPlane=1;camera.farPlane=11;camera.viewWindow={1,1};std::string error;
          Check(device->setCamera(camera,error),"camera setup");const auto m=CurrentViewProjection(*device);
          Check(std::abs((m[10]+m[14]))<1e-5f && std::abs((m[10]*11+m[14])/11-1)<1e-5f && m[5]<0,"camera clip mapping");
          pal4::portable::SphereVisibility visibility{};
          Check(device->classifySphere({0,0,5,0.1f},visibility,error) && visibility==pal4::portable::SphereVisibility::inside,"camera inside sphere");
          Check(device->classifySphere({10,0,5,0.1f},visibility,error) && visibility==pal4::portable::SphereVisibility::outside,"camera outside sphere");
          Check(device->classifySphere({0,0,1,0.1f},visibility,error) && visibility==pal4::portable::SphereVisibility::boundary,"camera boundary sphere"); }
        // Combat floats and the rendered model must agree in physical viewport
        // pixels, including when the 4:3 camera expands for a wide display.
        for(float aspect:{4.f/3.f,16.f/9.f,1600.f/720.f}){
            pal4::portable::RenderCamera camera;camera.nearPlane=1;camera.farPlane=1000;
            camera.viewWindow={.375f*aspect,.375f};camera.eye={15,20,30};
            std::string error;Check(device->setCamera(camera,error),"combat projection camera");
            const auto vp=CurrentViewProjection(*device);
            const auto viewport=ProjectionViewport(*device);
            for(const float x:{-60.f,0.f,60.f}){
                const std::array<float,3> point{15+x,20+x*.5f,230};
                const auto screen=device->projectCameraScreen(point);
                const auto clip=[&](unsigned row){return vp[row]*point[0]+vp[4+row]*point[1]+vp[8+row]*point[2]+vp[12+row];};
                const float u=(1+clip(0)/clip(3))*.5f,v=(1+clip(1)/clip(3))*.5f;
                Check(std::abs(screen[0]-u*viewport.extent.width)<.01f &&
                      std::abs(screen[1]-v*viewport.extent.height)<.01f,"combat number diverged from drawn actor");
            }
        }
        AtomicRaster raster(*host,*device,argv[1],argv[2]);AtomicSubmission submission(raster,*device);
        {pal4::portable::RenderCamera camera;camera.nearPlane=0.1f;camera.farPlane=1;camera.viewWindow={1,1};std::string error;
         Check(device->setCamera(camera,error),"draw camera setup");}
        Check(rw::Engine::init(),"librw init");initialized=true;rw::registerMeshPlugin();rw::registerSkinPlugin();rw::registerMatFXPlugin();
        auto params=MakeLibrwVulkanOpenParams(submission.Callback());Check(rw::Engine::open(&params),"librw open");opened=true;
        Check(rw::Engine::start(),"librw start");started=true;
        CheckTextureSnapshots();
        {
            Triangle frontTriangle(0.2f,{255,255,255,255},true),backTriangle(0.8f,{0,255,0,255});frontTriangle.AddSkin();Readback readback(*host);std::string error;
            frontTriangle.atomic->geometry->texCoords[0][0].u=std::bit_cast<float>(0xffffffffu);
            frontTriangle.atomic->geometry->texCoords[0][0].v=std::numeric_limits<float>::infinity();
            raster.SetProfiling(true);
            Check(device->beginFrame({0,0,0,255},error),error.c_str());
            const auto vp=CurrentViewProjection(*device);
            // Camera-right must project left as in the original RenderWare SDK.
            const float clipX=vp[0]*.1f+vp[4]*.2f+vp[8]*.5f+vp[12];
            const float clipW=vp[3]*.1f+vp[7]*.2f+vp[11]*.5f+vp[15];
            Check(clipW>0 && clipX/clipW<0,"camera right must project left");
            const auto centered=device->projectCameraScreen({0.f,0.f,.5f});
            Check(std::abs(centered[0]-160.f)<.01f && std::abs(centered[1]-120.f)<.01f,
                  "Vulkan viewport projection origin");
            const auto screen=device->projectCameraScreen({.1f,.2f,.5f});
            Check(std::abs(screen[0]-128.f)<.01f && std::abs(screen[1]-72.f)<.01f,"Vulkan camera screen projection");
            const auto clipped=device->projectCameraScreen({0,0,.05f});
            Check(clipped[0]==std::numeric_limits<float>::max() && clipped[1]==std::numeric_limits<float>::max(),"camera projection near clip");
            frontTriangle.atomic->render();backTriangle.atomic->render();
            Check(submission.ReplacedUvComponents()==2,"submission must count non-finite UV components");
            Check(device->endFrame(error),error.c_str());readback.Record();Check(device->present(error),error.c_str());host->WaitIdle();readback.CheckCenter();
            const auto idleScreen=device->projectCameraScreen({.1f,.2f,.5f});
            Check(std::abs(idleScreen[0]-screen[0])<.01f && std::abs(idleScreen[1]-screen[1])<.01f,
                  "camera projection must retain the actual camera and viewport after presentation");
            auto target=CreateVulkanRenderTexture(*host,*device,{64,64,pal4::portable::RenderTextureFormat::rgba8},error);Check(bool(target),error.c_str());
            Check(device->setRenderTarget(target.get(),error),error.c_str());Check(device->beginFrame({0,0,0,255},error),error.c_str());
            frontTriangle.atomic->render();backTriangle.atomic->render();Check(device->endFrame(error),error.c_str());Check(device->present(error),error.c_str());
            Check(device->setRenderTarget(nullptr,error),error.c_str());const auto pixels=target->CapturePixels();const auto offset=(32u*64u+32u)*4u;
            Check(raster.Metrics().bufferUploads==4 && raster.Metrics().bufferReuses==4 && raster.Metrics().bufferAllocations==0,"matching second-frame geometry buffers were not reused");
            Check(raster.Metrics().textureUploads==0 && raster.Metrics().textureCacheHits>0,
                  "unchanged textures were uploaded again for the next frame");
#ifdef __SWITCH__
            Check(raster.Metrics().descriptorAllocations==0 && raster.Metrics().descriptorCacheHits>0,
                  "stable textures did not reuse persistent descriptors");
#endif
            const auto cachedFormats=raster.PipelineCacheSize();Check(cachedFormats>=1 && cachedFormats<=2,"unexpected pipeline format cache count");
            Check(pixels.rgba.size()==64u*64u*4u && pixels.rgba[offset]>200 && pixels.rgba[offset+1]<30 && pixels.rgba[offset+2]<30,"offscreen texture readback");
            // Identical materials can share an upload but not a draw if the
            // second actor uses a different model transform.
            {
                AtomicMesh mesh;
                mesh.vertices={{{-.8f,-.8f,.5f},{0,0},{1,1,1,1}},{{.8f,-.8f,.5f},{0,0},{1,1,1,1}},
                               {{0.f,.8f,.5f},{0,0},{1,1,1,1}}};
                mesh.indices={0,1,2,0,1,2};
                mesh.batches={{0,3,{1,0,0,1}},{3,3,{1,0,0,1}}};
                const std::array<float,16> identity={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
                auto translated=identity;translated[12]=3;
                const AtomicRaster::SkinTransform transforms[]={{0,translated},{1,identity}};
                Check(device->beginFrame({0,0,0,255},error),error.c_str());
                raster.Begin();raster.DrawSkinRanges(mesh,transforms,{});
                Check(raster.Metrics().indexedDraws==2,"skin draw crossed a transform boundary");
                Check(device->endFrame(error),error.c_str());readback.Record();
                Check(device->present(error),error.c_str());host->WaitIdle();readback.CheckCenter();
                // More than two recording pages, a short tail, a bind-only
                // mesh and a nested serial range must preserve exact order.
                const auto many=[&](bool parallel){
                    Check(device->setRenderTarget(target.get(),error),error.c_str());
                    Check(device->beginFrame({0,0,0,255},error),error.c_str());
                    raster.Begin();
                    {
                        ScopedSceneRasterState range(parallel);
                        for(unsigned i=0;i<329;++i){
                            auto matrix=identity;
                            matrix[12]=float(i%15)*.12f-.84f;
                            matrix[13]=float(i%11)*.13f-.65f;
                            matrix[14]=.4f-float(i)*.0024f;
                            mesh.batches[0].color={float(i%7)/6.f,float(i%9)/8.f,1.f,1.f};
                            mesh.batches[0].indexCount=i%23?3:0;
                            mesh.batches[1].indexCount=0;
                            if(i==227){
                                ScopedSceneRasterState nested(false);
                                raster.Draw(mesh,matrix);
                            }else raster.Draw(mesh,matrix);
                        }
                    }
                    Check(device->endFrame(error),error.c_str());Check(device->present(error),error.c_str());
                    Check(device->setRenderTarget(nullptr,error),error.c_str());
                    return target->CapturePixels().rgba;
                };
                const auto direct=many(false);
                Check(direct.at(offset+2)>200 && many(true)==direct,"worker recording changed indexed pixels");
            }
            auto* lightRaster=rw::Raster::create(1,1,32,rw::Raster::TEXTURE|rw::Raster::C8888);
            Check(lightRaster && lightRaster->pixels,"light raster");
            lightRaster->pixels[0]=128;lightRaster->pixels[1]=128;lightRaster->pixels[2]=128;lightRaster->pixels[3]=255;
            auto* light=rw::Texture::create(lightRaster);Check(light,"light texture");
            Check(device->setRenderTarget(target.get(),error),error.c_str());Check(device->beginFrame({0,0,0,255},error),error.c_str());
            {ScopedAtomicLightmap binding(light,{1,1,1,1});frontTriangle.atomic->render();}Check(device->endFrame(error),error.c_str());Check(device->present(error),error.c_str());
            Check(device->setRenderTarget(nullptr,error),error.c_str());const auto dualPixels=target->CapturePixels();
            if(!(dualPixels.rgba[offset]>=120 && dualPixels.rgba[offset]<=136 && dualPixels.rgba[offset+1]<30 && dualPixels.rgba[offset+2]<30))
                throw std::runtime_error("dual texture GPU modulation: rgba="+std::to_string(dualPixels.rgba[offset])+","+
                    std::to_string(dualPixels.rgba[offset+1])+","+std::to_string(dualPixels.rgba[offset+2])+","+
                    std::to_string(dualPixels.rgba[offset+3])+"; shaders="+argv[1]+std::string(" ; ")+argv[2]);
            light->destroy();
            Triangle uvTriangle(.2f,{255,255,255,255},true);
            auto* uvMaterial=uvTriangle.atomic->geometry->meshHeader->getMeshes()[0].material;
            auto* uvRaster=rw::Raster::create(2,1,32,rw::Raster::TEXTURE|rw::Raster::C8888);Check(uvRaster && uvRaster->pixels,"MatFX UV raster");
            const std::uint8_t uvPixels[]{255,0,0,255,0,255,0,255};std::memcpy(uvRaster->pixels,uvPixels,sizeof(uvPixels));
            auto* uvTexture=rw::Texture::create(uvRaster);Check(uvTexture,"MatFX UV texture");uvTexture->setFilter(rw::Texture::NEAREST);uvMaterial->setTexture(uvTexture);uvTexture->destroy();
            rw::Matrix uvMatrix;uvMatrix.setIdentity();uvMatrix.pos.x=.5f;
            rw::MatFX::setEffects(uvMaterial,rw::MatFX::UVTRANSFORM);rw::MatFX::get(uvMaterial)->setUVTransformMatrices(&uvMatrix,nullptr);
            rw::MatFX::enableEffects(uvTriangle.atomic);
            const auto transformed=CopyUvMatFxAtomic(*uvTriangle.atomic,true);
            Check(std::abs(transformed.vertices.at(transformed.indices[0]).uv[0]-.5f)<1e-5f,"static MatFX UV matrix");
            const auto drawUv=[&](bool alreadyApplied){Check(device->setRenderTarget(target.get(),error),error.c_str());
                Check(device->beginFrame({0,0,0,255},error),error.c_str());
                {ScopedAtomicLightmap scope(nullptr,{1,1,1,1},-1,-1,0,false,alreadyApplied);uvTriangle.atomic->render();}
                Check(device->endFrame(error),error.c_str());Check(device->present(error),error.c_str());
                Check(device->setRenderTarget(nullptr,error),error.c_str());return target->CapturePixels();};
            const auto applied=drawUv(false),preapplied=drawUv(true);
            Check(raster.Metrics().bufferUploads==2 && raster.Metrics().bufferReuses==2 && raster.Metrics().bufferAllocations==0,"changed UV frame did not reuse and rewrite geometry buffers");
            Check(raster.PipelineCacheSize()==cachedFormats,"compatible offscreen frames rebuilt pipeline sets");
            Check(applied.rgba[offset]<30 && applied.rgba[offset+1]>200 && preapplied.rgba[offset]>200 && preapplied.rgba[offset+1]<30,
                "MatFX UV matrix application or preapplied scene ownership differs");
            rw::Matrix* retained{};rw::MatFX::get(uvMaterial)->getUVTransformMatrices(&retained,nullptr);
            Check(retained==&uvMatrix,"MatFX UV matrix ownership changed");
            rw::MatFX::get(uvMaterial)->setUVTransformMatrices(nullptr,nullptr);
            auto* writable=uvRaster->lock(0,rw::Raster::LOCKWRITE);
            Check(writable,"updated texture write lock");
            const std::uint8_t blue[]{0,0,255,255};
            std::memcpy(writable,blue,sizeof(blue));
            uvRaster->unlock(0);
            const auto rewritten=drawUv(true);
            Check(raster.Metrics().textureUploads==1 && rewritten.rgba[offset+2]>200 &&
                  rewritten.rgba[offset]<30 && rewritten.rgba[offset+1]<30,
                  "raster write revision did not update the GPU texture");
            const std::weak_ptr<const RasterTextureStamp> retired=GetRasterTextureStamp(*uvRaster);
            const auto retiredIdentity=retired.lock()->identity;
            uvMaterial->setTexture(nullptr);
            Check(retired.expired(),"destroyed raster retained its GPU cache identity");
            auto* replacementRaster=rw::Raster::create(1,1,32,rw::Raster::TEXTURE|rw::Raster::C8888);
            Check(replacementRaster && replacementRaster->pixels,"replacement raster");
            const std::uint8_t yellow[]{255,255,0,255};
            std::memcpy(replacementRaster->pixels,yellow,sizeof(yellow));
            const auto replacementStamp=GetRasterTextureStamp(*replacementRaster);
            Check(replacementStamp && replacementStamp->identity!=retiredIdentity,
                  "replacement raster reused its predecessor's cache identity");
            auto* replacement=rw::Texture::create(replacementRaster);
            Check(replacement,"replacement texture");
            uvMaterial->setTexture(replacement);
            replacement->destroy();
            const auto replaced=drawUv(true);
            Check(raster.Metrics().textureUploads==1 && replaced.rgba[offset]>200 &&
                  replaced.rgba[offset+1]>200 && replaced.rgba[offset+2]<30,
                  "replacement texture did not reach GPU readback");
            // Verify GPU-only inversion preserves the old blended RGB result,
            // opaque alpha, background, and the original fragment cutoff.
            auto shadow=CreateVulkanRenderTexture(*host,*device,{64,64,pal4::portable::RenderTextureFormat::rgb8},error);
            Check(bool(shadow),error.c_str());MaskTestActor shadowActor(raster);
            pal4::portable::RenderCamera shadowCamera;shadowCamera.nearPlane=.1f;shadowCamera.farPlane=10.f;
            Check(device->renderShadowMask(*shadow,shadowActor,shadowCamera,error),error.c_str());
            auto maskPixels=shadow->CapturePixels();
            Check(maskPixels.rgba[0]==0 && maskPixels.rgba[1]==0 && maskPixels.rgba[2]==0 && maskPixels.rgba[3]==255,"shadow mask clear");
            std::cerr<<"shadow mask center rgba="<<int(maskPixels.rgba[offset])<<","<<int(maskPixels.rgba[offset+1])<<","<<int(maskPixels.rgba[offset+2])<<","<<int(maskPixels.rgba[offset+3])<<" extent="<<shadow->options().width<<"x"<<shadow->options().height<<"\n";
            Check(std::abs(int(maskPixels.rgba[offset])-102)<=3 && std::abs(int(maskPixels.rgba[offset+1])-77)<=3 &&
                  std::abs(int(maskPixels.rgba[offset+2])-51)<=3 && maskPixels.rgba[offset+3]==255,"shadow mask inverted alpha blend");
            shadowActor.cutoff=.6f;
            Check(device->renderShadowMask(*shadow,shadowActor,shadowCamera,error),error.c_str());
            maskPixels=shadow->CapturePixels();
            Check(maskPixels.rgba[offset]==0 && maskPixels.rgba[offset+1]==0 && maskPixels.rgba[offset+2]==0 &&
                  maskPixels.rgba[offset+3]==255,"shadow mask cutoff");
#ifdef __SWITCH__
            // A cached native-DFF mesh must use the current Atomic frame,
            // rather than the frame matrix captured when the cache was built.
            auto staticOwner=std::make_shared<int>(0);int staticMeshIdentity{};
            const auto drawStatic=[&](float x){rw::Matrix m{};m.setIdentity();m.pos.x=x;m.update();backTriangle.frame->transform(&m,rw::COMBINEREPLACE);
                Check(device->setRenderTarget(target.get(),error),error.c_str());Check(device->beginFrame({0,0,0,255},error),error.c_str());
                {ScopedStaticAtomic cache(staticOwner,&staticMeshIdentity,0);backTriangle.atomic->render();}
                Check(device->endFrame(error),error.c_str());Check(device->present(error),error.c_str());Check(device->setRenderTarget(nullptr,error),error.c_str());return target->CapturePixels();};
            const auto origin=drawStatic(0);const auto hits=submission.StaticDffCacheHits();const auto moved=drawStatic(2.f);
            Check(submission.StaticDffCacheHits()>hits,"native DFF static cache was not reused");
            Check(origin.rgba[offset+1]>200 && moved.rgba[offset+1]<30,"cached native DFF did not follow live transform");
#endif
        }
        rw::Engine::stop();started=false;rw::Engine::close();opened=false;rw::Engine::term();initialized=false;
        std::cout<<"librw Atomic callback: skinned textured swapchain/offscreen GPU and depth readback passed\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';result=1;}
    if(started)rw::Engine::stop();if(opened)rw::Engine::close();if(initialized)rw::Engine::term();
    SDL_DestroyWindow(window);SDL_Quit();return result;
}
