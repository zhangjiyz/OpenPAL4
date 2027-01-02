#include "core/scene/water_sequence.h"
#include "vulkan_scene_renderer.h"
#include "librw_vulkan_device.h"
#include "../../core/base/low_memory.h"
#ifdef PAL4_VULKAN_MATERIAL_STUDY
#include "material_study.h"
#endif
#ifdef PAL4_VULKAN_LANDSCAPE
#include "landscape/renderer.h"
#endif
#include "vulkan_dff_merge_stats.h"
#include "atomic_ambient.h"
#include "atomic_submission.h"
#include "bsp_sector_visibility.h"
#include "environment_shells.h"
#include "native_dff_frustum.h"
#include "dff_serial_visibility.h"
#include "native_identity_uv.h"
#include "scene_detail.h"
#ifdef __SWITCH__
#include "static_foliage.h"
#include "static_scene_queue.h"
#endif
#ifdef PAL4_VULKAN_WORLD_CULL
#include "../librw/sector_tree.h"
#endif
#include "core/base/frame_profile.h"
#include "dff_cull_worker.h"
#include <cstdlib>
#include "core/base/frame_worker.h"
#include "../librw/bsp_diffuse_uv_upload.h"
#include "../librw/native_scene_dff.h"
#include "core/scene/rw_box_compat.h"
#include "core/effects/scene_render_queue.h"

#include <rw.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <chrono>
#include <cstring>
#include <utility>
#include <limits>
#include <map>
#include <stdexcept>

namespace pal4::vulkan {
namespace {
thread_local VulkanBspCullStats bspCullStats{};
thread_local VulkanDffCullStats dffCullStats{};
thread_local VulkanDffMergeStats dffMergeStats{};
#ifdef __SWITCH__
constexpr std::size_t minimumCullBatch=4097;
#else
constexpr std::size_t minimumCullBatch=256;
#endif
bool BackgroundCullEnabled() noexcept {
    const auto* option=std::getenv("PAL4_VULKAN_DFF_CULL_WORKER");
    return portable::FrameWorker::Enabled() && DffCullWorkerEnabled(option,true);
}
using namespace portable;

template<class T> struct RwDestroy {
    void operator()(T* resource) const { if (resource) resource->destroy(); }
};
template<class T> using RwOwner = std::unique_ptr<T, RwDestroy<T>>;

template<class T> RwOwner<T> Own(T* resource) {
    if (!resource) throw std::runtime_error("Vulkan scene resource allocation failed");
    return RwOwner<T>(resource);
}

rw::RGBA Color(const float* rgba) {
#ifdef __SWITCH__
    if(rgba[0]==1.f && rgba[1]==1.f && rgba[2]==1.f && rgba[3]==1.f)
        return {255,255,255,255};
#endif
    const auto channel = [](float value) {
        if (!std::isfinite(value)) throw std::invalid_argument("non-finite Vulkan scene color");
        return static_cast<rw::uint8>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
    };
    return {channel(rgba[0]), channel(rgba[1]), channel(rgba[2]), channel(rgba[3])};
}

RwOwner<rw::Texture> CreateTexture(const Texture& texture) {
    auto raster = Own(CreateTextureRaster(texture));
    auto result = Own(rw::Texture::create(raster.get()));
    raster.release();
    result->setFilter(texture.filter == TextureFilter::nearest ? rw::Texture::NEAREST : rw::Texture::LINEAR);
    const auto address = texture.address == TextureAddress::clamp ? rw::Texture::CLAMP : rw::Texture::WRAP;
    result->setAddressU(address);
    result->setAddressV(address);
    return result;
}

struct Batch {
#ifdef __SWITCH__
    StaticMeshHint hint;
    BspPacketBounds packet;
#endif
    RwOwner<rw::Material> material;
    RwOwner<rw::Geometry> geometry;
    RwOwner<rw::Frame> frame;
    RwOwner<rw::Atomic> atomic;
    // Generated geometry starts with both authored channels. Only animated
    // batches need extra copies, captured before the first in-place change.
    std::array<std::vector<rw::TexCoords>,2> original;
    std::span<const rw::TexCoords> BaseUv(unsigned channel) const {
        if (!original[channel].empty()) return original[channel];
        return {geometry->texCoords[channel], static_cast<std::size_t>(geometry->numVertices)};
    }
    bool identityUv{true};
};

struct MergedBspRun {std::size_t drawCount{};Batch batch;};
#ifdef __SWITCH__
using NativeBinding=DffSerialBinding<rw::Atomic,rw::Geometry,rw::Frame>;
using NativeBounds=DffLiveBounds<rw::Matrix>;
#else
using NativeBounds=DffLiveBounds<rw::Matrix,false>;
#endif
struct NativeAtomic {
    rw::Atomic* atomic{};
#ifdef __SWITCH__
    foliage_detail::PairBinding* foliage{};
    bool distantCard{};
    mutable bool cardHidden{};
#endif
    std::vector<std::size_t> drawIndices;
    std::vector<rw::TexCoords> baseUv;
#ifdef PAL4_VULKAN_STATIC_CACHE
    // Stable identity per actual Atomic/mesh, even for shared geometries.
#ifdef __SWITCH__
    using CacheKey=StaticMeshHint;
#else
    using CacheKey=std::uint8_t;
#endif
    std::vector<std::unique_ptr<CacheKey>> cacheKeys;
#endif
    bool maskedDetail{};
    bool ambientOnly{};
    rw::Geometry* boundedGeometry{};
    DffBounds bounds;
    mutable DffMatrix boundsMatrix{};
#ifdef __SWITCH__
    NativeBounds* live{};
    NativeBounds& Live() const {return *live;}
#else
    mutable NativeBounds live;
    NativeBounds& Live() const {return live;}
#endif
#ifdef PAL4_VULKAN_STATIC_CACHE
    std::vector<rw::TexCoords> baseLightUv;
    bool identityUvSafe{},identityLightUvSafe{};
#endif
};

struct SceneResources {
    SceneRenderStats stats;
    std::shared_ptr<const BspWorldSource> bsp;
    std::shared_ptr<void> staticLease=std::make_shared<int>(0);
    std::vector<RwOwner<rw::Texture>> textures;
    std::vector<std::vector<Batch>> draws;
    std::vector<std::unique_ptr<MergedBspRun>> merged;
    std::vector<rw::RGBA> colors;
    std::vector<bool> alpha;
    std::vector<bool> blendSources;
    std::vector<ShellFaces> shellFaces;
    std::vector<std::array<float,3>> worldDrawCenters;
    std::vector<rw::Texture*> lightmaps;
    std::array<float,4> lightScale{1,1,1,1};
    pal4::graphics::native_dff::Owner<rw::Clump> nativeClump;
    std::vector<NativeAtomic> native;
#ifdef __SWITCH__
    StaticFoliage foliage;
    BspBackdropBounds backdropBounds;
    // Owner thread only; the cull worker sees independent snapshots.
    DffFrustumCache frustumCache;
    std::vector<NativeBinding> bindings;
    std::vector<NativeBounds> liveBounds;
#endif
    std::shared_ptr<const ClumpDistanceSource> distance;

