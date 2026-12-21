#include "atomic_submission.h"
#include "atomic_ambient.h"
#include "effect_pixel_center.h"
#if defined(__SWITCH__) || defined(__ANDROID__)
#include "atomic_clip_visibility.h"
#endif
#ifdef __SWITCH__
#include "core/base/queue_profile.h"
#endif
#include <rw.h>
#include <stdexcept>
#include <limits>
#include <chrono>


namespace pal4::vulkan {
namespace { thread_local VulkanStaticPreparationStats prepStats{};
thread_local rw::Texture* currentLightmap{};
thread_local std::array<float,4> currentLightScale{1,1,1,1};
thread_local float currentAlphaCutoff=-1.f;thread_local int currentBlend=-1;thread_local int currentCulling=0;thread_local bool currentSky=false;thread_local bool currentUvOverride=false; thread_local std::weak_ptr<void> staticLease;thread_local const void* staticKey{};thread_local std::size_t staticMesh=std::numeric_limits<std::size_t>::max();
void SetStaticPose(AtomicMesh& mesh,rw::Atomic& atomic){
    auto* frame=atomic.getFrame();
    const auto* transform=frame?frame->getLTM():nullptr;
    if(!transform)throw std::logic_error("static atomic frame unavailable");
    mesh.objectToWorld={transform->right.x,transform->right.y,transform->right.z,0,
        transform->up.x,transform->up.y,transform->up.z,0,transform->at.x,transform->at.y,transform->at.z,0,
        transform->pos.x,transform->pos.y,transform->pos.z,1};
}
}
ScopedAtomicLightmap::ScopedAtomicLightmap(rw::Texture* texture,std::array<float,4> scale,float cutoff,int blend,int culling,bool sky,bool uvAlreadyApplied)
    :previous_(currentLightmap),previousScale_(currentLightScale),previousCutoff_(currentAlphaCutoff),previousBlend_(currentBlend),previousCulling_(currentCulling),previousSky_(currentSky),previousUvOverride_(currentUvOverride) {
    currentLightmap=texture;currentLightScale=scale;currentAlphaCutoff=cutoff;currentBlend=blend;currentCulling=culling;currentSky=sky;currentUvOverride=uvAlreadyApplied;
}
ScopedAtomicLightmap::~ScopedAtomicLightmap(){currentLightmap=previous_;currentLightScale=previousScale_;currentAlphaCutoff=previousCutoff_;currentBlend=previousBlend_;currentCulling=previousCulling_;currentSky=previousSky_;currentUvOverride=previousUvOverride_;}
ScopedStaticAtomic::ScopedStaticAtomic(std::weak_ptr<void> lease):previous_(staticLease),previousKey_(staticKey),previousMesh_(staticMesh){staticLease=std::move(lease);staticKey=nullptr;staticMesh=std::numeric_limits<std::size_t>::max();}
ScopedStaticAtomic::ScopedStaticAtomic(std::weak_ptr<void> lease,const void* key,std::size_t meshIndex):previous_(staticLease),previousKey_(staticKey),previousMesh_(staticMesh){staticLease=std::move(lease);staticKey=key;staticMesh=meshIndex;}
ScopedStaticAtomic::~ScopedStaticAtomic(){staticLease=std::move(previous_);staticKey=previousKey_;staticMesh=previousMesh_;}
VulkanStaticPreparationStats LastVulkanStaticPreparationStats() noexcept{return prepStats;}
void ResetVulkanStaticPreparationStats() noexcept{prepStats={};}
void SetVulkanStaticPreparationStages(double wait,double bsp,double dff) noexcept{prepStats.waitMs=wait;prepStats.bspMs=bsp;prepStats.dffMs=dff;}
#ifdef __SWITCH__
void AtomicSubmission::BeginStaticPreparation(){raster_.BeginStaticPreparation();}
bool AtomicSubmission::PrimeStaticMesh(rw::Atomic& atomic,const void* key,const std::shared_ptr<void>& lease,
                                       std::optional<std::size_t> meshIndex,const AtomicMesh* prepared){
    if(!key || !lease)throw std::invalid_argument("static preparation needs a key and lease");
    if(const auto found=staticMeshes_.find(key);found!=staticMeshes_.end() && found->second.lease.lock()==lease){
        const auto start=std::chrono::steady_clock::now();
        const bool admitted=raster_.PrimeStaticMesh(found->second.mesh,key,lease);
        prepStats.gpuMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        if(admitted)++prepStats.admitted;else ++prepStats.rejected;return admitted;
    }
    const auto cpuStart=std::chrono::steady_clock::now();
    AtomicMesh source;
    if(!prepared){source=CopyStaticAtomic(atomic);prepared=&source;}
    AtomicMesh value;
    if(meshIndex){
        if(*meshIndex>=prepared->batches.size())throw std::logic_error("static preparation mesh index unavailable");
        auto batch=prepared->batches[*meshIndex];
        if(std::size_t(batch.firstIndex)+batch.indexCount>prepared->indices.size())throw std::logic_error("static preparation indices invalid");
        value.vertices=prepared->vertices;value.objectToWorld=prepared->objectToWorld;
        value.indices.assign(prepared->indices.begin()+batch.firstIndex,prepared->indices.begin()+batch.firstIndex+batch.indexCount);
        batch.firstIndex=0;value.batches.push_back(batch);
    }else value=*prepared;
    replacedUvComponents_+=PrepareFiniteUvs(value);++prepStats.converted;
    prepStats.cpuMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-cpuStart).count();
    if(value.vertices.empty() || value.indices.empty()){++prepStats.rejected;return false;}
    const auto gpuStart=std::chrono::steady_clock::now();
    const bool admitted=raster_.PrimeStaticMesh(value,key,lease);
    prepStats.gpuMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-gpuStart).count();
    if(!admitted){++prepStats.rejected;return false;}
    staticLeaseTracker_.Track(lease);
    auto [entry,inserted]=staticMeshes_.try_emplace(key);
    if(!inserted && entry->second.lease.lock()!=lease)entry->second={};
    entry->second.lease=lease;entry->second.mesh=std::move(value);++prepStats.admitted;return true;
}
#endif

