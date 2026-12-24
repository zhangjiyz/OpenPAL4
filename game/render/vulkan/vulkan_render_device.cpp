#include "vulkan_render_device.h"
#ifdef PAL4_ANDROID_DUAL_SCREEN
#include "ports/android-ds/cpp/render_hooks.h"
#endif
#include "vulkan_render_texture.h"
#include "vulkan_texture_process.h"
#include "core/characters/actor_renderer.h"
#include "core/effects/frame_deferred.h"
#ifdef __SWITCH__
#include "core/base/frame_profile.h"
#endif
#include <algorithm>
#include <bit>
#include <cmath>
#include <exception>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace pal4::vulkan {
namespace {
bool Unavailable(std::string& error, const char* operation) { error=std::string("Vulkan ")+operation+" is not implemented"; return false; }
void Check(VkResult result,const char* operation) {
    if (result!=VK_SUCCESS) throw std::runtime_error(std::string(operation)+": VkResult "+std::to_string(result));
}
class Device final : public portable::RenderDevice {
public:
    explicit Device(Host& host):host_(host),shadowTextureProcess_(host,*this) {
        VkPhysicalDeviceProperties properties{}; vkGetPhysicalDeviceProperties(host.physicalDevice(),&properties);
        const auto extent=host_.extent();
        info_.width=static_cast<int>(extent.width);info_.height=static_cast<int>(extent.height);
        info_.videoDriver="SDL Vulkan"; info_.renderer=properties.deviceName;
        info_.version=std::to_string(VK_VERSION_MAJOR(properties.apiVersion))+"."+std::to_string(VK_VERSION_MINOR(properties.apiVersion));
        host_.BindSwapchainRetirement([this]{ReleaseSwapchainAttachments();});
    }
    ~Device() override {
        try { host_.WaitIdle(); } catch (...) {}
        host_.UnbindSwapchainRetirement();
        ReleaseSwapchainAttachments();
        ReleaseOffscreenFramebuffer();
        for(const auto& entry:renderPasses_)
            if(entry.second)vkDestroyRenderPass(host_.device(),entry.second,nullptr);
    }
    bool resourceChangesAllowed()const override { return !failed_ && !active_ && !ended_; }
    bool setRenderTarget(portable::RenderTexture* texture,std::string& error) override {
        if (!resourceChangesAllowed()) { error="cannot select target during a frame or after device failure"; return false; }
        auto* target=dynamic_cast<VulkanRenderTexture*>(texture);
        if(texture && (!target || &target->owner()!=this)){error="foreign Vulkan render target";return false;}
        if(selectedTarget_!=target && offscreenFramebuffer_){
            try {host_.WaitFrameSubmission();ReleaseOffscreenFramebuffer();}
            catch(const std::exception& e){failed_=true;error=e.what();return false;}
        }
        selectedTarget_=target;
        // Camera setup happens before beginFrame. Reflect the newly selected
        // target immediately rather than retaining the preceding offscreen size.
        const auto extent=target?target->extent():host_.extent();
        info_.width=static_cast<int>(extent.width);info_.height=static_cast<int>(extent.height);
        error.clear(); return true;
    }
    bool downsampleTexture(portable::RenderTexture& destination,portable::RenderTexture& source,std::string& e) override {return shadowTextureProcess_.Downsample(destination,source,e);}
    bool filterTexture(portable::RenderTexture& first,portable::RenderTexture& auxiliary,std::uint32_t iterations,std::string& e) override {return shadowTextureProcess_.Filter(first,auxiliary,iterations,e);}
    bool renderShadowProjection(portable::RenderTexture& source,const portable::ShadowProjectionInput& input,
                                const portable::ShadowProjectionQuery& query,portable::ShadowProjectionStats& result,
                                std::string& error) override {
        auto* texture=dynamic_cast<VulkanRenderTexture*>(&source);
        if(!active_ || shadowMask_ || !hasCamera_ || !projectionDraw_ || !texture ||
           &texture->owner()!=this || selectedTarget_==texture || !texture->hasColorContents() ||
           texture->options().format!=portable::RenderTextureFormat::rgb8){
            error="shadow projection requires a live camera pass and a completed same-device RGB mask";
            return false;
        }
        try {result=projectionDraw_(*texture,input,query);error.clear();return true;}
        catch(const std::exception& e){error=e.what();return false;}
    }
    void ShadowDraw(ShadowProjectionDraw draw){
        if(!resourceChangesAllowed())throw std::logic_error("Vulkan projection renderer requires an idle device");
        projectionDraw_=std::move(draw);
    }
    bool ActiveTarget(const VulkanRenderTexture& texture) const noexcept {return active_ && selectedTarget_==&texture;}
    bool renderShadowMask(portable::RenderTexture& target,portable::ActorRenderer& actor,const portable::RenderCamera& pose,std::string& error) override {
        if(!resourceChangesAllowed()){error="shadow mask requires an idle device";return false;}
        auto* texture=dynamic_cast<VulkanRenderTexture*>(&target);
        if(!texture||&texture->owner()!=this||texture->options().format!=portable::RenderTextureFormat::rgb8){error="shadow mask requires a same-device RGB target";return false;}
        auto* previous=selectedTarget_;const auto savedCamera=camera_;const bool savedHasCamera=hasCamera_;std::string stage;
        const auto restore=[&]{std::string ignored;if(active_){(void)endFrame(ignored);if(ended_)(void)present(ignored);}
            shadowMask_=false;(void)setRenderTarget(previous,ignored);if(savedHasCamera)(void)setCamera(savedCamera,ignored);else hasCamera_=false;};
        try {
            if(!setRenderTarget(texture,stage)||!setCamera(pose,stage))throw std::runtime_error(stage);
            shadowMask_=true;if(!beginFrame({0,0,0,255},stage))throw std::runtime_error(stage);
            actor.Render();if(!endFrame(stage)||!present(stage))throw std::runtime_error(stage);shadowMask_=false;
            if(!setRenderTarget(previous,stage))throw std::runtime_error(stage);
            if(savedHasCamera&&!setCamera(savedCamera,stage))throw std::runtime_error(stage);
            if(!savedHasCamera)hasCamera_=false;error.clear();return true;
        }catch(const std::exception& e){restore();error=e.what();return false;}
    }
    bool setCamera(const portable::RenderCamera& camera,std::string& e) override {
        const auto finite=[](const auto& a){for(float v:a)if(!std::isfinite(v))return false;return true;};
        if(!finite(camera.eye)||!finite(camera.right)||!finite(camera.up)||!finite(camera.at)||!finite(camera.viewWindow)||
           !std::isfinite(camera.nearPlane)||!std::isfinite(camera.farPlane)||camera.nearPlane<=0 ||
           camera.farPlane<=camera.nearPlane||camera.viewWindow[0]<=0||camera.viewWindow[1]<=0) {
            e="invalid Vulkan camera";return false;
        }
        if(active_ || ended_){e="camera changes require an idle frame";return false;}
        if(camera.projection!=portable::RenderProjection::perspective && camera.projection!=portable::RenderProjection::parallel){e="invalid camera projection";return false;}
        try {if(cameraUpdate_)cameraUpdate_(camera);}catch(const std::exception& ex){e=ex.what();return false;}
        camera_=camera;viewProjection_.reset();hasCamera_=true;e.clear();return true;
    }
    std::optional<portable::RenderCamera> observedCamera() const override {
        return hasCamera_?std::optional<portable::RenderCamera>(camera_):std::nullopt;
    }
    bool classifySphere(const std::array<float,4>& sphere,portable::SphereVisibility& result,std::string& e) override {
        if(!hasCamera_ || !std::isfinite(sphere[0]) || !std::isfinite(sphere[1]) || !std::isfinite(sphere[2]) ||
           !std::isfinite(sphere[3]) || sphere[3]<0) {e="invalid camera or sphere";return false;}
        const auto& c=camera_;const float d[]={sphere[0]-c.eye[0],sphere[1]-c.eye[1],sphere[2]-c.eye[2]};
        const auto dot=[&](const auto& a){return a[0]*d[0]+a[1]*d[1]+a[2]*d[2];};
        const float x=dot(c.right),y=dot(c.up),z=dot(c.at),r=sphere[3];bool boundary=false;
        const auto plane=[&](float signedDistance){if(signedDistance < -r)return false;if(signedDistance<=r)boundary=true;return true;};
        if(!plane(z-c.nearPlane)||!plane(c.farPlane-z)){result=portable::SphereVisibility::outside;e.clear();return true;}
        if(c.projection==portable::RenderProjection::perspective){
            const float nx=std::sqrt(1+c.viewWindow[0]*c.viewWindow[0]),ny=std::sqrt(1+c.viewWindow[1]*c.viewWindow[1]);
            if(!plane((z*c.viewWindow[0]+x)/nx)||!plane((z*c.viewWindow[0]-x)/nx)||
               !plane((z*c.viewWindow[1]+y)/ny)||!plane((z*c.viewWindow[1]-y)/ny)){
                result=portable::SphereVisibility::outside;e.clear();return true;}
        }else if(!plane(c.viewWindow[0]+x)||!plane(c.viewWindow[0]-x)||!plane(c.viewWindow[1]+y)||!plane(c.viewWindow[1]-y)){
            result=portable::SphereVisibility::outside;e.clear();return true;
        }
        result=boundary?portable::SphereVisibility::boundary:portable::SphereVisibility::inside;e.clear();return true;
    }
    std::array<float,2> projectCameraScreen(const std::array<float,3>& point)const override {
        // Projection is CPU-only and gameplay can request floating-text
        // coordinates between frames. The last synchronized camera and its
        // current target viewport remain valid after frame presentation.
        if(!hasCamera_)throw std::logic_error("camera screen projection requires a synchronized Vulkan camera");
        for(float value:point)if(!std::isfinite(value))throw std::invalid_argument("nonfinite camera projection point");
        const auto& c=camera_;const float delta[]{point[0]-c.eye[0],point[1]-c.eye[1],point[2]-c.eye[2]};
        const auto dot=[&](const auto& axis){return axis[0]*delta[0]+axis[1]*delta[1]+axis[2]*delta[2];};
        const auto x=dot(c.right),y=dot(c.up),z=dot(c.at);
        const auto missing=std::numeric_limits<float>::max();
        if(z<c.nearPlane || z>c.farPlane)return {missing,missing};
        // Rml overlays consume physical pixels relative to this viewport.
        // The VK draw matrix already includes both view-window scales. The
        // legacy extra inverse X scale is unity only at the authored 4:3 fit.
        const auto area=ProjectionViewport();
        const double depth=c.projection==portable::RenderProjection::perspective?z:1.0;
        return {static_cast<float>((.5-.5*x/(depth*c.viewWindow[0]))*area.extent.width),
                static_cast<float>((.5-.5*y/(depth*c.viewWindow[1]))*area.extent.height)};
    }
    bool setAmbientLight(const std::array<float,4>& color,std::string& e) override {
        if(!resourceChangesAllowed()){e="ambient light requires an idle device";return false;}
        for(float value:color)if(!std::isfinite(value)||value<0){e="invalid ambient light color";return false;}
        if(!ambientCallback_)return Unavailable(e,"ambient light owner");
        try{ambientCallback_(color);}catch(const std::exception& ex){e=ex.what();return false;}
        ambient_=color;e.clear();return true;
    }
    std::optional<std::array<float,4>> ambientLight() const override {
        if(!resourceChangesAllowed())throw std::logic_error("ambient light query requires an idle device");return ambient_;
    }
    std::array<float,4> FrameAmbient()const {return ambient_.value_or(std::array<float,4>{0,0,0,0});}
    bool clearAmbientLight(std::string& e) override {
        if(!resourceChangesAllowed()){e="ambient retirement requires an idle device";return false;}
        if(!ambientCallback_)return Unavailable(e,"ambient light owner");
        try{ambientCallback_(std::nullopt);}catch(const std::exception& ex){e=ex.what();return false;}
        ambient_.reset();e.clear();return true;
    }
    portable::RenderFogRuntimeState sceneFogState()const override {
        if(failed_)throw std::logic_error("fog state is unavailable after device failure");return fog_;
    }
    bool setSceneFogState(const portable::RenderFogRuntimeState& state,std::string& e) override {
        if(!active_){e="scene fog state requires an active frame";return false;}
        const auto mode=static_cast<int>(state.mode);
        if(mode<0 || mode>static_cast<int>(portable::RenderFogMode::linear)){e="invalid Vulkan fog mode";return false;}
        for(auto value:state.parameters)if(!std::isfinite(std::bit_cast<float>(value))){e="nonfinite Vulkan fog parameter";return false;}
        const float start=std::bit_cast<float>(state.parameters[0]),end=std::bit_cast<float>(state.parameters[1]);
        const float density=std::bit_cast<float>(state.parameters[2]),factor=std::bit_cast<float>(state.parameters[3]);
        if(density<0 || factor<0 || factor>1 || (state.mode==portable::RenderFogMode::linear && start==end)){
            e="invalid Vulkan fog range, density or factor";return false;}
        fog_=state;e.clear();return true;
    }
    bool beginFrame(const std::array<std::uint8_t,4>& color,std::string& error) override {
        if (failed_) { error="Vulkan frame device failed and must be recreated"; return false; }
        if (active_ || ended_) { error="frame already active or awaiting presentation"; return false; }
        try {
            renderPass_=VK_NULL_HANDLE;resumedPass_=VK_NULL_HANDLE;framebuffer_=VK_NULL_HANDLE;
            if(selectedTarget_)host_.BeginOffscreen();
            else if (!host_.BeginFrame()) {
#ifdef __ANDROID__
                // Android can withdraw the Java Surface before SDL delivers
                // the pause event. No command buffer or image is held here.
                throw portable::FrameDeferred{};
#else
                error="Vulkan surface is unavailable or resizing"; return false;
#endif
            }
            if(!selectedTarget_ && !depth_.view)CreateMainAttachments();
            renderPass_=RenderPass(false);
            const auto extent=selectedTarget_?selectedTarget_->extent():host_.extent();frameExtent_=extent;
            if(shadowMask_ && selectedTarget_ && host_.queuedShadowPasses()){
                // Avoid destroying a framebuffer every mask. Its attachments
                // outlive all queued draws, even across swapchain recreation.
                framebuffer_=selectedTarget_->ShadowFramebuffer(renderPass_);
            }else{
                const auto output=selectedTarget_?selectedTarget_->colorView():host_.currentImageView();
                auto& cached=selectedTarget_?offscreenFramebuffer_:swapchainFramebuffers_[output];
                if(!cached){
                    const bool resolve=Samples()!=VK_SAMPLE_COUNT_1_BIT;
                    const VkImageView views[]={resolve?msaaColor_.view:output,selectedTarget_?selectedTarget_->depthView():depth_.view,output};
                    VkFramebufferCreateInfo framebuffer{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
                    framebuffer.renderPass=renderPass_;
                    framebuffer.attachmentCount=resolve?3:2;
                    framebuffer.pAttachments=views;
                    framebuffer.width=extent.width;
                    framebuffer.height=extent.height;
                    framebuffer.layers=1;
                    Check(vkCreateFramebuffer(host_.device(),&framebuffer,nullptr,&cached),"create framebuffer");
                }
                framebuffer_=cached;
            }
            VkClearValue clear[2]{}; for (unsigned i=0;i<4;++i) clear[0].color.float32[i]=color[i]/255.0f; clear[1].depthStencil={1.0f,0};
            VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO}; begin.renderPass=renderPass_; begin.framebuffer=framebuffer_;
            begin.renderArea.extent=extent; begin.clearValueCount=2; begin.pClearValues=clear;
            vkCmdBeginRenderPass(host_.commandBuffer(),&begin,VK_SUBPASS_CONTENTS_INLINE);
            active_=true;
#ifdef __SWITCH__
            {portable::profile::Scope timing("vulkan.begin.camera_update");
#endif
            if(cameraBegin_)cameraBegin_();
#ifdef __SWITCH__
            }
#endif
            ++info_.framesBegun; info_.width=static_cast<int>(extent.width); info_.height=static_cast<int>(extent.height); error.clear(); return true;
        } catch (const portable::FrameDeferred&) {throw;}
        catch (const std::exception& e) {failed_=true; error=e.what(); return false;}
    }
    bool resumeAfterExternalDraw(std::string& e) override {return Unavailable(e,"external draw resumption");}
    bool captureRgba(std::vector<std::uint8_t>&,std::string& e) override {return Unavailable(e,"frame capture");}
    bool endFrame(std::string& error) override {
        if (!active_) {error="no active Vulkan frame"; return false;}
        try {
            if(cameraEnd_)cameraEnd_();
            if(!selectedTarget_ && mainFrameOverlay_)mainFrameOverlay_();
        }catch(const std::exception& e){failed_=true;error=e.what();return false;}
        vkCmdEndRenderPass(host_.commandBuffer()); active_=false; ended_=true;
        try{for(auto& capture:frameCaptures_)capture.first();}catch(const std::exception& e){failed_=true;error=e.what();return false;}
        error.clear(); return true;
    }
    bool discardCompletedFrame(std::string& error) override {
        if (failed_) {error="Vulkan frame device failed and must be recreated";return false;}
        if (!ended_ || active_) {error="no completed Vulkan frame";return false;}
        try {
            host_.DiscardFrame();
            ended_=false;
            frameCaptures_.clear();sceneCaptureCompletions_.clear();
            renderPass_=VK_NULL_HANDLE;resumedPass_=VK_NULL_HANDLE;framebuffer_=VK_NULL_HANDLE;
            error.clear();return true;
        } catch(const std::exception& e) {failed_=true;error=e.what();return false;}
    }
    bool present(std::string& error) override {
        if (!ended_) {error="no completed Vulkan frame"; return false;}
        try {
            if(selectedTarget_){
                host_.SubmitOffscreen();
                selectedTarget_->MarkColorWritten();
            }else host_.SubmitAndPresent();
            ended_=false; ++info_.framesPresented;
            auto sceneCompletions=std::move(sceneCaptureCompletions_);sceneCaptureCompletions_.clear();for(auto& complete:sceneCompletions)complete();
            auto captures=std::exchange(frameCaptures_,{});
            for(auto& capture:captures)capture.second();
            error.clear(); return true;}
        catch (const std::exception& e) {failed_=true; error=e.what(); return false;}
    }
    const portable::RenderDeviceInfo& info()const override {return info_;}
    std::array<VkFormat,2> AttachmentFormats() const {
        if(!active_)throw std::logic_error("attachment formats require an active Vulkan frame");
        return {selectedTarget_?selectedTarget_->colorFormat():host_.format(),selectedTarget_?selectedTarget_->depthFormat():depthFormat_};
    }
    void ConfigureSamples(unsigned requested,std::function<void(unsigned,unsigned)> report) {
        if(active_ || ended_ || depth_.view)throw std::logic_error("configure Vulkan samples before drawing");
        if(requested!=0 && requested!=2 && requested!=4)throw std::invalid_argument("invalid main sample count");
        requestedSamples_=requested;
        reportSamples_=std::move(report);
    }
    VkSampleCountFlagBits Samples() const {return selectedTarget_?VK_SAMPLE_COUNT_1_BIT:mainSamples_;}
    VkRenderPass ActivePass() const {
        if (!active_ || !renderPass_) throw std::logic_error("no active Vulkan render pass");
        return resumedPass_ ? resumedPass_ : renderPass_;
    }
    VkExtent2D Extent() const {if(!active_)throw std::logic_error("no active Vulkan frame");return frameExtent_;}
#ifdef PAL4_ANDROID_DUAL_SCREEN
    VkExtent2D menuSize{};
#endif
    VkRect2D ViewportForExtent(VkExtent2D e) const {
#ifdef PAL4_ANDROID_DUAL_SCREEN
        if(!selectedTarget_ && menuSize.width && menuSize.height){
            // Fit the lower display inside the swapchain before RmlUi lays out the page.
            const double scale=std::min({1.,double(e.width)/menuSize.width,double(e.height)/menuSize.height});
            const auto w=std::max(1u,unsigned(menuSize.width*scale+.5));
            const auto h=std::max(1u,unsigned(menuSize.height*scale+.5));
            return {{int((e.width-w)/2),int((e.height-h)/2)},{w,h}};
        }
#endif
        if(!aspect4x3_||selectedTarget_)return {{0,0},e};
        auto unit=std::min(e.width/4,e.height/3);if(!unit)throw std::logic_error("Vulkan viewport too small");
        const auto width=unit*4,height=unit*3;return {{static_cast<std::int32_t>((e.width-width)/2),static_cast<std::int32_t>((e.height-height)/2)},{width,height}};
    }
    VkRect2D Viewport() const {return ViewportForExtent(Extent());}
    VkRect2D ProjectionViewport() const {
        const auto extent=active_?frameExtent_:(selectedTarget_?selectedTarget_->extent():host_.extent());
        if(!extent.width || !extent.height)throw std::logic_error("projection viewport is unavailable");
        return ViewportForExtent(extent);
    }
    void MainAspect4x3(bool enabled){if(!resourceChangesAllowed())throw std::logic_error("viewport policy requires an idle frame");aspect4x3_=enabled;}
    bool Active() const noexcept {return active_;}
    bool Perspective() const {if(!hasCamera_)throw std::logic_error("Vulkan fog camera is not set");return camera_.projection==portable::RenderProjection::perspective;}
    portable::RenderTexture* SelectedTarget() const noexcept {return selectedTarget_;}
    bool ShadowMask() const noexcept {return shadowMask_;}
    std::array<float,16> ViewProjection() const {
        if(!hasCamera_)throw std::logic_error("Vulkan camera is not set");
        if(viewProjection_)return *viewProjection_;
        const auto& c=camera_;const auto dot=[&](const auto& a){return a[0]*c.eye[0]+a[1]*c.eye[1]+a[2]*c.eye[2];};
        const std::array<float,16> view={c.right[0],c.up[0],c.at[0],0,c.right[1],c.up[1],c.at[1],0,
            c.right[2],c.up[2],c.at[2],0,-dot(c.right),-dot(c.up),-dot(c.at),1};
        std::array<float,16> projection{};// RenderWare camera right maps to screen left; Vulkan Y is inverted separately.
        projection[0]=-1/c.viewWindow[0];projection[5]=-1/c.viewWindow[1];
        if(c.projection==portable::RenderProjection::perspective){projection[10]=c.farPlane/(c.farPlane-c.nearPlane);
            projection[11]=1;projection[14]=-c.nearPlane*c.farPlane/(c.farPlane-c.nearPlane);}
        else {projection[10]=1/(c.farPlane-c.nearPlane);projection[14]=-c.nearPlane/(c.farPlane-c.nearPlane);projection[15]=1;}
        std::array<float,16> out{};for(unsigned column=0;column<4;++column)for(unsigned row=0;row<4;++row)
            for(unsigned k=0;k<4;++k)out[column*4+row]+=projection[k*4+row]*view[column*4+k];
        viewProjection_=out;
        return out;
    }
    void CameraCallbacks(std::function<void(const portable::RenderCamera&)> update,std::function<void()> begin,std::function<void()> end) {
        if(active_||ended_)throw std::logic_error("camera callbacks require an idle frame");
        cameraUpdate_=std::move(update);cameraBegin_=std::move(begin);cameraEnd_=std::move(end);
    }
    void AmbientCallback(std::function<void(const std::optional<std::array<float,4>>&)> callback) {
        if(!resourceChangesAllowed())throw std::logic_error("ambient callback requires an idle frame");ambientCallback_=std::move(callback);
    }
    void CaptureHooks(std::function<void()> record,std::function<void()> complete){
        if(!active_||selectedTarget_||!record||!complete)throw std::logic_error("capture hooks require an active main frame");
        frameCaptures_.emplace_back(std::move(record),std::move(complete));
    }
    void MainFrameOverlay(std::function<void()> draw){mainFrameOverlay_=std::move(draw);}
    void SplitForSceneCapture(std::function<void()> record,std::function<void()> complete) {
        if(!active_ || selectedTarget_ || !record || !complete)
            throw std::logic_error("scene capture requires an active main Vulkan pass");
        sceneCaptureCompletions_.reserve(sceneCaptureCompletions_.size()+1);
        resumedPass_=RenderPass(true);
        auto command=host_.commandBuffer();
        vkCmdEndRenderPass(command);
        VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        begin.renderPass=resumedPass_;begin.framebuffer=framebuffer_;begin.renderArea.extent=frameExtent_;
        try {record();}
        catch (...) {vkCmdBeginRenderPass(command,&begin,VK_SUBPASS_CONTENTS_INLINE);throw;}
        vkCmdBeginRenderPass(command,&begin,VK_SUBPASS_CONTENTS_INLINE);
        sceneCaptureCompletions_.push_back(std::move(complete));
    }
private:
    VkRenderPass RenderPass(bool resume) {
        const auto colorFormat=selectedTarget_?selectedTarget_->colorFormat():host_.format();
        const auto depthFormat=selectedTarget_?selectedTarget_->depthFormat():depthFormat_;
        const auto key=std::tuple{colorFormat,depthFormat,selectedTarget_!=nullptr,resume,Samples()};
        auto& pass=renderPasses_[key];
        if(!pass)pass=CreateRenderPass(resume);
        return pass;
    }
    VkRenderPass CreateRenderPass(bool resume) {
        const auto samples=Samples();
        const bool resolve=samples!=VK_SAMPLE_COUNT_1_BIT;
        VkAttachmentDescription attachments[3]{};
        auto& color=attachments[0];
        color.format=selectedTarget_?selectedTarget_->colorFormat():host_.format();
        color.samples=samples;
        color.loadOp=resume?VK_ATTACHMENT_LOAD_OP_LOAD:VK_ATTACHMENT_LOAD_OP_CLEAR;
        color.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
        color.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;color.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
        color.initialLayout=resume?kMainImageLayout:VK_IMAGE_LAYOUT_UNDEFINED;
        color.finalLayout=selectedTarget_?VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:kMainImageLayout;
        auto& depth=attachments[1];
        depth.format=selectedTarget_?selectedTarget_->depthFormat():depthFormat_;
        depth.samples=samples;
        depth.loadOp=resume?VK_ATTACHMENT_LOAD_OP_LOAD:VK_ATTACHMENT_LOAD_OP_CLEAR;
        depth.storeOp=selectedTarget_?VK_ATTACHMENT_STORE_OP_DONT_CARE:VK_ATTACHMENT_STORE_OP_STORE;
        depth.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;depth.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
        depth.initialLayout=resume?VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:VK_IMAGE_LAYOUT_UNDEFINED;
        depth.finalLayout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        // A mid-frame capture reads the resolved swapchain image. Preserve
        // per-sample colour and depth across the subsequent LOAD pass.
        const VkAttachmentReference resolved{2,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        if(resolve){
            auto& output=attachments[2];
            output=color;
            output.samples=VK_SAMPLE_COUNT_1_BIT;
            output.loadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            color.initialLayout=resume?VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:VK_IMAGE_LAYOUT_UNDEFINED;
            color.finalLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        }
        const VkAttachmentReference colorReference{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        const VkAttachmentReference depthReference{1,VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;
        if(resolve)subpass.pResolveAttachments=&resolved;
        subpass.colorAttachmentCount=1;subpass.pColorAttachments=&colorReference;subpass.pDepthStencilAttachment=&depthReference;
        constexpr VkPipelineStageFlags attachmentStages=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
            VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        constexpr VkAccessFlags attachmentWrites=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        constexpr VkAccessFlags attachmentReads=VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
        VkSubpassDependency dependencies[2]{};
        dependencies[0]={VK_SUBPASS_EXTERNAL,0,attachmentStages,attachmentStages,attachmentWrites,attachmentReads|attachmentWrites,0};
        if(selectedTarget_ && host_.queuedShadowPasses()){
            // A previous scene may still sample the mask. Order reuse of
            // its attachments (including implicit transitions) after readers.
            dependencies[0].srcStageMask=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
            dependencies[0].srcAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
        }
        dependencies[1]={0,VK_SUBPASS_EXTERNAL,attachmentStages,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT|VK_PIPELINE_STAGE_TRANSFER_BIT,
            attachmentWrites,VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_TRANSFER_READ_BIT,0};
        VkRenderPassCreateInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        info.attachmentCount=resolve?3:2;info.pAttachments=attachments;info.subpassCount=1;info.pSubpasses=&subpass;
        info.dependencyCount=2;info.pDependencies=dependencies;
        VkRenderPass pass{};
        Check(vkCreateRenderPass(host_.device(),&info,nullptr,&pass),resume?"create load render pass":"create clear render pass");
        return pass;
    }
    struct Attachment {
        VkImage image{};
        VkDeviceMemory memory{};
        VkImageView view{};
        void Release(VkDevice device) noexcept {
            if(view)vkDestroyImageView(device,view,nullptr);
            if(image)vkDestroyImage(device,image,nullptr);
            if(memory)vkFreeMemory(device,memory,nullptr);
            *this={};
        }
    };
    VkSampleCountFlags SupportedSamples(VkFormat format,VkImageUsageFlags usage) const {
        VkImageFormatProperties caps{};
        const auto result=vkGetPhysicalDeviceImageFormatProperties(host_.physicalDevice(),format,VK_IMAGE_TYPE_2D,
            VK_IMAGE_TILING_OPTIMAL,usage,0,&caps);
        const auto extent=host_.extent();
        if(result!=VK_SUCCESS || extent.width>caps.maxExtent.width || extent.height>caps.maxExtent.height)return 0;
        return caps.sampleCounts;
    }
    void CreateMainAttachments() {
        for (auto format : {VK_FORMAT_D32_SFLOAT, VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D16_UNORM}) {
            VkFormatProperties props{}; vkGetPhysicalDeviceFormatProperties(host_.physicalDevice(),format,&props);
            if (props.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) {depthFormat_=format; break;}
        }
        if (depthFormat_==VK_FORMAT_UNDEFINED) throw std::runtime_error("no Vulkan depth attachment format");
        VkSampleCountFlags mask=0;
        if(requestedSamples_ || reportSamples_){
            VkPhysicalDeviceProperties props{};
            vkGetPhysicalDeviceProperties(host_.physicalDevice(),&props);
            mask=props.limits.framebufferColorSampleCounts & props.limits.framebufferDepthSampleCounts &
                SupportedSamples(host_.format(),VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) &
                SupportedSamples(depthFormat_,VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT) &
                (VK_SAMPLE_COUNT_2_BIT|VK_SAMPLE_COUNT_4_BIT);
        }
        for(auto samples:{VK_SAMPLE_COUNT_4_BIT,VK_SAMPLE_COUNT_2_BIT,VK_SAMPLE_COUNT_1_BIT}){
            if(samples!=VK_SAMPLE_COUNT_1_BIT && (samples>requestedSamples_ || !(mask&samples)))continue;
            mainSamples_=samples;
            try {
                CreateAttachment(depth_,depthFormat_,VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,VK_IMAGE_ASPECT_DEPTH_BIT);
                if(samples!=VK_SAMPLE_COUNT_1_BIT)
                    CreateAttachment(msaaColor_,host_.format(),VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,VK_IMAGE_ASPECT_COLOR_BIT);
            }catch(const std::runtime_error&){
                depth_.Release(host_.device());
                msaaColor_.Release(host_.device());
                if(samples==VK_SAMPLE_COUNT_1_BIT)throw;
                continue;
            }
            if(reportSamples_)reportSamples_(mask,samples);
            return;
        }
    }
    void CreateAttachment(Attachment& out,VkFormat format,VkImageUsageFlags usage,VkImageAspectFlags aspect) {
        const auto extent=host_.extent(); VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        image.imageType=VK_IMAGE_TYPE_2D; image.format=format; image.extent={extent.width,extent.height,1};
        image.mipLevels=1; image.arrayLayers=1; image.samples=mainSamples_; image.tiling=VK_IMAGE_TILING_OPTIMAL;
        image.usage=usage; image.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
        Check(vkCreateImage(host_.device(),&image,nullptr,&out.image),"create attachment image");
        VkMemoryRequirements req{}; vkGetImageMemoryRequirements(host_.device(),out.image,&req);
        VkPhysicalDeviceMemoryProperties props{}; vkGetPhysicalDeviceMemoryProperties(host_.physicalDevice(),&props);
        std::uint32_t index=props.memoryTypeCount;
        for(std::uint32_t i=0;i<props.memoryTypeCount;++i) if((req.memoryTypeBits & (1u<<i)) && (props.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)){index=i;break;}
#ifdef __SWITCH__
        if(index==props.memoryTypeCount)for(std::uint32_t i=0;i<props.memoryTypeCount;++i)if(req.memoryTypeBits&(1u<<i)){index=i;break;}
#endif
        if(index==props.memoryTypeCount) throw std::runtime_error("no device-local Vulkan attachment memory");
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; allocation.allocationSize=req.size; allocation.memoryTypeIndex=index;
        Check(vkAllocateMemory(host_.device(),&allocation,nullptr,&out.memory),"allocate attachment memory");
        Check(vkBindImageMemory(host_.device(),out.image,out.memory,0),"bind attachment memory");
        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO}; view.image=out.image; view.viewType=VK_IMAGE_VIEW_TYPE_2D;
        view.format=format; view.subresourceRange={aspect,0,1,0,1};
        Check(vkCreateImageView(host_.device(),&view,nullptr,&out.view),"create attachment view");
    }
    void ReleaseSwapchainAttachments() noexcept {
        for(const auto& entry:swapchainFramebuffers_)
            if(entry.second)vkDestroyFramebuffer(host_.device(),entry.second,nullptr);
        swapchainFramebuffers_.clear();
        depth_.Release(host_.device());
        msaaColor_.Release(host_.device());
        depthFormat_=VK_FORMAT_UNDEFINED;
        mainSamples_=VK_SAMPLE_COUNT_1_BIT;
    }
    void ReleaseOffscreenFramebuffer() noexcept {
        if(offscreenFramebuffer_)vkDestroyFramebuffer(host_.device(),offscreenFramebuffer_,nullptr);
        offscreenFramebuffer_=VK_NULL_HANDLE;
    }
    Host& host_;
    ShadowTextureProcess shadowTextureProcess_;
    VulkanRenderTexture* selectedTarget_{};VkExtent2D frameExtent_{};
    bool aspect4x3_{};
    VkRenderPass renderPass_{},resumedPass_{}; VkFramebuffer framebuffer_{};
    std::map<std::tuple<VkFormat,VkFormat,bool,bool,VkSampleCountFlagBits>,VkRenderPass> renderPasses_;
    std::map<VkImageView,VkFramebuffer> swapchainFramebuffers_;
    VkFramebuffer offscreenFramebuffer_{};
    VkFormat depthFormat_{};
    Attachment depth_,msaaColor_;
    VkSampleCountFlagBits mainSamples_=VK_SAMPLE_COUNT_1_BIT;
    unsigned requestedSamples_{};
    std::function<void(unsigned,unsigned)> reportSamples_;
    bool active_{},ended_{},failed_{},shadowMask_{};
    portable::RenderCamera camera_{}; bool hasCamera_{};
    mutable std::optional<std::array<float,16>> viewProjection_;
    std::function<void(const portable::RenderCamera&)> cameraUpdate_;std::function<void()> cameraBegin_,cameraEnd_;
    std::function<void(const std::optional<std::array<float,4>>&)> ambientCallback_;std::optional<std::array<float,4>> ambient_;
    std::function<void()> mainFrameOverlay_;
    std::vector<std::pair<std::function<void()>,std::function<void()>>> frameCaptures_;
    std::vector<std::function<void()>> sceneCaptureCompletions_;
    ShadowProjectionDraw projectionDraw_;
    portable::RenderFogRuntimeState fog_{};
    portable::RenderDeviceInfo info_;
};
}
std::unique_ptr<portable::RenderDevice> CreateRenderDevice(Host& host) {return std::make_unique<Device>(host);}
void ConfigureMainSamples(portable::RenderDevice& device,unsigned requested,std::function<void(unsigned,unsigned)> report) {
    auto* native=dynamic_cast<Device*>(&device);
    if(!native)throw std::invalid_argument("render device is not a Vulkan device");
    native->ConfigureSamples(requested,std::move(report));
}
VkSampleCountFlagBits ActiveSampleCount(portable::RenderDevice& device) {
    auto* native=dynamic_cast<Device*>(&device);
    if(!native)throw std::invalid_argument("render device is not a Vulkan device");
    return native->Samples();
}
std::array<VkFormat,2> ActiveAttachmentFormats(portable::RenderDevice& device) {
    auto* native=dynamic_cast<Device*>(&device);if(!native)throw std::invalid_argument("render device is not a Vulkan device");return native->AttachmentFormats();
}
VkRenderPass ActiveRenderPass(portable::RenderDevice& device) {
    auto* native=dynamic_cast<Device*>(&device);
    if (!native) throw std::invalid_argument("render device is not a Vulkan device");
    return native->ActivePass();
}
VkExtent2D ActiveExtent(portable::RenderDevice& device) {
    auto* native=dynamic_cast<Device*>(&device);if(!native)throw std::invalid_argument("render device is not a Vulkan device");return native->Extent();
}
VkRect2D ActiveViewport(portable::RenderDevice& device) {
    auto* native=dynamic_cast<Device*>(&device);if(!native)throw std::invalid_argument("render device is not a Vulkan device");return native->Viewport();
}
VkRect2D ProjectionViewport(portable::RenderDevice& device) {
    auto* native=dynamic_cast<Device*>(&device);if(!native)throw std::invalid_argument("render device is not a Vulkan device");return native->ProjectionViewport();
}
void SetMainAspect4x3(portable::RenderDevice& device,bool enabled) {
    auto* native=dynamic_cast<Device*>(&device);if(!native)throw std::invalid_argument("render device is not a Vulkan device");native->MainAspect4x3(enabled);
}
#ifdef PAL4_ANDROID_DUAL_SCREEN
void SetMenuViewport(portable::RenderDevice& device,VkExtent2D size){
    auto& native=dynamic_cast<Device&>(device);
    if(!native.resourceChangesAllowed())throw std::logic_error("menu viewport requires an idle frame");
    native.menuSize=size;
}
#endif
portable::RenderTexture* SelectedRenderTarget(portable::RenderDevice& device) {
    auto* native=dynamic_cast<Device*>(&device);if(!native)throw std::invalid_argument("render device is not a Vulkan device");return native->SelectedTarget();
}
bool CurrentCameraPerspective(portable::RenderDevice& device) {
    auto* native=dynamic_cast<Device*>(&device);if(!native)throw std::invalid_argument("render device is not a Vulkan device");return native->Perspective();
}
bool IsFrameActive(portable::RenderDevice& device) {
    auto* native=dynamic_cast<Device*>(&device);if(!native)throw std::invalid_argument("render device is not a Vulkan device");return native->Active();
}
std::array<float,4> CurrentAmbientLight(portable::RenderDevice& device) {
    auto* native=dynamic_cast<Device*>(&device);if(!native)throw std::invalid_argument("render device is not a Vulkan device");
    return native->FrameAmbient();
}
bool IsShadowMaskPass(portable::RenderDevice& device) {
    auto* native=dynamic_cast<Device*>(&device);if(!native)throw std::invalid_argument("render device is not a Vulkan device");return native->ShadowMask();
}
bool IsActiveTarget(portable::RenderDevice& device,const VulkanRenderTexture& texture) {
    auto* native=dynamic_cast<Device*>(&device);if(!native)throw std::invalid_argument("render device is not a Vulkan device");return native->ActiveTarget(texture);
}
void SetShadowProjectionDraw(portable::RenderDevice& device,ShadowProjectionDraw draw) {
    auto* native=dynamic_cast<Device*>(&device);if(!native)throw std::invalid_argument("render device is not a Vulkan device");native->ShadowDraw(std::move(draw));
}
std::array<float,16> CurrentViewProjection(portable::RenderDevice& device) {
    auto* native=dynamic_cast<Device*>(&device);
    if(!native)throw std::invalid_argument("render device is not a Vulkan device");
    return native->ViewProjection();
}
void SetCameraCallbacks(portable::RenderDevice& device,std::function<void(const portable::RenderCamera&)> update,
                        std::function<void()> begin,std::function<void()> end) {
    auto* native=dynamic_cast<Device*>(&device);if(!native)throw std::invalid_argument("render device is not a Vulkan device");
    native->CameraCallbacks(std::move(update),std::move(begin),std::move(end));
}
void SetAmbientCallback(portable::RenderDevice& device,std::function<void(const std::optional<std::array<float,4>>&)> callback) {
    auto* native=dynamic_cast<Device*>(&device);if(!native)throw std::invalid_argument("render device is not a Vulkan device");native->AmbientCallback(std::move(callback));
}
void SetFrameCaptureHooks(portable::RenderDevice& device,std::function<void()> record,std::function<void()> complete){
    auto* native=dynamic_cast<Device*>(&device);if(!native)throw std::invalid_argument("render device is not a Vulkan device");native->CaptureHooks(std::move(record),std::move(complete));
}
void SetMainFrameOverlay(portable::RenderDevice& device,std::function<void()> draw) {
    auto* native=dynamic_cast<Device*>(&device);if(!native)throw std::invalid_argument("render device is not a Vulkan device");
    native->MainFrameOverlay(std::move(draw));
}
void SplitFrameForSceneCapture(portable::RenderDevice& device,std::function<void()> record,std::function<void()> complete){
    auto* native=dynamic_cast<Device*>(&device);
    if(!native)throw std::invalid_argument("render device is not a Vulkan device");
    native->SplitForSceneCapture(std::move(record),std::move(complete));
}
}