    DrawAppearance DefaultAppearance(std::size_t index) const {
        const auto& base = colors[index];
        DrawAppearance result{true,{base.red/255.f,base.green/255.f,base.blue/255.f,base.alpha/255.f}};
        if(lightmaps[index])result.color={1,1,1,1};
        return result;
    }
};

void BuildNativeDff(SceneResources& resources, const Scene& scene) {
    using namespace pal4::graphics::native_dff;
    const auto& original = *scene.dff_source;
    std::vector<rw::Texture*> textures;
    for (const auto& texture : resources.textures) textures.push_back(texture.get());
    resources.nativeClump = ReadClump(scene, textures);
    auto atomics = AtomicsInStreamOrder(*resources.nativeClump, original);
    resources.distance = BuildDistanceSource(atomics, original);
    resources.stats.native_dff = true;
    resources.native.resize(atomics.size());
#ifdef __SWITCH__
    FoliageLodBuilder foliage;
#endif
    for (std::size_t index = 0; index < atomics.size(); ++index) {
        auto* atomic = atomics[index];
        if (!(atomic->object.object.flags & rw::Atomic::RENDER)) continue;
        if(std::find(original.unattached_patch_atomics.begin(),original.unattached_patch_atomics.end(),index)!=original.unattached_patch_atomics.end()){
            if(!atomic->geometry || !atomic->geometry->meshHeader || atomic->geometry->meshHeader->flags!=0x10u ||
               atomic->geometry->numTriangles!=0)
                throw std::invalid_argument("invalid unattached Patch control Atomic");
            ++resources.stats.unattached_patch_atomics;continue;
        }
        auto* geometry = atomic->geometry;
        if (!geometry || !geometry->meshHeader || (geometry->flags & rw::Geometry::NATIVE))
            throw std::invalid_argument("Vulkan environment DFF requires portable indexed geometry");
        auto& node = resources.native[atomics.size() - 1 - index];
        node.atomic = atomic;
        if (geometry->numMorphTargets == 1 && geometry->numVertices > 0 && geometry->morphTargets &&
            geometry->morphTargets[0].vertices && !rw::Skin::get(geometry)) {
            node.boundedGeometry=geometry;
            node.bounds.valid=true;
            for(int j=0;j<3;++j) {node.bounds.min[j]=std::numeric_limits<double>::infinity(); node.bounds.max[j]=-node.bounds.min[j];}
            for(int i=0;i<geometry->numVertices;++i) {
                const auto& v=geometry->morphTargets[0].vertices[i]; const double xyz[]={v.x,v.y,v.z};
                for(int j=0;j<3;++j) {if(!std::isfinite(xyz[j])) node.bounds.valid=false;
                    node.bounds.min[j]=std::min(node.bounds.min[j],xyz[j]); node.bounds.max[j]=std::max(node.bounds.max[j],xyz[j]);}
            }
        }
        const auto* meshes = geometry->meshHeader->getMeshes();
        for (unsigned slot = 0; slot < geometry->meshHeader->numMeshes; ++slot) {
            const auto draw = std::find_if(original.draws.begin(), original.draws.end(), [&](const auto& item) {
                return item.atomic == index && item.material_slot == unsigned(meshes[slot].materialIndex);
            });
            if (draw == original.draws.end())
                throw std::invalid_argument("Vulkan environment DFF mesh appearance is unbound");
            node.drawIndices.push_back(std::size_t(draw - original.draws.begin()));
#ifdef PAL4_VULKAN_STATIC_CACHE
            node.cacheKeys.push_back(std::make_unique<NativeAtomic::CacheKey>());
#endif
        }
        if (geometry->numTexCoordSets && geometry->texCoords[0])
            node.baseUv.assign(geometry->texCoords[0], geometry->texCoords[0] + geometry->numVertices);
#ifdef PAL4_VULKAN_STATIC_CACHE
        if(geometry->numTexCoordSets>1 && geometry->texCoords[1])
            node.baseLightUv.assign(geometry->texCoords[1],geometry->texCoords[1]+geometry->numVertices);
        node.identityUvSafe=IdentityUvBitsSafe(std::span<const rw::TexCoords>(node.baseUv));
        node.identityLightUvSafe=IdentityUvBitsSafe(std::span<const rw::TexCoords>(node.baseLightUv));
#endif
        node.maskedDetail=std::any_of(node.drawIndices.begin(),node.drawIndices.end(),
            [&](std::size_t i){return resources.blendSources[i];});
        // Q09/N02's rug and wall hangings have a zero additive prelight
        // term. Like rigid PALObject parts, they rely on RW LIGHT. Classify
        // once; never brighten painted gradients, masks or lightmapped BSP.
        constexpr auto lit=rw::Geometry::PRELIT|rw::Geometry::LIGHT|rw::Geometry::NORMALS;
        if(original.alpha_queue && original.original_member.ends_with("_clipNA.dff") &&
           node.drawIndices.size()==1 && !resources.lightmaps[node.drawIndices.front()] &&
           (geometry->flags&lit)==lit && geometry->colors && geometry->numVertices>0 &&
           !rw::Skin::get(geometry) && meshes[0].material && meshes[0].material->texture &&
           rw::MatFX::getEffects(meshes[0].material)==rw::MatFX::NOTHING)
            node.ambientOnly=NeedsObjectAmbient(std::span<const rw::RGBA>(geometry->colors,geometry->numVertices));
#ifdef __SWITCH__
        // Only immutable, original single-material environment cutouts.
        // Use the same prepend ordinal as RenderSelected, not stream order.
        if(!node.ambientOnly && original.alpha_queue && !scene.uv_dictionary && node.maskedDetail && node.bounds.valid &&
           node.identityUvSafe && node.drawIndices.size()==1 && foliage_detail::StaticPipeline(*atomic)){
            const auto id=node.drawIndices.front();
            const auto& draw=scene.draws[id];
            const auto* material=geometry->meshHeader->getMeshes()[0].material;
            const auto& tint=material->color;
            if(!resources.lightmaps[id] && draw.diffuse>=0 &&
               material->texture==resources.textures[draw.diffuse].get() &&
               tint.red==255 && tint.green==255 && tint.blue==255 && tint.alpha==255 &&
               std::all_of(draw.uv_animations.begin(),draw.uv_animations.end(),[](const auto& name){return name.empty();})){
                node.distantCard=geometry->numVertices<=16;
                foliage.Add(atomics.size()-1-index,*atomic);
            }
        }
#endif
        ++resources.stats.atomics;
    }
#ifdef __SWITCH__
    resources.foliage.Bind(foliage,resources.native);
    // Fixed size for the lifetime of this clump, shared with deferred draws.
    resources.liveBounds.resize(resources.native.size());
    resources.bindings.reserve(resources.native.size());
    for(std::size_t i=0;i<resources.native.size();++i){
        auto& node=resources.native[i];
        node.live=&resources.liveBounds[i];
        resources.bindings.push_back({node.atomic,node.bounds.valid?node.boundedGeometry:nullptr});
        if(node.drawIndices.size()==1)resources.bindings.back().onlyDraw=node.drawIndices.front();
    }
#endif
}

#ifdef __SWITCH__
DffCameraKey CurrentDffCameraKey() {
    DffCameraKey key;
    if(!rw::engine || !rw::engine->currentCamera)return {};
    for(int i=0;i<6;++i){
        const auto& p=rw::engine->currentCamera->frustumPlanes[i].plane;
        key[i]={p.normal.x,p.normal.y,p.normal.z,p.distance};
    }
    return key;
}
#endif
DffValidatedFrustum CurrentDffFrustum() {
    std::array<DffFrustumPlane,6> planes{};
    if(rw::engine && rw::engine->currentCamera)
        for(int i=0;i<6;++i) {const auto& p=rw::engine->currentCamera->frustumPlanes[i].plane;
            planes[i]={{p.normal.x,p.normal.y,p.normal.z},p.distance};}
    return DffValidatedFrustum(planes);
}
DffMatrix BoundsMatrix(const rw::Matrix& m) {
    return {{{m.right.x,m.right.y,m.right.z},{m.up.x,m.up.y,m.up.z},
             {m.at.x,m.at.y,m.at.z},{m.pos.x,m.pos.y,m.pos.z}}};
}
bool RefreshBounds(const NativeAtomic& node) {
    if (!node.atomic || node.atomic->geometry != node.boundedGeometry || !node.bounds.valid ||
        !node.atomic->getFrame()) return false;
    const auto* m=node.atomic->getFrame()->getLTM();
    if (!m) return false;
    // The live LTM may change between queuing an Atomic and drawing it.
    return node.Live().Refresh(*m,node.bounds,node.boundsMatrix,BoundsMatrix);
}
bool DffCulled(const NativeAtomic& node,const DffValidatedFrustum& frustum) {
    return frustum.valid && RefreshBounds(node) &&
        DffOutsideFrustum(node.Live().box,node.boundsMatrix,frustum,&node.Live().hint);
}
bool DffCulled(const NativeAtomic& node) {return DffCulled(node,CurrentDffFrustum());}
#ifdef __SWITCH__
bool CachedDffCulled(const NativeAtomic& node,NativeBounds& live,rw::Frame& frame,const DffValidatedFrustum& frustum,
                     std::uint64_t generation,std::size_t& hits,std::size_t& misses) {
    const auto* m=frustum.valid?frame.getLTM():nullptr;
    return m && live.Outside(*m,node.bounds,node.boundsMatrix,BoundsMatrix,frustum,generation,hits,misses);
}
struct DffMergeKey {
    const rw::Texture* diffuse{};const rw::Texture* lightmap{};
    std::array<std::uint8_t,4> color{};
    std::uint32_t flags{},cutoffBits{};int culling{};
    bool operator==(const DffMergeKey&)const=default;
};
class DffMergeProbe {
    bool enabled_{};std::optional<DffMergeKey> previous_;std::uint64_t run_{};
public:
    explicit DffMergeProbe(bool enabled):enabled_(enabled){}
    void Break(){previous_.reset();run_=0;}
    void Observe(const NativeAtomic& node,std::size_t mesh,const DrawAppearance& appearance,
                 rw::Texture* lightmap,bool alpha,bool blend,float cutoff,SceneCulling culling){
        if(!enabled_)return;
        auto* atomic=node.atomic;auto* geometry=atomic?atomic->geometry:nullptr;
        if(!appearance.visible || alpha || blend || appearance.color[3]<1.f || appearance.preserve_native_uv ||
           appearance.uv[0]!=kIdentityUv || appearance.uv[1]!=kIdentityUv || !geometry ||
           geometry!=node.boundedGeometry || !node.bounds.valid || rw::Skin::get(geometry) ||
           !geometry->meshHeader || mesh>=geometry->meshHeader->numMeshes || !atomic->getFrame()) {Break();return;}
        const auto* meshes=geometry->meshHeader->getMeshes();const auto& entry=meshes[mesh];
        if(!entry.numIndices || !entry.material || rw::MatFX::getEffects(entry.material)!=rw::MatFX::NOTHING ||
           !IdentityUvUnchanged(std::span<const rw::TexCoords>(node.baseUv),geometry->texCoords[0],node.identityUvSafe) ||
           (lightmap && !IdentityUvUnchanged(std::span<const rw::TexCoords>(node.baseLightUv),geometry->texCoords[1],node.identityLightUvSafe))) {Break();return;}
        const auto* matrix=atomic->getFrame()->getLTM();if(!matrix){Break();return;}
        const double values[]={matrix->right.x,matrix->right.y,matrix->right.z,matrix->up.x,matrix->up.y,matrix->up.z,
            matrix->at.x,matrix->at.y,matrix->at.z,matrix->pos.x,matrix->pos.y,matrix->pos.z};
        for(double value:values)if(!std::isfinite(value)){Break();return;}
        const double det=values[0]*(values[4]*values[8]-values[5]*values[7])-
            values[1]*(values[3]*values[8]-values[5]*values[6])+values[2]*(values[3]*values[7]-values[4]*values[6]);
        if(!std::isfinite(det) || det<=1e-12){Break();return;}
        auto color=Color(appearance.color.data());if(appearance.modulate_material==false)color={255,255,255,255};
        const DffMergeKey key{entry.material->texture,lightmap,{color.red,color.green,color.blue,color.alpha},
                              geometry->flags,std::bit_cast<std::uint32_t>(cutoff),static_cast<int>(culling)};
        ++dffMergeStats.candidates;
        if(previous_ && *previous_==key){++dffMergeStats.adjacentMatches;++run_;}
        else{++dffMergeStats.runs;run_=1;}
        dffMergeStats.maxRun=std::max(dffMergeStats.maxRun,run_);previous_=key;
    }
};
#endif

void RenderNativeMesh(const NativeAtomic& node, std::size_t meshIndex, const DrawAppearance& appearance,
                      rw::Texture* lightmap,const std::array<float,4>& lightScale,float alphaCutoff,bool blend,SceneCulling culling,bool sky,
                      const std::shared_ptr<void>& staticLease
#ifdef __SWITCH__
                      ,std::uint64_t foliagePass=0
#endif
                      ) {
    auto& geometry = *node.atomic->geometry;
    auto* meshes = geometry.meshHeader->getMeshes();
    auto& mesh = meshes[meshIndex];
    if(lightmap && (geometry.numTexCoordSets<2 || !geometry.texCoords[1]))
        throw std::logic_error("Vulkan lightmapped DFF lacks its second UV set");
    bool skipUv0=false,skipUv1=false;
#ifdef PAL4_VULKAN_STATIC_CACHE
    const bool cacheable=!node.ambientOnly && !appearance.preserve_native_uv && appearance.uv[0]==kIdentityUv &&
        appearance.uv[1]==kIdentityUv && !rw::Skin::get(&geometry) &&
        rw::MatFX::getEffects(mesh.material)==rw::MatFX::NOTHING;
    if(cacheable){
        skipUv0=IdentityUvUnchanged(std::span<const rw::TexCoords>(node.baseUv),geometry.texCoords[0],node.identityUvSafe);
        skipUv1=lightmap && IdentityUvUnchanged(std::span<const rw::TexCoords>(node.baseLightUv),geometry.texCoords[1],node.identityLightUvSafe);
    }
    const bool cacheStatic=cacheable && skipUv0 && (!lightmap || skipUv1) &&
#if defined(__ANDROID__) || defined(PAL4_OHOS)
       // Each cached BinMesh currently owns a vertex copy. Avoid multiplying
       // the memory footprint of large, multi-material scenery.
       (node.drawIndices.size()==1 || (node.drawIndices.size()<=4 && geometry.numVertices<=1024)) &&
#endif
       node.atomic->renderCB==rw::Atomic::defaultRenderCB && rw::engine && rw::engine->driver[rw::PLATFORM_VULKAN] &&
       node.atomic->getPipeline()==rw::engine->driver[rw::PLATFORM_VULKAN]->defaultPipeline;
    if(cacheStatic){
        auto color=Color(appearance.color.data());
        if(appearance.modulate_material==false)color={255,255,255,255};
        ScopedAtomicLightmap light(lightmap,lightScale,alphaCutoff,blend?1:0,static_cast<int>(culling),sky,true);
#ifdef __SWITCH__
        const FoliageSlot slot{node.foliage,node.atomic,foliagePass,static_cast<int>(culling)};
        const bool paired=node.foliage && foliagePass && !lightmap && blend && alphaCutoff==0.f && !sky &&
                          appearance.color==std::array<float,4>{1,1,1,1};
#endif
        auto* key=node.cacheKeys.at(meshIndex).get();
        if(AtomicSubmission::TrySubmitCachedScene(*node.atomic,staticLease,key,meshIndex,
                                               {color.red,color.green,color.blue,color.alpha}
#ifdef __SWITCH__
                                               ,paired?&slot:nullptr,key
#endif
                                               ))return;
    }
#endif
    std::vector<rw::TexCoords> originalLightUv;
    if(lightmap && !skipUv1)originalLightUv.assign(geometry.texCoords[1],geometry.texCoords[1]+geometry.numVertices);
    struct RestoreLightUv {rw::TexCoords* uv;const std::vector<rw::TexCoords>& original;
        ~RestoreLightUv(){if(uv)std::copy(original.begin(),original.end(),uv);}}
        restoreLight{lightmap && !skipUv1?geometry.texCoords[1]:nullptr,originalLightUv};
    if(lightmap && !skipUv1){const auto& uv=appearance.uv[1];
        for(std::size_t i=0;i<originalLightUv.size();++i){const auto& source=originalLightUv[i];
            geometry.texCoords[1][i]={uv[0]*source.u+uv[2]*source.v+uv[4],uv[1]*source.u+uv[3]*source.v+uv[5]};}}
    auto color = Color(appearance.color.data());
    if (appearance.modulate_material == false) color = {255,255,255,255};
    std::vector<rw::uint32> counts;
#ifdef PAL4_VULKAN_STATIC_CACHE
    const bool singleMesh=node.drawIndices.size()==1;
    const auto singleCount=singleMesh?meshes[0].numIndices:rw::uint32{};
    if(!singleMesh)
#endif
    {
        counts.reserve(node.drawIndices.size());
        for (std::size_t i = 0; i < node.drawIndices.size(); ++i) counts.push_back(meshes[i].numIndices);
    }
    struct RestoreMesh {
        rw::Mesh* meshes;
        const std::vector<rw::uint32>& counts;
        rw::Material& material;
        rw::RGBA color;
        rw::TexCoords* uv;
        const std::vector<rw::TexCoords>& baseUv;
        bool restoreUv;
#ifdef PAL4_VULKAN_STATIC_CACHE
        bool singleMesh;rw::uint32 singleCount;
#endif
        ~RestoreMesh() {
#ifdef PAL4_VULKAN_STATIC_CACHE
            if(singleMesh)meshes[0].numIndices=singleCount;
#endif
            for (std::size_t i = 0; i < counts.size(); ++i) meshes[i].numIndices = counts[i];
            material.color = color;
            if (restoreUv && !baseUv.empty()) std::copy(baseUv.begin(), baseUv.end(), uv);
        }
    } restore{meshes, counts, *mesh.material, mesh.material->color, geometry.texCoords[0], node.baseUv, !skipUv0
#ifdef PAL4_VULKAN_STATIC_CACHE
        ,singleMesh,singleCount
#endif
    };
    for (std::size_t i = 0; i < counts.size(); ++i)
        if (i != meshIndex) meshes[i].numIndices = 0;
    mesh.material->color = color;
    if (!appearance.preserve_native_uv && !skipUv0)
        for (std::size_t i = 0; i < node.baseUv.size(); ++i) {
            const auto& source = node.baseUv[i];
            const auto& uv = appearance.uv[0];
            geometry.texCoords[0][i] = {
                uv[0] * source.u + uv[2] * source.v + uv[4],
                uv[1] * source.u + uv[3] * source.v + uv[5]};
        }
    ScopedAtomicLightmap light(lightmap,lightScale,alphaCutoff,blend?1:0,static_cast<int>(culling),sky,!appearance.preserve_native_uv);
#ifdef PAL4_VULKAN_STATIC_CACHE
    ScopedStaticAtomic cache(cacheStatic?std::weak_ptr<void>(staticLease):std::weak_ptr<void>{},node.cacheKeys.at(meshIndex).get(),meshIndex);
#else
    (void)staticLease;
#endif
#ifdef __SWITCH__
    StaticSceneRun callback(false);
#endif
    // Ambient belongs to this frame (including deferred alpha draws), not
    // to the immutable scene cache or the underlying shared DFF.
    if(node.ambientOnly && !sky){
        ScopedAtomicAmbient ambient;
        node.atomic->render();
    }else node.atomic->render();
}

Batch BuildBatch(const Scene& scene, const Draw& draw, std::uint32_t offset, std::uint32_t count,
                 const pal4::graphics::BspDiffuseUvUpload& diffuseUv, rw::Texture* texture,
                 std::span<const Draw> mergedDraws = {}) {
    Batch batch;
    batch.material = Own(rw::Material::create());
    if (texture) batch.material->setTexture(texture);
    batch.geometry = Own(rw::Geometry::create(count, count / 3,
        rw::Geometry::POSITIONS | rw::Geometry::PRELIT | rw::Geometry::TEXTURED2 | rw::Geometry::MODULATE));
    auto& geometry = *batch.geometry;
    if (geometry.matList.appendMaterial(batch.material.get()) < 0)
        throw std::runtime_error("Vulkan scene material list allocation failed");
    std::size_t mergedIndex=0, mergedOffset=0;
    for (std::uint32_t i = 0; i < count; ++i) {
        while (!mergedDraws.empty() && mergedIndex < mergedDraws.size() &&
               mergedOffset == mergedDraws[mergedIndex].count) { ++mergedIndex; mergedOffset=0; }
        if (!mergedDraws.empty() && mergedIndex == mergedDraws.size())
            throw std::logic_error("invalid merged BSP range");
        const auto index = mergedDraws.empty() ? std::size_t(draw.first) + offset + i :
            std::size_t(mergedDraws[mergedIndex].first) + mergedOffset++;
        const auto& vertex = scene.vertices[index];
        for (auto value : vertex.position)
            if (!std::isfinite(value)) throw std::invalid_argument("non-finite Vulkan vertex position");
        for (auto value : vertex.uv1)
            if (!std::isfinite(value)) throw std::invalid_argument("non-finite Vulkan lightmap UV");
        geometry.morphTargets[0].vertices[i] = {vertex.position[0], vertex.position[1], vertex.position[2]};
        const auto uv = diffuseUv.At(index);
        geometry.texCoords[0][i] = {uv[0], uv[1]};
        geometry.texCoords[1][i] = {vertex.uv1[0], vertex.uv1[1]};
        geometry.colors[i] = Color(vertex.color);
    }
    for (std::uint32_t i = 0; i < count / 3; ++i)
        geometry.triangles[i] = {{static_cast<rw::uint16>(i * 3), static_cast<rw::uint16>(i * 3 + 1),
                                  static_cast<rw::uint16>(i * 3 + 2)}, 0};
    geometry.calculateBoundingSphere();
    geometry.buildMeshes();
    batch.frame = Own(rw::Frame::create());
    batch.atomic = Own(rw::Atomic::create());
    batch.atomic->setFrame(batch.frame.get());
    batch.atomic->setGeometry(&geometry, 0);
    return batch;
}

// SceneRenderQueue invokes this only for consecutive entries *after* sorting.
// Never carry cached bindings across an observer, actor run or external draw.
void DrawEnvironmentRun(const std::function<void()>& draws) {
    ScopedSceneRasterState state(true);
#ifdef __SWITCH__
    StaticSceneRun run(true);
#endif
    draws();
}

bool StaticQueueAppearance(const DrawAppearance& appearance) {
    return !appearance.preserve_native_uv && appearance.uv[0]==kIdentityUv && appearance.uv[1]==kIdentityUv;
}

// An earlier queue callback can change the live RW state after enqueue.
// Drain any pending packets before falling back to an unrestricted callback.
bool DefaultQueueMesh(rw::Atomic* atomic,rw::Geometry* geometry,std::size_t index) {
    const auto* driver=rw::engine?rw::engine->driver[rw::PLATFORM_VULKAN]:nullptr;
    if(!driver || !atomic || atomic->renderCB!=rw::Atomic::defaultRenderCB ||
       atomic->getPipeline()!=driver->defaultPipeline || !geometry || atomic->geometry!=geometry ||
       !geometry->meshHeader || index>=geometry->meshHeader->numMeshes || rw::Skin::get(geometry))return false;
    auto* material=geometry->meshHeader->getMeshes()[index].material;
    return material && rw::MatFX::getEffects(material)==rw::MatFX::NOTHING;
}

// Both command representations revalidate the live camera, transform and
// pipeline at their original sorted position, including after callbacks.
bool DrawQueuedNativeMesh(SceneResources& resources,std::size_t atomic,std::size_t mesh,
                          const DrawAppearance& appearance,float cutoff,SceneCulling culling,
                          bool sky,bool cullEnvironment,bool grouped
#ifdef __SWITCH__
                          ,std::uint64_t foliagePass,bool serialCache
#endif
                          ){
    const auto& node=resources.native[atomic];
    const bool regular=grouped && DefaultQueueMesh(node.atomic,node.boundedGeometry,mesh);
    if(cullEnvironment && !sky){
#ifdef __SWITCH__
        if(serialCache && regular){
            auto& cache=resources.frustumCache;
            const auto& live=cache.Resolve(CurrentDffCameraKey());
            // The borrowed traversal frame is not valid across a queue flush.
            auto* frame=node.atomic->getFrame();
            if(frame && node.bounds.valid && node.atomic->geometry==node.boundedGeometry &&
               CachedDffCulled(node,node.Live(),*frame,live,cache.Generation(),
                               dffCullStats.queueCacheHits,dffCullStats.queueCacheMisses))return false;
        }else
#endif
        if(DffCulled(node))return false;
    }
    std::optional<ScopedSceneRasterState> fallback;
    if(grouped && !regular)fallback.emplace(false);
    const auto index=node.drawIndices[mesh];
    RenderNativeMesh(node,mesh,appearance,resources.lightmaps[index],resources.lightScale,cutoff,
                     resources.blendSources[index] || appearance.color[3]<1.f,culling,sky,resources.staticLease
#ifdef __SWITCH__
                     ,grouped && !fallback?foliagePass:0
#endif
                     );
    return true;
}

#ifdef __SWITCH__
void DrawIndexedDff(SceneResources& resources,const NativeDffItem& item){
    DrawQueuedNativeMesh(resources,item.atomic,item.mesh,item.Appearance(),item.cutoff,item.culling,
                         false,true,true,item.foliagePass,item.serialCache);
}
using DffSnapshot=StaticSceneQueue<SceneResources,NativeDffItem,DrawIndexedDff>;
#endif

void DrawBspAtomic(SceneResources& resources,Batch& batch,bool cacheable){
#if defined(__ANDROID__) || defined(__SWITCH__) || defined(PAL4_OHOS)
    // These are generated single-material batches. Preserve the regular RW
    // path for alternate pipelines, custom callbacks and animated UVs.
    if(cacheable && batch.atomic->renderCB==rw::Atomic::defaultRenderCB && rw::engine &&
       rw::engine->driver[rw::PLATFORM_VULKAN] &&
       batch.atomic->getPipeline()==rw::engine->driver[rw::PLATFORM_VULKAN]->defaultPipeline &&
       batch.atomic->geometry==batch.geometry.get() && batch.geometry->meshHeader->numMeshes==1){
        const auto& c=batch.material->color;
        if(AtomicSubmission::TrySubmitCachedScene(*batch.atomic,resources.staticLease,
             batch.atomic->geometry,0,{c.red,c.green,c.blue,c.alpha}
#ifdef __SWITCH__
             ,nullptr,&batch.hint
#endif
             ))return;
    }
#endif
    ScopedStaticAtomic cache(cacheable?std::weak_ptr<void>(resources.staticLease):std::weak_ptr<void>{});
#ifdef __SWITCH__
    StaticSceneRun callback(false);
#endif
    batch.atomic->render();
}
void DrawBatches(SceneResources& resources, std::size_t index, const DrawAppearance& appearance,
                 const std::function<void(const SceneSubmission&)>& observer,float alphaCutoff,SceneCulling culling,bool sky,
                 [[maybe_unused]] AtomicSubmission* immediate=nullptr) {
    auto color = Color(appearance.color.data());
    if (appearance.modulate_material == false) color = {255,255,255,255};
    for (auto& batch : resources.draws[index]) {
        batch.material->color = color;
        const bool staticUv=appearance.uv[0]==kIdentityUv && appearance.uv[1]==kIdentityUv;
        const int blend=(resources.blendSources[index] || color.alpha<255)?1:0;
#ifdef __SWITCH__
        // The first draw after an animated UV must still restore both RW
        // channels. Deferred callbacks never supply an immediate submission.
        if(immediate && staticUv && batch.identityUv &&
           immediate->TrySubmitBsp(*batch.atomic,resources.staticLease,batch.geometry.get(),batch.hint,batch.packet,
                {color.red,color.green,color.blue,color.alpha},resources.lightmaps[index],resources.lightScale,
                alphaCutoff,blend,static_cast<int>(culling)))continue;
#endif
        if(!staticUv || !batch.identityUv) {
            for(unsigned channel=0;channel<2;++channel) {
                auto& original=batch.original[channel];
                auto* target=batch.geometry->texCoords[channel];
                if(original.empty())original.assign(target,target+batch.geometry->numVertices);
                const auto& uv=appearance.uv[channel];
                for(std::size_t i=0;i<original.size();++i){
                    const auto& source=original[i];
                    target[i]={uv[0]*source.u+uv[2]*source.v+uv[4],
                               uv[1]*source.u+uv[3]*source.v+uv[5]};
                }
            }
        }
        batch.identityUv=staticUv;
        ScopedAtomicLightmap light(resources.lightmaps[index],resources.lightScale,alphaCutoff,
            blend,static_cast<int>(culling),sky,true);
        DrawBspAtomic(resources,batch,resources.bsp && staticUv);
    }
    if (observer) observer({SceneSubmissionStage::drawn, index, appearance.sort_distance.value_or(0.f)});
}

void DrawQueuedBatches(SceneResources& resources,std::size_t index,const DrawAppearance& appearance,
                       const std::function<void(const SceneSubmission&)>& observer,
                       float cutoff,SceneCulling culling,bool sky,bool grouped) {
    // A callback queued before these draws may have changed a live mesh.
    std::optional<ScopedSceneRasterState> fallback;
    if(grouped)for(const auto& batch:resources.draws[index]){
        if(!DefaultQueueMesh(batch.atomic.get(),batch.geometry.get(),0) ||
           batch.geometry->meshHeader->numMeshes!=1){fallback.emplace(false);break;}
    }
    DrawBatches(resources,index,appearance,observer,cutoff,culling,sky);
}
#ifdef __SWITCH__
void DrawIndexedBsp(SceneResources& resources,const BspQueueItem& item){
    DrawQueuedBatches(resources,item.index,item.appearance,{},item.cutoff,item.culling,false,true);
}
using BspSnapshot=StaticSceneQueue<SceneResources,BspQueueItem,DrawIndexedBsp>;
#endif

void DrawMergedBsp(SceneResources& resources,std::size_t index,const DrawAppearance& appearance,
                   Batch& batch,float alphaCutoff,SceneCulling culling,bool sky,
                   [[maybe_unused]] AtomicSubmission* immediate){
    auto color=Color(appearance.color.data());if(appearance.modulate_material==false)color={255,255,255,255};
    batch.material->color=color;
#ifdef __SWITCH__
    // This is the union packet prepared from the merged triangle list, not
    // the bounds of its first source draw.
    if(immediate && immediate->TrySubmitBsp(*batch.atomic,resources.staticLease,batch.geometry.get(),
        batch.hint,batch.packet,{color.red,color.green,color.blue,color.alpha},resources.lightmaps[index],
        resources.lightScale,alphaCutoff,0,static_cast<int>(culling)))return;
#endif
    ScopedAtomicLightmap light(resources.lightmaps[index],resources.lightScale,alphaCutoff,0,static_cast<int>(culling),sky,true);
    DrawBspAtomic(resources,batch,true);
}

class VulkanSceneRenderer final : public SceneRenderer, public SequenceMaterial {
public:
    explicit VulkanSceneRenderer(AtomicSubmission* submission=nullptr):submission_(submission) {}
    VulkanSceneRenderer(const VulkanSceneRenderer&) = default;
#ifdef __SWITCH__
    void PrepareFrames() override {
        if(!submission_ || !resources_)return;
        // A frame change must not drain the preceding present to stage a
        // new image. Reuse the same bounded, revision-aware scene cache;
        // images it declines still get the normal first-use upload.
        profile::Scope timing("vulkan.prewarm.sequence");
        for(const auto& texture:resources_->textures)submission_->PrimeStaticTexture(texture.get());
    }
#endif
    void SelectFrame(std::size_t index) override {
        auto* texture=resources_->textures.at(index).get();
        for(auto& node:resources_->native){
            if(!node.atomic)continue;
            auto* header=node.atomic->geometry->meshHeader;
            for(std::size_t i=0;i<node.drawIndices.size();++i){
                auto* material=header->getMeshes()[i].material;
                if(material && material->texture!=texture)material->setTexture(texture);
            }
        }
    }
    void Build(const Scene& scene) override {
        auto pending = std::make_shared<SceneResources>();
        pending->bsp = scene.bsp_source;
        for(float v:scene.saturation)if(!std::isfinite(v))throw std::invalid_argument("non-finite Vulkan lightmap saturation");
        if(!std::isfinite(scene.brightness))throw std::invalid_argument("non-finite Vulkan lightmap brightness");
        const float brightness=1.f+scene.brightness;
        pending->lightScale={scene.saturation[0]*brightness,scene.saturation[1]*brightness,scene.saturation[2]*brightness,brightness};
        pending->stats.source_draws = scene.draws.size();
        pending->stats.textures = scene.textures.size();
        if(!scene.dff_source)pending->draws.resize(scene.draws.size());
        pending->colors.reserve(scene.draws.size());
        pending->lightmaps.reserve(scene.draws.size());
        pending->worldDrawCenters.reserve(scene.draws.size());
#ifdef __SWITCH__
        if(scene.bsp_source && !scene.dff_source)
            for(const auto& vertex:scene.vertices)pending->backdropBounds.Include(vertex.position);
#endif
        for (const auto& draw : scene.draws) {
            if (draw.first > scene.vertices.size() || draw.count > scene.vertices.size() - draw.first ||
                draw.count % 3)
                throw std::invalid_argument("invalid Vulkan scene draw range");
            for (const auto index : {draw.diffuse, draw.lightmap})
                if (index < -1 || (index >= 0 && std::size_t(index) >= scene.textures.size()))
                    throw std::invalid_argument("invalid Vulkan scene texture reference");
        }
        const pal4::graphics::BspDiffuseUvUpload diffuseUv(scene,true);
        pending->stats.positive_uv_triangles=diffuseUv.PositiveTriangles();
        pending->stats.mixed_positive_uv_triangles=diffuseUv.MixedPositiveTriangles();
        pending->textures.reserve(scene.textures.size());
        for (const auto& texture : scene.textures) {
            pending->textures.push_back(CreateTexture(texture));
#ifdef PAL4_VULKAN_MATERIAL_STUDY
            if(auto* study=MaterialStudy::Current())
                study->Attach(texture,pending->textures.back().get(),
                    [](const portable::Texture& t){return CreateTexture(t).release();});
#endif
            pending->stats.alpha_textures += texture.alpha;
            pending->stats.trilinear_base_level_only_textures += texture.filter == TextureFilter::trilinear;
        }
        for (std::size_t index = 0; index < scene.draws.size(); ++index) {
            const auto& draw = scene.draws[index];
            const auto color = Color(draw.color);
            pending->colors.push_back(color);
            pending->lightmaps.push_back(draw.lightmap<0?nullptr:pending->textures[draw.lightmap].get());
            const auto first = scene.vertices.begin() + draw.first;
            const bool blendSource=(draw.diffuse >= 0 && scene.textures[draw.diffuse].alpha) ||
                std::any_of(first, first + draw.count, [](const Vertex& vertex) {return vertex.color[3] < 1.f;});
            pending->blendSources.push_back(blendSource);
            pending->alpha.push_back(color.alpha < 255 || blendSource);
            {
                std::array<float,3> center{};
                if(scene.atomic_centers.size()==scene.draws.size())center=scene.atomic_centers[index];
                else if(draw.count){
                    for(unsigned axis=0;axis<3;++axis){
                        float low=first->position[axis],high=low;
                        for(auto v=first+1;v!=first+draw.count;++v){
                            low=std::min(low,v->position[axis]);high=std::max(high,v->position[axis]);
                        }
                        center[axis]=low*.5f+high*.5f;
                    }
                }
                pending->worldDrawCenters.push_back(center);
            }
            pending->stats.triangles += draw.count / 3;
            pending->stats.lightmap_draws += draw.lightmap>=0;
            if (scene.dff_source) continue;
            constexpr std::uint32_t batchLimit = 65535;
            for (std::uint32_t offset = 0; offset < draw.count;) {
                const auto count = std::min(batchLimit, draw.count - offset);
                auto* texture = draw.diffuse < 0 ? nullptr : pending->textures[draw.diffuse].get();
                pending->draws[index].push_back(BuildBatch(scene, draw, offset, count, diffuseUv, texture));
                ++pending->stats.atomics;
                offset += count;
            }
            pending->stats.split_draws += draw.count > batchLimit;
        }
        std::vector<std::uint8_t> mergedClaims;
        // Merged runs duplicate the per-draw geometry needed for visibility changes.
        if(!LowMemoryMode() && scene.bsp_source && !scene.dff_source && ClaimBspDraws(*scene.bsp_source,scene.draws.size(),mergedClaims)){
            // Sector boundaries need not split a run. Keep source draw order
            // and check every draw's visibility and appearance at submission.
            pending->merged.resize(scene.draws.size());
            for(std::size_t first=0;first<scene.draws.size();){
                const auto& base=scene.draws[first];
                std::size_t next=first+1;
                std::uint32_t vertices=base.count;
                if(!mergedClaims[first] || !vertices || vertices%3 || pending->alpha[first] || vertices>65535){
                    first=next;continue;
                }
                for(;next<scene.draws.size();++next){
                    const auto& d=scene.draws[next];
                    if(!mergedClaims[next] || !d.count || d.count%3 || pending->alpha[next] ||
                       d.diffuse!=base.diffuse || d.lightmap!=base.lightmap ||
                       !std::equal(std::begin(d.color),std::end(d.color),std::begin(base.color)) ||
                       d.count>65535-vertices)break;
                    vertices+=d.count;
                }
                if(next>first+1){
                    auto run=std::make_unique<MergedBspRun>();
                    run->drawCount=next-first;
                    auto* texture=base.diffuse<0?nullptr:pending->textures[base.diffuse].get();
                    run->batch=BuildBatch(scene,base,0,vertices,diffuseUv,texture,
                        std::span<const Draw>(scene.draws).subspan(first,next-first));
                    pending->merged[first]=std::move(run);
                }
                first=next;
            }
        }
        if (scene.dff_source) {
            pending->shellFaces=EnvironmentShellFaces(scene,pending->alpha);
            BuildNativeDff(*pending, scene);
        }
        FinishBackgroundCull();cullResult_.clear();batchFrustum_.reset();cullCache_.clear();
#ifndef __SWITCH__
        cullCacheMatrices_.clear();
#endif
        resources_ = std::move(pending);
    }