rw::vulkan::AtomicSubmission AtomicSubmission::Callback() noexcept {
    return {this, &AtomicSubmission::Submit};
}

#ifdef __SWITCH__
bool AtomicSubmission::TrySubmitCachedDff(rw::Atomic& atomic,std::weak_ptr<void> owner,const void* key,std::size_t mesh,
                                           const std::array<std::uint8_t,4>& color){
    if(!rw::engine || !key || !rw::engine->vulkanSubmission.hostContext ||
       rw::engine->vulkanSubmission.submitAtomic!=&AtomicSubmission::Submit)return false;
    auto* self=static_cast<AtomicSubmission*>(rw::engine->vulkanSubmission.hostContext);
    const auto lease=owner.lock();if(!lease)return false;
    self->PrepareFrame();
    const auto entry=self->staticMeshes_.find(key);
    if(entry==self->staticMeshes_.end() || entry->second.lease.lock()!=lease)return false;
    auto& cached=entry->second.mesh;
    if(cached.batches.size()!=1 || mesh>=atomic.geometry->meshHeader->numMeshes)
        throw std::logic_error("cached DFF mesh index unavailable");
    const auto* material=atomic.geometry->meshHeader->getMeshes()[mesh].material;
    if(!material)throw std::logic_error("static DFF material unavailable");
    SetStaticPose(cached,atomic);
    cached.batches[0].color={color[0]/255.f,color[1]/255.f,color[2]/255.f,color[3]/255.f};
    cached.batches[0].texture=material->texture;
    ++self->staticDffCacheHits_;
    self->DrawMesh(cached,key,lease);
    return true;
}
#endif

void AtomicSubmission::PrepareFrame(){
    if (device_) {
        const auto frame=device_->info().framesBegun;
        if (!frame) throw std::logic_error("Vulkan atomic requires an active frame");
        if (frame!=preparedFrame_) {
            raster_.Begin();
            preparedFrame_=frame;
            {
#ifdef __SWITCH__
                portable::profile::Scope timing("vulkan.static.cpu_collect");
                if(staticLeaseTracker_.RemoveExpired())
#endif
                for(auto it=staticMeshes_.begin();it!=staticMeshes_.end();)
                    if(it->second.lease.expired())it=staticMeshes_.erase(it);else ++it;
            }
        }
        SetViewProjection(CurrentViewProjection(*device_));
    }
    if (!hasViewProjection_) throw std::logic_error("Vulkan view-projection is not set");
}

