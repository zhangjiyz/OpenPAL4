#include "vulkan_combat_screen_catalog.h"
#include "oldtv_profile.h"
#include "vulkan_backend.h"
#include "vulkan_render_texture.h"
#include "vulkan_render_device.h"
#include "atomic_raster.h"
#include "core/combat/system_owner.h"
#include "core/resources/package.h"
#include "core/resources/game_path.h"
#include <fstream>
#include "render/librw/librw_combat_screen_catalog.h"
#include "core/effects/render_backend.h"
#include <rw.h>
#include <stdexcept>
#include <utility>

namespace pal4::vulkan {
struct VulkanCombatScreenCatalog::Impl {
    Host& host;portable::RenderDevice& device;
    std::unique_ptr<portable::RenderTexture> target;
    std::unique_ptr<AtomicRaster> oldTv;
    std::uint64_t captureFrame{};
    std::filesystem::path gameData,oldTvVertex,oldTvFragment;
    graphics::LibrwCombatScreenCatalog catalog;
    Impl(Host& h,portable::RenderBackend& backend,portable::ChapterCombatSystemOwner& system,portable::CombatActorManagerIdentity& manager)
      :host(h),device(backend.device()),catalog(system,manager,graphics::CombatScreenDeviceBindings{
        device,[&backend]{return VulkanBackendCamera(backend);},
        [this](int w,int h,unsigned kind){
            if(kind==5u){
                if(target)throw std::logic_error("combat capture already allocated");
                std::string error;target=CreateVulkanRenderTexture(host,device,{w,h,portable::RenderTextureFormat::rgba8},error);
                if(!target)throw std::runtime_error(error);
            }else if(kind!=1u || !target)throw std::logic_error("combat capture depth without color");
            auto* raster=rw::Raster::create(w,h,kind==5u?32:24,
                (kind==5u?rw::Raster::CAMERATEXTURE:rw::Raster::ZBUFFER)|rw::Raster::DONTALLOCATE);
            if(!raster && kind==5u)target.reset();
            return raster;
        },
        [this](rw::Camera* camera,const rw::RGBA& color,unsigned flags){
            if(!camera || !camera->frameBuffer || !camera->zBuffer || !target || flags!=3u)
                throw std::logic_error("invalid Vulkan combat capture clear");
            std::string error;auto* previous=SelectedRenderTarget(device);
            if(!device.setRenderTarget(target.get(),error))throw std::runtime_error(error);
            try {
                if(!device.beginFrame({color.red,color.green,color.blue,color.alpha},error) ||
                   !device.endFrame(error) || !device.present(error))throw std::runtime_error(error);
                if(!device.setRenderTarget(previous,error))throw std::runtime_error(error);
            }catch(...){std::string ignored;(void)device.setRenderTarget(previous,ignored);throw;}
        },
        [this]{captureFrame=0;target.reset();},
        [this,&system](std::uint32_t handler,std::uint32_t slot){
            auto& memory=system.Memory();
            if(memory.ReadDword(handler)!=0x842240u)throw std::logic_error("unsupported Vulkan combat screen handler");
            if(slot==4u)return memory.ReadByte(handler+4u)!=0;
            if(slot!=0x30u)throw std::invalid_argument("invalid Vulkan screen handler slot");
            if(!oldTv)LoadConfiguredOldTv();
            memory.WriteByte(handler+4u,1u);return true;
        },
        [&system](std::uint32_t handler){system.Memory().WriteByte(handler+5u,1u);},
        [&system](std::uint32_t handler){system.Memory().WriteByte(handler+5u,0u);system.Memory().WriteByte(handler+4u,0u);}}) {}
    void LoadOldTv(std::span<const std::uint8_t> bytes,OldTvSource source,
                   const std::filesystem::path& vertex,const std::filesystem::path& fragment){
        if(oldTv || !device.resourceChangesAllowed())throw std::logic_error("OldTV configuration requires an idle, unconfigured catalog");
        CheckOldTvSource(bytes,source);
        auto renderer=std::make_unique<AtomicRaster>(host,device,vertex,fragment,true);
        renderer->PrepareShaders();oldTv=std::move(renderer);
    }
    void LoadConfiguredOldTv(){
        if(gameData.empty())throw std::logic_error("original OldTV game data root is not configured");
        std::ifstream file(portable::ResolveOriginalPath(gameData/"2d.cpk"),std::ios::binary);
        if(!file)throw std::runtime_error("cannot open original OldTV 2d.cpk");
        portable::PackageReader package(file);
        auto source=package.Read("ScreenEffect\\OldTVScreen\\OldTV.fx",1024u*1024u);
        LoadOldTv(source,OldTvSource::installedArchive,oldTvVertex,oldTvFragment);
    }
};
VulkanCombatScreenCatalog::VulkanCombatScreenCatalog(Host& h,portable::RenderBackend& b,portable::ChapterCombatSystemOwner& s,portable::CombatActorManagerIdentity& m):impl_(std::make_unique<Impl>(h,b,s,m)){}
VulkanCombatScreenCatalog::~VulkanCombatScreenCatalog()=default;
void VulkanCombatScreenCatalog::Initialize(){impl_->catalog.Initialize();}
void VulkanCombatScreenCatalog::Close(){impl_->catalog.Close();}
void VulkanCombatScreenCatalog::HandleScript(std::int32_t key){impl_->catalog.HandleScript(key);}
std::size_t VulkanCombatScreenCatalog::HandlerCount()const noexcept{return impl_->catalog.HandlerCount();}
std::uint32_t VulkanCombatScreenCatalog::HandlerToken(std::uint32_t key)const{return impl_->catalog.HandlerToken(key);}
bool VulkanCombatScreenCatalog::Initialized()const noexcept{return impl_->catalog.Initialized();}
bool VulkanCombatScreenCatalog::HasActiveEffect()const noexcept{return impl_->catalog.ActiveKey()!=0;}
void VulkanCombatScreenCatalog::CompositeActiveEffect(){CaptureCurrentFrame();DrawActiveEffect();}
void VulkanCombatScreenCatalog::SetOldTvResourceRoot(const std::filesystem::path& root,
        const std::filesystem::path& vertex,const std::filesystem::path& fragment){
    auto& p=*impl_;if(p.oldTv || root.empty() || vertex.empty() || fragment.empty())
        throw std::invalid_argument("invalid OldTV resource root or shader path");
    p.gameData=root;p.oldTvVertex=vertex;p.oldTvFragment=fragment;
}
void VulkanCombatScreenCatalog::ConfigureOldTv(std::span<const std::uint8_t> bytes,
        const std::filesystem::path& vertex,const std::filesystem::path& fragment){
    impl_->LoadOldTv(bytes,OldTvSource::explicitProfile,vertex,fragment);
}
void VulkanCombatScreenCatalog::DrawActiveEffect(){
    auto& p=*impl_;auto* target=dynamic_cast<VulkanRenderTexture*>(p.target.get());
    if(p.catalog.ActiveKey()!=12 || !p.oldTv || !target || !IsFrameActive(p.device) ||
       !p.captureFrame || p.captureFrame!=p.device.info().framesBegun)
        throw std::logic_error("OldTV draw requires an active handler and captured main frame");
    p.oldTv->Begin();AtomicMesh quad;
    quad.vertices={{{-1,-1,0},{0,0},{1,1,1,1}},{{3,-1,0},{2,0},{1,1,1,1}},{{-1,3,0},{0,2},{1,1,1,1}}};
    quad.indices={0,1,2};quad.batches.push_back({0,3,{1,1,1,1},nullptr});
    const std::array<float,16> identity{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    p.oldTv->DrawWithRenderTexture(quad,identity,*target);p.captureFrame=0;
}
void VulkanCombatScreenCatalog::CaptureCurrentFrame(){
    auto& p=*impl_;auto* target=dynamic_cast<VulkanRenderTexture*>(p.target.get());
    if(!p.catalog.Initialized() || !target || !target->hasColorContents())
        throw std::logic_error("combat capture requires an initialized target");
    // The device also supports independent HUD/scene snapshots in one
    // frame. Only reject overwriting this catalog's unconsumed capture.
    if(p.captureFrame && p.captureFrame==p.device.info().framesBegun)
        throw std::logic_error("combat screen already captured this frame");
    VkFormatProperties source{},destination{};
    vkGetPhysicalDeviceFormatProperties(p.host.physicalDevice(),p.host.format(),&source);
    vkGetPhysicalDeviceFormatProperties(p.host.physicalDevice(),target->colorFormat(),&destination);
    if(!(source.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT) ||
       !(destination.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT))
        throw std::runtime_error("combat scene capture requires supported Vulkan image blitting");
    auto* host=&p.host;
    const auto sourceExtent=ActiveExtent(p.device);
    SplitFrameForSceneCapture(p.device,[host,target,sourceExtent]{
        const auto command=host->commandBuffer();
        VkImageMemoryBarrier barriers[2]{};
        for(auto& barrier:barriers){barrier.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
            barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};}
        barriers[0].image=host->currentImage();barriers[0].oldLayout=kMainImageLayout;
        barriers[0].newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;barriers[0].srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        barriers[0].dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
        barriers[1].image=target->colorImage();barriers[1].oldLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barriers[1].newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;barriers[1].srcAccessMask=VK_ACCESS_SHADER_READ_BIT;
        barriers[1].dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,2,barriers);
        const auto destinationExtent=target->extent();
        VkImageBlit blit{};blit.srcSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        blit.dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        blit.srcOffsets[1]={static_cast<int32_t>(sourceExtent.width),static_cast<int32_t>(sourceExtent.height),1};
        blit.dstOffsets[1]={static_cast<int32_t>(destinationExtent.width),static_cast<int32_t>(destinationExtent.height),1};
        vkCmdBlitImage(command,host->currentImage(),VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,target->colorImage(),
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&blit,VK_FILTER_NEAREST);
        barriers[0].oldLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;barriers[0].newLayout=kMainImageLayout;
        barriers[0].srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT;barriers[0].dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        barriers[1].oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;barriers[1].newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barriers[1].srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barriers[1].dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,2,barriers);
    },[target]{target->MarkColorWritten();});
    p.captureFrame=p.device.info().framesBegun;
}
portable::RenderTexturePixels VulkanCombatScreenCatalog::CapturePixels()const{if(!impl_->target)throw std::logic_error("combat capture target is unavailable");return impl_->target->CapturePixels();}
}