    std::size_t BackgroundCullSize() const noexcept {return cullCache_.size();}
    bool BeginBackgroundCull(const DffValidatedFrustum& frustum, std::optional<DffCullWorker>& worker){
        if(cullCache_.size()<minimumCullBatch || !frustum.valid)return false;
#ifdef __SWITCH__
        if(snapshotBusy_ || batchWorker_ || !frustum.reorderSafe)return false;
        // For a stationary camera use the serial memo, never replay results
        // from a previous snapshot. Moving transforms still revalidate.
        cullResult_.clear();
        if(batchFrustum_ && SameDffFrustum(*batchFrustum_,frustum))return false;
#else
        // Reuse only while the projection and the immutable inputs match.
        // The owner still verifies each live transform before consuming it.
        if(batchFrustum_ && SameDffFrustum(*batchFrustum_,frustum) &&
           cullResult_.size()==cullCache_.size())return true;
        cullResult_.clear(); batchFrustum_.reset();
#endif
        try {
            if(!worker)worker.emplace();
            if(!worker->Submit(cullCache_,frustum))return false;
        }
        catch (...) { return false; }
        batchWorker_=&*worker;batchFrustum_=frustum;return true;
    }
    void FinishBackgroundCull() noexcept {
        if(!batchWorker_)return;
        try{profile::Scope wait("dff.batch.wait");cullResult_=batchWorker_->Wait();}catch(...){cullResult_.clear();}
        batchWorker_=nullptr;
    }
#ifndef __SWITCH__
    void RefreshCullCache(){
        profile::Scope timing("dff.batch.refresh");
        if(cullCache_.size()!=resources_->native.size()){
            cullCache_.resize(resources_->native.size());cullCacheMatrices_.resize(resources_->native.size());
        }
        for(std::size_t i=0;i<resources_->native.size();++i){
            const auto& node=resources_->native[i];auto& item=cullCache_[i];
            auto* frame=node.atomic?node.atomic->getFrame():nullptr;
            const auto* m=frame?frame->getLTM():nullptr;
            const auto& live=node.Live();
            if(!m || !node.bounds.valid || node.atomic->geometry!=node.boundedGeometry || !live.box.valid ||
               std::memcmp(&live.transform,m,sizeof(*m))!=0){item.eligible=false;continue;}
            if(!item.eligible || std::memcmp(&cullCacheMatrices_[i],m,sizeof(*m))!=0){
                item.box=live.box;item.matrix=node.boundsMatrix;cullCacheMatrices_[i]=*m;item.eligible=true;
            }
            item.hint=live.hint;
        }
    }
#endif
    void Render(std::span<const DrawAppearance> appearance, const SceneRenderOptions& options) override {
        RenderSelected(appearance,options,{});
    }
    void RenderSelected(std::span<const DrawAppearance> appearance,const SceneRenderOptions& options,
                        std::span<const std::uint8_t> visibleDraws, bool cullEnvironment = false) {
        const auto count = resources_->colors.size();
        if(!visibleDraws.empty() && visibleDraws.size()!=count)throw std::logic_error("BSP visibility count mismatch");
        // The authored sky shell is observed from inside. Keep both sides
        // visible in this pass, which never writes scene depth.
        const auto culling = options.sky ? SceneCulling::none : options.culling;
        if (!appearance.empty() && appearance.size() != count)
            throw std::invalid_argument("Vulkan scene appearance count differs from draw count");
        if (resources_->nativeClump) {
            // A world-layer traversal shares one active camera; queued work
            // explicitly obtains a fresh frustum when it actually executes.
            std::optional<std::array<double,3>> detailEye;
#ifndef __SWITCH__
            const auto frustum=cullEnvironment?CurrentDffFrustum():DffValidatedFrustum(std::array<DffFrustumPlane,6>{});
#endif
            const auto enabled=[](const char* name){const char* value=std::getenv(name);return value && value[0]=='1' && value[1]=='\0';};
            const bool workerEnabled=cullEnvironment && resources_->native.size()>=minimumCullBatch && BackgroundCullEnabled();
#ifndef __SWITCH__
            const auto& cullInput=cullCache_;
            const auto& cullMatrices=cullCacheMatrices_;
#endif
            const auto* driver=rw::engine?rw::engine->driver[rw::PLATFORM_VULKAN]:nullptr;
            const auto defaultPipeline=[driver](rw::Atomic* atomic){
                return atomic->renderCB==rw::Atomic::defaultRenderCB && atomic->getPipeline()==driver->defaultPipeline;
            };
            const bool synchronousState=cullEnvironment && !options.submission_observer &&
                (!options.atomic_appearance || options.atomic_appearance_read_only) && driver &&
#ifdef __SWITCH__
                NativeBinding::Validate(resources_->bindings,defaultPipeline);
#else
                std::all_of(resources_->native.begin(),resources_->native.end(),[&](const auto& node){
                    return !node.atomic || defaultPipeline(node.atomic);
                });
#endif
            const ScopedSceneRasterState rasterState(synchronousState);
#ifdef __SWITCH__
            StaticSceneRun submissionRun(synchronousState && !options.sky);
#endif
            const bool verifyBatch=enabled("PAL4_VULKAN_DFF_CULL_VERIFY");
            bool cullCacheDirty = cullCache_.size() != resources_->native.size();
#ifdef __SWITCH__
            const bool serialCache=synchronousState && !options.sky;
            // Snapshot by value: a nested queue flush must not replace the
            // frustum or generation being used by this traversal.
            const auto frustum=serialCache?resources_->frustumCache.Resolve(CurrentDffCameraKey()):
                (cullEnvironment?CurrentDffFrustum():DffValidatedFrustum(std::array<DffFrustumPlane,6>{}));
            const auto generation=serialCache?resources_->frustumCache.Generation():0;
            DffMergeProbe mergeProbe(profile::active && synchronousState && !options.sky);
            std::shared_ptr<DffSnapshot> queuedMeshes;
            ++resources_->foliage.pass;
            if(cullEnvironment && !options.sky){
                dffCullStats.foliagePairs+=resources_->foliage.lod.PairCount();
                dffCullStats.foliageBoundPairs+=resources_->foliage.bindings.size();
            }
            DffSnapshotAccess access(snapshotBusy_,workerEnabled && generation && !batchWorker_);
            bool publish=access.owns;
            if(publish && cullCacheDirty){
                try{cullCache_.resize(resources_->native.size());}
                catch(...){publish=false;}
            }
            // Consume each completed result at most once. A nested traversal
            // can refresh live LTMs but cannot publish while we own the batch.
            std::vector<DffCullBatchResult> results;
            if(publish)results.swap(cullResult_);
            const bool useResults=publish && results.size()==resources_->native.size() &&
                                  batchFrustum_ && SameDffFrustum(*batchFrustum_,frustum);
#else
            const bool useResults=workerEnabled && synchronousState && batchFrustum_ && SameDffFrustum(*batchFrustum_,frustum);
#endif
            const bool cullNodes=cullEnvironment && !options.sky && !options.submission_observer &&
                (!options.atomic_appearance || options.atomic_appearance_read_only);
            if(frustum.valid && cullNodes && resources_->native.size()>=512 &&
#ifndef __SWITCH__
               ReducedDetail() &&
#endif
               rw::engine && rw::engine->currentCamera && rw::engine->currentCamera->getFrame()){
                if(const auto* m=rw::engine->currentCamera->getFrame()->getLTM())
                    detailEye=std::array<double,3>{m->pos.x,m->pos.y,m->pos.z};
            }
            for (std::size_t atomic = 0; atomic < resources_->native.size(); ++atomic) {
                const auto& node = resources_->native[atomic];
#ifdef __SWITCH__
                const auto* entry=generation?&resources_->bindings[atomic]:nullptr;
                if(entry && atomic+8<resources_->bindings.size()){
                    if(auto* next=resources_->bindings[atomic+8].frame){
                        __builtin_prefetch(&next->ltm);
                        __builtin_prefetch(&next->root);
                        const auto& future=resources_->liveBounds[atomic+8];
                        __builtin_prefetch(&future.transform);
                        __builtin_prefetch(&future.hint);
                    }
                }
                if(!(entry?entry->atomic:node.atomic)){mergeProbe.Break();continue;}
#else
                if(!node.atomic)continue;
#endif
                if(cullNodes) {
                    ++dffCullStats.tested;
                    bool culled=false;
#ifdef __SWITCH__
                    if(entry){
                        if(!entry->frame)++dffCullStats.fallback;
                        else if(publish){
                            if(const auto* m=entry->frame->getLTM())
                                culled=resources_->liveBounds[atomic].OutsideSnapshot(*m,node.bounds,
                                    node.boundsMatrix,BoundsMatrix,frustum,generation,cullCache_[atomic],
                                    useResults?&results[atomic]:nullptr,verifyBatch,dffCullStats);
                        }
                        else culled=CachedDffCulled(node,resources_->liveBounds[atomic],*entry->frame,frustum,generation,
                                                    dffCullStats.cacheHits,dffCullStats.cacheMisses);
                    }else
#endif
                    if(!node.bounds.valid || node.atomic->geometry!=node.boundedGeometry || !node.atomic->getFrame() ||
                       !frustum.valid) ++dffCullStats.fallback;
                    else {
#ifdef __SWITCH__
                        culled=DffCulled(node,frustum);
#else
                        bool used=false;
                        if(useResults && atomic<cullResult_.size() && cullInput[atomic].eligible){
                            const auto* m=node.atomic->getFrame()->getLTM();
                            if(m && node.Live().hint==cullInput[atomic].hint && std::memcmp(&cullMatrices[atomic],m,sizeof(*m))==0){
                                auto result=cullResult_[atomic];used=true;++dffCullStats.batchUsed;
                                if(verifyBatch){const bool expected=DffCulled(node,frustum);const auto hint=node.Live().hint;++dffCullStats.batchVerified;
                                    if(expected!=result.culled || hint!=result.hint){++dffCullStats.batchMismatch;result={hint,expected};}}
                                node.Live().hint=result.hint;culled=result.culled;
                            }
                            if(!used)cullCacheDirty=true;
                        }
                        if(!used)culled=DffCulled(node,frustum);
#endif
                    }
                    if(culled){
                        ++dffCullStats.culled;
#ifdef __SWITCH__
                        mergeProbe.Break();
#endif
                        continue;
                    }
                }
#ifndef __SWITCH__
                if(detailEye && node.maskedDetail && RefreshBounds(node) &&
                   DistantDetail(node.Live().box,node.boundsMatrix,*detailEye)){
                    ++dffCullStats.culled;
                    continue;
                }
#endif
                const auto evaluated = options.atomic_appearance ? options.atomic_appearance(atomic)
                                                                : std::span<const DrawAppearance>{};
                if (options.atomic_appearance && evaluated.size() != count)
                    throw std::logic_error("Vulkan DFF Atomic callback returned invalid appearance count");
#ifdef __SWITCH__
                // Still execute every distance callback in traversal order for
                // plugin and shared-material side effects. Most rejected props
                // have just one draw; avoid the cold per-node mesh allocation.
                if(entry && entry->onlyDraw<evaluated.size() && !evaluated[entry->onlyDraw].visible){
                    mergeProbe.Break();
                    continue;
                }
                // Run original appearance callbacks first. Restrict the last
                // LOD to small static cutouts; never drop an entire clump.
                if(node.distantCard){
                    node.cardHidden=detailEye && entry && RefreshBounds(node) &&
                        DistantDetail(node.Live().box,node.boundsMatrix,*detailEye,node.cardHidden);
                    if(node.cardHidden){
                        ++dffCullStats.culled;
                        mergeProbe.Break();
                        continue;
                    }
                }
#endif
                for (std::size_t mesh = 0; mesh < node.drawIndices.size(); ++mesh) {
                    const auto index = node.drawIndices[mesh];
                    if(!evaluated.empty() && !evaluated[index].visible){
#ifdef __SWITCH__
                        mergeProbe.Break();
#endif
                        continue;
                    }
                    DrawAppearance current=appearance.empty()?resources_->DefaultAppearance(index):appearance[index];
                    if (!evaluated.empty()) {
                        current.visible = evaluated[index].visible;
                        current.color = evaluated[index].color;
                        current.modulate_material = evaluated[index].modulate_material;
                    }
                    if(current.visible)ResolveWorldAlphaDistance(index,current,options);
                    auto meshCulling=culling;
                    if(culling==SceneCulling::clockwise && !resources_->shellFaces.empty()){
                        const auto faces=resources_->shellFaces[index];
                        // Never blend the back wall a second time during a fade.
                        if(faces==ShellFaces::both && current.color[3]>=1.f)
                            meshCulling=SceneCulling::none;
                        else if(faces!=ShellFaces::layer)
                            meshCulling=SceneCulling::counter_clockwise;
                    }
#ifdef __SWITCH__
                    mergeProbe.Observe(node,mesh,current,resources_->lightmaps[index],resources_->alpha[index],
                                       resources_->blendSources[index],options.alpha_cutoff,meshCulling);
#endif
#ifdef PAL4_VULKAN_STATIC_CACHE
                    if(current.visible && !(options.alpha_queue && (resources_->alpha[index] || current.color[3]<1.f) && current.sort_distance)) {
                        // The checked synchronous range keeps the same camera
                        // and transforms. External callbacks still recheck.
                        if(!cullEnvironment || options.sky || synchronousState || !DffCulled(node)) {
                            if(cullEnvironment && !options.sky)++dffCullStats.immediateSubmissions;
                            RenderNativeMesh(node,mesh,current,resources_->lightmaps[index],resources_->lightScale,options.alpha_cutoff,
                                resources_->blendSources[index] || current.color[3]<1.f,meshCulling,options.sky,resources_->staticLease);
                            if(options.submission_observer)
                                options.submission_observer({SceneSubmissionStage::drawn,atomic,current.sort_distance.value_or(0.f)});
                        }
                        continue;
                    }
#endif
                    if (current.visible)
                        SubmitNativeMesh(index,atomic,mesh,current,options,meshCulling,cullEnvironment,synchronousState
#ifdef __SWITCH__
                            ,generation!=0,queuedMeshes
#endif
                            );
                }
            }
#ifndef __SWITCH__
            if(workerEnabled && !options.sky && !batchWorker_ && cullCacheDirty){
                cullResult_.clear();batchFrustum_.reset();
                RefreshCullCache();
            }
#endif
            return;
        }
        // BSP sector winding is opposite to the geometry stream winding used
        // by our Atomic upload. Preserve one-sided rasterization while mapping
        // the original world cull state to the Vulkan pipeline convention.
        auto worldCulling=culling;
        if(resources_->bsp){
            if(worldCulling==SceneCulling::clockwise)worldCulling=SceneCulling::counter_clockwise;
            else if(worldCulling==SceneCulling::counter_clockwise)worldCulling=SceneCulling::clockwise;
        }
        // Arbitrary observers/appearance callbacks or deferred transparent work
        // may issue unrelated commands, so cache only a synchronous BSP range.
        const bool opaqueDrawsSynchronous=!options.alpha_queue || options.world_alpha_sort_eye.has_value();
        const bool synchronousBsp=resources_->bsp && !options.submission_observer &&
            !options.atomic_appearance && opaqueDrawsSynchronous;
        ScopedSceneRasterState rasterState(synchronousBsp);
        auto* immediate=synchronousBsp && !options.sky?submission_:nullptr;
#ifdef __SWITCH__
        StaticSceneRun submissionRun(synchronousBsp && !options.sky);
        std::shared_ptr<BspSnapshot> queuedBsp;
#endif
        for (std::size_t index = 0; index < count; ++index) {
#ifdef __SWITCH__
            // Only touch storage owned by the world. Neither the following
            // material nor its frame is assumed unchanged by this hint.
            // Pull the vector's first cache line before following its
            // pointers below. Do not dereference a future RW texture.
            const auto ahead=index+6;
            if(immediate && ahead<count && !visibleDraws.empty() && visibleDraws[ahead] &&
               !resources_->alpha[ahead] && !resources_->draws[ahead].empty()){
                const auto& future=resources_->draws[ahead].front();
                __builtin_prefetch(&future);
                __builtin_prefetch(&future.material);
                __builtin_prefetch(&future.atomic);
            }
            const auto nextDraw=index+3;
            if(synchronousBsp && submission_ && nextDraw<count && !visibleDraws.empty() &&
               visibleDraws[nextDraw] && !resources_->alpha[nextDraw] &&
               !resources_->draws[nextDraw].empty() && StaticSceneRun::PreparedFor(submission_)){
                const auto& batch=resources_->draws[nextDraw].front();
                __builtin_prefetch(batch.atomic.get());
                __builtin_prefetch(&batch.atomic->renderCB);
                __builtin_prefetch(batch.material.get());
                __builtin_prefetch(&batch.geometry->meshHeader);
                __builtin_prefetch(&batch.frame->ltm);
                __builtin_prefetch(&batch.frame->root);
                submission_->PrefetchStaticMesh(batch.geometry.get(),batch.hint);
            }
            // The first two stages brought in the material and geometry.
            // Hint the last pointer hop, without reading the texture or
            // relying on its identity, sampler, revision or current pixels.
            const auto closeDraw=index+1;
            if(immediate && closeDraw<count && !visibleDraws.empty() && visibleDraws[closeDraw] &&
               !resources_->alpha[closeDraw] && !resources_->draws[closeDraw].empty()){
                const auto& batch=resources_->draws[closeDraw].front();
                __builtin_prefetch(batch.geometry->meshHeader);
                __builtin_prefetch(batch.material->texture);
                __builtin_prefetch(resources_->lightmaps[closeDraw]);
            }
#endif
            if ((!visibleDraws.empty() && !visibleDraws[index]) || resources_->draws[index].empty()) continue;
            DrawAppearance current=appearance.empty()?resources_->DefaultAppearance(index):appearance[index];
            if (options.atomic_appearance) {
                const auto override = options.atomic_appearance(index);
                if (override.size() != 1)
                    throw std::logic_error("Vulkan scene Atomic callback must provide one material");
                current.visible = override.front().visible;
                current.color = override.front().color;
                current.modulate_material = override.front().modulate_material;
            }
            if (!current.visible) continue;
            if(!options.submission_observer && !options.atomic_appearance && opaqueDrawsSynchronous &&
               index<resources_->merged.size() && resources_->merged[index] && current.color[3]>=1.f &&
               current.uv[0]==kIdentityUv && current.uv[1]==kIdentityUv){
                auto& run=*resources_->merged[index];bool eligible=true;
                for(std::size_t j=1;j<run.drawCount;++j){const auto next=index+j;
                    if((!visibleDraws.empty()&&!visibleDraws[next]) || (!appearance.empty() &&
                       (!appearance[next].visible || appearance[next].color!=current.color ||
                        appearance[next].uv!=current.uv || appearance[next].modulate_material!=current.modulate_material))){eligible=false;break;}}
                if(eligible){DrawMergedBsp(*resources_,index,current,run.batch,options.alpha_cutoff,worldCulling,options.sky,immediate);
                    if(bspCullStats.active){++bspCullStats.mergedRuns;bspCullStats.drawsEliminated+=run.drawCount-1;++bspCullStats.immediateSubmissions;}
                    index+=run.drawCount-1;continue;}
            }
            ResolveWorldAlphaDistance(index,current,options);
            if (options.alpha_queue && (resources_->alpha[index] || current.color[3] < 1.f) && current.sort_distance) {
                if(bspCullStats.active && resources_->bsp)++bspCullStats.queuedSubmissions;
                if (options.submission_observer)
                    options.submission_observer({SceneSubmissionStage::queued, index, *current.sort_distance});
                const bool grouped=resources_->bsp && !options.sky && !options.submission_observer &&
                    !options.atomic_appearance && StaticQueueAppearance(current);
#ifdef __SWITCH__
                if(grouped){
                    BspSnapshot::Append(queuedBsp,resources_,std::min<std::size_t>(count,256),
                        *options.alpha_queue,DrawEnvironmentRun,*current.sort_distance,
                        {index,current,options.alpha_cutoff,worldCulling});
                    continue;
                }
#endif
                options.alpha_queue->Enqueue(*current.sort_distance,
                    [resources = resources_, index, current, observer = options.submission_observer, cutoff = options.alpha_cutoff,culling = worldCulling,sky = options.sky,grouped] {
                        DrawQueuedBatches(*resources,index,current,observer,cutoff,culling,sky,grouped);
                    },grouped?DrawEnvironmentRun:nullptr);
            } else {
                if(bspCullStats.active && resources_->bsp)bspCullStats.immediateSubmissions+=resources_->draws[index].size();
                DrawBatches(*resources_, index, current, options.submission_observer,options.alpha_cutoff,worldCulling,options.sky,immediate);
            }
        }
    }

