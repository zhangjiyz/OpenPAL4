#include "sdl_player_platform.h"
#include "binding.h"
#include "rmlui_frame_service.h"
#include "sdl_vulkan_host.h"
#include "vulkan_backend.h"
#include "vulkan_frame_capture.h"
#include "core/effects/screen_effect.h"
#include "core/base/frame_profile.h"
#include <RmlUi/Core.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace pal4::vulkan {
namespace {
class VulkanFrames final:public sdl_game::FramePlatform {
    Host& host_;portable::RenderDevice& device_;SDL_Window* window_;
    std::shared_ptr<PendingFrameCapture> pendingCapture_,pendingScene_,latestScene_,spareScene_;
    mutable std::vector<std::uint8_t> captured_;
    using Clock=std::chrono::steady_clock;
    Clock::time_point nextSceneCaptureAttempt_{};
public:
    VulkanFrames(Host& host,portable::RenderDevice& device,SDL_Window* window):host_(host),device_(device),window_(window){}
    ~VulkanFrames()override{if(pendingCapture_||pendingScene_||latestScene_)try{host_.WaitIdle();}catch(...){}}
    int RenderWidth()const override{return 800;}
    int RenderHeight()const override{return 600;}
    void Bind()const override{if(IsFrameActive(device_))return;captured_.clear();std::string error;if(!device_.setRenderTarget(nullptr,error))throw std::runtime_error(error);}
    void BeginFrame()const override{portable::profile::Scope timing("vulkan.begin_frame");std::string error;if(!device_.beginFrame({0,0,0,255},error))throw std::runtime_error(error);}
    void Present()const override{if(!IsFrameActive(device_))return;portable::profile::Scope timing("vulkan.present");std::string error;if(!device_.endFrame(error)||!device_.present(error))throw std::runtime_error(error);}
    bool ReadyToPresent() const noexcept override { return SdlHostSurfaceReady(host_); }
    std::vector<std::uint8_t> CaptureRgba()const override{
        if(IsFrameActive(device_))return CaptureAndPresent(host_,device_,RenderWidth(),RenderHeight());
        if(captured_.empty())throw std::logic_error("no captured Vulkan player frame");return captured_;
    }
    void RequestCapture()override{
        if(pendingCapture_)return;
        captured_.clear();
        auto capture=std::make_shared<PendingFrameCapture>(host_,device_,RenderWidth(),RenderHeight());
        SetFrameCaptureHooks(device_,[capture]{capture->Record();},[this,capture]{
            captured_=capture->Complete();
            pendingCapture_.reset();
        });
        pendingCapture_=std::move(capture);
    }
    bool RetainSceneFrame()override{
        if(pendingScene_)return true;
        const auto now=Clock::now();
        if(now<nextSceneCaptureAttempt_)return false;
        // The spare predates the latest scene submission. Switch waits the
        // corresponding older scene before it can submit that latest scene.
        auto capture=std::move(spareScene_);
        try{
            if(!capture || !capture->PrepareReuse(device_)){
                capture.reset(); // Free the old-size staging buffer before replacing it.
                capture=std::make_shared<PendingFrameCapture>(host_,device_,RenderWidth(),RenderHeight());
            }
        }catch(const FrameCaptureAllocationError& error){
            if(nextSceneCaptureAttempt_==Clock::time_point{})
                std::cerr<<"Scene snapshot unavailable: "<<error.what()<<'\n';
            nextSceneCaptureAttempt_=now+std::chrono::seconds(1);
            return false;
        }
        nextSceneCaptureAttempt_={};
        SplitFrameForSceneCapture(device_,[capture]{capture->Record(true);},[this,capture]{
            spareScene_=std::exchange(latestScene_,capture);
            pendingScene_.reset();
        });
        pendingScene_=std::move(capture);
        return true;
    }
    std::vector<std::uint8_t> LatestSceneRgba()const override{
        if(!latestScene_)throw std::logic_error("no presented Vulkan Scene frame available");
        return latestScene_->Complete();
    }
#ifdef __ANDROID__
    std::shared_ptr<PendingFrameCapture> secondary_;
    bool BeginSecondaryMenu(RmlVulkanHost& ui, unsigned units, std::function<void(std::vector<std::uint8_t>,int,int)> deliver, bool& routed) {
        routed = false;
        auto scene = latestScene_;
        if (!scene || !scene->CanRestore() || IsFrameActive(device_) || pendingCapture_) return false;
        // Use the physical menu size for both glyph rasterization and Vulkan.
        // Query the actual viewport after acquisition in case the surface resized.
        SetMainAspect4x3(device_,true,units);
        BeginFrame();
        if (!IsFrameActive(device_)) {
            SetMainAspect4x3(device_,false);
            return true;
        }
        const auto area = ActiveViewport(device_);
        const int width = int(area.extent.width), height = int(area.extent.height);
        ui.SetLogicalSize(width,height);
        std::shared_ptr<PendingFrameCapture> capture;
        // Acquisition can resize the surface. If the scene no longer fits or
        // readback allocation fails, leave a usable centered menu on primary.
        if (!scene->CanRestore()) scene.reset();
        if (scene && deliver) {
            try {
                if (!secondary_ || !secondary_->PrepareReuse(device_)) {
                    secondary_.reset();
                    secondary_ = std::make_shared<PendingFrameCapture>(host_,device_,width,height);
                }
                capture = secondary_;
            } catch (const FrameCaptureAllocationError&) { scene.reset(); }
        }
        routed = bool(scene);
        SetFrameCaptureHooks(device_, [scene,capture] {
            if (capture) capture->Record();
            if (scene) scene->Restore();
        }, [this,&ui,capture,width,height,deliver=std::move(deliver)] {
            SetMainAspect4x3(device_,false);
            ui.SetLogicalSize(0,0);
            if (capture) deliver(capture->ReadViewport(),width,height);
        });
        return true;
    }
#endif
    void HandleEvent(const SDL_Event& event)override{HandleSdlWindowEvent(host_,window_,event);}
};
}
struct SdlPlayerPlatform::Impl {
    std::unique_ptr<Host> host;std::unique_ptr<portable::RenderBackend> backend;
    RmlVulkanHost ui;RmlUiFrameService uiFrames;VulkanFrames frames;
    Impl(SDL_Window* w,const std::filesystem::path& vertex,const std::filesystem::path& fragment,
         std::string assets,const std::string& log,portable::UiReader reader)
        :host(CreateSdlHost(w)),backend(CreateVulkanBackend(*host,vertex,fragment)),
         ui(*host,backend->device(),vertex,fragment,std::move(assets),log,std::move(reader)),uiFrames(ui),frames(*host,backend->device(),w){
        SetMainAspect4x3(backend->device(),false);
    }
};
SdlPlayerPlatform::SdlPlayerPlatform(SDL_Window* window,const std::filesystem::path& vertex,const std::filesystem::path& fragment,
    std::string assets,const std::string& log,portable::UiReader reader)
    :impl_(std::make_unique<Impl>(window,vertex,fragment,std::move(assets),log,std::move(reader))){}
