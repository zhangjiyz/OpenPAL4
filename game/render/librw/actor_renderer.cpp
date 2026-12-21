#include "render/librw/librw_actor_renderer.h"
#include "core/scene/world.h"
#include "rw.h"
#include "texture_resource.h"
#include "shadow_light.h"
#include "native_actor_resource.h"
#include "actor_state_codec.h"
#include "core/characters/actor_dff_source.h"
#include "spatial_atomic.h"
#include "skin_uv_scope.h"
#include "core/effects/scene_render_queue.h"
#ifdef __SWITCH__
#include "core/base/queue_profile.h"
#endif
#include "core/compat/rw_math_compat.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>

namespace pal4::graphics {
namespace {
template<class T> struct Destroy { void operator()(T* p) const { if(p) p->destroy(); } };
template<class T> using Owner=std::unique_ptr<T,Destroy<T>>;
template<class T> T* Require(T* p,const char* message) { if(!p) throw std::runtime_error(message); return p; }
void Check(bool condition,const char* message) { if(!condition) throw std::runtime_error(message); }
[[noreturn]] void InvalidQueueDistance(const char* prefix,const char* path,const portable::Actor& actor,
    std::size_t atomic,bool originalPose,const portable::Matrix& matrix,const std::array<float,3>& point,
    const std::array<float,3>& camera,float distance) {
    // Construct this diagnostic only on the existing fatal path; never alter
    // the original distance or suppress an invalid queue submission.
    std::ostringstream out;
    out<<prefix<<" path="<<path<<" atomic="<<atomic<<" pose="<<(originalPose?"native":"portable");
    if(atomic<actor.atomic_spheres.size()) {
        const auto& sphere=actor.atomic_spheres[atomic];
        out<<" frame="<<sphere.frame<<" sphere_absent="<<sphere.absent<<" sphere_bits=";
        for(float v:sphere.sphere)out<<std::hex<<std::setw(8)<<std::setfill('0')<<std::bit_cast<std::uint32_t>(v)<<',';
        out<<std::dec;
    }
    if(actor.render_bindings && atomic<actor.render_bindings->atomics.size())
        out<<" geometry="<<actor.render_bindings->atomics[atomic].geometry;
    out<<" dff_source="<<static_cast<const void*>(actor.dff_source.get());
    if(actor.dff_source)out<<" dff_bytes="<<actor.dff_source->bytes.size();
    auto values=[&](const char* label,const auto& data){
        out<<' '<<label<<'=';
        for(float v:data)out<<v<<'('<<std::hex<<std::setw(8)<<std::setfill('0')<<std::bit_cast<std::uint32_t>(v)<<std::dec<<"),";
    };
    values("world_matrix",matrix);values("point",point);values("camera",camera);
    values("distance",std::array<float,1>{distance});
    throw std::runtime_error(out.str());
}
rw::uint8 Channel(float v) { Check(std::isfinite(v),"actor bridge: non-finite color"); return static_cast<rw::uint8>(std::lround(std::clamp(v,0.f,1.f)*255)); }
rw::RGBA Color(const float* v) { return {Channel(v[0]),Channel(v[1]),Channel(v[2]),Channel(v[3])}; }
void ValidateAppearance(const portable::DrawAppearance& draw){
    for(float value:draw.color)Check(std::isfinite(value),"actor renderer: non-finite material color");
    for(const auto& channel:draw.uv)for(float value:channel)Check(std::isfinite(value),"actor renderer: non-finite material UV");
    Check(draw.uv[1]==portable::kIdentityUv,"actor renderer: dual UV skin material is not bound");
}
rw::Matrix Matrix(const portable::Matrix& m) {
    for(float v:m) Check(std::isfinite(v),"actor bridge: non-finite matrix");
    // RW's padding slots are flags, not homogeneous float entries.
    rw::Matrix r{};r.right={m[0],m[1],m[2]};r.up={m[4],m[5],m[6]};
    r.at={m[8],m[9],m[10]};r.pos={m[12],m[13],m[14]};return r;
}
struct Batch {
    std::size_t draw{},source_geometry{};
    rw::World* world{};
    Owner<rw::Material> material;
    Owner<rw::Geometry> geometry;
    Owner<rw::Frame> frame;
    Owner<rw::HAnimHierarchy> hierarchy;
    Owner<rw::Atomic> atomic;
    std::vector<std::uint32_t> palettes;
    ~Batch() {
        if(atomic && atomic->world) world->removeAtomic(atomic.get());
        atomic.reset();hierarchy.reset();frame.reset();geometry.reset();material.reset();
    }
};
}
struct LibrwActorRenderer::Impl {
    explicit Impl(rw::World& w):world(w) {}
    rw::World& world;
    portable::Actor actor;
    portable::ActorRenderStats stats;
    std::vector<portable::Matrix> frames;
    rw::Matrix instance{};
    std::shared_ptr<ActorRoot> root;
    std::vector<Owner<rw::Texture>> textures;
    std::vector<std::unique_ptr<Batch>> batches;
    std::unique_ptr<NativeActorResource> native;
    bool originalPose{},handAttached{};
    std::weak_ptr<void> animationProducer;
    std::weak_ptr<void> rootProducer;
    std::uint64_t spatialRevision{};
    struct Pose {
        std::vector<portable::Matrix> frames;
        rw::Matrix instance;
        std::vector<std::uint32_t> flags;
    };
    Pose FreezePose()const{return {frames,instance,actor.render_bindings->geometry_flags};}
    portable::Matrix AtomicMatrix(std::size_t atomic)const{
        if(originalPose)return native->AtomicWorldMatrix(atomic);
        const auto local=Matrix(frames.at(actor.atomic_spheres.at(atomic).frame));rw::Matrix world;
        rw::Matrix::mult(&world,&local,&instance);
        return {world.right.x,world.right.y,world.right.z,0,world.up.x,world.up.y,world.up.z,0,
            world.at.x,world.at.y,world.at.z,0,world.pos.x,world.pos.y,world.pos.z,1};
    }
    void ApplyAtomicPose(const Pose& pose,std::size_t atomic){
#ifdef __SWITCH__
        const bool profiling=portable::profile::active;const auto started=profiling?portable::profile::Now():0.0;
#endif
        stats.frozen_pose_matrix_writes+=native->SetAtomicFrames(atomic,pose.frames);native->SetAtomicGeometryFlags(atomic,pose.flags);
        root->frame->transform(&pose.instance,rw::COMBINEREPLACE);
#ifdef __SWITCH__
        if(profiling)portable::profile::actor_pose_apply_ms+=portable::profile::Now()-started;
#endif
    }
    void RenderFrozenAtomic(const Pose& pose,std::span<const portable::DrawAppearance> appearance,std::size_t atomic,bool compact=false){
        // Applying a command must not overwrite the caller's newer mutable pose.
        // The resource owner stays alive through this guard and the command.
        struct Restore {
            Impl& owner;std::size_t atomic;
            ~Restore(){
#ifdef __SWITCH__
                const bool profiling=portable::profile::active;const auto started=profiling?portable::profile::Now():0.0;
#endif
                owner.stats.frozen_pose_matrix_writes+=owner.native->SetAtomicFrames(atomic,owner.frames);owner.native->SetAtomicGeometryFlags(atomic,owner.actor.render_bindings->geometry_flags);
                owner.root->frame->transform(&owner.instance,rw::COMBINEREPLACE);
#ifdef __SWITCH__
                if(profiling)portable::profile::actor_pose_restore_ms+=portable::profile::Now()-started;
#endif
            }
        } restore{*this,atomic};
        ApplyAtomicPose(pose,atomic);native->RenderAtomic(atomic,appearance,compact);++stats.frozen_atomic_draws;
    }
    ~Impl(){if(root)root->active=false;}
    void ApplyFrames() {
        if(native){native->SetFrames(frames);return;}
        for(auto& batch:batches)
            for(std::size_t i=0;i<batch->palettes.size();++i)
                batch->hierarchy->matrices[i]=Matrix(frames.at(actor.palettes.at(batch->palettes[i]).frame));
    }
};
LibrwActorRenderer::LibrwActorRenderer(rw::World& world):impl_(std::make_shared<Impl>(world)) {}
LibrwActorRenderer::LibrwActorRenderer(std::shared_ptr<Impl> resource):impl_(std::move(resource)){}
LibrwActorRenderer::~LibrwActorRenderer()=default;
void LibrwActorRenderer::Build(const portable::Actor& source) {
    Check(!source.frames.empty() && source.influences.size()==source.mesh.vertices.size(),"actor bridge: missing frames or skin influences");
    Check(source.render_bindings.has_value(),"actor bridge: original geometry mappings required");
    auto next=std::make_shared<Impl>(impl_->world);next->actor=source;
    next->instance.setIdentity();
    next->root=std::make_shared<ActorRoot>();
    const auto& bindings=*source.render_bindings;
    Check(bindings.draws.size()==source.mesh.draws.size(),"actor bridge: draw mapping count mismatch");
    Check(bindings.geometry_flags.size()==bindings.geometry_materials.size(),"actor bridge: original geometry flags missing");
    Check(bindings.material_surface_properties && bindings.material_surface_properties->size()==bindings.materials.size(),"actor bridge: original material surface properties missing");
    std::vector<std::set<std::uint32_t>> geometryBones(bindings.geometry_materials.size());
    std::vector<std::vector<std::uint32_t>> drawBones;
    for(std::size_t d=0;d<source.mesh.draws.size();++d) {
        const auto& draw=source.mesh.draws[d];
        Check(draw.first<=source.mesh.vertices.size() && draw.count<=source.mesh.vertices.size()-draw.first && draw.count%3==0 && draw.count<=65535,"actor bridge: invalid or oversized draw");
        Check(draw.diffuse>=-1 && (draw.diffuse<0 || std::size_t(draw.diffuse)<source.mesh.textures.size()),"actor bridge: unresolved original texture index");
        const auto geometry=bindings.atomics.at(bindings.draws[d].atomic).geometry;
        if(bindings.geometry_flags.at(geometry)&rw::Geometry::NORMALS)
            Check(source.bind_normals && source.bind_normals->size()==source.mesh.vertices.size(),"actor bridge: NORMALS requires original bind normals");
        std::set<std::uint32_t> bones;
        for(std::size_t i=draw.first;i<std::size_t(draw.first)+draw.count;++i) {
            const auto& influence=source.influences[i];float total{};
            for(unsigned j=0;j<4;++j) {
                Check(std::isfinite(influence.weights[j]) && influence.weights[j]>=0,"actor bridge: invalid weight");total+=influence.weights[j];
                if(influence.weights[j]==0) continue;
                const auto bone=influence.bones[j];Check(bone<source.palettes.size() && source.palettes[bone].frame<portable::ActorSkinFrameCount(source),"actor bridge: invalid palette/frame");
                bones.insert(bone);geometryBones.at(geometry).insert(bone);
            }
            Check(total>0,"actor bridge: vertex has no effective influence");
        }
        Check(!bones.empty(),"actor bridge: draw has no effective bones");
#if defined(RW_VULKAN)
        // Vulkan evaluates every palette matrix on the CPU. Only the packed
        // Skin vertex indices constrain the size of a generated batch.
        constexpr auto indexCount=std::size_t(std::numeric_limits<rw::uint8>::max())+1;
        Check(bones.size()<=indexCount,"actor bridge: draw exceeds Vulkan Skin index capacity");
#else
        Check(bones.size()<=64,"actor bridge: draw requires >64 bones; upstream GL3 needs a split-palette pipeline");
#endif
        drawBones.emplace_back(bones.begin(),bones.end());
    }
    for(const auto& bones:geometryBones) {
        next->stats.geometry_used_bones.push_back(bones.size());
        next->stats.max_geometry_used_bones=std::max(next->stats.max_geometry_used_bones,bones.size());
    }
    next->stats.frames=portable::ActorSkinFrameCount(source);next->stats.source_palettes=source.palettes.size();
    if(source.dff_source){
        next->native=std::make_unique<NativeActorResource>(next->world,next->actor,next->root);
        if(const auto& map=source.dff_source->environment)
            next->native->SetEnvironmentMap(*map,source.dff_source->environment_coefficient,false);
        next->stats.native_dff=true;next->stats.textures=source.mesh.textures.size();
        next->stats.atomics=next->native->AtomicCount();
        next->stats.original_alpha_queue=next->native->AlphaQueueBindings();
        next->stats.max_batch_bones=next->stats.max_geometry_used_bones;
        for(const auto& draw:source.mesh.draws)next->stats.triangles+=draw.count/3;
        if(source.borrowed_skin_bind_frames)next->frames=*source.borrowed_skin_bind_frames;
        else portable::SampleActorClipFrames(next->actor,nullptr,0,portable::AnimationTimeMode::loop,next->frames);
        next->ApplyFrames();impl_.swap(next);return;
    }
    for(const auto& texture:source.mesh.textures) next->textures.emplace_back(CreateTexture(texture));
    next->stats.textures=next->textures.size();
    for(std::size_t d=0;d<source.mesh.draws.size();++d) {
        const auto& draw=source.mesh.draws[d];auto batch=std::make_unique<Batch>();batch->world=&next->world;batch->palettes=drawBones[d];batch->draw=d;
        next->stats.max_batch_bones=std::max(next->stats.max_batch_bones,batch->palettes.size());
        batch->material.reset(Require(rw::Material::create(),"actor bridge: material allocation failed"));batch->material->color=Color(draw.color);
        const auto& mapping=bindings.draws[d];const auto geometryIndex=bindings.atomics.at(mapping.atomic).geometry;batch->source_geometry=geometryIndex;
        const auto materialIndex=bindings.geometry_materials.at(geometryIndex).at(mapping.material_slot);
        const auto& surface=bindings.material_surface_properties->at(materialIndex);
        for(float value:surface)Check(std::isfinite(value),"actor bridge: non-finite material surface properties");
        batch->material->surfaceProps={surface[0],surface[1],surface[2]};
        if(draw.diffuse>=0) batch->material->setTexture(next->textures[draw.diffuse].get());
        const auto flags=bindings.geometry_flags.at(geometryIndex);
        constexpr unsigned supported=rw::Geometry::POSITIONS|rw::Geometry::TEXTURED|rw::Geometry::PRELIT|rw::Geometry::NORMALS|rw::Geometry::LIGHT|rw::Geometry::MODULATE;
        Check((flags&rw::Geometry::POSITIONS)!=0 && !(flags&rw::Geometry::TEXTURED2),"actor bridge: unsupported original geometry vertex format");
        batch->geometry.reset(Require(rw::Geometry::create(draw.count,draw.count/3,flags&supported),"actor bridge: geometry allocation failed"));
        auto& geometry=*batch->geometry;Check(geometry.matList.appendMaterial(batch->material.get())>=0,"actor bridge: material list allocation failed");
        // Geometry plugin owns Skin and its allocated data. Never use C++ new:
        // upstream destroySkin frees both with the active librw allocator.
        auto* skin=static_cast<rw::Skin*>(Require(rwMalloc(sizeof(rw::Skin),static_cast<rw::uint32>(rw::MEMDUR_EVENT)|rw::ID_SKIN),"actor bridge: Skin allocation failed"));
        std::memset(skin,0,sizeof(*skin));rw::Skin::set(&geometry,skin);
        skin->init(static_cast<rw::int32>(batch->palettes.size()),static_cast<rw::int32>(batch->palettes.size()),draw.count);
        Require(skin->data,"actor bridge: Skin data allocation failed");
        for(std::size_t i=0;i<batch->palettes.size();++i) {
            skin->usedBones[i]=static_cast<rw::uint8>(i);const auto inverse=Matrix(source.palettes[batch->palettes[i]].inverse_bind);
            std::memcpy(skin->inverseMatrices+i*16,&inverse,64);
        }
        for(std::uint32_t i=0;i<draw.count;++i) {
            const auto& vertex=source.mesh.vertices[draw.first+i];
            for(float v:vertex.position) Check(std::isfinite(v),"actor bridge: invalid bind vertex");
            geometry.morphTargets[0].vertices[i]={vertex.position[0],vertex.position[1],vertex.position[2]};
            if(geometry.numTexCoordSets)geometry.texCoords[0][i]={vertex.uv0[0],vertex.uv0[1]};
            if(flags&rw::Geometry::PRELIT)geometry.colors[i]=Color(vertex.color);
            if(flags&rw::Geometry::NORMALS){const auto& normal=source.bind_normals->at(draw.first+i);
                for(float value:normal)Check(std::isfinite(value),"actor bridge: non-finite bind normal");
                geometry.morphTargets[0].normals[i]={normal[0],normal[1],normal[2]};}
            const auto& influence=source.influences[draw.first+i];
            for(unsigned j=0;j<4;++j) {
                skin->weights[i*4+j]=influence.weights[j];
                skin->indices[i*4+j]=influence.weights[j]==0?0:static_cast<rw::uint8>(std::lower_bound(batch->palettes.begin(),batch->palettes.end(),influence.bones[j])-batch->palettes.begin());
            }
        }
        skin->findNumWeights(draw.count);
        for(std::uint32_t i=0;i<draw.count/3;++i) geometry.triangles[i]={{static_cast<rw::uint16>(i*3),static_cast<rw::uint16>(i*3+1),static_cast<rw::uint16>(i*3+2)},0};
        geometry.calculateBoundingSphere();geometry.buildMeshes();
        batch->frame.reset(Require(rw::Frame::create(),"actor bridge: frame allocation failed"));
        next->root->frame->addChild(batch->frame.get());
        batch->hierarchy.reset(Require(rw::HAnimHierarchy::create(skin->numBones,nullptr,nullptr,rw::HAnimHierarchy::LOCALSPACEMATRICES,sizeof(rw::HAnimKeyFrame)),"actor bridge: HAnim allocation failed"));
        batch->atomic.reset(Require(rw::Atomic::create(),"actor bridge: Atomic allocation failed"));
        batch->atomic->setFrame(batch->frame.get());batch->atomic->setGeometry(&geometry,0);
        rw::Skin::setHierarchy(batch->atomic.get(),batch->hierarchy.get());rw::Skin::setPipeline(batch->atomic.get(),1);
        next->world.addAtomic(batch->atomic.get());next->stats.triangles+=draw.count/3;next->batches.push_back(std::move(batch));
    }
    next->stats.atomics=next->batches.size();
    if(source.borrowed_skin_bind_frames)next->frames=*source.borrowed_skin_bind_frames;
    else portable::SampleActorClipFrames(next->actor,nullptr,0,portable::AnimationTimeMode::loop,next->frames);
    next->ApplyFrames();
    impl_.swap(next);
}
void LibrwActorRenderer::SetFrames(std::span<const portable::Matrix> frames) {
    // A shadow borrows only the main skin palette; its separately owned root
    // still follows original Frame events. Independent actors retain the guard.
    Check(impl_->animationProducer.expired()&&(impl_->rootProducer.expired()||impl_->actor.borrowed_skin_bind_frames),"actor renderer: frame override conflicts with original event consumer");
    Check(!impl_->actor.frames.empty() && frames.size()==portable::ActorSkinFrameCount(impl_->actor),
          "actor renderer: sampled frame count differs from original hierarchy");
    for(const auto& frame:frames) {
        (void)Matrix(frame); // validate all numeric components before mutation
        Check(frame[3]==0 && frame[7]==0 && frame[11]==0 && frame[15]==1,
              "actor renderer: sampled frame must be canonical numeric affine");
    }
    std::vector<portable::Matrix> next(frames.begin(),frames.end());
    const bool changed=impl_->originalPose||impl_->frames.size()!=next.size()||std::memcmp(impl_->frames.data(),next.data(),next.size()*sizeof(portable::Matrix))!=0;
    impl_->originalPose=false;impl_->frames.swap(next);impl_->ApplyFrames();if(changed&&impl_->native){impl_->native->MarkSpatialDirty();++impl_->spatialRevision;}
}
std::vector<portable::Matrix> LibrwActorRenderer::SetOriginalPose(const portable::AnimationClip* clip,float seconds){
    Check(impl_->animationProducer.expired(),"actor renderer: pose override conflicts with original animation consumer");
    Check(bool(impl_->native),"actor renderer: original pose requires original DFF");
    auto frames=impl_->native->SetOriginalPose(clip,seconds);
    impl_->frames=frames;impl_->originalPose=true;++impl_->spatialRevision;
    return frames;
}
std::vector<portable::Matrix> LibrwActorRenderer::SetOriginalBlendPose(const portable::AnimationClip& from,const portable::AnimationClip& to,float weight){
    Check(impl_->animationProducer.expired(),"actor renderer: blend override conflicts with original animation consumer");
    Check(bool(impl_->native),"actor renderer: original blend requires original DFF");
    auto frames=impl_->native->SetOriginalBlendPose(from,to,weight);
    impl_->frames=frames;impl_->originalPose=true;++impl_->spatialRevision;
    return frames;
}
portable::ActorPoseView LibrwActorRenderer::BorrowCurrentPose()const{
    Check(bool(impl_->native)&&!impl_->actor.borrowed_skin_bind_frames,"current main pose requires an original independent resource");
    const auto& m=impl_->instance;
    return {impl_->frames,{m.right.x,m.right.y,m.right.z,0,m.up.x,m.up.y,m.up.z,0,
        m.at.x,m.at.y,m.at.z,0,m.pos.x,m.pos.y,m.pos.z,1}};
}
portable::ActorResourceBounds LibrwActorRenderer::CalculateResourceBounds()const{
    Check(bool(impl_->native)&&!impl_->actor.borrowed_skin_bind_frames,"resource bounds require an original independent Clump");
    return impl_->native->CalculateResourceBounds();
}
portable::ActorLocalBox LibrwActorRenderer::CalculateResourceBox(std::uint32_t mode)const{
    if(!impl_->native)throw std::logic_error("librw actor: native bounds unavailable");
    return impl_->native->CalculateResourceBox(mode);
}
std::array<float,4> LibrwActorRenderer::CalculateResourceSphere(std::uint32_t mode)const{
    if(!impl_->native)throw std::logic_error("librw actor: native bounds unavailable");
    return impl_->native->CalculateResourceSphere(mode);
}
portable::ActorMatrixState LibrwActorRenderer::ResourceRootTransform()const{
    Check(bool(impl_->native)&&!impl_->actor.borrowed_skin_bind_frames,"resource root requires an original independent Clump");
    return impl_->native->ResourceRootTransform();
}
portable::ActorFrameState LibrwActorRenderer::BorrowRootFrameState()const{
    Check(bool(impl_->native),"source root requires an original Clump");return impl_->native->BorrowRootFrameState();
}
portable::ActorLocalBox LibrwActorRenderer::ResourceBoxFromPoints(std::span<const std::array<float,3>> points)const{
    Check(!points.empty()&&points.size()<=8,"resource box requires original corner points");std::vector<rw::V3d> values;
    for(const auto& p:points){for(float value:p)Check(std::isfinite(value),"nonfinite resource box point");values.push_back({p[0],p[1],p[2]});}
    rw::BBox box;box.calculate(values.data(),static_cast<rw::int32>(values.size()));
    return {{box.sup.x,box.sup.y,box.sup.z},{box.inf.x,box.inf.y,box.inf.z}};
}
portable::ActorPoseConsumer LibrwActorRenderer::OriginalAnimationConsumer(){
    Check(bool(impl_->native),"actor renderer: original events require original DFF");
    Check(impl_->animationProducer.expired(),"actor renderer: original animation producer already bound");
    auto producer=std::make_shared<unsigned>(0);impl_->animationProducer=producer;
    return [resource=impl_,producer=std::move(producer)](const portable::ActorPoseEvent& event){
        (void)producer; // Copies of one consumer share its exclusive producer lease.
        auto result=resource->native->ApplyAnimationEvent(event);
        if(event.operation==portable::ActorPoseOperation::update_matrices){
            resource->frames=result.frames;resource->originalPose=true;++resource->spatialRevision;
        }
        return result;
    };
}
portable::ActorRootConsumer LibrwActorRenderer::OriginalRootConsumer(){
    Check(bool(impl_->native),"actor renderer: original root events require original DFF");
    Check(impl_->rootProducer.expired(),"actor renderer: original root producer already bound");
    auto producer=std::make_shared<unsigned>(0);impl_->rootProducer=producer;
    return [resource=impl_,producer=std::move(producer)](const portable::ActorRootEvent& event){
        (void)producer;const auto value=resource->native->ApplyRootEvent(event);
        resource->instance=value;
        const bool matrix_only=event.operation==portable::ActorRootOperation::matrix_translate||event.operation==portable::ActorRootOperation::matrix_rotate;
        if(matrix_only)resource->root->frame->matrix=value;
        else{resource->root->frame->transform(&value,rw::COMBINEREPLACE);++resource->spatialRevision;}
        resource->originalPose=true;
        return portable::Matrix{value.right.x,value.right.y,value.right.z,0,value.up.x,value.up.y,value.up.z,0,
            value.at.x,value.at.y,value.at.z,0,value.pos.x,value.pos.y,value.pos.z,1};
    };
}
portable::ActorRuntimeState LibrwActorRenderer::CaptureRuntimeState()const{
    using actor_state::Require;
    Require(bool(impl_->native) && !impl_->actor.borrowed_skin_bind_frames,"actor checkpoint: original independent resource required");
    Require(!impl_->root->lightOwned,"actor checkpoint: retire live light first");
    return CaptureResourceState(nullptr);
}
portable::ActorRuntimeState LibrwActorRenderer::CaptureResourceState(rw::Frame* light)const{
    portable::ActorRuntimeState result;
    result.original_dff=impl_->actor.dff_source->bytes;result.hierarchy_frames=impl_->actor.dff_source->hierarchy;
    result.geometry_flags=impl_->actor.render_bindings->geometry_flags;result.sampled_frames=impl_->frames;
    result.instance=actor_state::Capture(impl_->instance);result.original_pose=impl_->originalPose;result.spatial_revision=impl_->spatialRevision;
    result.native=impl_->native->CaptureRuntimeState(light);return result;
}
void LibrwActorRenderer::RestoreRuntimeState(const portable::Actor& source,const portable::ActorRuntimeState& state){
    (void)RestoreResourceState(source,state,nullptr);
}
portable::ShadowActorRuntimeState LibrwActorRenderer::CaptureShadowRuntimeState(const portable::ShadowLight& light)const{
    actor_state::Require(impl_->native&&impl_->actor.borrowed_skin_bind_frames,"shadow actor checkpoint: original borrowed resource required");
    auto* frame=LibrwShadowLightFrame(light,impl_->root);
    portable::ShadowActorRuntimeState out;out.actor=CaptureResourceState(frame);out.light=light.CaptureRuntimeState();
    out.borrowed_bind_frames=*impl_->actor.borrowed_skin_bind_frames;return out;
}
std::unique_ptr<portable::ShadowLight> LibrwActorRenderer::RestoreShadowRuntimeState(const portable::Actor& source,const portable::ShadowActorRuntimeState& state){
    using actor_state::Require;
    Require(state.version==1&&source.borrowed_skin_bind_frames&&state.borrowed_bind_frames==*source.borrowed_skin_bind_frames,"shadow actor checkpoint: borrowed binding/version differs");
    Require(state.light.parent==state.actor.native.render_root,"shadow actor checkpoint: parent state contradicts actor");
    return RestoreResourceState(source,state.actor,&state.light);
}
std::unique_ptr<portable::ShadowLight> LibrwActorRenderer::RestoreResourceState(const portable::Actor& source,const portable::ActorRuntimeState& state,const portable::ShadowLightRuntimeState* lightState){
    using actor_state::Require;
    Require(impl_->animationProducer.expired() && impl_->rootProducer.expired() && impl_.use_count()==1,"actor checkpoint: retire producers and deferred draws before replacement");
    Require(!impl_->native || !impl_->native->SpatiallyRegistered(),"actor checkpoint: retire world association before replacement");
    Require(!impl_->root || !impl_->root->lightOwned,"actor checkpoint: retire live light before replacement");
    Require(state.version==1 && source.dff_source && bool(source.borrowed_skin_bind_frames)==bool(lightState) && source.render_bindings,"actor checkpoint: unsupported resource/version");
    Require(state.original_dff==source.dff_source->bytes && state.hierarchy_frames==source.dff_source->hierarchy,"actor checkpoint: original DFF identity differs");
    Require(state.geometry_flags.size()==source.render_bindings->geometry_flags.size(),"actor checkpoint: geometry count differs");
    for(unsigned i=0;i<state.geometry_flags.size();++i)Require(((state.geometry_flags[i]^source.render_bindings->geometry_flags[i])&~0x60u)==0,"actor checkpoint: geometry vertex layout differs");
    Require(state.sampled_frames.size()==portable::ActorSkinFrameCount(source),"actor checkpoint: sampled frame count differs");
    for(const auto& matrix:state.sampled_frames){
        (void)Matrix(matrix);Require(matrix[3]==0 && matrix[7]==0 && matrix[11]==0 && matrix[15]==1,"actor checkpoint: non-affine sampled matrix");
    }
    const auto instance=actor_state::Restore(state.instance);
    LibrwActorRenderer candidate(impl_->world);candidate.Build(source);
    candidate.SetGeometryFlags(state.geometry_flags);
    auto& next=*candidate.impl_;
    auto light=lightState?candidate.CreateShadowLight():nullptr;
    auto* lightFrame=light?LibrwShadowLightFrame(*light,next.root):nullptr;
    next.native->RestoreRuntimeState(state.native,lightFrame);
    next.frames=state.sampled_frames;next.instance=instance;next.originalPose=state.original_pose;next.spatialRevision=state.spatial_revision;
    if(lightState)light->RestoreRuntimeState(*lightState);
    // No animation/root producer, world or queue can observe the candidate.
    // Import never evaluates a pose or synchronizes a Frame cache.
    impl_.swap(candidate.impl_);
    return light;
}
std::size_t LibrwActorRenderer::WorldBindingCount()const{return impl_->native?impl_->native->SpatialRegistrationCount():0;}
void LibrwActorRenderer::SetPose(const portable::AnimationClip* clip,float seconds,portable::AnimationTimeMode mode) {
    std::vector<portable::Matrix> frames;
    portable::SampleActorClipFrames(impl_->actor,clip,seconds,mode,frames);SetFrames(frames);
}
void LibrwActorRenderer::SetBlendFirstPoses(const portable::AnimationClip& from,const portable::AnimationClip& to,float weight) {
    std::vector<portable::Matrix> frames;
    portable::SampleBlendedActorClipFrames(impl_->actor,from,to,weight,frames);SetFrames(frames);
}
void LibrwActorRenderer::SetInstance(std::array<float,3> position,float yaw) {SetInstance(position,{0,yaw,0});}
void LibrwActorRenderer::SetInstance(std::array<float,3> position,std::array<float,3> rotation) {
    SetInstanceMatrix(portable::InstanceMatrix(position,rotation));
}
void LibrwActorRenderer::SetGeometryFlags(std::span<const std::uint32_t> flags){
    Check(impl_->actor.render_bindings.has_value(),"actor renderer: geometry flags require a built actor");
    auto& original=impl_->actor.render_bindings->geometry_flags;
    Check(flags.size()==original.size(),"actor renderer: geometry flag count mismatch");
    for(std::size_t i=0;i<flags.size();++i)
        Check(((flags[i]^original[i])&~0x60u)==0,"actor renderer: vertex-layout flag update requires rebuild");
    std::copy(flags.begin(),flags.end(),original.begin());
    if(impl_->native)impl_->native->SetGeometryFlags(flags);
    for(auto& batch:impl_->batches)
        batch->geometry->flags=(batch->geometry->flags&~0x60u)|(flags[batch->source_geometry]&0x60u);
}
void LibrwActorRenderer::SetMaterialColor(std::uint32_t color){
    Check(bool(impl_->native),"actor renderer: native material owner unavailable");
    impl_->native->SetMaterialColor(color);
    auto& bindings=*impl_->actor.render_bindings;
    for(const auto& atomic:bindings.atomics){auto& flags=bindings.geometry_flags.at(atomic.geometry);if((flags&8u)!=0u)flags|=0x40u;}
}
void LibrwActorRenderer::SetEnvironmentMap(const portable::Texture& texture,float coefficient,bool framebufferAlpha){
    Check(bool(impl_->native),"actor renderer: environment mapping requires an original DFF");
    impl_->native->SetEnvironmentMap(texture,coefficient,framebufferAlpha);
}
void LibrwActorRenderer::SetFaceTexture(const portable::Texture& texture,std::string_view name){
    Check(bool(impl_->native),"actor renderer: native face owner unavailable");
    impl_->native->SetFaceTexture(texture,name);
}
void LibrwActorRenderer::RestoreFaceTexture(){Check(bool(impl_->native),"actor renderer: native face owner unavailable");impl_->native->RestoreFaceTexture();RefreshAlphaBindings();}
void LibrwActorRenderer::SetLegTexture(const portable::Texture& texture,std::string_view name){
    Check(bool(impl_->native),"actor renderer: native leg owner unavailable");
    impl_->native->SetLegTexture(texture,name);
    RefreshAlphaBindings();
}
void LibrwActorRenderer::RestoreLegTexture(){
    Check(bool(impl_->native),"actor renderer: native leg owner unavailable");
    impl_->native->RestoreLegTexture();
    RefreshAlphaBindings();
}
std::optional<portable::Matrix> LibrwActorRenderer::SceneHandHookMatrix(bool left)const{
    Check(bool(impl_->native),"scene hand hook requires native actor");
    const auto hook=portable::FindActorHookAtomic(impl_->actor,left?"hook_LHWeapon":"hook_RHWeapon");
    if(!hook)return {};
    return impl_->native->AtomicWorldMatrix(*hook);
}
std::optional<portable::Matrix> LibrwActorRenderer::NamedHookWorldMatrix(std::string_view name)const{
    Check(bool(impl_->native),"named hook requires native actor");
    const auto hook=portable::FindActorHookAtomic(impl_->actor,name);
    if(!hook)return {};
    return impl_->native->AtomicWorldMatrix(*hook);
}
void LibrwActorRenderer::RefreshAlphaBindings(){
    Check(bool(impl_->native),"actor renderer: native alpha owner unavailable");
    impl_->native->RefreshAlphaBindings();impl_->stats.original_alpha_queue=impl_->native->AlphaQueueBindings();
}
void LibrwActorRenderer::SetInstanceMatrix(const portable::Matrix& matrix) {
    Check(!impl_->handAttached,"actor renderer: instance override conflicts with attached hand");
    Check(impl_->rootProducer.expired(),"actor renderer: instance override conflicts with original root consumer");
    const auto canonical=Matrix(matrix); // checks every input component first
    Check(matrix[3]==0 && matrix[7]==0 && matrix[11]==0 && matrix[15]==1,
          "actor bridge: instance matrix must be canonical numeric affine");
    Check(bool(impl_->root),"actor renderer: instance transform requires Build");
    // Native Matrix padding is not state and may be uninitialized after root
    // events. A restored matrix canonicalizes it; compare only values/flags so
    // that restoration cannot change whether a later same-value write is dirty.
    const bool changed=actor_state::Capture(impl_->instance)!=actor_state::Capture(canonical);
    impl_->instance=canonical;
    impl_->root->frame->transform(&impl_->instance,rw::COMBINEREPLACE);
    if(impl_->native){
        impl_->native->SetInstanceMatrix(matrix);
        if(changed||impl_->originalPose)++impl_->spatialRevision;
    }
}
std::unique_ptr<portable::ActorSceneHandAttachment> LibrwActorRenderer::AttachSceneHand(
    portable::ActorRenderer& child,pal4::BaseObjectState& state,std::array<float,3> scale,std::string_view effect,bool left,portable::SceneHandServices& services){
    auto* hand=dynamic_cast<LibrwActorRenderer*>(&child);
    Check(hand && hand!=this && &impl_->world==&hand->impl_->world && impl_->native && hand->impl_->native,
          "scene hand requires actual same-world native renderers");
    Check(!hand->impl_->handAttached,"scene hand renderer already attached");
    struct Binding final:portable::ActorSceneHandAttachment {
        std::shared_ptr<Impl> parent,child;pal4::BaseObjectState& state;portable::SceneHandServices& services;bool left,attached{};
        Binding(std::shared_ptr<Impl> p,std::shared_ptr<Impl> c,pal4::BaseObjectState& s,bool l,portable::SceneHandServices& v)
            :parent(std::move(p)),child(std::move(c)),state(s),services(v),left(l){}
        ~Binding()override{try{Close();}catch(...){std::terminate();}}
        void Synchronize()override{
            Check(attached && child->handAttached,"scene hand binding is closed");
            const auto next=Matrix(child->native->AttachedWorldMatrix());
            if(actor_state::Capture(next).components!=actor_state::Capture(child->instance).components){
                child->instance=next;
                child->root->frame->transform(&child->instance,rw::COMBINEREPLACE);
                child->originalPose=true;++child->spatialRevision;
            }
            services.SetEffectTransform(child->native->SceneHandEffectMatrix());
        }
        void Close()override{
            if(!attached)return;
            parent->native->DetachSceneHand(*child->native,state,left,services);
            child->handAttached=false;attached=false;
        }
    };
    auto binding=std::make_unique<Binding>(impl_,hand->impl_,state,left,services);
    impl_->native->AttachSceneHand(*hand->impl_->native,state,scale,effect,left,services);
    hand->impl_->handAttached=true;binding->attached=true;
    return binding;
}
std::unique_ptr<portable::ActorHandAttachment> LibrwActorRenderer::AttachCombatHand(
    portable::ActorRenderer& child,std::string_view hook,std::uint32_t animationId){
    auto* hand=dynamic_cast<LibrwActorRenderer*>(&child);
    Check(hand && hand!=this && &impl_->world==&hand->impl_->world && impl_->native && hand->impl_->native,
          "Combat hand requires actual same-world native renderers");
    Check(!hand->impl_->handAttached && hand->impl_->rootProducer.expired(),"Combat hand renderer already attached or owned");
    struct Binding final:portable::ActorHandAttachment {
        std::shared_ptr<Impl> parent,child;std::string hook;bool attached{};
        Binding(std::shared_ptr<Impl> p,std::shared_ptr<Impl> c,std::string_view h)
            :parent(std::move(p)),child(std::move(c)),hook(h){}
        ~Binding() override{try{Close();}catch(...){std::terminate();}}
        void Synchronize()override{
            Check(attached && child->handAttached,"Combat hand binding is closed");
            child->instance=Matrix(child->native->AttachedWorldMatrix());
            child->root->frame->transform(&child->instance,rw::COMBINEREPLACE);
            child->originalPose=true;++child->spatialRevision;
        }
        void Close()override{
            if(!attached)return;
            parent->native->DetachCombatHand(*child->native,hook);child->handAttached=false;attached=false;
        }
    };
    auto binding=std::make_unique<Binding>(impl_,hand->impl_,hook);
    impl_->native->AttachCombatHand(*hand->impl_->native,hook,animationId);
    hand->impl_->handAttached=true;binding->attached=true;
    return binding;
}
std::unique_ptr<portable::ShadowLight> LibrwActorRenderer::CreateShadowLight(){
    Check(impl_->actor.borrowed_skin_bind_frames.has_value() && bool(impl_->root),"actor renderer: light requires an original shadow resource");
    return CreateLibrwShadowLight(impl_->root);
}
void LibrwActorRenderer::Render(std::span<const portable::DrawAppearance> appearance,const portable::ActorRenderOptions& options) {
    RenderSubset(appearance,options,{});
}
std::array<rw::Frame*,2> LibrwActorRenderer::RuntimeRoots()const{return {SpatialRoot(),RenderRoot()};}
std::vector<rw::Frame*> LibrwActorRenderer::RuntimeFrames()const{Check(bool(impl_->native),"actor Frame checkpoint requires original native DFF");return impl_->native->RuntimeFrames();}
std::vector<rw::Frame*> LibrwActorRenderer::RuntimeShadowFrames(const portable::ShadowLight& light)const{
    (void)CaptureShadowRuntimeState(light);auto out=RuntimeFrames();out.push_back(LibrwShadowLightFrame(light,impl_->root));return out;
}
rw::Frame* LibrwActorRenderer::SpatialRoot()const{Check(bool(impl_->native),"actor world: original native DFF required");return impl_->native->SpatialRoot();}
void LibrwActorRenderer::UnregisterSpatialRoot(){impl_->native->UnregisterSpatialRoot();}
rw::Frame* LibrwActorRenderer::RegisterSpatialRoot(){Check(bool(impl_->native),"actor world: original native DFF required");return impl_->native->RegisterSpatialRoot();}
rw::Frame* LibrwActorRenderer::RegisterRestoredSpatialRoot(){return impl_->native->RegisterRestoredSpatialRoot();}
bool LibrwActorRenderer::SpatiallyRegistered()const{return impl_->native&&impl_->native->SpatiallyRegistered();}
rw::Frame* LibrwActorRenderer::RenderRoot()const{return impl_->root->frame;}
std::uint64_t LibrwActorRenderer::SpatialRevision()const{return impl_->spatialRevision;}
std::span<const std::size_t> LibrwActorRenderer::SpatialOrder()const{Check(bool(impl_->native),"actor world: original DFF required");return impl_->native->SpatialOrder();}
bool LibrwActorRenderer::OwnsWorld(const rw::World& world)const{return &impl_->world==&world;}
std::vector<SpatialAtomic> LibrwActorRenderer::SpatialAtomics()const{
    Check(bool(impl_->native),"actor world: original native DFF required");std::vector<SpatialAtomic> output;
    for(auto index:impl_->native->SpatialOrder()){
        const auto matrix=impl_->AtomicMatrix(index);
        const auto sphere=portable::rw_math::TransformSphere(matrix,portable::rw_math::FrameMatrixFlags(matrix),impl_->actor.atomic_spheres.at(index).sphere);
        output.push_back({index,sphere});
    }
    return output;
}
void LibrwActorRenderer::ValidateFrame(std::span<const portable::DrawAppearance> appearance)const{
    Check(appearance.empty() || appearance.size()==impl_->actor.mesh.draws.size(),"actor renderer: appearance count mismatch");
    for(const auto& draw:appearance)ValidateAppearance(draw);
}
void LibrwActorRenderer::SetFrustumCallbacks(bool enabled){Check(bool(impl_->native),"8452 requires original native DFF");impl_->native->SetFrustumCallbacks(enabled);}
bool LibrwActorRenderer::FrustumCollisionAllowed()const{Check(bool(impl_->native),"8452 query requires original native DFF");return impl_->native->FrustumCollisionAllowed();}
portable::rw_math::RotationQueryResult LibrwActorRenderer::QueryRootRotation()const{
    Check(bool(impl_->native)&&impl_->originalPose,"root rotation requires actual original Frame producers");
    return impl_->native->QueryRootRotation();
}
std::optional<portable::ClumpCollisionHit> LibrwActorRenderer::IntersectLine(std::array<float,3> start,std::array<float,3> end)const{
    Check(bool(impl_->native)&&impl_->originalPose,"Clump collision requires actual original Frame producers");
    return impl_->native->IntersectLine(start,end);
}
std::vector<std::vector<portable::CollisionTriangle>> LibrwActorRenderer::CollisionTriangles()const{
    return impl_->native->CollisionTriangles();
}

void LibrwActorRenderer::RenderSubset(std::span<const portable::DrawAppearance> appearance,const portable::ActorRenderOptions& options,std::optional<std::size_t> selected) {
    ValidateFrame(appearance);
    const bool frustum=impl_->native&&impl_->native->HasFrustumCallbacks();
    if(frustum&&!options.alpha_queue){
        portable::SceneRenderQueue local;auto next=options;next.alpha_queue=&local;RenderSubset(appearance,next,selected);local.Flush();return;
    }
    if(options.atomic_appearance||frustum){
        Check((appearance.empty()||!options.atomic_appearance)&&impl_->native&&options.alpha_queue,"actor callbacks require original DFF, an explicit queue and no precomputed appearance");
        Check(!selected||*selected<impl_->stats.original_alpha_queue.size(),"actor callback index exceeds source");
        Check(rw::engine->currentCamera!=nullptr,"actor callbacks require an active camera");
        const auto pose=std::make_shared<Impl::Pose>(impl_->FreezePose());
        for(std::size_t atomic=selected.value_or(0);atomic<(selected?*selected+1:impl_->stats.original_alpha_queue.size());++atomic){
            if(!impl_->native->AtomicRenderEnabled(atomic))continue;
            // Getters run only at the shared game callback's actual read point.
            // Original producers query the source Frame, not render-only skin
            // rewiring. Explicit numeric-pose fixtures retain their existing
            // backend matrix adapter rather than reading a stale bind Frame.
            const portable::ActorAtomicContext context{atomic,
                [owner=impl_,atomic]{return owner->AtomicMatrix(atomic);},
                []{auto* camera=static_cast<rw::Camera*>(rw::engine->currentCamera);
                    Check(camera!=nullptr,"actor callback camera retired");const auto& p=camera->getFrame()->getLTM()->pos;
                    return std::array<float,3>{p.x,p.y,p.z};}};
            std::span<const portable::DrawAppearance> material=appearance;
            if(frustum)impl_->native->DispatchFrustum(atomic,context.world_matrix,[&]{if(options.atomic_appearance)material=options.atomic_appearance(context);});
            else if(options.atomic_appearance)material=options.atomic_appearance(context);
            Check(material.empty()||material.size()==impl_->actor.mesh.draws.size(),"actor Atomic appearance count mismatch");
            // Even non-drawing source Atomics execute their game callbacks;
            // they can share geometry/material state with subsequent Atomics.
            if(!impl_->native->AtomicDrawable(atomic))continue;
            auto frozen=std::make_shared<std::vector<portable::DrawAppearance>>(impl_->native->FreezeAtomicAppearance(atomic,material));
            for(const auto& draw:*frozen)ValidateAppearance(draw);
            if(!frozen->empty()&&std::none_of(frozen->begin(),frozen->end(),[](const auto& draw){return draw.visible;}))continue;
            float distance{};
            if(impl_->stats.original_alpha_queue[atomic]){
                const auto& sphere=impl_->actor.atomic_spheres.at(atomic).sphere;
                const auto matrix=context.world_matrix();
                const auto point=portable::rw_math::TransformPoint(matrix,{sphere[0],sphere[1],sphere[2]});
                const auto eye=context.camera_position();distance=portable::OriginalGeometryQueueDistance(point.data(),eye.data());
                if(!std::isfinite(distance)||distance<0)InvalidQueueDistance("actor callback queue distance is invalid","RenderSubset.callback",impl_->actor,atomic,impl_->originalPose,matrix,point,eye,distance);
            }
            auto draw=[owner=impl_,pose,material=std::move(frozen),atomic,distance,observer=options.submission_observer]{
                owner->RenderFrozenAtomic(*pose,*material,atomic,true);
                if(observer)observer({portable::SceneSubmissionStage::drawn,atomic,distance});
            };
            if(impl_->stats.original_alpha_queue[atomic]){
                options.alpha_queue->Enqueue(distance,std::move(draw));
                if(options.submission_observer)options.submission_observer({portable::SceneSubmissionStage::queued,atomic,distance});
            }else draw();
        }
        return;
    }
    if(options.alpha_queue){
        Check(bool(impl_->native),"actor queue: original native DFF required");
        Check(impl_->actor.atomic_spheres.size()==impl_->stats.original_alpha_queue.size(),"actor queue: original Atomic spheres required");
        Check(!selected||*selected<impl_->stats.original_alpha_queue.size(),"actor world: Atomic index exceeds source");
        auto* camera=static_cast<rw::Camera*>(rw::engine->currentCamera);
        Check(camera!=nullptr,"actor queue: active camera required");
        const auto& eye=camera->getFrame()->getLTM()->pos;
        const std::array<float,3> cameraPosition{eye.x,eye.y,eye.z};
        const auto pose=std::make_shared<Impl::Pose>(impl_->FreezePose());
        const auto material=std::make_shared<std::vector<portable::DrawAppearance>>(appearance.begin(),appearance.end());
        std::vector<std::pair<std::size_t,float>> candidates;
        // Validate all numeric inputs before drawing or submitting anything.
        for(std::size_t i=selected.value_or(0);i<(selected?*selected+1:impl_->stats.original_alpha_queue.size());++i)if(impl_->native->AtomicDrawable(i)){
            // The original default callback does not calculate a queue key.
            if(!impl_->stats.original_alpha_queue[i]){candidates.emplace_back(i,0);continue;}
            const auto& source=impl_->actor.atomic_spheres[i];
            const auto numeric=impl_->AtomicMatrix(i);
            const auto point=portable::rw_math::TransformPoint(numeric,{source.sphere[0],source.sphere[1],source.sphere[2]});
            const float distance=portable::OriginalGeometryQueueDistance(point.data(),cameraPosition.data());
            if(!std::isfinite(distance)||distance<0)InvalidQueueDistance("actor queue: invalid distance","RenderSubset.queue",impl_->actor,i,impl_->originalPose,numeric,point,cameraPosition,distance);
            candidates.emplace_back(i,distance);
        }
        for(auto [atomic,distance]:candidates){
            auto atomicMaterial=material;
            if(impl_->stats.original_alpha_queue[atomic])
                atomicMaterial=std::make_shared<std::vector<portable::DrawAppearance>>(
                    impl_->native->FreezeAtomicAppearance(atomic,*material));
            auto draw=[owner=impl_,pose,material,atomic,distance,observer=options.submission_observer]{
                owner->RenderFrozenAtomic(*pose,*material,atomic);
                if(observer)observer({portable::SceneSubmissionStage::drawn,atomic,distance});
            };
            if(impl_->stats.original_alpha_queue[atomic]){
                options.alpha_queue->Enqueue(distance,[owner=impl_,pose,atomicMaterial,atomic,distance,observer=options.submission_observer]{
                    owner->RenderFrozenAtomic(*pose,*atomicMaterial,atomic,true);
                    if(observer)observer({portable::SceneSubmissionStage::drawn,atomic,distance});
                });
                if(options.submission_observer)options.submission_observer({portable::SceneSubmissionStage::queued,atomic,distance});
            }else draw();
        }
        return;
    }
    Check(!options.submission_observer,"actor observer requires an explicit queue");
    if(impl_->native){if(selected)impl_->native->RenderAtomic(*selected,appearance);else impl_->native->Render(appearance);return;}
    Check(!selected,"actor world: original native DFF required");
    for(const auto& batch:impl_->batches){
        if(!appearance.empty() && !appearance[batch->draw].visible)continue;
        const auto color=batch->material->color;const auto flags=batch->geometry->flags;
        struct Restore {
            rw::Material& material;rw::Geometry& geometry;rw::RGBA color;rw::uint32 flags;
            ~Restore(){material.color=color;geometry.flags=flags;}
        } restore{*batch->material,*batch->geometry,color,flags};
        if(!appearance.empty()){
            const auto& state=appearance[batch->draw];batch->material->color=Color(state.color.data());
            if(state.modulate_material.value_or(true))batch->geometry->flags|=rw::Geometry::MODULATE;
            else batch->geometry->flags&=~rw::Geometry::MODULATE;
        }
        SkinUvScope uv(*batch->material,appearance.empty()?nullptr:&appearance[batch->draw]);
        batch->atomic->render();
    }
}
const portable::ActorRenderStats& LibrwActorRenderer::stats() const {return impl_->stats;}
const portable::Actor& LibrwActorRenderer::source() const {return impl_->actor;}
const std::vector<portable::Matrix>& LibrwActorRenderer::sampledFrames() const {return impl_->frames;}
}

namespace pal4::graphics {
std::unique_ptr<portable::ActorRenderer> CreateLibrwActorRenderer(rw::World& world) {
    return std::make_unique<LibrwActorRenderer>(world);
}
}