    bool ReducedDetail()const noexcept{return submission_ && submission_->ReduceDistantDetail();}
#ifdef __SWITCH__
    AtomicSubmission* Submission()const noexcept{return submission_;}
    bool CanPrecedeBackdrop(const SceneRenderOptions& options) const {
        // With a sort eye ResolveWorldAlphaDistance queues even untagged
        // alpha draws. Only unblended, depth-writing BSP batches remain.
        return resources_->bsp && submission_ && !options.sky && !options.atomic_appearance &&
            !options.submission_observer && options.alpha_queue && options.world_alpha_sort_eye &&
            submission_->InFrontOfSky(resources_->backdropBounds);
    }
    void PrimeBsp(){
        if(!submission_ || !resources_->bsp)return;
        BspCoverageBuilder coverage;
        const auto prime=[&](Batch& batch,std::size_t index){
            batch.packet.ready=false;
            auto* atomic=batch.atomic.get();if(!atomic || !batch.geometry || !batch.geometry->meshHeader ||
                atomic->renderCB!=rw::Atomic::defaultRenderCB || !rw::engine || !rw::engine->driver[rw::PLATFORM_VULKAN] ||
                atomic->getPipeline()!=rw::engine->driver[rw::PLATFORM_VULKAN]->defaultPipeline || rw::Skin::get(batch.geometry.get()) ||
                !IdentityUvBitsSafe(batch.BaseUv(0)) ||
                !IdentityUvBitsSafe(batch.BaseUv(1)))return;
            const auto* meshes=batch.geometry->meshHeader->getMeshes();
            for(unsigned i=0;i<batch.geometry->meshHeader->numMeshes;++i)
                if(!meshes[i].material || rw::MatFX::getEffects(meshes[i].material)!=rw::MatFX::NOTHING)return;
            (void)submission_->PrimeStaticMesh(*atomic,batch.geometry.get(),resources_->staticLease,
                                                {},nullptr,resources_->lightmaps[index],&coverage,&batch.packet);
        };
        for(std::size_t i=0;i<resources_->draws.size();++i)for(auto& batch:resources_->draws[i])prime(batch,i);
        for(std::size_t i=0;i<resources_->merged.size();++i)
            if(auto& merged=resources_->merged[i])prime(merged->batch,i);
    }
    void PrimeDff(){
        if(!submission_ || !resources_->nativeClump || !rw::engine || !rw::engine->driver[rw::PLATFORM_VULKAN])return;
        for(auto& node:resources_->native){
            auto* atomic=node.atomic;
            if(node.ambientOnly || !atomic || !atomic->geometry || atomic->geometry!=node.boundedGeometry || !node.bounds.valid ||
               !node.identityUvSafe || !node.identityLightUvSafe || !atomic->geometry->meshHeader ||
               atomic->renderCB!=rw::Atomic::defaultRenderCB || rw::Skin::get(atomic->geometry) ||
               atomic->getPipeline()!=rw::engine->driver[rw::PLATFORM_VULKAN]->defaultPipeline)continue;
            auto* header=atomic->geometry->meshHeader;auto* meshes=header->getMeshes();
            bool eligible=true;
            for(unsigned i=0;i<header->numMeshes;++i)
                if(!meshes[i].material || rw::MatFX::getEffects(meshes[i].material)!=rw::MatFX::NOTHING){eligible=false;break;}
            if(!eligible)continue;
            // Convert source geometry once; each slice retains its original
            // BinMesh indices, and the submission copies only that range.
            const auto base=CopyStaticAtomic(*atomic);
            for(std::size_t i=0;i<node.cacheKeys.size();++i)
                if(meshes[i].numIndices)(void)submission_->PrimeStaticMesh(*atomic,node.cacheKeys[i].get(),resources_->staticLease,i,&base);
        }
    }
#endif

