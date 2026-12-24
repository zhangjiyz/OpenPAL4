#include "vulkan_system_background.h"
#include "vulkan_equipment_preview.h"
#include "vulkan_render_device.h"
#include "core/session/game_session.h"
#include "ui/game/ui_world.h"
#include "system_background_camera.h"
#include "core/effects/render_backend.h"
#include "core/effects/scene_render_queue.h"
#include "ui/rmlui/rmlui_system.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace pal4::vulkan {
using namespace portable;
struct VulkanSystemBackground::Impl {
    ChapterHost& host;
    RenderBackend& backend;
    RenderDevice& device;UiWorld world;SystemBackgroundCamera camera;
    RenderCamera frame_camera;
    std::unique_ptr<SceneRenderer> opaque,transparent;float seconds{};
    std::unique_ptr<VulkanEquipmentPreview> equipment;
    std::optional<std::array<float,4>> previous_ambient;
    bool equipment_lighting{};
    Impl(ChapterHost& host,RenderBackend& backend):host(host),backend(backend),device(backend.device()),
        world(ReadUiWorld("BJ",[&host](auto name){return ReadUiMember(host,name);},true)),camera(world.world),opaque(backend.createScene()){
        if(!opaque)throw std::logic_error("System BJ world renderer is unavailable");opaque->Build(world.world);
        if(world.transparent){transparent=backend.createScene();if(!transparent)throw std::logic_error("System BJ transparent renderer is unavailable");transparent->Build(*world.transparent);}
    }
    void PrepareFrame(){
        std::string error;
        const auto extent=ProjectionViewport(device).extent;
        frame_camera=camera.RenderPose(extent.width,extent.height);
        if(!device.setCamera(frame_camera,error))
            throw std::runtime_error("System BJ camera: "+error);
    }
    void BeginEquipmentLighting(){
        if(equipment_lighting)return;
        // The original collection UI world has its own full white ambient
        // light. VK borrows the field device, so restore its light on exit.
        const auto previous=device.ambientLight();
        std::string error;
        if(!device.setAmbientLight({1.f,1.f,1.f,1.f},error))
            throw std::runtime_error("System BJ equipment light: "+error);
        previous_ambient=previous;
        equipment_lighting=true;
    }
    void EndEquipmentLighting(){
        if(!equipment_lighting)return;
        std::string error;
        const bool restored=previous_ambient?device.setAmbientLight(*previous_ambient,error):device.clearAmbientLight(error);
        if(!restored)throw std::runtime_error("restore field light after System BJ: "+error);
        previous_ambient.reset();
        equipment_lighting=false;
    }
    void Draw(float elapsed){
        if(!std::isfinite(elapsed)||elapsed<0)throw std::invalid_argument("invalid System background delta");
        seconds+=elapsed;
        SceneRenderOptions options;options.culling=SceneCulling::clockwise;
        const auto appearance=world.world_animations?world.world_animations->Evaluate(world.world,seconds):std::vector<DrawAppearance>{};
        opaque->Render(appearance,options);
        if(!world.transparent)return;
        const auto& scene=*world.transparent;if(scene.atomic_centers.size()!=scene.draws.size())throw std::logic_error("System BJ transparent atomic centers missing");
        auto trans=world.transparent_animations?world.transparent_animations->Evaluate(scene,seconds):std::vector<DrawAppearance>{};
        if(trans.empty()){trans.resize(scene.draws.size());for(std::size_t i=0;i<trans.size();++i){trans[i].visible=true;std::copy_n(scene.draws[i].color,4,trans[i].color.begin());}}
        const auto eye=frame_camera.eye;
        for(std::size_t i=0;i<trans.size();++i){const auto& c=scene.atomic_centers[i];const auto x=c[0]-eye[0],y=c[1]-eye[1],z=c[2]-eye[2];trans[i].sort_distance=x*x+y*y+z*z;}
        SceneRenderQueue queue;options.alpha_cutoff=0;options.alpha_queue=&queue;transparent->Render(trans,options);queue.Flush();
    }
};
VulkanSystemBackground::VulkanSystemBackground(ChapterHost& host,RenderBackend& backend):impl_(std::make_unique<Impl>(host,backend)){}
VulkanSystemBackground::~VulkanSystemBackground()=default;
void VulkanSystemBackground::PrepareFrame(){impl_->PrepareFrame();}
void VulkanSystemBackground::PrepareEquipmentPreview(const sdl_game::RmlEquipmentPreviewState& state,float elapsed){
    if(!state.visible){
        CloseEquipmentPreview();
        return;
    }
    auto& p=*impl_;
    if(!p.equipment)p.equipment=std::make_unique<VulkanEquipmentPreview>(p.host,p.backend);
    p.equipment->SetVisible(true);
    p.equipment->SetSelection(state.item);
    p.equipment->PrepareFrame(elapsed,p.frame_camera,CurrentViewProjection(p.device));
    p.BeginEquipmentLighting();
}
void VulkanSystemBackground::CloseEquipmentPreview(){
    auto& p=*impl_;
    if(p.equipment){
        p.equipment->Close();
        p.equipment.reset();
    }
    p.EndEquipmentLighting();
}
void VulkanSystemBackground::Draw(float elapsed){
    impl_->Draw(elapsed);
    if(impl_->equipment)impl_->equipment->Draw();
}
}
