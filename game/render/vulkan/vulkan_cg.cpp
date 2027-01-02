#include "vulkan_cg.h"
#include "oldtv_profile.h"
#include "vulkan_scene_copy.h"
#include "atomic_raster.h"
#include "vulkan_render_texture.h"
#include "vulkan_render_device.h"
#include "core/effects/render_backend.h"
#include "core/scene/scene_cg.h"
#include "core/resources/package.h"
#include "core/resources/game_path.h"
#include "core/tasks/timed_effect_state.h"
#include <algorithm>
#include <array>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <utility>

namespace pal4::vulkan {
namespace {
class Backend final:public portable::ISceneCgBackend {
    enum class ShaderProfile { none, oldTv, invert, blur };
    static constexpr std::size_t timedTargetCount=pal4::kTimedEffectHistoryCount+1;
    Host& host_;portable::RenderDevice& device_;std::filesystem::path vertex_,fragment_;
    std::unique_ptr<portable::RenderTexture> target_;std::unique_ptr<AtomicRaster> raster_;
    ShaderProfile profile_{ShaderProfile::none};std::uint64_t captureFrame_{};
    portable::EffectRenderState timedState_;
    std::array<std::unique_ptr<VulkanRenderTexture>,timedTargetCount> timedTargets_;
    std::unique_ptr<AtomicRaster> timedRaster_;
    std::uint64_t timedCaptureFrame_{},timedDrawFrame_{};
    std::size_t timedCaptureIndex_{timedTargetCount};