    const SceneRenderStats& stats() const override { return resources_->stats; }
    std::shared_ptr<const ClumpDistanceSource> DistanceSource() const override { return resources_->distance; }
    std::shared_ptr<const BspWorldSource> BspSource() const { return resources_->bsp; }

private:
    // Native clip meshes and BSP share the environment queue. Even when no UV
    // animation supplies a sort key, leaf edges must blend after opaque actors.
    void ResolveWorldAlphaDistance(std::size_t index,DrawAppearance& current,
                                   const SceneRenderOptions& options) const {
        if(!options.alpha_queue || !options.world_alpha_sort_eye || current.sort_distance ||
           !(resources_->alpha[index] || current.color[3]<1.f))return;
        const auto& center=resources_->worldDrawCenters[index];
        const auto& eye=*options.world_alpha_sort_eye;
        current.sort_distance=OriginalGeometryQueueDistance(center.data(),eye.data());
    }
    void SubmitNativeMesh(std::size_t index, std::size_t atomic, std::size_t mesh, const DrawAppearance& appearance,
                          const SceneRenderOptions& options, SceneCulling culling, bool cullEnvironment, bool synchronousState
#ifdef __SWITCH__
                          ,bool serialCache,std::shared_ptr<DffSnapshot>& queuedMeshes
#endif
                          ) {
        const auto distance = appearance.sort_distance.value_or(0.f);
        const bool deferred=options.alpha_queue && (resources_->alpha[index] || appearance.color[3]<1.f) && appearance.sort_distance;
        const bool canGroup=deferred && synchronousState && !options.sky;
#ifdef __SWITCH__
        if(canGroup && !options.submission_observer && NativeDffItem::CanPack(appearance)){
            ++dffCullStats.queuedSubmissions;
            DffSnapshot::Append(queuedMeshes,resources_,std::min<std::size_t>(resources_->native.size(),1024),
                                *options.alpha_queue,DrawEnvironmentRun,distance,
                                {atomic,mesh,resources_->foliage.pass,appearance.color,options.alpha_cutoff,
                                 culling,appearance.modulate_material,serialCache});
            return;
        }
#endif
        // Observers and non-identity UVs retain the full owning callback.
        const bool grouped=canGroup && StaticQueueAppearance(appearance);
        auto draw = [resources=resources_,atomic,mesh,appearance,cutoff=options.alpha_cutoff,culling,
#ifdef __SWITCH__
                     foliagePass=resources_->foliage.pass,serialCache,
#endif
                     sky=options.sky,cullEnvironment,grouped,observer=options.submission_observer,distance] {
            if(!DrawQueuedNativeMesh(*resources,atomic,mesh,appearance,cutoff,culling,sky,cullEnvironment,grouped
#ifdef __SWITCH__
                                     ,foliagePass,serialCache
#endif
                                     ))return;
            if (observer) observer({SceneSubmissionStage::drawn, atomic, distance});
        };
        if (deferred) {
            if(cullEnvironment && !options.sky)++dffCullStats.queuedSubmissions;
            if (options.submission_observer) options.submission_observer({SceneSubmissionStage::queued, atomic, distance});
            options.alpha_queue->Enqueue(distance,std::move(draw),grouped?DrawEnvironmentRun:nullptr);
        } else {
            if(cullEnvironment && !options.sky)++dffCullStats.immediateSubmissions;
            draw();
        }
    }
    AtomicSubmission* submission_{};
    std::shared_ptr<SceneResources> resources_ = std::make_shared<SceneResources>();
    std::vector<DffCullBatchItem> cullCache_;
#ifdef __SWITCH__
    bool snapshotBusy_{};
#else
    std::vector<rw::Matrix> cullCacheMatrices_;
#endif
    std::vector<DffCullBatchResult> cullResult_;std::optional<DffValidatedFrustum> batchFrustum_;DffCullWorker* batchWorker_{};
};

class VulkanSceneWorldRenderer final : public SceneWorldRenderer {
public:
#ifdef PAL4_VULKAN_LANDSCAPE
    explicit VulkanSceneWorldRenderer(std::unique_ptr<landscape::Renderer> scene)
        : order_(WorldRenderOrder::front_to_back), landscape_(std::move(scene)) {}
    std::span<const landscape::View> LandscapeViews() const {
        return landscape_ ? landscape_->views() : std::span<const landscape::View>{};
    }
    void PrepareLandscape(landscape::FrameOptions options) {
        if (!landscape_) throw std::logic_error("expected a landscape world");
        landscape_->Prepare(options);
    }
#endif
    VulkanSceneWorldRenderer(SceneRenderer& world, std::span<SceneRenderer* const> layers,WorldRenderOrder order):order_(order) {
        auto* main = dynamic_cast<VulkanSceneRenderer*>(&world);
        if (!main || !main->BspSource())
            throw std::invalid_argument("Vulkan scene world requires an original BSP");
        world_ = std::make_unique<VulkanSceneRenderer>(*main);
#ifdef PAL4_VULKAN_WORLD_CULL
        const auto source=world_->BspSource();
        // Only indexed, disjoint sector ranges can be masked without changing
        // draw ownership. Unknown synthetic fixtures retain the full path.
        std::vector<std::uint8_t> claimed;
        const bool usable=ClaimBspDraws(*source,world_->stats().source_draws,claimed);
        if(usable){try{tree_=std::make_unique<pal4::graphics::SectorTree>(*source);claimed_=std::move(claimed);}catch(const std::exception&){tree_.reset();}}
#endif
        for (auto* layer : layers) {
            auto* environment = dynamic_cast<VulkanSceneRenderer*>(layer);
            if (!environment || !environment->stats().native_dff)
                throw std::invalid_argument("Vulkan scene world requires original environment DFFs");
            layers_.push_back(std::make_unique<VulkanSceneRenderer>(*environment));
        }
#ifdef __SWITCH__
        if(auto* submission=world_->Submission()){
            using Clock=std::chrono::steady_clock;
            ResetVulkanStaticPreparationStats();
            const auto first=Clock::now();
            {profile::Scope timing("vulkan.prewarm.wait");submission->BeginStaticPreparation();}
            const auto afterWait=Clock::now();
            {profile::Scope timing("vulkan.prewarm.bsp");world_->PrimeBsp();}
            const auto afterBsp=Clock::now();
            {profile::Scope timing("vulkan.prewarm.dff");for(auto& layer:layers_)layer->PrimeDff();}
            const auto afterDff=Clock::now();
            const auto ms=[](auto from,auto to){return std::chrono::duration<double,std::milli>(to-from).count();};
            SetVulkanStaticPreparationStages(ms(first,afterWait),ms(afterWait,afterBsp),ms(afterBsp,afterDff));
        }
#endif
    }