void AtomicSubmission::Submit(void* context, rw::Atomic* atomic, rw::vulkan::AtomicPipeline pipeline) {
    if (!context || !atomic) throw std::invalid_argument("invalid Vulkan atomic submission");
    if(pipeline==rw::vulkan::AtomicPipeline::MatFX && atomic->geometry && rw::Skin::get(atomic->geometry))
        throw std::logic_error("Vulkan MatFX skinned atomic requires its skin pipeline");
    auto& self = *static_cast<AtomicSubmission*>(context);
    self.PrepareFrame();
    const auto lease=staticLease.lock();const void* key=lease && pipeline==rw::vulkan::AtomicPipeline::Default ? (staticKey?staticKey:atomic->geometry) : nullptr;
    AtomicMesh dynamicMesh;AtomicMesh* selected=&dynamicMesh;
    if(key){
        auto found=self.staticMeshes_.find(key);
        if(found!=self.staticMeshes_.end() && found->second.lease.lock()!=lease)self.staticMeshes_.erase(found);
        auto [entry,created]=self.staticMeshes_.try_emplace(key);
        if(!created && staticKey)++self.staticDffCacheHits_;
        if(created){try{
#ifdef __SWITCH__
            self.staticLeaseTracker_.Track(lease);
#endif
            entry->second.lease=lease;entry->second.mesh=CopyStaticAtomic(*atomic);
            if(staticKey){if(staticMesh>=entry->second.mesh.batches.size())throw std::logic_error("static DFF mesh index unavailable");
                const auto selectedBatch=entry->second.mesh.batches[staticMesh];entry->second.mesh.batches={selectedBatch};}
            self.replacedUvComponents_+=PrepareFiniteUvs(entry->second.mesh);}catch(...){self.staticMeshes_.erase(entry);throw;}}
        selected=&entry->second.mesh;
        if(selected->batches.size()!=1)throw std::logic_error("static scene cache requires one material batch");
        const auto materialIndex=staticKey?staticMesh:0;
        if(materialIndex>=atomic->geometry->meshHeader->numMeshes)throw std::logic_error("static material index unavailable");
        const auto* material=atomic->geometry->meshHeader->getMeshes()[materialIndex].material;
        // The mesh is immutable; the frame is not. Always use the current LTM.
        SetStaticPose(*selected,*atomic);
        if(!material)throw std::logic_error("static BSP material unavailable");
        const auto& color=material->color;
        selected->batches[0].color={color.red/255.f,color.green/255.f,color.blue/255.f,color.alpha/255.f};
        selected->batches[0].texture=material->texture;
    }else{
        const auto camera=self.device_?self.device_->observedCamera():std::optional<portable::RenderCamera>{};
        const auto ambient=self.device_?CurrentAmbientLight(*self.device_):std::array<float,4>{};
        const auto* cameraPtr=camera?&*camera:nullptr;
        if(pipeline==rw::vulkan::AtomicPipeline::Skin){
#ifdef __SWITCH__
            const bool profiling=portable::profile::active;const auto started=profiling?portable::profile::Now():0.0;
#endif
#ifdef __SWITCH__
            CopySkinnedAtomic(*atomic,self.skinScratch_,cameraPtr,&ambient);selected=&self.skinScratch_;
#else
            CopySkinnedAtomic(*atomic,dynamicMesh,cameraPtr,&ambient);
#endif
#ifdef __SWITCH__
            if(profiling)portable::profile::actor_skin_ms+=portable::profile::Now()-started;
#endif
        }else dynamicMesh=pipeline==rw::vulkan::AtomicPipeline::MatFX ? CopyUvMatFxAtomic(*atomic,!currentUvOverride,cameraPtr,&ambient) : CopyStaticAtomic(*atomic);
        // Rigid objects also use the Skin pipeline. Apply the current
        // world's ambient to the upload copy only, never to shadow masks.
        if(ScopedAtomicAmbient::Active() && self.device_ && !IsShadowMaskPass(*self.device_)){
            const auto& geometry=*atomic->geometry;
            constexpr auto lit=rw::Geometry::PRELIT|rw::Geometry::LIGHT;
            if((geometry.flags&lit)==lit && geometry.colors){
                const auto* meshes=geometry.meshHeader->getMeshes();
                ApplyAtomicAmbient(*selected,ambient,[&](std::size_t i){
                    return meshes[i].material->surfaceProps.ambient;
                });
            }
        }
        self.replacedUvComponents_+=PrepareFiniteUvs(*selected);
    }
    // The original skin pass uses ALPHAGREATER with a reference of zero.
    // Blending alone does not prevent transparent texels from writing depth.
    const float defaultAlphaCutoff=pipeline==rw::vulkan::AtomicPipeline::Skin?0.f:-1.f;
    self.DrawMesh(*selected,key,lease,defaultAlphaCutoff);
}

void AtomicSubmission::DrawMesh(AtomicMesh& mesh,const void* key,const std::shared_ptr<void>& lease,float defaultAlphaCutoff){
    const float alphaCutoff=currentAlphaCutoff>=0.f?currentAlphaCutoff:defaultAlphaCutoff;
    for(auto& batch:mesh.batches){batch.alphaCutoff=alphaCutoff;batch.blend=currentBlend;batch.culling=device_ && currentCulling ? 3-currentCulling : currentCulling;batch.sky=currentSky;batch.lightTexture=currentLightmap;
        if(batch.environment && currentLightmap)throw std::logic_error("Vulkan environment and lightmap samplers cannot be combined");
        if(batch.environment && batch.sky)throw std::logic_error("Vulkan environment sky is unsupported");
        if(currentLightmap){
            for(unsigned i=0;i<4;++i)batch.color[i]*=currentLightScale[i];}}
    std::array<float, 16> mvp{};
    for (unsigned column = 0; column < 4; ++column)
        for (unsigned row = 0; row < 4; ++row)
            for (unsigned k = 0; k < 4; ++k)
                mvp[column * 4 + row] += viewProjection_[k * 4 + row] * mesh.objectToWorld[column * 4 + k];
    ApplyEffectPixelCenter(mvp,effectViewport_[0],effectViewport_[1]);
#if defined(__SWITCH__) || defined(__ANDROID__)
    // Scripted cameras can leave most of the world inside the RW bounds.
    // Test the exact submitted MVP, never a shadow or offscreen projection.
    if(device_ &&
#ifdef __SWITCH__
       !lease &&
#endif
       !currentSky && !SelectedRenderTarget(*device_) &&
       !IsShadowMaskPass(*device_) && AtomicOutsideClip(mesh.vertices,mvp)) return;
#endif
    if(key)raster_.DrawStatic(mesh,mvp,key,lease);else raster_.Draw(mesh,mvp);
}
}