    portable::RenderTextureOptions CaptureOptions(portable::RenderTextureFormat format)const{
        const auto extent=host_.extent();
        if(!extent.width||!extent.height || extent.width>std::numeric_limits<int>::max() || extent.height>std::numeric_limits<int>::max())
            throw std::runtime_error("invalid Scene CG dimensions");
        return {static_cast<int>(extent.width),static_cast<int>(extent.height),format};
    }
public:
    Backend(Host& host,portable::RenderBackend& backend,std::filesystem::path vertex,std::filesystem::path fragment)
        :host_(host),device_(backend.device()),vertex_(std::move(vertex)),fragment_(std::move(fragment)){}
    bool SupportsOldTv()const override{return true;}
    bool SupportsInvert()const override{return true;}
    bool SupportsBlur()const override{return true;}
    portable::SceneCgDimensions Dimensions()const override{const auto e=host_.extent();return {static_cast<int>(e.width),static_cast<int>(e.height)};}
    bool LoadOldTv(std::span<const std::uint8_t> source,std::uint32_t configuration)override{
        if(configuration!=0x105u)throw std::invalid_argument("invalid OldTV FX configuration");
        CheckOldTvSource(source,OldTvSource::installedArchive);
        return LoadShader(ShaderProfile::oldTv,fragment_);
    }
    bool LoadInvert(std::span<const std::uint8_t> source,std::uint32_t configuration)override{
        std::uint64_t hash=14695981039346656037ull;
        for(auto byte:source)hash=(hash^byte)*1099511628211ull;
        if(configuration!=0x105u || source.size()!=310u || hash!=0xa5045163231a0242ull)
            throw std::invalid_argument("unsupported original Invert FX source profile");
        return LoadShader(ShaderProfile::invert,vertex_.parent_path()/"scene_invert.frag.spv");
    }
    bool LoadBlur(std::span<const std::uint8_t> source,std::uint32_t configuration)override{
        std::uint64_t hash=14695981039346656037ull;
        for(auto byte:source)hash=(hash^byte)*1099511628211ull;
        if(configuration!=0x104u || source.size()!=697u || hash!=0xa4f5c55b4da8076cull)
            throw std::invalid_argument("unsupported original Blur FX source profile");
        return LoadShader(ShaderProfile::blur,vertex_.parent_path()/"scene_blur.frag.spv");
    }
private:
    bool LoadShader(ShaderProfile profile,const std::filesystem::path& fragment) {
        if(!device_.resourceChangesAllowed() || timedRaster_ || profile_!=ShaderProfile::none)
            throw std::logic_error("Scene CG setup requires idle, unused Vulkan resources");
        auto raster=std::make_unique<AtomicRaster>(host_,device_,vertex_,fragment,true);raster->PrepareShaders();
        std::string error;auto target=CreateVulkanRenderTexture(host_,device_,CaptureOptions(portable::RenderTextureFormat::rgba8),error);
        if(!target)throw std::runtime_error(error);
        auto* previous=SelectedRenderTarget(device_);
        if(!device_.setRenderTarget(target.get(),error))throw std::runtime_error(error);
        try{if(!device_.beginFrame({0,0,0,255},error) || !device_.endFrame(error) || !device_.present(error))throw std::runtime_error(error);
            if(!device_.setRenderTarget(previous,error))throw std::runtime_error(error);
        }catch(...){std::string ignored;(void)device_.setRenderTarget(previous,ignored);throw;}
        target_=std::move(target);raster_=std::move(raster);profile_=profile;return true;
    }
public:
    bool CaptureWorld()override{
        auto* target=dynamic_cast<VulkanRenderTexture*>(target_.get());
        if(profile_==ShaderProfile::none || !raster_ || !target || !target->hasColorContents())
            throw std::logic_error("Scene CG requires restored shader capture resources");
        Capture(*target);
        captureFrame_=device_.info().framesBegun;return true;
    }
    bool LoadTimed()override{
        if(!device_.resourceChangesAllowed() || timedRaster_ || profile_!=ShaderProfile::none)
            throw std::logic_error("timed Scene CG setup requires idle, unused resources");
        // This effect samples opaque scene color; only each history layer's
        // vertex alpha participates in the blend.
        const auto options=CaptureOptions(portable::RenderTextureFormat::rgb8);
        timedState_.depth_test=false;
        auto raster=std::make_unique<AtomicRaster>(host_,device_,vertex_,vertex_.parent_path()/"atomic_basic.frag.spv",false,&timedState_);
        raster->PrepareShaders();
        decltype(timedTargets_) targets;
        for(auto& target:targets)target=std::make_unique<VulkanRenderTexture>(host_,device_,options);
        timedTargets_=std::move(targets);
        timedRaster_=std::move(raster);
        return true;
    }
    bool CaptureTimed(std::size_t history_index)override{
        if(!timedRaster_)throw std::logic_error("timed Scene CG resources are not loaded");
        const auto frame=device_.info().framesBegun;
        if(timedCaptureFrame_==frame && frame)throw std::logic_error("timed Scene CG captured twice in one frame");
        Capture(*timedTargets_.at(history_index));
        timedCaptureFrame_=frame;
        timedCaptureIndex_=history_index;
        return true;
    }
    bool DrawTimed(std::size_t history_index,std::uint8_t alpha)override{
        if(!timedRaster_ || !IsFrameActive(device_))throw std::logic_error("timed Scene CG draw requires an active frame");
        const auto frame=device_.info().framesBegun;
        if(timedCaptureFrame_==frame && history_index==timedCaptureIndex_)
            throw std::logic_error("timed Scene CG cannot use the current capture as history");
        const auto& target=*timedTargets_.at(history_index);
        if(!target.hasColorContents())throw std::logic_error("timed Scene CG history has not been captured");
        if(timedDrawFrame_!=frame){
            timedRaster_->Begin();
            timedDrawFrame_=frame;
        }
        DrawCapture(*timedRaster_,target,static_cast<float>(alpha)/255.0f);
        return true;
    }
    void ReleaseTimed()override{
        if(!timedRaster_)return;
        if(!device_.resourceChangesAllowed())throw std::logic_error("timed Scene CG release requires an idle Vulkan device");
        host_.WaitIdle();
        timedRaster_.reset();
        for(auto& target:timedTargets_)target.reset();
        timedCaptureFrame_=timedDrawFrame_=0;
        timedCaptureIndex_=timedTargetCount;
    }
private:
    void Capture(VulkanRenderTexture& destinationImage) {
        CopySceneColor(host_,device_,destinationImage);
    }
    static void DrawCapture(AtomicRaster& raster,const VulkanRenderTexture& target,float alpha){
        const std::array<float,4> color{1,1,1,alpha};
        AtomicMesh quad;quad.vertices={{{-1,-1,0},{0,0},color},{{3,-1,0},{2,0},color},{{-1,3,0},{0,2},color}};
        quad.indices={0,1,2};quad.batches.push_back({0,3,{1,1,1,1},nullptr});
        const std::array<float,16> identity{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
        raster.DrawWithRenderTexture(quad,identity,target);
    }
    bool DrawShader(ShaderProfile profile){
        auto* target=dynamic_cast<VulkanRenderTexture*>(target_.get());
        if(profile_!=profile || !target || !raster_ || !captureFrame_ || captureFrame_!=device_.info().framesBegun)
            throw std::logic_error("Scene CG source frame is unavailable");
        raster_->Begin();DrawCapture(*raster_,*target,1);captureFrame_=0;return true;
    }
    void Retire(){if(target_ || raster_){host_.WaitIdle();target_.reset();raster_.reset();}captureFrame_=0;}
public:
    bool DrawOldTv()override{return DrawShader(ShaderProfile::oldTv);}
    bool DrawInvert()override{return DrawShader(ShaderProfile::invert);}
    bool DrawBlur()override{return DrawShader(ShaderProfile::blur);}
    void Release()override{Retire();profile_=ShaderProfile::none;}
    void Abandon()override{
        (void)target_.release();(void)raster_.release();profile_=ShaderProfile::none;captureFrame_=0;
        (void)timedRaster_.release();
        for(auto& target:timedTargets_)(void)target.release();
        timedCaptureFrame_=timedDrawFrame_=0;
        timedCaptureIndex_=timedTargetCount;
    }
    void Suspend(){Retire();}
};
class ChapterCg final:public portable::IChapterCg {
    std::function<std::filesystem::path()> root_;Backend backend_;portable::SceneCg cg_;
    bool Read(std::string_view path,std::vector<std::uint8_t>& output){
        std::string normalized(path);std::replace(normalized.begin(),normalized.end(),'/','\\');auto lower=normalized;
        for(auto& c:lower)if(c>='A'&&c<='Z')c=static_cast<char>(c-'A'+'a');constexpr std::string_view prefix="gamedata\\2d\\";
        if(!lower.starts_with(prefix))throw std::invalid_argument("CG resource is outside original 2d.cpk");
        const auto root=root_();if(root.empty())throw std::logic_error("CG game data root is not configured");
        std::ifstream stream(portable::ResolveOriginalPath(root/"2d.cpk"),std::ios::binary);if(!stream)throw std::runtime_error("cannot open original CG 2d.cpk");
        portable::PackageReader package(stream);auto bytes=package.ReadIfPresent(normalized.substr(prefix.size()),1024u*1024u);if(!bytes)return false;output=std::move(*bytes);return true;
    }
public:
    ChapterCg(Host& host,portable::RenderBackend& backend,std::function<std::filesystem::path()> root,std::filesystem::path vertex,std::filesystem::path fragment)
        :root_(std::move(root)),backend_(host,backend,std::move(vertex),std::move(fragment)),cg_([this](auto path,auto& out){return Read(path,out);},backend_){if(!root_)throw std::invalid_argument("CG root provider missing");}
    void Play(std::int32_t index)override{if(!cg_.Play(index))throw std::runtime_error("Scene CG: "+std::string(cg_.Diagnostic()));}
    void SetFrameElapsed(double elapsed)override{cg_.SetFrameElapsed(elapsed);}
    void Stop()override{cg_.Stop();}void Render()override{if(!cg_.Render())throw std::runtime_error("Scene CG: "+std::string(cg_.Diagnostic()));}
    void Reset()override{cg_.Close();}
    bool CanSuspendGraphics()const noexcept override{return !cg_.Active();}
    void SuspendGraphics()override{
        // The interface has no idle resume/rebind callback for the borrowed
        // Vulkan host. Never retire a live effect and silently lose its state.
        if(cg_.Active())throw std::logic_error("active Scene CG prevents Vulkan graphics suspension");
        cg_.Close();
    }
    void AbandonGraphics()noexcept override{try{cg_.Abandon();}catch(...){}}
    bool Active()const noexcept override{return cg_.Active();}std::string_view Diagnostic()const noexcept override{return cg_.Diagnostic();}
};
}
std::unique_ptr<portable::IChapterCg> CreateVulkanChapterCg(Host& host,portable::RenderBackend& backend,std::function<std::filesystem::path()> root,std::filesystem::path vertex,std::filesystem::path fragment){return std::make_unique<ChapterCg>(host,backend,std::move(root),std::move(vertex),std::move(fragment));}
}