    std::vector<SceneWorldActorHandle> AttachActors(std::span<ActorRenderer* const> actors) override {
        auto pending = actors_;
        std::vector<SceneWorldActorHandle> result;
        for (auto* actor : actors) {
            if (!actor || std::any_of(pending.begin(), pending.end(), [actor](const auto& entry) {return entry.second == actor;}))
                throw std::invalid_argument("Vulkan scene world received a null or attached actor");
            static std::atomic<std::uint64_t> next{1};
            auto handle = next.load(std::memory_order_relaxed);
            do {
                if (handle == std::numeric_limits<std::uint64_t>::max())
                    throw std::overflow_error("Vulkan scene world exhausted actor handles");
            } while (!next.compare_exchange_weak(handle, handle + 1, std::memory_order_relaxed));
            result.push_back({handle});
            pending.emplace(handle, actor);
        }
        actors_.swap(pending);
        return result;
    }

    void DetachActors(std::span<const SceneWorldActorHandle> handles) override {
        auto pending = actors_;
        for (const auto handle : handles)
            if (pending.erase(handle.value) != 1)
                throw std::invalid_argument("Vulkan scene world received a detached actor handle");
        actors_.swap(pending);
    }

    SceneWorldActorHandle ActorHandle(const ActorRenderer& actor) const override {
        for (const auto& [id, member] : actors_)
            if (member == &actor) return {id};
        return {};
    }

