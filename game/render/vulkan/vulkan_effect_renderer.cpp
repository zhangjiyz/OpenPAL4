#include "vulkan_render_device.h"
#include "vulkan_effect_renderer.h"
#include "librw_vulkan_device.h"
#include "effect_pixel_center.h"
#include "effect_texture_cache.h"
#include "particle_instance_policy.h"
#ifdef __ANDROID__
#include <sys/system_properties.h>
#endif
#ifdef __SWITCH__
#include "atomic_clip_visibility.h"
#endif
#include "atomic_raster.h"
#include <rw.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace pal4::vulkan {
namespace {
struct TextureOwner {rw::Texture* value{};~TextureOwner(){if(value)value->destroy();}};
struct Variant {
    std::array<VkFormat,2> formats;
    VkSampleCountFlagBits samples;
    bool shadow,instanced;
    portable::EffectRenderState state;std::unique_ptr<AtomicRaster> raster;std::uint64_t frame{};
};
}
// Owned per backend, never shared across devices. Each state gets one
// transient upload cursor per frame, not one pipeline and pool per emitter.
struct EffectRasterPool {
    std::vector<Variant> variants;
    AtomicMesh scratch;
    EffectTextureCache<TextureOwner> images;
};
std::shared_ptr<EffectRasterPool> CreateEffectRasterPool(){return std::make_shared<EffectRasterPool>();}
namespace {
bool ParticleInstancesAllowed(std::string_view renderer) noexcept {
#ifdef __ANDROID__
    static const auto model = [] {
        std::array<char, PROP_VALUE_MAX> value{};
        __system_property_get("ro.product.model", value.data());
        return value;
    }();
    return AllowParticleInstances(true, model.data(), renderer);
#else
    return AllowParticleInstances(false, {}, renderer);
#endif
}
bool Same(const portable::EffectRenderState& a,const portable::EffectRenderState& b){
    return a.source==b.source&&a.destination==b.destination&&a.blend==b.blend&&a.depth_test==b.depth_test&&a.depth_write==b.depth_write&&a.cull==b.cull;
}
class Renderer final:public portable::EffectRenderer {
    Host& host_;portable::RenderDevice& device_;std::filesystem::path vertex_,fragment_;
    std::vector<std::shared_ptr<TextureOwner>> textures_;std::shared_ptr<EffectRasterPool> pool_;bool built_{};
    const bool particle_instances_;
public:
    Renderer(Host& h,portable::RenderDevice& d,std::filesystem::path v,std::filesystem::path f,std::shared_ptr<EffectRasterPool> pool):host_(h),device_(d),vertex_(std::move(v)),fragment_(std::move(f)),pool_(pool?std::move(pool):CreateEffectRasterPool()),particle_instances_(ParticleInstancesAllowed(d.info().renderer)){}
    void Build(std::span<const portable::Texture> source) override {
        // First construction only creates CPU librw rasters. GPU images are
        // uploaded by AtomicRaster when the draw is recorded; its transition
        // submission completes before the frame command buffer is submitted.
        // Replacing a previously built set must wait until no frame can refer
        // to its texture identities and descriptor cache.
        if(built_ && !device_.resourceChangesAllowed())throw std::logic_error("Vulkan effect rebuild requires idle device");
        std::vector<std::shared_ptr<TextureOwner>> next;next.reserve(source.size());
        const auto create=[](const auto& image){
            auto owner=std::make_shared<TextureOwner>();auto* raster=CreateTextureRaster(image);
            owner->value=rw::Texture::create(raster);if(!owner->value){raster->destroy();throw std::runtime_error("Vulkan effect texture allocation failed");}
            using Filter=portable::TextureFilter;
            switch(image.filter){case Filter::nearest:owner->value->setFilter(rw::Texture::NEAREST);break;
                case Filter::linear:owner->value->setFilter(rw::Texture::LINEAR);break;
                case Filter::nearest_mipmap_nearest:owner->value->setFilter(rw::Texture::MIPNEAREST);break;
                case Filter::nearest_mipmap_linear:owner->value->setFilter(rw::Texture::LINEARMIPNEAREST);break;
                case Filter::linear_mipmap_nearest:owner->value->setFilter(rw::Texture::MIPLINEAR);break;
                case Filter::trilinear:owner->value->setFilter(rw::Texture::LINEARMIPLINEAR);break;}
            const auto address=image.address==portable::TextureAddress::clamp?rw::Texture::CLAMP:rw::Texture::WRAP;
            owner->value->setAddressU(address);owner->value->setAddressV(address);
            return owner;
        };
        for(const auto& image:source){
            next.push_back(pool_->images.Acquire(image,[&]{return create(image);}));
        }textures_=std::move(next);built_=true;
    }
    bool SupportsParticleInstances() const noexcept override {return particle_instances_;}
    std::uint32_t RenderParticles(std::span<const portable::ParticleInstance> instances,const portable::EffectRenderState& state) override {
        if(instances.empty())return 0;
        if(textures_.size()!=1)throw std::logic_error("PTank requires one texture");
        auto& raster=BeginVariant(state,true);
        auto matrix=CurrentViewProjection(device_);
        const auto extent=ActiveExtent(device_);
        ApplyEffectPixelCenter(matrix,extent.width,extent.height);
        raster.DrawParticles(instances,textures_.front()->value,matrix);
        return static_cast<std::uint32_t>(instances.size()*2);
    }
private:
    AtomicRaster& BeginVariant(const portable::EffectRenderState& state,bool instanced){
        if(state.particle_look.optimized||state.particle_look.scene_depth)throw std::logic_error("Vulkan effect particle look is not implemented");
        const auto formats=ActiveAttachmentFormats(device_);
        const auto samples=ActiveSampleCount(device_);
        const bool shadow=IsShadowMaskPass(device_);
        auto& variants_=pool_->variants;
        auto it=std::find_if(variants_.begin(),variants_.end(),[&](const Variant& v){return formats==v.formats && samples==v.samples && shadow==v.shadow && instanced==v.instanced && Same(v.state,state);});
        if(it==variants_.end()){variants_.push_back({formats,samples,shadow,instanced,state,std::make_unique<AtomicRaster>(host_,device_,vertex_,fragment_,false,&state,instanced),0});it=variants_.end()-1;}
        const auto frame=device_.info().framesBegun;if(!frame)throw std::logic_error("Vulkan effect requires active frame");
        if(it->frame!=frame){it->raster->Begin();it->frame=frame;}
        return *it->raster;
    }
public:
    std::uint32_t Render(std::span<const portable::Vertex> vertices,std::span<const portable::Draw> draws,
        const std::array<float,16>& model,const portable::EffectRenderState& state,std::span<const portable::DrawAppearance> appearance) override {
        if(!appearance.empty()&&appearance.size()!=draws.size())throw std::invalid_argument("Vulkan effect appearance size mismatch");
        auto& raster=BeginVariant(state,false);
        auto matrix=ProjectAtomic(CurrentViewProjection(device_),model);
        const auto extent=ActiveExtent(device_);
        ApplyEffectPixelCenter(matrix,extent.width,extent.height);
        auto& mesh=pool_->scratch;
        mesh.vertices.clear();mesh.indices.clear();mesh.batches.clear();
        for(std::size_t n=0;n<draws.size();++n){const auto& draw=draws[n];if(!appearance.empty()&&!appearance[n].visible)continue;
            if(draw.lightmap>=0)throw std::logic_error("Vulkan effect lightmaps are not implemented");
            if(draw.count%3 || draw.first>vertices.size() || draw.count>vertices.size()-draw.first)throw std::invalid_argument("invalid Vulkan effect draw range");
            if(draw.diffuse>=0&&std::size_t(draw.diffuse)>=textures_.size())throw std::invalid_argument("invalid Vulkan effect texture index");
            if(!draw.count)continue;
            const auto first=static_cast<std::uint32_t>(mesh.indices.size());
            const auto uv=appearance.empty()?portable::kIdentityUv:appearance[n].uv[0];
            for(std::uint32_t i=0;i<draw.count;++i){const auto& v=vertices[draw.first+i];mesh.vertices.push_back({{v.position[0],v.position[1],v.position[2]},
                {uv[0]*v.uv0[0]+uv[2]*v.uv0[1]+uv[4],uv[1]*v.uv0[0]+uv[3]*v.uv0[1]+uv[5]},
                {v.color[0],v.color[1],v.color[2],v.color[3]}});mesh.indices.push_back(first+i);}
            std::array<float,4> color{};for(int i=0;i<4;++i)color[i]=appearance.empty()?draw.color[i]:appearance[n].color[i];
            mesh.batches.push_back({first,draw.count,color,draw.diffuse<0?nullptr:textures_[draw.diffuse]->value});
        }
        if(!mesh.indices.empty()){
#ifdef __SWITCH__
            // Keep the logical triangle count and validate every draw even
            // when a small sprite is entirely outside the main viewport.
            if(mesh.vertices.size()>12 || !IsMainColorPass(device_) || !AtomicOutsideClip(mesh.vertices,matrix))
#endif
                raster.Draw(mesh,matrix);
        }
        return static_cast<std::uint32_t>(mesh.indices.size()/3);
    }
};
}
std::unique_ptr<portable::EffectRenderer> CreateVulkanEffectRenderer(Host& host,portable::RenderDevice& device,
    const std::filesystem::path& vertex,const std::filesystem::path& fragment,std::shared_ptr<EffectRasterPool> pool){
    return std::make_unique<Renderer>(host,device,vertex,fragment,std::move(pool));
}
}
