#include "rmlui_vulkan_renderer.h"
#ifdef PAL4_ANDROID_DUAL_SCREEN
#include "ports/android-ds/cpp/render_hooks.h"
#endif
#include "atomic_raster.h"
#include "ui/rmlui/host/texture_source.h"
#include "ui/rmlui/views/original_atlas_reader.h"
#include <RmlUi/Core.h>
#include <rw.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <unordered_set>
#include <vector>

namespace pal4::vulkan {
namespace {
class Renderer final : public Rml::RenderInterface {
    struct Geometry {std::vector<Rml::Vertex> vertices;std::vector<int> indices;};
    portable::RenderDevice& device_;AtomicRaster raster_;pal4::rmlui::OriginalAtlasReader atlases_;
    std::unordered_set<Geometry*> geometries_;std::unordered_set<rw::Texture*> textures_;
    Rml::Matrix4f transform_=Rml::Matrix4f::Identity();VkRect2D clip_{};
    bool transformed_{},scissor_{},empty_{};std::uint64_t frame_{};
    int logicalWidth_{},logicalHeight_{};
#ifdef PAL4_ANDROID_DUAL_SCREEN
    Rml::Vector2i origin_{};
#endif
public:
    Renderer(Host& host,portable::RenderDevice& device,const std::filesystem::path& v,const std::filesystem::path& f,portable::UiReader reader)
        :device_(device),raster_(host,device,v,f,true),atlases_(std::move(reader)){}
    ~Renderer() override {for(auto* g:geometries_)delete g;for(auto* t:textures_)t->destroy();}
#ifdef PAL4_ANDROID_DUAL_SCREEN
    void SetOrigin(int x,int y){origin_={x,y};}
    void SetLogicalSize(int width,int height){if(width<0||height<0||((width==0)!=(height==0)))throw std::invalid_argument("invalid Vulkan UI logical size");logicalWidth_=width;logicalHeight_=height;}
#else
    void SetLogicalSize(int width,int height){if(width<=0||height<=0)throw std::invalid_argument("invalid Vulkan UI logical size");logicalWidth_=width;logicalHeight_=height;}
#endif
    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> vertices,Rml::Span<const int> indices) override {
        if(vertices.empty()||indices.empty()||indices.size()%3)throw std::invalid_argument("invalid Vulkan UI geometry");
        for(int i:indices)if(i<0||std::size_t(i)>=vertices.size())throw std::invalid_argument("invalid Vulkan UI index");
        auto geometry=std::make_unique<Geometry>();geometry->vertices.assign(vertices.begin(),vertices.end());geometry->indices.assign(indices.begin(),indices.end());
        geometries_.insert(geometry.get());return reinterpret_cast<Rml::CompiledGeometryHandle>(geometry.release());
    }
    void ReleaseGeometry(Rml::CompiledGeometryHandle handle) override {auto* p=reinterpret_cast<Geometry*>(handle);if(geometries_.erase(p))delete p;}
    void RenderGeometry(Rml::CompiledGeometryHandle handle,Rml::Vector2f translation,Rml::TextureHandle texture) override {
        if(scissor_ && empty_)return;auto* geometry=reinterpret_cast<Geometry*>(handle);
        if(!geometries_.contains(geometry))throw std::invalid_argument("foreign Vulkan UI geometry");
        auto* image=reinterpret_cast<rw::Texture*>(texture);if(image && !textures_.contains(image))throw std::invalid_argument("foreign Vulkan UI texture");
        if(frame_!=device_.info().framesBegun){raster_.Begin();frame_=device_.info().framesBegun;}
        const auto area=ActiveViewport(device_);const float width=logicalWidth_?float(logicalWidth_):float(area.extent.width);
        const float height=logicalHeight_?float(logicalHeight_):float(area.extent.height);
        AtomicMesh mesh;mesh.vertices.reserve(geometry->vertices.size());
        for(const auto& v:geometry->vertices){auto p=Rml::Vector4f(v.position.x+translation.x,v.position.y+translation.y,0,1);if(transformed_)p=transform_*p;
            if(!std::isfinite(p.w)||p.w<=0)throw std::runtime_error("unsupported Vulkan UI perspective clip");
#ifdef PAL4_ANDROID_DUAL_SCREEN
            const auto& c=v.colour;mesh.vertices.push_back({{2*(p.x/p.w-origin_.x)/width-1,2*(p.y/p.w-origin_.y)/height-1,0},
#else
            const auto& c=v.colour;mesh.vertices.push_back({{2*p.x/p.w/width-1,2*p.y/p.w/height-1,0},
#endif
                {v.tex_coord.x,v.tex_coord.y},{c.red/255.f,c.green/255.f,c.blue/255.f,c.alpha/255.f}});}
        for(int i:geometry->indices)mesh.indices.push_back(static_cast<std::uint32_t>(i));
        mesh.batches.push_back({0,static_cast<std::uint32_t>(mesh.indices.size()),{1,1,1,1},image});
        raster_.Draw(mesh,{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},scissor_?&clip_:nullptr);
    }
    Rml::TextureHandle LoadTexture(Rml::Vector2i& size,const Rml::String& path) override {
        const auto image=path.starts_with("pal4-ui:")?atlases_.Read(path):pal4::rmlui::ReadUiTexture({},path);
        if(!image)return 0;size={int(image->width),int(image->height)};return GenerateTexture(image->rgba,size);
    }
    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> bytes,Rml::Vector2i size) override {
        if(size.x<=0||size.y<=0||bytes.size()!=std::size_t(size.x)*size.y*4)throw std::invalid_argument("invalid Vulkan UI texture");
        auto* raster=rw::Raster::create(size.x,size.y,32,rw::Raster::TEXTURE|rw::Raster::C8888);
        if(!raster||!raster->pixels){if(raster)raster->destroy();throw std::runtime_error("Vulkan UI raster allocation failed");}
        for(int y=0;y<size.y;++y)std::memcpy(raster->pixels+std::size_t(y)*raster->stride,bytes.data()+std::size_t(y)*size.x*4,std::size_t(size.x)*4);
        auto* image=rw::Texture::create(raster);if(!image){raster->destroy();throw std::runtime_error("Vulkan UI texture allocation failed");}
        textures_.insert(image);return reinterpret_cast<Rml::TextureHandle>(image);
    }
    void ReleaseTexture(Rml::TextureHandle handle) override {auto* t=reinterpret_cast<rw::Texture*>(handle);if(textures_.erase(t))t->destroy();}
    void EnableScissorRegion(bool value) override {scissor_=value;}
    void SetScissorRegion(Rml::Rectanglei rect) override {
        const auto area=ActiveViewport(device_);const int width=logicalWidth_?logicalWidth_:int(area.extent.width),height=logicalHeight_?logicalHeight_:int(area.extent.height);
#ifdef PAL4_ANDROID_DUAL_SCREEN
        rect=rect.Translate(-origin_);
#endif
        const int l=std::clamp(rect.Left(),0,width),r=std::clamp(rect.Right(),0,width);
        const int t=std::clamp(rect.Top(),0,height),b=std::clamp(rect.Bottom(),0,height);empty_=r<=l||b<=t;
        if(!empty_){const auto left=area.offset.x+int(std::floor(double(l)*area.extent.width/width));
            const auto right=area.offset.x+int(std::ceil(double(r)*area.extent.width/width));
            const auto top=area.offset.y+int(std::floor(double(t)*area.extent.height/height));
            const auto bottom=area.offset.y+int(std::ceil(double(b)*area.extent.height/height));
            clip_={{left,top},{std::uint32_t(right-left),std::uint32_t(bottom-top)}};}
    }
    void SetTransform(const Rml::Matrix4f* matrix) override {transformed_=matrix!=nullptr;if(matrix)transform_=*matrix;}
};
}
std::unique_ptr<Rml::RenderInterface> CreateRmlVulkanRenderer(Host& host,portable::RenderDevice& device,
    const std::filesystem::path& vertex,const std::filesystem::path& fragment,portable::UiReader reader) {
    return std::make_unique<Renderer>(host,device,vertex,fragment,std::move(reader));
}
#ifdef PAL4_ANDROID_DUAL_SCREEN
void SetRmlVulkanOrigin(Rml::RenderInterface& renderer,int x,int y){
    dynamic_cast<Renderer&>(renderer).SetOrigin(x,y);
}
#endif
void SetRmlVulkanLogicalSize(Rml::RenderInterface& renderer,int width,int height){
    auto* native=dynamic_cast<Renderer*>(&renderer);if(!native)throw std::invalid_argument("foreign Vulkan UI renderer");native->SetLogicalSize(width,height);
}
}