    void Synchronize() override {}

    void QueryShadowGround(const ShadowProjectionBox& box, const ShadowProjectionVisitor& visit) const override {
        if (!visit) throw std::invalid_argument("Vulkan world shadow visitor is missing");
        if (!world_) throw std::logic_error("a landscape has no original BSP shadow query");
        const auto source = world_->BspSource();
        rw_collision::ForAllWorldBoxIntersections(*source, box.minimum, box.maximum,
            [&](const rw_collision::WorldBoxHit& hit) {
                visit({hit.normal, {*hit.vertices[0], *hit.vertices[1], *hit.vertices[2]}});
                return true;
            });
    }

    std::vector<SceneWorldAssociation> Associations() const override {
        throw std::logic_error("Vulkan BSP sector associations are unavailable");
    }

    void Render(std::span<const DrawAppearance> worldAppearance, const SceneRenderOptions& worldOptions,
                std::span<const SceneWorldLayer> layers, std::span<const SceneWorldActor> actors) override {
        RenderWithBackdrop(worldAppearance,worldOptions,layers,actors,{});
    }
    void RenderWithBackdrop(std::span<const DrawAppearance> worldAppearance,const SceneRenderOptions& worldOptions,
                std::span<const SceneWorldLayer> layers,std::span<const SceneWorldActor> actors,
                const std::function<void()>& backdrop) override {
        if (layers.size() != layers_.size() || actors.size() != actors_.size())
            throw std::invalid_argument("Vulkan scene world received incomplete layer or actor inputs");
        std::map<std::uint64_t, const SceneWorldActor*> views;
        for (const auto& actor : actors)
            if (!actors_.contains(actor.handle.value) || !views.emplace(actor.handle.value, &actor).second)
                throw std::invalid_argument("Vulkan scene world received a foreign or duplicate actor handle");
        bspCullStats={};
        dffCullStats={};
        dffMergeStats={};
        const std::function<void()>* afterBsp=nullptr;
        if(backdrop){
#ifdef __SWITCH__
            if(world_ && world_->CanPrecedeBackdrop(worldOptions))afterBsp=&backdrop;
            else
#endif
                backdrop();
        }
#ifdef PAL4_VULKAN_LANDSCAPE
        if (landscape_) landscape_->Render();
        else
#endif
        RenderOriginalEnvironment(worldAppearance,worldOptions,layers,afterBsp);
        for (const auto& [id, actor] : actors_) {
            const auto& view = *views.at(id);
            if (view.visible) actor->Render(view.appearance, view.options);
        }
    }

private:
    void RenderOriginalEnvironment(std::span<const DrawAppearance> worldAppearance,
        const SceneRenderOptions& worldOptions, std::span<const SceneWorldLayer> layers,
        const std::function<void()>* afterBsp) {
        VulkanSceneRenderer* background=nullptr;
#ifdef __SWITCH__
        // One worker per world: reentry cannot submit a second layer between
        // completion and collection of the outer layer's batch.
        DffSnapshotAccess owner(cullActive_);
        const bool allowWorker=owner.owns && BackgroundCullEnabled();
#else
        const bool allowWorker=BackgroundCullEnabled();
#endif
        if(allowWorker){
            std::size_t largest=0;
            for(std::size_t i=0;i<layers.size();++i){const auto& o=layers[i].options;
                if(o.sky || o.submission_observer || (o.atomic_appearance && !o.atomic_appearance_read_only))continue;
                const auto size=layers_[i]->BackgroundCullSize();if(size>largest){largest=size;background=layers_[i].get();}}
            if(background && !background->BeginBackgroundCull(CurrentDffFrustum(),cullWorker_))background=nullptr;
        }
        // BSP rendering can throw; never leave a borrowed snapshot in flight.
        struct FinishBatch {VulkanSceneRenderer* layer;~FinishBatch(){if(layer)layer->FinishBackgroundCull();}} finishBatch{background};
        {profile::Scope worldTiming("vulkan.world.bsp");
#ifdef PAL4_VULKAN_WORLD_CULL
        if(tree_ && rw::engine && rw::engine->currentCamera && rw::engine->currentCamera->getFrame()){
            const auto source=world_->BspSource();
            const auto& camera=*rw::engine->currentCamera;
            BspVisibilityKey key{};std::size_t keyIndex=0;
            const auto add=[&](float value){key[keyIndex++]=std::bit_cast<std::uint32_t>(value);};
            const auto& eye=camera.getFrame()->getLTM()->pos;
            add(eye.x);add(eye.y);add(eye.z);
            const auto& box=camera.frustumBoundBox;
            add(box.inf.x);add(box.inf.y);add(box.inf.z);add(box.sup.x);add(box.sup.y);add(box.sup.z);
            for(const auto& entry:camera.frustumPlanes){const auto& p=entry.plane;add(p.normal.x);add(p.normal.y);add(p.normal.z);add(p.distance);}
            const auto& selected=visibilityCache_.Resolve(key,*source,claimed_,[&]{profile::Scope timing("vulkan.world.sectors");return tree_->Visible(camera,order_);});
            bspCullStats={source->sectors.size(),visibilityCache_.VisibleCount(),selected.size(),
                static_cast<std::size_t>(std::count(selected.begin(),selected.end(),std::uint8_t{1})),0,0,true};
            world_->RenderSelected(worldAppearance,worldOptions,selected);
        }else
#endif
            world_->Render(worldAppearance, worldOptions);
        }
        if(afterBsp)(*afterBsp)();
        if(background){background->FinishBackgroundCull();finishBatch.layer=nullptr;}
        {profile::Scope layerTiming("vulkan.world.layers");
        for (std::size_t index = 0; index < layers.size(); ++index)
#ifdef PAL4_VULKAN_WORLD_CULL
            layers_[index]->RenderSelected(layers[index].appearance, layers[index].options, {}, true);
#else
            layers_[index]->RenderSelected(layers[index].appearance,layers[index].options,{},world_->ReducedDetail());
#endif
        }
    }

