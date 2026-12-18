#include "vulkan_equipment_preview.h"
#include "item_preview_light.h"
#include "item_preview_pose.h"
#include "core/session/game_session.h"
#include "core/characters/actor_dff_source.h"
#include "core/characters/original_actor.h"
#include "core/effects/effect_document.h"
#include "core/effects/effect_group_renderer.h"
#include "core/effects/image_texture.h"
#include "core/effects/render_backend.h"
#include "core/effects/scene_render_queue.h"
#include "core/resources/game_path.h"
#include "core/resources/package.h"
#include "core/resources/clump_environment.h"
#include "core/scene/world.h"
#include <cmath>
#include <bit>
#include <fstream>
#include <stdexcept>
#include <utility>

namespace pal4::vulkan {
using namespace portable;
namespace {
Matrix Transform(Point3 position,Point3 rotation,Point3 scale){
    auto result=InstanceMatrix(position,rotation);
    for(unsigned row=0;row<3;++row)for(unsigned col=0;col<3;++col)result[row*4+col]*=scale[row];
    return result;
}
}
struct VulkanEquipmentPreview::Impl {
    ChapterHost& host;RenderBackend& backend;
    std::optional<sdl_game::EquipmentPreviewSelection> requested;
    Point3 item_scale{1,1,1};
    bool visible{},shared_dirty{true},item_dirty{true},prepared{};float angle{};
    Actor item,flower;
    std::unique_ptr<ActorRenderer> item_renderer,flower_renderer;
    std::unique_ptr<EffectPlayback> effect;
    std::unique_ptr<EffectGroupRenderer> effects;
    EffectPlayback::Handle handle{};
    Impl(ChapterHost& h,RenderBackend& b):host(h),backend(b){}
    void RequireIdle()const {if(!backend.device().resourceChangesAllowed())throw std::logic_error("equipment preview resource change requires idle device");}
    void Retire(){
        prepared=false;
        if(effects)effects->ClearQueued();
        effects.reset();
        if(effect){if(effect->Contains(handle))effect->Stop(handle);effect->Clear();effect.reset();}
        item_renderer.reset();flower_renderer.reset();item={};flower={};
    }
    Texture FlowerTexture(std::string_view name){
        if(name.empty() || name.find_first_of("\\/:")!=name.npos || name.find("..")!=name.npos)
            throw std::runtime_error("invalid original UI flower texture name");
        const auto base=std::string("model\\_ui_flower\\")+std::string(name);
        auto bytes=ReadUiMember(host,base+".dds");if(!bytes)bytes=ReadUiMember(host,base+".png");
        if(!bytes)throw std::runtime_error("original UI flower texture missing: "+std::string(name));
        const bool dds=bytes->size()>=4 && (*bytes)[0]=='D' && (*bytes)[1]=='D' && (*bytes)[2]=='S' && (*bytes)[3]==' ';
        return DecodeOriginalTexture(*bytes,dds);
    }
    void BindFlowerEnvironment(){
        if(!flower.dff_source || flower.dff_source->textures.empty())return;
        // The original component derives this configuration filename from its
        // model name and first material's texture.
        const auto name="model\\_ui_flower\\_ui_flower_"+flower.dff_source->textures.front().name+".eff";
        const auto bytes=ReadUiMember(host,name);
        if(!bytes)return;
        const auto config=ReadClumpEnvironment(*bytes);
        if(!config)return;
        const auto& member=config->member;
        std::ifstream stream(ResolveOriginalPath(std::filesystem::path(host.game_data)/"matfx.cpk"),std::ios::binary);
        if(!stream)throw std::runtime_error("cannot open original MatFX archive");
        PackageReader archive(stream);
        const auto map=archive.Read(member);
        flower_renderer->SetEnvironmentMap(DecodeOriginalTexture(map,member.ends_with(".dds")),
            config->coefficient,false);
    }
    void BuildShared(){
        RequireIdle();Retire();if(!visible){shared_dirty=false;return;}
        if(!host.arena_source)throw std::logic_error("equipment preview original resource source unavailable");
        auto dff=ReadUiMember(host,"model\\_ui_flower\\_ui_flower.dff");
        if(!dff)throw std::runtime_error("original UI flower DFF is missing");
        flower=ReadOriginalActor(*dff,[this](std::string_view name){return FlowerTexture(name);});
        // Match UI component LoadClump's original sampler and geometry flags;
        // leave original per-material colours intact.
        PrepareActorTextureFiltering(flower);
        PrepareActorGeometryFlags(flower);
        PrepareActorInstanceRoot(flower);
        flower_renderer=backend.createActor();if(!flower_renderer)throw std::runtime_error("equipment preview flower renderer unavailable");
        flower_renderer->Build(flower);
        BindFlowerEnvironment();
        flower_renderer->SetInstanceMatrix(Transform({-59.669998f,309.85999f,298.26001f},{0,0,0},{3.5f,3.5f,3.5f}));
        EnsureEffectResources(host);
        effect=std::make_unique<EffectPlayback>([this](std::string_view name){return ReadEffectPlan(*host.effect_preview_documents->Load(name));},
            *host.effect_preview_textures,host.crt_random,host.particle_counts,host.effect_preview_counts,
            host.effect_audio.get(),&host.effect_range_random,nullptr,host.effect_task_clock);
        handle=effect->CreateAt("LH",{-59.669998f,200.86f,298.26001f},-1,false);
        if(!effect->Contains(handle))throw std::runtime_error("original LH preview effect unavailable");
        effect->SetScale(handle,{2.2f,2.2f,2.2f});
        effects=std::make_unique<EffectGroupRenderer>(backend);effects->BindPlayback(*effect);
        shared_dirty=false;item_dirty=true;
    }
    void BuildItem(){
        RequireIdle();item_renderer.reset();item={};angle=0;
        if(requested && !requested->model.empty()){
            if(!requested->property && requested->type>6)throw std::invalid_argument("invalid equipment preview type");
            const bool weapon=!requested->property && requested->type<=2;
            const auto directory=std::string("gamedata\\")+(weapon?"PALWeapon\\":"PALObject\\")+requested->model+"\\";
            item=host.arena_source->ReadOriginalActorResource(directory,requested->model,requested->texture,true);
            // GameResourceManager initializes +C4/+C8/+CC to 1, then
            // LoadExtSizeScl reads the optional original three-word member.
            item_scale={1,1,1};
            if(weapon)if(const auto bytes=host.arena_source->ReadObjectMember(directory,"extSize.scl")){
                if(bytes->size()<12)throw std::runtime_error("truncated original weapon extSize.scl");
                for(unsigned axis=0;axis<3;++axis){std::uint32_t word{};
                    for(unsigned byte=0;byte<4;++byte)word|=std::uint32_t((*bytes)[axis*4+byte])<<(byte*8);
                    item_scale[axis]=std::bit_cast<float>(word);
                    if(!std::isfinite(item_scale[axis]))throw std::runtime_error("invalid original weapon extSize.scl");}
            }
            PrepareActorInstanceRoot(item);
            item_renderer=backend.createActor();if(!item_renderer)throw std::runtime_error("equipment preview item renderer unavailable");
            item_renderer->Build(item);
        }
        item_dirty=false;
    }
};
VulkanEquipmentPreview::VulkanEquipmentPreview(ChapterHost& h,RenderBackend& b):impl_(std::make_unique<Impl>(h,b)){}
VulkanEquipmentPreview::~VulkanEquipmentPreview()=default;
void VulkanEquipmentPreview::SetSelection(std::optional<sdl_game::EquipmentPreviewSelection> item){
    auto& s=*impl_;
    if(!item && !s.requested)return;
    if(item && s.requested && item->sequence==s.requested->sequence && item->type==s.requested->type &&
       item->model==s.requested->model && item->texture==s.requested->texture &&
       item->property==s.requested->property)return;
    s.requested=std::move(item);s.item_dirty=true;s.prepared=false;
}
void VulkanEquipmentPreview::SetVisible(bool visible){if(impl_->visible!=visible){impl_->visible=visible;impl_->shared_dirty=true;impl_->prepared=false;}}
void VulkanEquipmentPreview::PrepareFrame(float elapsed,const RenderCamera& camera,const std::array<float,16>& projection){
    auto& s=*impl_;s.RequireIdle();s.prepared=false;
    if(s.effects)s.effects->ClearQueued();
    if(!std::isfinite(elapsed)||elapsed<0)throw std::invalid_argument("invalid equipment preview elapsed");
    if(s.shared_dirty)s.BuildShared();
    if(!s.visible)return;
    if(s.item_dirty){
        try{s.BuildItem();}
        catch(const std::exception& error){
            // A broken optional preview must not terminate shopping or inventory.
            s.host.trace<<"item preview unavailable: "<<(s.requested?s.requested->model:std::string{})
                        <<" error="<<error.what()<<std::endl;
            s.item_renderer.reset();s.item={};s.item_dirty=false;
        }
    }
    s.angle=std::fmod(s.angle+50.f*elapsed,360.f);
    if(s.item_renderer){const Point3 scale=!s.requested->property && s.requested->type<=2?s.item_scale:Point3{1,1,1};
        s.item_renderer->SetInstanceMatrix(ItemPreviewPose(s.angle,scale));}
    s.effect->SetSceneCamera(camera);s.effect->Advance(elapsed);
    s.effects->Prepare(*s.effect,projection,camera.eye);s.prepared=true;
}
void VulkanEquipmentPreview::Draw(){
    auto& s=*impl_;if(!s.visible)return;
    if(s.shared_dirty || s.item_dirty || !s.prepared)throw std::logic_error("equipment preview frame was not prepared");
    s.prepared=false;
    SceneRenderQueue alpha;ActorRenderOptions options;options.alpha_queue=&alpha;
    s.flower_renderer->Render({},options);
    {
        // Include deferred item batches, but not the LH particle pass.
        ScopedItemPreviewLight light;
        if(s.item_renderer)s.item_renderer->Render({},options);
        alpha.Flush();
    }
    (void)s.effects->Draw();
}
void VulkanEquipmentPreview::Close(){impl_->RequireIdle();impl_->Retire();impl_->visible=false;impl_->shared_dirty=false;impl_->item_dirty=true;}
}