SdlPlayerPlatform::~SdlPlayerPlatform()=default;
void SdlPlayerPlatform::BindChapter(portable::ChapterHost& host,bool disableShadows){BindChapterRenderer(host,*impl_->backend,*impl_->host,true,disableShadows);}
portable::RenderBackend& SdlPlayerPlatform::Backend(){return *impl_->backend;}
Host& SdlPlayerPlatform::NativeHost(){return *impl_->host;}
Rml::Context& SdlPlayerPlatform::UiContext(){return impl_->ui.Context();}
sdl_game::UiFrameService& SdlPlayerPlatform::UiFrames(){return impl_->uiFrames;}
sdl_game::FramePlatform& SdlPlayerPlatform::Frames(){return impl_->frames;}
void SdlPlayerPlatform::DrawVideoFrame(std::span<const std::uint8_t> pixels,int width,int height){impl_->ui.DrawVideoFrame(pixels,width,height);}
void SdlPlayerPlatform::DrawSceneBackground(std::span<const std::uint8_t> pixels){
    // The snapshot covers the entire output and uses the readback's logical dimensions.
    impl_->ui.DrawVideoFrame(pixels,impl_->frames.RenderWidth(),impl_->frames.RenderHeight(),false);
}
#ifdef __ANDROID__
bool SdlPlayerPlatform::BeginSecondaryMenu(unsigned units, std::function<void(std::vector<std::uint8_t>,int,int)> deliver, bool& routed) {
    return impl_->frames.BeginSecondaryMenu(impl_->ui,units,std::move(deliver),routed);
}
#endif
void SdlPlayerPlatform::DrawScreenFade(const portable::ScreenFadeState& fade){
    if(!fade.active || fade.alpha<=0.f)return;
    const auto alpha=static_cast<std::uint8_t>(std::clamp(std::lround(fade.alpha),0l,255l));
    const auto premultiply=[alpha](std::uint8_t color){
        return static_cast<std::uint8_t>((color*alpha+127u)/255u);
    };
    const Rml::ColourbPremultiplied color{premultiply(fade.red),premultiply(fade.green),premultiply(fade.blue),alpha};
    auto& context=UiContext();
    const auto dimensions=context.GetDimensions();
    const auto width=static_cast<float>(dimensions.x),height=static_cast<float>(dimensions.y);
    UiFrames().Draw([&]{
        auto& manager=context.GetRenderManager();
        manager.PrepareRender(dimensions);
        struct Reset {Rml::RenderManager& manager;~Reset(){manager.ResetState();}} reset{manager};
        Rml::Mesh mesh;
        mesh.vertices={{{0.f,0.f},color,{}},{{width,0.f},color,{}},
                       {{width,height},color,{}},{{0.f,height},color,{}}};
        mesh.indices={0,1,2,0,2,3};
        auto geometry=manager.MakeGeometry(std::move(mesh));
        geometry.Render({});
    });
}
}