    WorldRenderOrder order_;
#ifdef PAL4_VULKAN_LANDSCAPE
    std::unique_ptr<landscape::Renderer> landscape_;
#endif
#ifdef PAL4_VULKAN_WORLD_CULL
    std::unique_ptr<pal4::graphics::SectorTree> tree_;
    std::vector<std::uint8_t> claimed_;
    BspVisibilityCache visibilityCache_;
#endif
    std::unique_ptr<VulkanSceneRenderer> world_;
    std::vector<std::unique_ptr<VulkanSceneRenderer>> layers_;
    // One lazy worker per world. Join it before releasing borrowed layers or
    // handing a Switch NRO back to its loader.
#ifdef __SWITCH__
    bool cullActive_{};
#endif
    std::optional<DffCullWorker> cullWorker_;
    std::map<std::uint64_t, ActorRenderer*> actors_;
};
}

VulkanDffMergeStats LastVulkanDffMergeStats() noexcept{return dffMergeStats;}
#ifdef PAL4_VULKAN_LANDSCAPE
std::unique_ptr<portable::SceneWorldRenderer> landscape::CreateWorld(
    Host& host,portable::RenderDevice& device,const std::filesystem::path& path) {
    return std::make_unique<VulkanSceneWorldRenderer>(std::make_unique<Renderer>(host,device,path));
}
std::span<const landscape::View> landscape::Views(const portable::SceneWorldRenderer& world) {
    return dynamic_cast<const VulkanSceneWorldRenderer&>(world).LandscapeViews();
}
void landscape::Prepare(portable::SceneWorldRenderer& world, FrameOptions options) {
    dynamic_cast<VulkanSceneWorldRenderer&>(world).PrepareLandscape(options);
}
#endif
VulkanBspCullStats LastVulkanBspCullStats() noexcept{return bspCullStats;}
VulkanDffCullStats LastVulkanDffCullStats() noexcept{return dffCullStats;}
std::unique_ptr<portable::SceneRenderer> CreateVulkanSceneRenderer(AtomicSubmission* submission) {
    return std::make_unique<VulkanSceneRenderer>(submission);
}

std::unique_ptr<portable::SceneWorldRenderer> CreateVulkanSceneWorldRenderer(
    portable::SceneRenderer& world, std::span<portable::SceneRenderer* const> layers,
    portable::WorldRenderOrder order) {
    return std::make_unique<VulkanSceneWorldRenderer>(world, layers, order);
}
}
