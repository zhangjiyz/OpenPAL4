#include "native_actor_resource.h"
#include "texture_resource.h"
#include "core/characters/actor_dff_source.h"
#include "core/resources/dff_collision.h"
#include "core/compat/rw_math_compat.h"
#include "geometry_alpha.h"
#include "atomic_frustum.h"
#include "render/librw/actor_geometry_refinement.h"
#if defined(RW_GL3)
#include "render/librw/scene_material_lighting.h"
#elif defined(RW_VULKAN)
#include "render/vulkan/atomic_ambient.h"
#endif
#include <rw.h>
#include "skin_uv_scope.h"
#include "actor_state_codec.h"
#include "actor_bounds.h"
#include "core/characters/actor_animation_binding.h"
#include "core/objects/base_object_weapon.h"
#include "core/compat/rw_plugin_8451.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <functional>
#include <limits>
#include <set>
#include <stdexcept>

namespace pal4::graphics {
#ifndef PAL4_NATIVE_ACTOR_SKIN_BATCH_EMPTY
#define PAL4_NATIVE_ACTOR_SKIN_BATCH_EMPTY 0
#endif
#ifndef PAL4_NATIVE_ACTOR_SKIN_TRACE
#define PAL4_NATIVE_ACTOR_SKIN_TRACE 0
#endif
namespace {
void Check(bool value,const std::string& error){if(!value)throw std::runtime_error(error);}
template<class T>struct Destroy {void operator()(T* p)const{if(p)p->destroy();}};
template<class T>using Owner=std::unique_ptr<T,Destroy<T>>;

#if defined(RW_GL3)
// Use stock skin lighting at the actual draw (including deferred alpha) so
// every normal follows its original bones, weights and current animation.
class ActorMaterialLights {
public:
    explicit ActorMaterialLights(rw::Geometry& geometry):geometry_(geometry),flags_(geometry.flags){
        const auto* settings=ScopedSceneMaterialLighting::Current();
        if(!settings||!settings->light_actors||!(flags_&rw::Geometry::NORMALS))return;
        settings_=settings;
        world_=static_cast<rw::World*>(rw::engine->currentWorld);
        Check(world_!=nullptr,"actor material lighting requires a live world");
        const auto& d=settings->direction;const auto len=std::hypot(d[0],d[1],d[2]);
        const auto validLevel=[](float value){return std::isfinite(value)&&value>=0;};
        Check(std::isfinite(len)&&len>0&&validLevel(settings->actor_ambient)&&validLevel(settings->actor_key)&&
              std::isfinite(settings->actor_wetness)&&settings->actor_wetness>=0&&settings->actor_wetness<=1.f&&
              (!settings->actor_skin||(validLevel(settings->actor_skin_ambient)&&validLevel(settings->actor_skin_key))),
              "invalid actor material lighting");
        for(const auto& color:{settings->ambient_color,settings->key_color})
            for(float value:color)Check(validLevel(value),"invalid actor lighting color");
        ambient_.reset(rw::Light::create(rw::Light::AMBIENT));key_.reset(rw::Light::create(rw::Light::DIRECTIONAL));
        frame_.reset(rw::Frame::create());
        Check(ambient_&&key_&&frame_,"actor material lights allocation failed");
        for(auto* list:{&world_->globalLights,&world_->localLights}){
            FORLIST(link,*list){auto* light=rw::Light::fromWorld(link);
                if(light->getFlags()&rw::Light::LIGHTATOMICS)old_.emplace_back(rw::Light::fromWorld(link),light->getFlags());}
        }
        // RenderWare stores light travel direction, opposite the public vector.
        rw::Matrix model{};model.setIdentity();model.flags=0;
        model.at={-d[0]/len,-d[1]/len,-d[2]/len};frame_->transform(&model,rw::COMBINEREPLACE);
        key_->setFrame(frame_.get());
        ambient_->setFlags(rw::Light::LIGHTATOMICS);key_->setFlags(rw::Light::LIGHTATOMICS);
        SetLevels(false);
        for(const auto& [light,flags]:old_)light->setFlags(flags&~rw::Light::LIGHTATOMICS);
        world_->addLight(ambient_.get());world_->addLight(key_.get());geometry_.flags|=rw::Geometry::LIGHT;
        if(settings->stats)++settings->stats->actors;
    }
    ActorMaterialLights(const ActorMaterialLights&)=delete;
    ActorMaterialLights& operator=(const ActorMaterialLights&)=delete;
    bool UsesMaterialLighting()const noexcept{return settings_&&(settings_->actor_skin||settings_->actor_wetness>.001f);}
    void Draw(rw::Atomic* atomic,rw::gl3::InstanceDataHeader* header)const{
        if(settings_&&!ScopedSceneShadowDepth::Current()){
            const auto& map=settings_->directional_shadow;
            const bool shadow=settings_->actor_receive_shadows&&map.texture&&map.strength>0&&
                map.texel_size[0]>0&&map.texel_size[1]>0;
            std::optional<rw::gl3::SkinWetMaterial> wet;
            if(settings_->actor_wetness>.001f){
                const auto* camera=rw::engine->currentCamera;
                if(camera&&camera->getFrame()){
                    const auto eye=camera->getFrame()->getLTM()->pos;
                    const auto& d=settings_->direction;
                    const auto& color=settings_->key_color;
                    const float key=skin_?settings_->actor_skin_key:settings_->actor_key;
                    const float ambient=skin_?settings_->actor_skin_ambient:settings_->actor_ambient;
                    wet=rw::gl3::SkinWetMaterial{{eye.x,eye.y,eye.z},{d[0],d[1],d[2]},
                        {key*color[0],key*color[1],key*color[2]},settings_->actor_wetness,
                        skin_?1.f:0.f,ambient};
                }
            }
            if(shadow||wet){
                const float sampling[]{map.texel_size[0],map.texel_size[1],map.radius,map.strength};
                const float bias[]{map.depth_bias,map.slope_bias};
                const bool drawn=rw::gl3::skinRenderDirectionalShadow(atomic,header,
                    shadow?map.world_to_clip.data():nullptr,sampling,bias,wet?&*wet:nullptr);
                if(drawn&&settings_->stats)++settings_->stats->actor_shadow_receivers;
                return;
            }
        }
        rw::gl3::skinRenderCB(atomic,header);
    }
    void SelectMaterial(const rw::Material& material){
        if(!UsesMaterialLighting())return;
        const bool skin=material.texture&&settings_->actor_skin&&settings_->actor_skin(material.texture->name);
        if(skin!=skin_)SetLevels(skin);
        if(skin&&settings_->stats)++settings_->stats->actor_skin;
    }
    ~ActorMaterialLights(){
        if(!world_)return;
        geometry_.flags=flags_;world_->removeLight(key_.get());world_->removeLight(ambient_.get());
        key_->setFrame(nullptr);
        for(const auto& [light,flags]:old_)light->setFlags(flags);
    }
private:
    void SetLevels(bool skin){
        skin_=skin;
        const auto ambient=skin?settings_->actor_skin_ambient:settings_->actor_ambient;
        const auto key=skin?settings_->actor_skin_key:settings_->actor_key;
        const auto& a=settings_->ambient_color;const auto& k=settings_->key_color;
        const float neutral=std::clamp(settings_->actor_ambient_neutral_mix,0.f,1.f);
        ambient_->setColor(ambient*.97f*std::lerp(a[0],1.f,neutral),
                           ambient*std::lerp(a[1],1.f,neutral),
                           ambient*1.04f*std::lerp(a[2],1.f,neutral));
        key_->setColor(key*k[0],key*.96f*k[1],key*.88f*k[2]);
    }
    rw::Geometry& geometry_;
    rw::uint32 flags_{};
    const SceneMaterialLighting* settings_{};
    bool skin_{};
    rw::World* world_{};
    Owner<rw::Frame> frame_;
    Owner<rw::Light> ambient_,key_;
    std::vector<std::pair<rw::Light*,rw::uint32>> old_;
};
#endif

rw::Matrix Matrix(const portable::Matrix& m){rw::Matrix r{};r.right={m[0],m[1],m[2]};r.up={m[4],m[5],m[6]};r.at={m[8],m[9],m[10]};r.pos={m[12],m[13],m[14]};return r;}
portable::Matrix Numeric(const rw::Matrix& m){return {m.right.x,m.right.y,m.right.z,0,m.up.x,m.up.y,m.up.z,0,m.at.x,m.at.y,m.at.z,0,m.pos.x,m.pos.y,m.pos.z,1};}
std::string Key(std::string name){for(char& c:name)if(c>='A'&&c<='Z')c=char(c-'A'+'a');return name;}
rw::RGBA Color(const std::array<float,4>& value){rw::RGBA out;auto* bytes=reinterpret_cast<rw::uint8*>(&out);for(unsigned i=0;i<4;++i)bytes[i]=rw::uint8(std::lround(std::clamp(value[i],0.f,1.f)*255));return out;}
Owner<rw::Animation> LoadAnimation(const portable::AnimationClip& clip,rw::HAnimHierarchy* h){
    Check(h && clip.original_bytes && std::isfinite(clip.duration) && clip.duration>0,"native actor: original ANM/hierarchy absent");
    Owner<rw::Animation> result;
    // Mutable stream storage is temporary; the Animation owns loaded keys.
    auto bytes=*clip.original_bytes;
    Check(bytes.size()>=32,"native actor: truncated original ANM");
    auto word=[&](std::size_t offset){std::uint32_t value{};std::memcpy(&value,bytes.data()+offset,4);return value;};
    const auto count=word(20);
    Check(word(12)==0x100&&word(16)==1,"native actor: unsupported original ANM scheme");
    Check(count>=2u*unsigned(h->numNodes)&&count<=2000000&&bytes.size()==32ull+36ull*count&&word(4)==bytes.size()-12,
        "native actor: original ANM frame extent differs");
    for(std::uint32_t i=0;i<count;++i){const auto previous=word(64ull+36ull*i);
        if(i>=unsigned(h->numNodes))Check(previous%36==0&&previous/36<count,"native actor: original ANM previous key outside stream");
        if(i<=unsigned(h->numNodes))Check((previous==0)==(i==unsigned(h->numNodes)),"native actor: original ANM initial node band differs");
    }
    rw::StreamMemory stream;stream.open(bytes.data(),bytes.size());
    Check(rw::findChunk(&stream,rw::ID_ANIMANIMATION,nullptr,nullptr),"native actor: original ANM chunk absent");
    result.reset(rw::Animation::streamRead(&stream));
    Check(result && stream.tell()==bytes.size() && result->getNumNodes()==h->numNodes,"native actor: original ANM node/stream mismatch");
    Check(result->duration==clip.duration,"native actor: original ANM duration differs");
    return result;
}
struct BlendSource {
    std::shared_ptr<const std::vector<std::uint8_t>> bytes;
    std::shared_ptr<rw::Animation> animation;
    Owner<rw::AnimInterpolator> interpolator;
    void Load(const portable::AnimationClip& clip,rw::HAnimHierarchy* h,std::shared_ptr<rw::Animation> loaded){
        animation=std::move(loaded);bytes=clip.original_bytes;
        interpolator.reset(rw::AnimInterpolator::create(h->numNodes,sizeof(rw::HAnimInterpFrame)));
        Check(bool(interpolator)&&interpolator->setCurrentAnim(animation.get()),"native actor: blend source initialization failed");
    }
};
struct TextureReadScope {
    const portable::Actor& source;rw::TexDictionary* previous;decltype(rw::Texture::readCB) callback;
    std::map<rw::Texture*,rw::uint32> samplers;std::string error;
    inline static TextureReadScope* active{};
    TextureReadScope(const portable::Actor& actor,rw::TexDictionary* dictionary):source(actor),previous(rw::TexDictionary::getCurrent()),callback(rw::Texture::readCB){
        Check(!active,"native actor: concurrent texture reader");active=this;rw::TexDictionary::setCurrent(dictionary);rw::Texture::readCB=Read;
    }
    ~TextureReadScope(){rw::Texture::readCB=callback;rw::TexDictionary::setCurrent(previous);active=nullptr;}
    static rw::Texture* Read(const char* name,const char* mask){
        auto& scope=*active;
        try{
            Check(name,"native actor: missing texture name");

            const auto key=Key(name);const auto& bindings=scope.source.dff_source->textures;
            const auto found=std::find_if(bindings.begin(),bindings.end(),[&](const auto& binding){return Key(binding.name)==key;});
            Check(found!=bindings.end(),"native actor: missing texture binding: "+key);
            Check(Key(found->mask.c_str())==Key(mask?mask:""),"native actor: texture mask differs from parsed binding");
            if(found->texture==portable::ActorDffTexture::MissingTexture)return nullptr;
            Check(found->texture<scope.source.mesh.textures.size(),"native actor: texture binding index out of range");
            Owner<rw::Texture> texture(CreateTexture(scope.source.mesh.textures[found->texture]));
            std::strncpy(texture->name,name,31);texture->name[31]=0;scope.samplers.emplace(texture.get(),texture->filterAddressing);return texture.release();
        }catch(const std::exception& exception){scope.error=exception.what();return nullptr;}
    }
};
struct Node {
    rw::World* world{};rw::Atomic* atomic{};std::uint32_t frame{};bool rigid{};
#if defined(RW_VULKAN)
    bool objectAmbient{};
#endif
    Owner<rw::Frame> renderFrame;Owner<rw::HAnimHierarchy> hierarchy;std::vector<std::size_t> meshDraws;
    ~Node(){if(atomic){if(atomic->world)world->removeAtomic(atomic);rw::Skin::setHierarchy(atomic,nullptr);atomic->setFrame(nullptr);}}
};
}
struct NativeActorResource::Impl {
    const portable::Actor& source;std::shared_ptr<ActorRoot> root;
    Owner<rw::TexDictionary> dictionary;
    Owner<rw::Texture> faceTexture,faceBaseline;
    rw::Material* faceMaterial{};
    bool faceTextureAlpha{};
    Owner<rw::Texture> legTexture,legBaseline;
    rw::Material* legMaterial{};
    bool legTextureAlpha{};
    std::shared_ptr<const std::vector<std::uint8_t>> animationBytes;
    std::shared_ptr<rw::Animation> animation;
    std::map<std::weak_ptr<const std::vector<std::uint8_t>>,std::weak_ptr<rw::Animation>,std::owner_less<>> animationCache;
    std::shared_ptr<rw::Animation> AnimationResource(const portable::AnimationClip& clip){
        Check(originalHierarchy && clip.original_bytes && std::isfinite(clip.duration)&&clip.duration>0,"native actor: original animation absent");
        for(auto it=animationCache.begin();it!=animationCache.end();)
            if(it->first.expired()||it->second.expired())it=animationCache.erase(it);else ++it;
        if(const auto found=animationCache.find(clip.original_bytes);found!=animationCache.end()){
            if(auto loaded=found->second.lock()){
                Check(loaded->duration==clip.duration,"native actor: original animation duration differs");
                return loaded;
            }
        }
        std::shared_ptr<rw::Animation> loaded(LoadAnimation(clip,originalHierarchy).release(),Destroy<rw::Animation>{});
        animationCache[clip.original_bytes]=loaded;return loaded;
    }
    std::array<BlendSource,2> blendSources;
    Owner<rw::Clump> clump;
    struct IndexedFrames {
        rw::FrameList_ list{};
        ~IndexedFrames(){rwFree(list.frames);}
    } indexedFrames;
    rw::HAnimHierarchy* originalHierarchy{}; // borrowed from original Clump
    bool originalMatricesValid{};
    std::vector<rw::Atomic*> originalAtomics; // borrowed, original prepend order
    std::unique_ptr<AtomicFrustumCallbacks> frustum;
    mutable std::unique_ptr<portable::OriginalClumpCollision> collision;
    mutable std::optional<portable::ObjectCollisionGeometry> movement_collision;
    std::vector<rw::Matrix> bindModelling;
    std::vector<std::unique_ptr<Node>> nodes;std::vector<rw::Geometry*> geometries;
    std::vector<bool> skinTraceReported;
    std::vector<bool> alphaBindings;
    std::vector<std::size_t> spatialOrder;
    std::size_t spatialRegistrations{};
    Impl(const portable::Actor& actor,std::shared_ptr<ActorRoot> frame):source(actor),root(std::move(frame)){}
    portable::ObjectCollisionGeometry ReadCollisionGeometry() const {
        // Native instancing and setGeometry use morphTargets[0]. No morph
        // interpolator is bound, even for skinned GOBs such as M06/4 flower.
        auto geometry=portable::ReadDffObjectCollision(source.dff_source->bytes,true,
                                                      portable::ObjectMorphPolicy::base_target);
        portable::ValidateObjectCollision(geometry,source);
        Check(geometry.atomics.size()==originalAtomics.size(),"native collision Atomic count differs");
        for(std::size_t i=0;i<geometry.atomics.size();++i){
            const auto* native=originalAtomics[i]->geometry;
            const auto& query=geometry.atomics[i].source;
            Check(native&&native->numMorphTargets>=1&&query&&query->geometry&&
                static_cast<std::uint32_t>(native->numMorphTargets)==query->geometry->morph_target_count,
                "native collision morph source differs");
        }
        return geometry;
    }
};
NativeActorResource::NativeActorResource(rw::World& world,const portable::Actor& source,std::shared_ptr<ActorRoot> root):impl_(std::make_unique<Impl>(source,std::move(root))){
    auto& owner=*impl_;Check(bool(source.dff_source),"native actor: original DFF absent");
    const auto& original=*source.dff_source;const auto& bindings=*source.render_bindings;
    Check(bindings.atomic_frames && bindings.atomic_frames->size()==bindings.atomics.size(),"native actor: original atomic frames absent");
    owner.dictionary.reset(rw::TexDictionary::create());Check(bool(owner.dictionary),"native actor: dictionary allocation failed");
    {
        TextureReadScope scope(source,owner.dictionary.get());
        // StreamMemory exposes writable storage; lend a temporary copy instead of casting away immutability.
        auto bytes=original.bytes;rw::StreamMemory stream;stream.open(bytes.data(),bytes.size());
        Check(rw::findChunk(&stream,rw::ID_CLUMP,nullptr,nullptr),"native actor: clump chunk missing");
        owner.clump.reset(rw::Clump::streamRead(&stream,&owner.indexedFrames.list));
        Check(bool(owner.clump) && scope.error.empty(),"native actor: stream read failed: "+scope.error);
        Check(stream.tell()==original.bytes.size(),"native actor: trailing DFF bytes");
        for(auto [texture,sampler]:scope.samplers)texture->filterAddressing=sampler;
    }
    Check(std::size_t(owner.clump->getFrame()->count())==source.frames.size(),"native actor: source frame count differs");
    for(const auto frame:original.hierarchy)Check(frame<portable::ActorSkinFrameCount(source),"native actor: sampled skin frame out of range");
    std::vector<rw::Atomic*> atomics;FORLIST(link,owner.clump->atomics)atomics.push_back(rw::Atomic::fromClump(link));
    std::reverse(atomics.begin(),atomics.end());Check(atomics.size()==bindings.atomics.size(),"native actor: atomic mapping differs");
    owner.originalAtomics=atomics;
    owner.frustum=std::make_unique<AtomicFrustumCallbacks>(owner.originalAtomics);
    const auto& indexed=owner.indexedFrames.list;
    Check(std::size_t(indexed.numFrames)==source.frames.size(),"native actor: indexed Frame count differs");
    for(int i=0;i<indexed.numFrames;++i)owner.bindModelling.push_back(indexed.frames[i]->matrix);
    owner.bindModelling[0]=Matrix(source.frames[0].local);
    owner.bindModelling[0].flags=portable::rw_math::FrameMatrixFlags(source.frames[0].local);
    indexed.frames[0]->transform(&owner.bindModelling[0],rw::COMBINEREPLACE);
    if(!source.borrowed_skin_bind_frames){
        owner.originalHierarchy=rw::HAnimHierarchy::find(owner.clump->getFrame());
        if(auto* h=owner.originalHierarchy){
            Check(!(h->flags&(rw::HAnimHierarchy::NOMATRICES|rw::HAnimHierarchy::SUBHIERARCHY)),"native actor: unsupported original animation hierarchy");
            Check(std::size_t(h->numNodes)==original.hierarchy.size(),"native actor: original HAnim node count differs");
            h->attach();
            for(int i=0;i<h->numNodes;++i)
                Check(h->nodeInfo[i].frame==indexed.frames[original.hierarchy[i]],"native actor: original HAnim Frame binding differs");
        }
    }
    for(std::size_t i=0;i<atomics.size();++i){
        const auto frame=bindings.atomic_frames->at(i);
        Check(frame<std::size_t(indexed.numFrames) && atomics[i]->getFrame()==indexed.frames[frame],
            "native actor: original Atomic/Frame index differs");
    }
    std::map<const rw::ObjectWithFrame*,std::size_t> spatialIds;
    for(std::size_t i=0;i<atomics.size();++i)spatialIds.emplace(&atomics[i]->object,i);
    std::function<void(rw::Frame*)> visit=[&](rw::Frame* frame){
        FORLIST(link,frame->objectList){const auto* object=rw::ObjectWithFrame::fromFrame(link);
            if(auto found=spatialIds.find(object);found!=spatialIds.end())owner.spatialOrder.push_back(found->second);}
        for(auto* child=frame->child;child;child=child->next)visit(child);
    };
    visit(owner.clump->getFrame());Check(owner.spatialOrder.size()==atomics.size(),"native actor: original Frame visitation lost Atomics");
    std::vector<Owner<rw::Geometry>> refined;
    if(const auto* refine=ScopedActorGeometryRefinement::For(source.dff_source.get())){
        refined.resize(bindings.geometry_flags.size());
        std::vector<rw::Geometry*> visited(refined.size());
        for(const auto& draw:bindings.draws){
            const auto index=bindings.atomics.at(draw.atomic).geometry;
            auto* geometry=atomics.at(draw.atomic)->geometry;
            auto& original=visited.at(index);
            if(original){
                Check(original==geometry,"actor refinement: shared geometry mapping differs");
                continue;
            }
            original=geometry;
            auto* replacement=(*refine)(*geometry);
            Check(replacement!=geometry,"actor refinement: callback must return newly owned geometry");
            refined[index].reset(replacement);
        }
        for(std::size_t i=0;i<atomics.size();++i){
            const auto index=bindings.atomics[i].geometry;
            if(refined.at(index)){
                Check(visited[index]==atomics[i]->geometry,"actor refinement: shared original geometry differs");
                atomics[i]->setGeometry(refined[index].get(),0);
            }
        }
    }
    owner.geometries.resize(bindings.geometry_flags.size());owner.nodes.resize(atomics.size());std::map<rw::Geometry*,bool> rigid;
    for(std::size_t i=0;i<atomics.size();++i){
        auto* atomic=atomics[i];const auto index=bindings.atomics[i].geometry;auto* geometry=atomic->geometry;
        if(owner.geometries.at(index))Check(owner.geometries[index]==geometry,"native actor: shared geometry mapping differs");
        owner.geometries[index]=geometry;geometry->flags=bindings.geometry_flags[index];
        if(!refined.empty() && refined[index])geometry->flags&=~rw::Geometry::TRISTRIP;
        owner.alphaBindings.push_back(GeometryHasOriginalAlpha(*geometry,[&](const rw::Texture* texture){
            const auto found=std::find_if(original.textures.begin(),original.textures.end(),[&](const auto& item){return Key(item.name)==Key(texture->name);});
            Check(found!=original.textures.end(),"native actor: classification texture not retained");
            Check(found->texture!=portable::ActorDffTexture::MissingTexture && found->texture<source.mesh.textures.size(),
                  "native actor: classification texture binding is invalid");
            return TextureHasOriginalAlpha(source.mesh.textures[found->texture]);
        }));
        if(std::none_of(bindings.draws.begin(),bindings.draws.end(),[&](const auto& draw){return draw.atomic==i;}))continue;
        auto node=std::make_unique<Node>();node->world=&world;node->frame=bindings.atomic_frames->at(i);
        auto* skin=rw::Skin::get(geometry);node->rigid=rigid.emplace(geometry,skin==nullptr).first->second;
#if defined(RW_VULKAN)
        // Classify once, before rigid geometry gets a synthetic Skin. OJ37
        // mixes 32 ambient-only parts and 4 painted parts in one clump.
        constexpr auto lit=rw::Geometry::PRELIT|rw::Geometry::LIGHT|rw::Geometry::NORMALS;
        if(original.scene_object && node->rigid && !original.environment &&
           (geometry->flags&lit)==lit && geometry->colors && geometry->numVertices>0 &&
           geometry->meshHeader && geometry->meshHeader->numMeshes){
            const auto* meshes=geometry->meshHeader->getMeshes();
            node->objectAmbient=std::all_of(meshes,meshes+geometry->meshHeader->numMeshes,
                [](const auto& mesh){return mesh.material && mesh.material->texture;}) &&
                vulkan::NeedsObjectAmbient(std::span<const rw::RGBA>(geometry->colors,geometry->numVertices));
        }
#endif
        if(!skin){
            skin=static_cast<rw::Skin*>(rwMalloc(sizeof(rw::Skin),static_cast<rw::uint32>(rw::MEMDUR_EVENT)|rw::ID_SKIN));
            Check(skin!=nullptr,"native actor: rigid skin allocation failed");std::memset(skin,0,sizeof(*skin));rw::Skin::set(geometry,skin);
            skin->init(1,1,geometry->numVertices);Check(skin->data!=nullptr,"native actor: rigid skin data allocation failed");
            skin->usedBones[0]=0;rw::Matrix identity;identity.setIdentity();std::memcpy(skin->inverseMatrices,&identity,64);
            for(int v=0;v<geometry->numVertices;++v)for(unsigned j=0;j<4;++j){skin->indices[v*4+j]=0;skin->weights[v*4+j]=j==0?1.f:0.f;}
            skin->findNumWeights(geometry->numVertices);
        }
#if defined(RW_VULKAN)
        constexpr auto indexCount=std::numeric_limits<rw::uint8>::max()+1;
        Check(skin->numBones>0 && skin->numBones<=indexCount &&
              skin->numUsedBones>=0 && skin->numUsedBones<=skin->numBones,
              "native actor: Skin exceeds Vulkan index capacity");
#else
        Check(skin->numBones<=64 || (skin->numUsedBones>0 && skin->numUsedBones<=64),"native actor: >64 effective bones requires split geometry");
#endif
        Check(node->rigid || std::size_t(skin->numBones)<=original.hierarchy.size(),"native actor: original HAnim mapping missing");
        node->hierarchy.reset(rw::HAnimHierarchy::create(skin->numBones,nullptr,nullptr,rw::HAnimHierarchy::LOCALSPACEMATRICES,sizeof(rw::HAnimKeyFrame)));
        node->renderFrame.reset(rw::Frame::create());Check(bool(node->hierarchy)&&bool(node->renderFrame),"native actor: render pose allocation failed");
        owner.root->frame->addChild(node->renderFrame.get());
        atomic->setFrame(node->renderFrame.get());rw::Skin::setHierarchy(atomic,node->hierarchy.get());rw::Skin::setPipeline(atomic,1);
        world.addAtomic(atomic);node->atomic=atomic;owner.nodes[i]=std::move(node);
    }
    constexpr auto absent=std::numeric_limits<std::size_t>::max();
    for(auto& node:owner.nodes)if(node){
        auto* geometry=node->atomic->geometry;Check(geometry->meshHeader!=nullptr,"native actor: BinMesh absent");
        node->meshDraws.assign(geometry->meshHeader->numMeshes,absent);
        const auto* meshes=geometry->meshHeader->getMeshes();
        for(unsigned mesh=0;mesh<node->meshDraws.size();++mesh){
            const auto slot=meshes[mesh].materialIndex;
            Check(slot>=0 && slot<geometry->matList.numMaterials && geometry->matList.materials[slot]==meshes[mesh].material,"native actor: original mesh material slot missing");
        }
    }
    for(std::size_t draw=0;draw<bindings.draws.size();++draw){
        const auto& mapping=bindings.draws[draw];auto* node=owner.nodes.at(mapping.atomic).get();
        Check(node!=nullptr,"native actor: visible atomic absent");const auto* meshes=node->atomic->geometry->meshHeader->getMeshes();bool found=false;
        for(unsigned mesh=0;mesh<node->meshDraws.size();++mesh)if(meshes[mesh].materialIndex==int(mapping.material_slot)){
            Check(node->meshDraws[mesh]==absent,"native actor: duplicate original draw binding");node->meshDraws[mesh]=draw;found=true;
        }
        Check(found,"native actor: original material mesh absent");
    }
    for(const auto& node:owner.nodes)if(node)for(auto draw:node->meshDraws)Check(draw!=absent,"native actor: original mesh appearance missing");
#if PAL4_NATIVE_ACTOR_SKIN_TRACE
    owner.skinTraceReported.resize(owner.nodes.size());
#endif
}
NativeActorResource::~NativeActorResource()=default;
std::size_t NativeActorResource::AtomicCount()const{return std::count_if(impl_->nodes.begin(),impl_->nodes.end(),[](const auto& node){return bool(node);});}
std::vector<bool> NativeActorResource::AlphaQueueBindings()const{return impl_->alphaBindings;}
std::span<const std::size_t> NativeActorResource::SpatialOrder()const{return impl_->spatialOrder;}
rw::Frame* NativeActorResource::SpatialRoot()const{return impl_->clump->getFrame()->root;}
rw::Frame* NativeActorResource::RegisterSpatialRoot(){++impl_->spatialRegistrations;auto* root=SpatialRoot();root->updateObjectsOnly();return root;}
rw::Frame* NativeActorResource::RegisterRestoredSpatialRoot(){actor_state::Require(!impl_->spatialRegistrations,"native actor: restored root already registered");++impl_->spatialRegistrations;return SpatialRoot();}
void NativeActorResource::UnregisterSpatialRoot(){Check(impl_->spatialRegistrations!=0,"native actor: unbalanced spatial registration");--impl_->spatialRegistrations;}
void NativeActorResource::MarkSpatialDirty(){if(impl_->spatialRegistrations)SpatialRoot()->updateObjects();}
bool NativeActorResource::SpatiallyRegistered()const{return impl_->spatialRegistrations!=0;}
std::size_t NativeActorResource::SpatialRegistrationCount()const{return impl_->spatialRegistrations;}
namespace {
std::uint32_t KeyIndex(const rw::AnimInterpolator& interpolator,const void* key,bool endAllowed){
    using actor_state::Require;
    const auto& animation=*interpolator.currentAnim;
    const auto first=reinterpret_cast<std::uintptr_t>(animation.keyframes),value=reinterpret_cast<std::uintptr_t>(key);
    const auto stride=static_cast<std::uintptr_t>(interpolator.currentAnimKeyFrameSize);
    Require(stride && value>=first && (value-first)%stride==0,"actor checkpoint: key is not in the owned ANM");
    const auto index=(value-first)/stride;
    Require(index<static_cast<unsigned>(animation.numFrames) || (endAllowed && index==static_cast<unsigned>(animation.numFrames)),"actor checkpoint: key index outside ANM");
    return static_cast<std::uint32_t>(index);
}
portable::ActorInterpolationState CaptureInterpolator(const rw::AnimInterpolator& interpolator,const std::vector<std::uint8_t>& bytes){
    using actor_state::Require;
    Require(interpolator.currentAnim && interpolator.currentAnimKeyFrameSize==sizeof(rw::HAnimKeyFrame) &&
        interpolator.currentInterpKeyFrameSize==sizeof(rw::HAnimInterpFrame),"actor checkpoint: unsupported interpolator scheme");
    portable::ActorInterpolationState out;out.original_anm=bytes;
    out.duration=std::bit_cast<std::uint32_t>(interpolator.currentAnim->duration);out.time=std::bit_cast<std::uint32_t>(interpolator.currentTime);
    out.next_key=KeyIndex(interpolator,interpolator.nextFrame,true);
    for(int i=0;i<interpolator.numNodes;++i){
        // Only the two key references and seven numeric values are portable.
        const auto* frame=reinterpret_cast<const rw::HAnimInterpFrame*>(reinterpret_cast<const std::uint8_t*>(&interpolator+1)+i*interpolator.currentInterpKeyFrameSize);
        const std::array<float,7> values{frame->q.x,frame->q.y,frame->q.z,frame->q.w,frame->t.x,frame->t.y,frame->t.z};
        portable::ActorInterpolationState::Frame result;result.key1=KeyIndex(interpolator,frame->keyFrame1,false);result.key2=KeyIndex(interpolator,frame->keyFrame2,false);
        for(unsigned j=0;j<values.size();++j){Require(std::isfinite(values[j]),"actor checkpoint: nonfinite interpolation frame");result.quaternion_translation[j]=std::bit_cast<std::uint32_t>(values[j]);}
        out.frames.push_back(result);
    }
    return out;
}
void RestoreInterpolator(rw::AnimInterpolator& target,rw::Animation& animation,const portable::ActorInterpolationState& value){
    using actor_state::Require;using actor_state::Float;
    const auto* info=animation.interpInfo;
    Require(info->id==1 && info->animKeyFrameSize==sizeof(rw::HAnimKeyFrame) && info->interpKeyFrameSize==sizeof(rw::HAnimInterpFrame),"actor checkpoint: unsupported ANM scheme");
    Require(value.frames.size()==static_cast<unsigned>(target.numNodes) && animation.getNumNodes()==target.numNodes,"actor checkpoint: interpolator node count differs");
    Require(value.next_key>=2u*static_cast<unsigned>(target.numNodes) && value.next_key<=static_cast<unsigned>(animation.numFrames),"actor checkpoint: next-key index outside initialized ANM band");
    const float time=Float(value.time);Require(time>=0 && time<=animation.duration,"actor checkpoint: interpolator clock outside ANM");
    // Initialization binds only new library callbacks/keys. Do not call select,
    // seek, interpolation or HAnim update to reconstruct a cached state.
    target.currentAnim=&animation;target.currentTime=time;target.currentAnimKeyFrameSize=info->animKeyFrameSize;
    target.currentInterpKeyFrameSize=info->interpKeyFrameSize;target.applyCB=info->applyCB;target.blendCB=info->blendCB;target.interpCB=info->interpCB;target.addCB=info->addCB;
    target.nextFrame=animation.getAnimFrame(value.next_key);
    for(int i=0;i<target.numNodes;++i){
        const auto& source=value.frames[i];Require(source.key1<value.next_key && source.key2<value.next_key,"actor checkpoint: interpolation key outside consumed ANM band");
        Require(animation.getAnimFrame(source.key2)->prev==animation.getAnimFrame(source.key1),"actor checkpoint: key pair is not adjacent in its original track");
        auto* frame=reinterpret_cast<rw::HAnimInterpFrame*>(target.getInterpFrame(i));
        frame->keyFrame1=reinterpret_cast<rw::HAnimKeyFrame*>(animation.getAnimFrame(source.key1));frame->keyFrame2=reinterpret_cast<rw::HAnimKeyFrame*>(animation.getAnimFrame(source.key2));
        const auto& q=source.quaternion_translation;frame->q={Float(q[0]),Float(q[1]),Float(q[2]),Float(q[3])};frame->t={Float(q[4]),Float(q[5]),Float(q[6])};
    }
}
}
std::vector<rw::Frame*> NativeActorResource::RuntimeFrames()const{
    std::vector<rw::Frame*> frames;
    for(int i=0;i<impl_->indexedFrames.list.numFrames;++i)frames.push_back(impl_->indexedFrames.list.frames[i]);
    frames.push_back(impl_->root->frame);for(const auto& node:impl_->nodes)if(node)frames.push_back(node->renderFrame.get());
    return frames;
}
portable::ActorNativeState NativeActorResource::CaptureRuntimeState(rw::Frame* coordinatedLight)const{
    using actor_state::Require;using actor_state::Capture;
    const auto& owner=*impl_;
    Require(owner.root->lightOwned==(coordinatedLight!=nullptr) && owner.clump->lights.isEmpty() && owner.clump->cameras.isEmpty(),"actor checkpoint: retire uncoordinated light/camera owners first");
    Require(!coordinatedLight||(owner.source.borrowed_skin_bind_frames&&coordinatedLight->getParent()==owner.root->frame&&coordinatedLight->root==owner.root->frame),"actor checkpoint: foreign coordinated light frame");
    portable::ActorNativeState out;
    for(int i=0;i<owner.indexedFrames.list.numFrames;++i)out.indexed_frames.push_back(Capture(*owner.indexedFrames.list.frames[i]));
    out.render_root=Capture(*owner.root->frame);
    for(auto* atomic:owner.originalAtomics)out.atomics.push_back({atomic->object.object.flags,atomic->object.object.privateFlags,Capture(atomic->boundingSphere),Capture(atomic->worldBoundingSphere)});
    out.frustum_callbacks=owner.frustum->Capture();
    for(const auto& node:owner.nodes){
        if(!node){out.render_nodes.emplace_back();continue;}
        portable::ActorRenderNodeState value;value.frame=Capture(*node->renderFrame);value.hierarchy_flags=node->hierarchy->flags;
        for(int i=0;i<node->hierarchy->numNodes;++i)value.palette.push_back(Capture(node->hierarchy->matrices[i]));
        out.render_nodes.emplace_back(std::move(value));
    }
    out.has_hierarchy=owner.originalHierarchy!=nullptr;out.hierarchy_matrices_valid=owner.originalMatricesValid;
    if(auto* h=owner.originalHierarchy){
        out.hierarchy_flags=h->flags;
        if(owner.originalMatricesValid)for(int i=0;i<h->numNodes;++i)out.hierarchy_matrices.push_back(Capture(h->matrices[i]));
        if(owner.animation){Require(h->interpolator->currentAnim==owner.animation.get(),"actor checkpoint: target animation ownership differs");out.interpolators[0]=CaptureInterpolator(*h->interpolator,*owner.animationBytes);}
        for(unsigned i=0;i<2;++i)if(const auto& source=owner.blendSources[i];source.interpolator)out.interpolators[i+1]=CaptureInterpolator(*source.interpolator,*source.bytes);
    }
    const std::array<rw::Frame*,2> roots{SpatialRoot(),owner.root->frame};
    FORLIST(link,rw::engine->frameDirtyList)for(unsigned i=0;i<roots.size();++i)if(link==&roots[i]->inDirtyList)out.dirty_roots.push_back(i);
    return out;
}
void NativeActorResource::RestoreRuntimeState(const portable::ActorNativeState& state,rw::Frame* coordinatedLight){
    using actor_state::Require;using actor_state::Restore;using actor_state::Validate;
    auto& owner=*impl_;auto* h=owner.originalHierarchy;
    Require(!owner.spatialRegistrations && owner.root->lightOwned==(coordinatedLight!=nullptr) && owner.clump->lights.isEmpty() && owner.clump->cameras.isEmpty(),"actor checkpoint: restore requires an unbound coordinated candidate");
    Require(!coordinatedLight||(owner.source.borrowed_skin_bind_frames&&coordinatedLight->getParent()==owner.root->frame&&coordinatedLight->root==owner.root->frame),"actor checkpoint: foreign coordinated light frame");
    Require(state.indexed_frames.size()==static_cast<unsigned>(owner.indexedFrames.list.numFrames) && state.atomics.size()==owner.originalAtomics.size() && state.render_nodes.size()==owner.nodes.size(),"actor checkpoint: original resource layout differs");
    Require(state.has_hierarchy==(h!=nullptr),"actor checkpoint: original hierarchy differs");
    owner.frustum->Validate(state.frustum_callbacks);
    Require(!state.hierarchy_matrices_valid || h,"actor checkpoint: hierarchy matrices without hierarchy");
    Require(state.hierarchy_matrices.size()==(state.hierarchy_matrices_valid?static_cast<unsigned>(h->numNodes):0),"actor checkpoint: hierarchy matrix count differs");
    Require(!(state.hierarchy_flags&(rw::HAnimHierarchy::NOMATRICES|rw::HAnimHierarchy::SUBHIERARCHY)),"actor checkpoint: unsupported hierarchy flags");
    for(unsigned i=0;i<state.indexed_frames.size();++i)Validate(state.indexed_frames[i],owner.indexedFrames.list.frames[i]==SpatialRoot());
    Validate(state.render_root,true);
    for(const auto& matrix:state.hierarchy_matrices)(void)Restore(matrix);
    for(unsigned i=0;i<state.render_nodes.size();++i){
        const auto& value=state.render_nodes[i];const auto& node=owner.nodes[i];Require(bool(value)==bool(node),"actor checkpoint: render node mapping differs");
        if(!value)continue;
        Validate(value->frame,false);Require(value->palette.size()==static_cast<unsigned>(node->hierarchy->numNodes) && value->hierarchy_flags==node->hierarchy->flags,"actor checkpoint: render palette layout differs");
        for(const auto& matrix:value->palette)(void)Restore(matrix);
    }
    for(const auto& atomic:state.atomics){(void)actor_state::Sphere(atomic.local_sphere);(void)actor_state::Sphere(atomic.world_sphere);}
    std::array<bool,2> dirty{};
    for(auto index:state.dirty_roots){Require(index<2 && !dirty[index],"actor checkpoint: invalid owned dirty-root order");dirty[index]=true;}
    Require(dirty[0]==bool(state.indexed_frames[0].private_flags&rw::Frame::HIERARCHYSYNC) && dirty[1]==bool(state.render_root.private_flags&rw::Frame::HIERARCHYSYNC),"actor checkpoint: dirty-list flags differ");
    for(unsigned i=0;i<state.interpolators.size();++i)if(const auto& value=state.interpolators[i]){
        Require(h!=nullptr,"actor checkpoint: interpolation without hierarchy");
        portable::AnimationClip clip;clip.duration=actor_state::Float(value->duration);clip.original_bytes=std::make_shared<const std::vector<std::uint8_t>>(value->original_anm);
        auto animation=owner.AnimationResource(clip);
        if(i==0){owner.animation=std::move(animation);owner.animationBytes=clip.original_bytes;RestoreInterpolator(*h->interpolator,*owner.animation,*value);}
        else{
            auto& source=owner.blendSources[i-1];source.animation=std::move(animation);source.bytes=clip.original_bytes;
            source.interpolator.reset(rw::AnimInterpolator::create(h->numNodes,sizeof(rw::HAnimInterpFrame)));
            Require(bool(source.interpolator),"actor checkpoint: source interpolator allocation failed");RestoreInterpolator(*source.interpolator,*source.animation,*value);
        }
    }
    // New candidate roots are currently linked by construction. Unlink by the
    // authoritative HIERARCHYSYNC bits, never stale LLLink pointer values.
    const std::array<rw::Frame*,2> roots{SpatialRoot(),owner.root->frame};
    for(auto* root:roots)if(root->object.privateFlags&rw::Frame::HIERARCHYSYNC){root->inDirtyList.remove();root->object.privateFlags&=~rw::Frame::HIERARCHYSYNC;}
    for(unsigned i=0;i<state.indexed_frames.size();++i)Restore(*owner.indexedFrames.list.frames[i],state.indexed_frames[i]);
    Restore(*owner.root->frame,state.render_root);
    for(unsigned i=0;i<state.render_nodes.size();++i)if(const auto& value=state.render_nodes[i]){
        auto& node=*owner.nodes[i];Restore(*node.renderFrame,value->frame);
        for(unsigned j=0;j<value->palette.size();++j)node.hierarchy->matrices[j]=Restore(value->palette[j]);
    }
    if(h){h->flags=state.hierarchy_flags;for(unsigned i=0;i<state.hierarchy_matrices.size();++i)h->matrices[i]=Restore(state.hierarchy_matrices[i]);}
    owner.originalMatricesValid=state.hierarchy_matrices_valid;
    for(unsigned i=0;i<state.atomics.size();++i){auto& atomic=*owner.originalAtomics[i];const auto& value=state.atomics[i];
        atomic.object.object.flags=value.flags;atomic.object.object.privateFlags=value.private_flags;atomic.boundingSphere=actor_state::Sphere(value.local_sphere);atomic.worldBoundingSphere=actor_state::Sphere(value.world_sphere);}
    owner.frustum->Restore(state.frustum_callbacks);
    for(auto index:state.dirty_roots)rw::engine->frameDirtyList.append(&roots[index]->inDirtyList);
}
void NativeActorResource::SetInstanceMatrix(const portable::Matrix& matrix){
    auto value=Matrix(matrix);value.flags=portable::rw_math::FrameMatrixFlags(matrix);
    impl_->clump->getFrame()->transform(&value,rw::COMBINEREPLACE);
}
rw::Matrix NativeActorResource::ApplyRootEvent(const portable::ActorRootEvent& event){
    using Op=portable::ActorRootOperation;
    Check(event.combine==portable::ActorRootCombine::replace||event.combine==portable::ActorRootCombine::post,"native actor: unsupported root combine");
    for(float value:event.vector)Check(std::isfinite(value),"native actor: nonfinite root vector");
    Check(std::isfinite(event.angle),"native actor: nonfinite root angle");
    if(event.operation==Op::rotate||event.operation==Op::matrix_rotate)Check(event.axis<3,"native actor: invalid root axis");
    auto* frame=impl_->clump->getFrame();const auto combine=event.combine==portable::ActorRootCombine::replace?rw::COMBINEREPLACE:rw::COMBINEPOSTCONCAT;
    const rw::V3d vector{event.vector[0],event.vector[1],event.vector[2]};
    switch(event.operation){
    case Op::identity:frame->matrix.setIdentity();frame->updateObjects();break;
    case Op::scale:frame->scale(&vector,combine);break;
    case Op::translate:frame->translate(&vector,combine);break;
    case Op::matrix_translate:frame->matrix.translate(&vector,combine);break;
    case Op::matrix_rotate:{rw::V3d axis{};if(event.axis==0)axis.x=1;else if(event.axis==1)axis.y=1;else axis.z=1;frame->matrix.rotate(&axis,event.angle,combine);break;}
    case Op::rotate:{rw::V3d axis{};if(event.axis==0)axis.x=1;else if(event.axis==1)axis.y=1;else axis.z=1;frame->rotate(&axis,event.angle,combine);break;}
    case Op::update_objects:frame->updateObjects();break;
    case Op::transform:{const auto matrix=actor_state::Restore(event.transform);frame->transform(&matrix,combine);break;}
    default:throw std::runtime_error("native actor: unsupported root operation");
    }
    // Modelling is returned directly. A getLTM here would consume dirty caches.
    return frame->matrix;
}
portable::rw_math::RotationQueryResult NativeActorResource::QueryRootRotation()const{
    // The PC consumer queries frame+0x10 (modelling), not RwFrameGetLTM.
    // Never turn this read into a hierarchy/cache synchronization event.
    const auto matrix=Numeric(impl_->clump->getFrame()->matrix);
    for(float value:matrix)Check(std::isfinite(value),"root rotation: nonfinite input");
    const auto result=portable::rw_math::QueryRotation(matrix);
    for(float value:result.axis)Check(std::isfinite(value),"root rotation: nonfinite axis");
    Check(std::isfinite(result.degrees),"root rotation: nonfinite angle");
    return result;
}
portable::ActorFrameState NativeActorResource::BorrowRootFrameState()const{
    return actor_state::Capture(*impl_->clump->getFrame());
}
std::optional<portable::ClumpCollisionHit> NativeActorResource::IntersectLine(std::array<float,3> start,std::array<float,3> end)const{
    auto& owner=*impl_;
    if(!owner.collision){
        // Reuse movement's source when present. Camera-only objects need
        // just the shared indexed source, not the expanded triangle arrays.
        const auto makeQuery=[](const portable::ObjectCollisionGeometry& geometry){
            return std::make_unique<portable::OriginalClumpCollision>(geometry,portable::ClumpCollisionMorphMode::base_target);
        };
        owner.collision=owner.movement_collision?makeQuery(*owner.movement_collision):makeQuery(owner.ReadCollisionGeometry());
    }
    return owner.collision->Closest(start,end,[&owner](std::size_t index){
        const auto frame=owner.source.render_bindings->atomic_frames->at(index);
        const auto* ltm=owner.indexedFrames.list.frames[frame]->getLTM();
        return portable::ClumpCollisionMatrix{Numeric(*ltm),ltm->flags};
    });
}
std::vector<std::vector<portable::CollisionTriangle>> NativeActorResource::CollisionTriangles()const{
    auto& owner=*impl_;
    if(!owner.movement_collision)owner.movement_collision=owner.ReadCollisionGeometry();
    const auto& geometry=*owner.movement_collision;
    std::vector<portable::Matrix> frames(owner.source.frames.size());
    for(std::size_t i=0;i<frames.size();++i)frames[i]=Numeric(*owner.indexedFrames.list.frames[i]->getLTM());
    const portable::Matrix identity{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    std::vector<std::vector<portable::CollisionTriangle>> result;result.reserve(geometry.atomics.size());
    for(const auto& atomic:geometry.atomics)result.push_back(portable::TransformObjectCollision(atomic,frames,identity));
    return result;
}
portable::ActorResourceBounds NativeActorResource::CalculateResourceBounds()const{
    return CalculateLibrwActorBounds(impl_->originalAtomics,*impl_->clump->getFrame());
}
portable::ActorLocalBox NativeActorResource::CalculateResourceBox(std::uint32_t mode)const{
    return CalculateLibrwActorBox(impl_->originalAtomics,*impl_->clump->getFrame(),mode);
}
std::array<float,4> NativeActorResource::CalculateResourceSphere(std::uint32_t mode)const{
    return CalculateLibrwActorSphere(impl_->originalAtomics,*impl_->clump->getFrame(),mode);
}
portable::ActorMatrixState NativeActorResource::ResourceRootTransform()const{
    return actor_state::Capture(*impl_->clump->getFrame()->getLTM());
}
portable::Matrix NativeActorResource::AtomicWorldMatrix(std::size_t atomic)const{
    const auto frame=impl_->source.render_bindings->atomic_frames->at(atomic);
    return Numeric(*impl_->indexedFrames.list.frames[frame]->getLTM());
}
namespace {
struct SceneWeaponRuntime final : IBaseObjectWeaponRuntime {
    enum : std::uint32_t { weapon=0x1000, root=0x2000, hand=0x3000, handframe=0x4000, effect=0x5000, effectframe=0x6000, scaleid=0x7000, nameid=0x8000, arena=0x9000 };
    rw::Frame *rootFrame,*handFrame,*bodyFrame,*effectFrame;
    std::array<float,3> scale; std::string_view name; portable::SceneHandServices& services;
    bool added{};std::array<std::uint32_t,2> created{0xffffffffu,0};
    SceneWeaponRuntime(rw::Frame* r,rw::Frame* h,rw::Frame* b,rw::Frame* e,std::array<float,3> s,std::string_view n,portable::SceneHandServices& v)
        :rootFrame(r),handFrame(h),bodyFrame(b),effectFrame(e),scale(s),name(n),services(v){}
    std::uint32_t GetUserData(std::uint32_t,std::string_view hook)override {
        if(hook=="hook_hand")return handFrame?std::uint32_t(hand):0u;
        if(hook=="hook_effect")return effectFrame?std::uint32_t(effect):0u;
        return bodyFrame?std::uint32_t(hand):0u;
    }
    std::uint32_t ReadDword(std::uint32_t address)override {
        if(address==weapon+4)return root;
        if(address==hand+4)return handframe;
        if(address==effect+4)return effectframe;
        throw std::logic_error("scene hand invalid field");
    }
    void InvertTransform(std::uint32_t dst,std::uint32_t src)override {Check(dst==root+16u && src==handframe+16u && handFrame,"scene hand inverse arguments");Check(rw::Matrix::invert(&rootFrame->matrix,&handFrame->matrix),"scene hand inverse failed");}
    void ScaleFrame(std::uint32_t frame,std::uint32_t value,std::uint32_t mode)override {Check(frame==root && value==scaleid && mode==2u,"scene hand scale arguments");const rw::V3d v{scale[0],scale[1],scale[2]};rootFrame->scale(&v,rw::COMBINEPOSTCONCAT);}
    void UpdateFrame(std::uint32_t frame)override {Check(frame==root,"scene hand update arguments");rootFrame->updateObjects();}
    void RotateMatrix(std::uint32_t matrix,std::uint32_t axis,float angle,std::uint32_t mode)override {Check(matrix==root+16u && mode==2u && ((axis==0x8433a0u && angle==90.f)||(axis==0x8433acu && angle==180.f)),"scene hand rotation arguments");const rw::V3d v=axis==0x8433a0u?rw::V3d{1,0,0}:rw::V3d{0,0,1};rootFrame->matrix.rotate(&v,angle,rw::COMBINEPOSTCONCAT);}
    void ProcessUserData(std::uint32_t base,std::string_view hook,std::uint32_t frame)override {Check(base && (hook=="hook_LHWeapon"||hook=="hook_RHWeapon") && frame==root && bodyFrame && !rootFrame->getParent(),"scene hand parent arguments");bodyFrame->addChild(rootFrame);}
    bool EffectNeedsUpdate(BaseObjectState& state,std::uint32_t offset)override{return services.EffectNeedsUpdate({state.Read(offset),state.Read(offset+4)});}
    void UpdateEffect(BaseObjectState& state,std::uint32_t offset)override {const auto h=services.StopEffect({state.Read(offset),state.Read(offset+4)});state.Write(offset,h[0]);state.Write(offset+4,h[1]);}
    std::uint32_t EffectSingleton()override{return 1;}
    BaseObjectEffectCreation CreateEffect(std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t)override {created=services.CreateEffect(name);return {{created[0],created[1]},{created[0],created[1]}};}
    void ResetTemporary(BaseObjectEffectHandle& handle)override {handle={0xffffffffu,0};}
    void SetEffectProperties(BaseObjectState&,std::uint32_t,std::uint32_t)override {services.SetEffectTransform(Numeric(*(effectFrame?effectFrame:rootFrame)->getLTM()));}
    void RefreshEffect(BaseObjectState& state,std::uint32_t offset)override {services.PauseEffect({state.Read(offset),state.Read(offset+4)});}
    std::uint32_t ArenaManager()override{return arena;}
    void AddClump(std::uint32_t,std::uint32_t)override {services.AddToWorld();added=true;}
    void RemoveClump(std::uint32_t,std::uint32_t)override {services.RemoveFromWorld();}
    void RemoveFrameChild(std::uint32_t,std::string_view,std::uint32_t)override {Check(rootFrame->getParent()==bodyFrame,"scene hand detach parent mismatch");rootFrame->removeChild();}
};
}
void NativeActorResource::AttachSceneHand(NativeActorResource& child,BaseObjectState& state,std::array<float,3> scale,std::string_view name,bool left,portable::SceneHandServices& services){
    auto& p=*impl_;auto& c=*child.impl_;
    const auto body=portable::FindActorHookAtomic(p.source,left?"hook_LHWeapon":"hook_RHWeapon");
    const auto hand=portable::FindActorHookAtomic(c.source,"hook_hand");
    const auto effect=portable::FindActorHookAtomic(c.source,"hook_effect");
    Check(bool(body),"scene hand body hook unavailable");
    Check(bool(hand),"scene hand child hook_hand unavailable");
    Check(c.clump->getFrame() && !c.clump->getFrame()->getParent(),"scene hand child root already parented");
    SceneWeaponRuntime runtime(c.clump->getFrame(),c.originalAtomics.at(*hand)->getFrame(),p.originalAtomics.at(*body)->getFrame(),effect?c.originalAtomics.at(*effect)->getFrame():nullptr,scale,name,services);
    Check(state.Read(left?0x51cu:0x518u)==0 && !services.EffectNeedsUpdate({state.Read(left?0x528u:0x520u),state.Read(left?0x52cu:0x524u)}),"scene hand slot already occupied");
    try {
        const auto result=left?BaseObjectWeapon::SetupLeft(state,SceneWeaponRuntime::weapon,SceneWeaponRuntime::scaleid,SceneWeaponRuntime::nameid,runtime):BaseObjectWeapon::SetupRight(state,SceneWeaponRuntime::weapon,SceneWeaponRuntime::scaleid,SceneWeaponRuntime::nameid,runtime);
        Check(result!=0,"scene hand setup failed");
    } catch(...) {
        if(runtime.added)services.RemoveFromWorld();
        if(services.EffectNeedsUpdate(runtime.created))(void)services.StopEffect(runtime.created);
        if(runtime.rootFrame->getParent())runtime.rootFrame->removeChild();
        state.Write(left?0x51cu:0x518u,0);state.Write(left?0x528u:0x520u,0xffffffffu);state.Write(left?0x52cu:0x524u,0);
        throw;
    }
}
void NativeActorResource::DetachSceneHand(NativeActorResource& child,BaseObjectState& state,bool left,portable::SceneHandServices& services){
    const auto body=portable::FindActorHookAtomic(impl_->source,left?"hook_LHWeapon":"hook_RHWeapon");
    Check(bool(body),"scene hand detach hook unavailable");
    SceneWeaponRuntime runtime(child.impl_->clump->getFrame(),nullptr,impl_->originalAtomics.at(*body)->getFrame(),nullptr,{}, {},services);
    const auto result=left?BaseObjectWeapon::CleanupLeft(state,runtime):BaseObjectWeapon::CleanupRight(state,runtime);
    Check(result!=0,"scene hand cleanup failed");
}
portable::Matrix NativeActorResource::SceneHandEffectMatrix()const{
    const auto effect=portable::FindActorHookAtomic(impl_->source,"hook_effect");
    return Numeric(*(effect?impl_->originalAtomics.at(*effect)->getFrame():impl_->clump->getFrame())->getLTM());
}
void NativeActorResource::AttachCombatHand(NativeActorResource& child,std::string_view hook,std::uint32_t animationId){
    auto& parent=*impl_;auto& item=*child.impl_;
    Check(&child!=this && parent.clump && item.clump,"Combat hand requires distinct live clumps");
    const auto parent_atomic=portable::FindActorHookAtomic(parent.source,hook);
    Check(parent_atomic && *parent_atomic<parent.originalAtomics.size(),"Combat body hook Atomic unavailable");
    auto* hook_frame=parent.originalAtomics[*parent_atomic]->getFrame();auto* child_frame=item.clump->getFrame();
    Check(hook_frame && child_frame && !child_frame->getParent(),"Combat hand Frame already attached or unavailable");
    struct Runtime final : IActorAnimationBindingRuntime {
        enum : std::uint32_t {component=0x1000,clump=0x2000,hand=0x3000,root=0x4000,handframe=0x5000,context=0x6000,callback=0x7000};
        Impl& item;rw::Frame* parent;rw::Frame* root_frame;rw::Atomic* hand_atomic{};bool attached{};
        Runtime(Impl& i,rw::Frame* p,rw::Frame* r):item(i),parent(p),root_frame(r){}
        static void Identity(rw::Atomic*){}
        std::uint32_t ReadWord(std::uint32_t value)override{
            if(value==component+20u)return clump;
            if(value==clump+4u)return root;
            if(value==hand+60u && hand_atomic)return clump;
            if(value==hand+4u && hand_atomic)return handframe;
            throw std::invalid_argument("Combat hand binding field");
        }
        void WriteWord(std::uint32_t value,std::uint32_t v)override{
            if(value!=hand+72u || v!=callback || !hand_atomic)throw std::invalid_argument("Combat hand hook callback");
            hand_atomic->setRenderCB(&Identity);
        }
        bool EqualIgnoringCase(std::string_view a,std::string_view b)override{
            if(a.size()!=b.size())return false;
            for(std::size_t i=0;i<a.size();++i){auto x=static_cast<unsigned char>(a[i]),y=static_cast<unsigned char>(b[i]);
                if(x>='A'&&x<='Z')x+=32;
                if(y>='A'&&y<='Z')y+=32;
                if(x!=y)return false;}
            return true;
        }
        std::uint32_t FindHookHand(std::uint32_t value)override{
            if(value!=clump)throw std::invalid_argument("Combat hand clump");
            const auto found=portable::FindActorHookAtomic(item.source,"hook_hand");
            if(!found)return 0;
            hand_atomic=item.originalAtomics.at(*found);return hand;
        }
        std::uint32_t IdentityRenderCallback()override{return callback;}
        std::uint32_t DefaultRenderCallback()override{throw std::logic_error("unexpected Combat hand default callback");}
        void InvertMatrix(std::uint32_t destination,std::uint32_t source)override{
            if(destination!=root+16u || source!=handframe+16u || !hand_atomic)throw std::invalid_argument("Combat hand inverse target");
            if(!rw::Matrix::invert(&root_frame->matrix,&hand_atomic->getFrame()->matrix))throw std::runtime_error("Combat hand hook matrix inverse failed");
        }
        void UpdateFrame(std::uint32_t value)override{if(value!=root)throw std::invalid_argument("Combat hand Frame");root_frame->updateObjects();}
        void RotateMatrix(std::uint32_t value,std::uint32_t axis,float angle,std::uint32_t mode)override{
            if(value!=root+16u || mode!=2u || (axis!=0x84493cu && axis!=0x844948u))throw std::invalid_argument("Combat hand rotation");
            const rw::V3d direction=axis==0x84493cu?rw::V3d{1,0,0}:rw::V3d{0,0,1};root_frame->matrix.rotate(&direction,angle,rw::COMBINEPOSTCONCAT);
        }
        void ProcessUserData(std::uint32_t value,std::string_view,std::uint32_t frame)override{
            if(value!=context || frame!=root || root_frame->getParent())throw std::logic_error("Combat hand Frame parent invalid");
            parent->addChild(root_frame);attached=true;
        }
        std::uint32_t HideHookAtomics(std::uint32_t value)override{
            if(value!=clump)throw std::invalid_argument("Combat hand hide hooks");
            const auto& bindings=*item.source.render_bindings;
            if(!bindings.geometry_user_data)throw std::logic_error("Combat hand hook metadata absent");
            for(std::size_t i=0;i<bindings.atomics.size();++i){
                const auto geometry=bindings.atomics[i].geometry;
                for(const auto& data:bindings.geometry_user_data->at(geometry))if(data.format==3)for(const auto& name:data.strings)
                    if(name.size()>5 && RwHookPrefixMatches(name,"hook_"))item.originalAtomics.at(i)->setRenderCB(&Identity);
            }
            return clump;
        }
    } runtime(item,hook_frame,child_frame);
    try{(void)ActorAnimationBinding::Update(Runtime::component,Runtime::context,hook,animationId,runtime);}
    catch(...){if(runtime.attached)child_frame->removeChild();throw;}
    Check(child_frame->getParent()==hook_frame,"Combat hand Frame did not attach to requested hook");
}
void NativeActorResource::DetachCombatHand(NativeActorResource& child,std::string_view hook){
    const auto atomic=portable::FindActorHookAtomic(impl_->source,hook);
    Check(atomic && *atomic<impl_->originalAtomics.size(),"Combat hand detach hook unavailable");
    auto* parent=impl_->originalAtomics[*atomic]->getFrame();auto* frame=child.impl_->clump->getFrame();
    Check(parent && frame && frame->getParent()==parent,"Combat hand detach parent mismatch");frame->removeChild();
}
portable::Matrix NativeActorResource::AttachedWorldMatrix()const{
    auto* frame=impl_->clump->getFrame();Check(frame && frame->getParent(),"Combat hand Frame is not attached");
    // HAnim can publish a new parent LTM directly without dirtying this
    // attached subtree. Recompute the weapon and its effect hooks from it.
    frame->updateObjects();
    return Numeric(*frame->getLTM());
}
std::vector<portable::Matrix> NativeActorResource::SetOriginalPose(const portable::AnimationClip* clip,float seconds){
    auto& owner=*impl_;
    Check(!owner.source.borrowed_skin_bind_frames,"native actor: shadow borrows main pose");
    Check(std::isfinite(seconds)&&seconds>=0 && (!clip?seconds==0:std::isfinite(clip->duration)&&seconds<=clip->duration),"native actor: original sample time out of range");
    auto* h=owner.originalHierarchy;
    std::shared_ptr<rw::Animation> nextAnimation;
    if(clip){
        Check(h && clip->original_bytes && clip->duration>0,"native actor: original ANM/hierarchy absent");
        if(owner.animationBytes!=clip->original_bytes){
            nextAnimation=owner.AnimationResource(*clip);
        }
        const auto* animation=nextAnimation?nextAnimation.get():owner.animation.get();
        Check(animation && animation->duration==clip->duration,"native actor: original ANM duration differs");
    }
    // Allocate/validate the returned bind-frame space before changing the owner.
    std::vector<portable::Matrix> frames;
    portable::SampleActorClipFrames(owner.source,nullptr,0,portable::AnimationTimeMode::clamp,frames);
    if(clip){
        if(nextAnimation){owner.animation.swap(nextAnimation);owner.animationBytes=clip->original_bytes;}
        h->flags|=rw::HAnimHierarchy::UPDATEMODELLINGMATRICES|rw::HAnimHierarchy::UPDATELTMS|rw::HAnimHierarchy::LOCALSPACEMATRICES;
        Check(h->interpolator->setCurrentAnim(owner.animation.get()),"native actor: original animation rejected");
        h->interpolator->addTime(seconds);h->updateMatrices();owner.originalMatricesValid=true;
        for(int i=0;i<h->numNodes;++i)frames[owner.source.dff_source->hierarchy[i]]=Numeric(h->matrices[i]);
        if(owner.spatialRegistrations)SpatialRoot()->updateObjectsOnly();
    }else{
        // Root placement is a separate actual event, so preserve its current
        // instance while restoring all non-root bind modelling matrices.
        for(int i=1;i<owner.indexedFrames.list.numFrames;++i)
            owner.indexedFrames.list.frames[i]->matrix=owner.bindModelling[i];
        SpatialRoot()->updateObjects();
    }
    SetFrames(frames);return frames;
}
std::vector<portable::Matrix> NativeActorResource::SetOriginalBlendPose(const portable::AnimationClip& from,const portable::AnimationClip& to,float weight){
    auto& owner=*impl_;auto* h=owner.originalHierarchy;
    Check(!owner.source.borrowed_skin_bind_frames,"native actor: shadow borrows main pose");
    Check(h && owner.animation && h->interpolator->currentAnim==owner.animation.get(),"native actor: blend target has no selected original animation");
    Check(std::isfinite(weight)&&weight>=0&&weight<=1,"native actor: original blend weight out of range");
    Check(from.original_bytes && to.original_bytes && std::isfinite(from.duration)&&from.duration>0 &&
        std::isfinite(to.duration)&&to.duration>0,"native actor: original blend source absent");
    // Prepare both sources transactionally. The callback's sign mutation remains
    // on the owned interpolators, never in caller-owned immutable CPK bytes.
    const bool replace=owner.blendSources[0].bytes!=from.original_bytes||owner.blendSources[1].bytes!=to.original_bytes;
    std::array<BlendSource,2> next;
    if(replace){next[0].Load(from,h,owner.AnimationResource(from));next[1].Load(to,h,owner.AnimationResource(to));}
    else Check(owner.blendSources[0].animation->duration==from.duration&&owner.blendSources[1].animation->duration==to.duration,
        "native actor: original blend source duration differs");
    std::vector<portable::Matrix> frames;
    portable::SampleActorClipFrames(owner.source,nullptr,0,portable::AnimationTimeMode::clamp,frames);
    if(replace)owner.blendSources.swap(next);
    Check(h->interpolator->blend(owner.blendSources[0].interpolator.get(),owner.blendSources[1].interpolator.get(),weight),
        "native actor: original interpolator blend rejected");
    h->flags|=rw::HAnimHierarchy::UPDATEMODELLINGMATRICES|rw::HAnimHierarchy::UPDATELTMS|rw::HAnimHierarchy::LOCALSPACEMATRICES;
    h->updateMatrices();owner.originalMatricesValid=true;
    for(int i=0;i<h->numNodes;++i)frames[owner.source.dff_source->hierarchy[i]]=Numeric(h->matrices[i]);
    if(owner.spatialRegistrations)SpatialRoot()->updateObjectsOnly();
    SetFrames(frames);return frames;
}
portable::ActorPoseResult NativeActorResource::ApplyAnimationEvent(const portable::ActorPoseEvent& event){
    using Operation=portable::ActorPoseOperation;using Role=portable::ActorPoseInterpolator;
    auto& owner=*impl_;auto* h=owner.originalHierarchy;
    Check(h&&!owner.source.borrowed_skin_bind_frames,"native actor: original event hierarchy absent");
    if(event.operation==Operation::select){
        Check(event.clip!=nullptr,"native actor: animation selection clip absent");
        Check(event.interpolator==Role::target||event.interpolator==Role::from||event.interpolator==Role::to,"native actor: foreign interpolator role");
        auto loaded=owner.AnimationResource(*event.clip);
        if(event.interpolator==Role::target){
            Check(h->interpolator->setCurrentAnim(loaded.get()),"native actor: target animation selection rejected");
            owner.animation=std::move(loaded);owner.animationBytes=event.clip->original_bytes;
        }else{
            BlendSource next;next.Load(*event.clip,h,std::move(loaded));
            std::swap(owner.blendSources[event.interpolator==Role::from?0:1],next);
        }
        return {{},owner.animation?std::optional<float>(h->interpolator->currentTime):std::nullopt};
    }
    Check(event.interpolator==Role::target&&owner.animation&&h->interpolator->currentAnim==owner.animation.get(),"native actor: event target unselected");
    switch(event.operation){
    case Operation::set_time:{
        Check(std::isfinite(event.value)&&event.value>=0&&event.value<=owner.animation->duration,"native actor: absolute animation time out of range");
        // The public SDK absolute-time API applies a rounded delta, rather
        // than assigning the requested float. Reuse librw sampling primitives
        // at that observed clock; do not overwrite its interpolator afterward.
        const float delta=event.value-h->interpolator->currentTime;
        const float effective=h->interpolator->currentTime+delta;
        Check(h->interpolator->setCurrentAnim(owner.animation.get()),"native actor: absolute animation reset rejected");
        h->interpolator->addTime(effective);return {{},h->interpolator->currentTime};
    }
    case Operation::add_time:
        Check(std::isfinite(event.value)&&event.value>=0&&h->interpolator->currentTime+event.value<=owner.animation->duration,"native actor: animation delta out of range");
        h->interpolator->addTime(event.value);return {{},h->interpolator->currentTime};
    case Operation::blend:
        Check(owner.blendSources[0].interpolator&&owner.blendSources[1].interpolator,"native actor: event blend sources unselected");
        Check(h->interpolator->blend(owner.blendSources[0].interpolator.get(),owner.blendSources[1].interpolator.get(),event.value),"native actor: event blend rejected");
        return {{},h->interpolator->currentTime};
    case Operation::update_matrices:{
        std::vector<portable::Matrix> frames;
        portable::SampleActorClipFrames(owner.source,nullptr,0,portable::AnimationTimeMode::clamp,frames);
        h->flags|=rw::HAnimHierarchy::UPDATEMODELLINGMATRICES|rw::HAnimHierarchy::UPDATELTMS|rw::HAnimHierarchy::LOCALSPACEMATRICES;
        h->updateMatrices();owner.originalMatricesValid=true;
        for(int i=0;i<h->numNodes;++i)frames[owner.source.dff_source->hierarchy[i]]=Numeric(h->matrices[i]);
        if(owner.spatialRegistrations)SpatialRoot()->updateObjectsOnly();
        SetFrames(frames);return {std::move(frames),h->interpolator->currentTime};
    }
    default:throw std::runtime_error("native actor: unsupported animation event");
    }
}
std::size_t NativeActorResource::SetFrames(std::span<const portable::Matrix> frames){
    std::size_t writes{};
    for(std::size_t i=0;i<impl_->nodes.size();++i)writes+=SetAtomicFrames(i,frames);
    return writes;
}
std::size_t NativeActorResource::SetAtomicFrames(std::size_t index,std::span<const portable::Matrix> frames){
    std::size_t writes{};
    if(const auto& node=impl_->nodes.at(index))for(int bone=0;bone<node->hierarchy->numNodes;++bone){
        const auto frame=node->rigid?node->frame:impl_->source.dff_source->hierarchy.at(bone);
#ifdef __SWITCH__
        // rw::Matrix is plain data. Compare the complete live representation,
        // not a cached generation: borrowed hierarchies and animation owners
        // may have changed it since the queued snapshot was captured.
        static_assert(sizeof(rw::Matrix)==64);
        const auto& source=frames[frame];
        auto& live=node->hierarchy->matrices[bone];
        // Matrix() copies these four triples and zeroes every RW flag/pad.
        // Compare those exact output bits directly; only construct the 64-byte
        // temporary when the live hierarchy actually differs.
        const bool equal=live.flags==0 && live.pad1==0 && live.pad2==0 && live.pad3==0 &&
            std::memcmp(&live.right,source.data(),12)==0 &&
            std::memcmp(&live.up,source.data()+4,12)==0 &&
            std::memcmp(&live.at,source.data()+8,12)==0 &&
            std::memcmp(&live.pos,source.data()+12,12)==0;
        if(!equal){
            live=Matrix(source);
            ++writes;
        }
#else
        node->hierarchy->matrices[bone]=Matrix(frames[frame]);
        ++writes;
#endif
    }
    return writes;
}
void NativeActorResource::SetAtomicGeometryFlags(std::size_t index,std::span<const std::uint32_t> flags){
    const auto geometry=impl_->source.render_bindings->atomics.at(index).geometry;
    auto* native=impl_->geometries.at(geometry);
    Check(native!=nullptr,"native actor: frozen Atomic geometry absent");
    native->flags=(native->flags&~0x60u)|(flags[geometry]&0x60u);
}
void NativeActorResource::SetGeometryFlags(std::span<const std::uint32_t> flags){
    for(std::size_t i=0;i<impl_->geometries.size();++i)if(auto* geometry=impl_->geometries[i])geometry->flags=(geometry->flags&~0x60u)|(flags[i]&0x60u);
}
void NativeActorResource::Render(std::span<const portable::DrawAppearance> appearance){
    // nodes are in original prepend order, not librw's append-stream order.
    // Within each Atomic consume the original BinMesh order, retaining source
    // draw IDs only as keys into the game's appearance snapshot.
    for(std::size_t i=0;i<impl_->nodes.size();++i)RenderAtomic(i,appearance);
}
bool NativeActorResource::AtomicDrawable(std::size_t index)const{return bool(impl_->nodes.at(index));}
bool NativeActorResource::AtomicRenderEnabled(std::size_t index)const{return (impl_->originalAtomics.at(index)->object.object.flags&4u)!=0;}
void NativeActorResource::SetFrustumCallbacks(bool enabled){impl_->frustum->SetEnabled(enabled);}
bool NativeActorResource::HasFrustumCallbacks()const{return impl_->frustum->HasWrapper();}
bool NativeActorResource::FrustumCollisionAllowed()const{return impl_->frustum->CollisionAllowed();}
void NativeActorResource::DispatchFrustum(std::size_t atomic,const std::function<portable::Matrix()>& matrix,const std::function<void()>& continuation){impl_->frustum->Dispatch(atomic,matrix,continuation);}
void NativeActorResource::SetMaterialColor(std::uint32_t packed){
    rw::RGBA color{};auto* channels=reinterpret_cast<rw::uint8*>(&color);
    for(unsigned i=0;i<4;++i)channels[i]=static_cast<rw::uint8>(packed>>(8*i));
    for(auto* geometry:impl_->geometries)if(geometry){
        if((geometry->flags&8u)!=0u)geometry->flags|=0x40u;
        for(int i=0;i<geometry->matList.numMaterials;++i)geometry->matList.materials[i]->color=color;
    }
}
void NativeActorResource::SetEnvironmentMap(const portable::Texture& texture,float coefficient,bool framebufferAlpha){
    Check(std::isfinite(coefficient) && coefficient>=0.f,"native actor: invalid environment coefficient");
    const auto& owner=*impl_;
    std::set<rw::Material*> materials;
    for(const auto& node:owner.nodes){
        if(!node)continue;
        Check(node->rigid,"native actor: environment mapping requires a rigid source");
        auto& list=node->atomic->geometry->matList;
        for(int i=0;i<list.numMaterials;++i){
            auto* material=list.materials[i];
            const auto effect=rw::MatFX::getEffects(material);
            Check(effect==rw::MatFX::NOTHING || effect==rw::MatFX::ENVMAP,
                "native actor: conflicting environment material effect");
            materials.insert(material);
        }
    }
    Check(!materials.empty(),"native actor: environment map has no material");
    Owner<rw::Texture> map(CreateTexture(texture));
    for(auto* material:materials){
        rw::MatFX::setEffects(material,rw::MatFX::ENVMAP);
        auto* effect=rw::MatFX::get(material);
        effect->setEnvFrame(nullptr);
        effect->setEnvTexture(map.get());
        effect->setEnvCoefficient(coefficient);
        effect->setEnvFBAlpha(framebufferAlpha);
    }
    for(const auto& node:owner.nodes){
        if(!node)continue;
        rw::MatFX::enableEffects(node->atomic);
        // The renderer transports original rigid poses in a one-bone
        // palette. MatFX must not discard that pose when selecting a pipeline.
        rw::Skin::setPipeline(node->atomic,1);
    }
}
void NativeActorResource::SetFaceTexture(const portable::Texture& texture,std::string_view name){
    Check(!name.empty() && name.size()<=31,"native actor: invalid face texture name");
    const auto& bindings=*impl_->source.render_bindings;
    if(!bindings.geometry_user_data)return;
    rw::Material* face=nullptr;
    // RpClumpForAllAtomics traverses the clump's prepend order.
    for(std::size_t i=impl_->originalAtomics.size();i-->0 && !face;){
        const auto geometryIndex=bindings.atomics.at(i).geometry;
        for(const auto& entry:bindings.geometry_user_data->at(geometryIndex)){
            if(entry.format!=3)continue;
            for(const auto& value:entry.strings)if(value.size()>4 && value.compare(0,4,"FACE")==0){
                auto* geometry=impl_->originalAtomics.at(i)->geometry;
                Check(geometry && geometry->matList.numMaterials>0 && geometry->matList.materials[0],"native actor: FACE material missing");
                face=geometry->matList.materials[0];break;
            }
            if(face)break;
        }
    }
    if(!face)return;
    if(!impl_->faceMaterial){impl_->faceMaterial=face;if(auto* baseline=face->texture){baseline->addRef();impl_->faceBaseline.reset(baseline);}}
    Check(impl_->faceMaterial==face,"native actor: FACE material changed");
    Owner<rw::Texture> replacement(CreateTexture(texture));
    Check(bool(replacement),"native actor: FACE texture upload failed");
    std::memcpy(replacement->name,name.data(),name.size());replacement->name[name.size()]=0;
    face->setTexture(replacement.get());
    impl_->faceTexture=std::move(replacement);
    impl_->faceTextureAlpha=TextureHasOriginalAlpha(texture);
}
void NativeActorResource::RestoreFaceTexture(){
    if(!impl_->faceMaterial || !impl_->faceBaseline)return;
    impl_->faceMaterial->setTexture(impl_->faceBaseline.get());impl_->faceTexture.reset();impl_->faceTextureAlpha=false;
}
void NativeActorResource::SetLegTexture(const portable::Texture& texture,std::string_view name){
    Check(!name.empty() && name.size()<=31,"native actor: invalid leg texture name");
    auto& owner=*impl_;
    const auto& bindings=*owner.source.render_bindings;
    // GameObject_ProcessAtomicData2 (0x443BD0) uses the first material of
    // the first clump atomic with the indexed LEG user-data string.
    if(!owner.legMaterial && bindings.geometry_user_data){
        for(std::size_t i=owner.originalAtomics.size();i-->0 && !owner.legMaterial;){
            const auto geometryIndex=bindings.atomics.at(i).geometry;
            const auto& entries=bindings.geometry_user_data->at(geometryIndex);
            for(std::size_t n=0;n<entries.size();++n){
                const auto& entry=entries[n];
                if(entry.format!=3 || n>=entry.strings.size())continue;
                const auto& marker=entry.strings[n];
                if(marker.size()<=3 || !std::string_view(marker).starts_with("LEG"))continue;
                auto* geometry=owner.originalAtomics.at(i)->geometry;
                Check(geometry && geometry->matList.numMaterials>0 && geometry->matList.materials[0],
                    "native actor: LEG material missing");
                owner.legMaterial=geometry->matList.materials[0];
                if(auto* baseline=owner.legMaterial->texture){
                    baseline->addRef();
                    owner.legBaseline.reset(baseline);
                }
                break;
            }
        }
    }
    if(!owner.legMaterial || !owner.legBaseline)return;
    Owner<rw::Texture> replacement(CreateTexture(texture));
    Check(bool(replacement),"native actor: LEG texture upload failed");
    std::memcpy(replacement->name,name.data(),name.size());replacement->name[name.size()]=0;
    owner.legMaterial->setTexture(replacement.get());
    owner.legTexture=std::move(replacement);
    owner.legTextureAlpha=TextureHasOriginalAlpha(texture);
}
void NativeActorResource::RestoreLegTexture(){
    auto& owner=*impl_;
    if(!owner.legTexture)return;
    owner.legMaterial->setTexture(owner.legBaseline.get());
    owner.legTexture.reset();
}
void NativeActorResource::RefreshAlphaBindings(){
    const auto& source=impl_->source;
    Check(bool(source.dff_source),"native actor: alpha classification requires original DFF");
    const auto& textures=source.dff_source->textures;
    std::vector<bool> next;next.reserve(impl_->originalAtomics.size());
    for(const auto* atomic:impl_->originalAtomics){
        Check(atomic && atomic->geometry,"native actor: alpha classification geometry missing");
        next.push_back(GeometryHasOriginalAlpha(*atomic->geometry,[&](const rw::Texture* texture){
            if(texture==impl_->faceTexture.get())return impl_->faceTextureAlpha;
            if(texture==impl_->legTexture.get())return impl_->legTextureAlpha;
            const auto found=std::find_if(textures.begin(),textures.end(),[&](const auto& item){return Key(item.name)==Key(texture->name);});
            Check(found!=textures.end(),"native actor: classification texture not retained");
            Check(found->texture!=portable::ActorDffTexture::MissingTexture && found->texture<source.mesh.textures.size(),
                  "native actor: classification texture binding is invalid");
            return TextureHasOriginalAlpha(source.mesh.textures[found->texture]);
        }));
    }
    impl_->alphaBindings=std::move(next);
}
std::vector<portable::DrawAppearance> NativeActorResource::FreezeAtomicAppearance(std::size_t index,std::span<const portable::DrawAppearance> appearance)const{
    std::vector<portable::DrawAppearance> result;
    if(!appearance.empty()){
        if(const auto& node=impl_->nodes.at(index)){
            result.reserve(node->meshDraws.size());for(auto draw:node->meshDraws)result.push_back(appearance[draw]);
        }
    } else if(const auto& node=impl_->nodes.at(index)){
        const auto& geometry=*node->atomic->geometry;const auto* meshes=geometry.meshHeader->getMeshes();
        result.reserve(node->meshDraws.size());
        for(std::size_t i=0;i<node->meshDraws.size();++i){
            portable::DrawAppearance item;item.visible=true;item.preserve_native_uv=true;
            const auto* color=reinterpret_cast<const rw::uint8*>(&meshes[i].material->color);
            for(unsigned c=0;c<4;++c)item.color[c]=float(color[c])/255.f;
            item.modulate_material=(geometry.flags&rw::Geometry::MODULATE)!=0;result.push_back(item);
        }
    }
    return result;
}
void NativeActorResource::RenderAtomic(std::size_t index,std::span<const portable::DrawAppearance> appearance,bool compact){
    if(const auto& node=impl_->nodes.at(index)){
        auto* atomic=node->atomic;auto& geometry=*atomic->geometry;
#if defined(RW_GL3)
        atomic->getPipeline()->instance(atomic);auto* header=static_cast<rw::gl3::InstanceDataHeader*>(geometry.instData);
        Check(header && header->platform==rw::PLATFORM_GL3,"native actor: GL3 instance missing");
        Check(header->numMeshes==node->meshDraws.size(),"native actor: mesh layout changed after Build");
        std::optional<ActorMaterialLights> lighting;
        if(!impl_->source.borrowed_skin_bind_frames)lighting.emplace(geometry);
        const auto draw=[&](rw::gl3::InstanceDataHeader* view){
            if(lighting)lighting->Draw(atomic,view);
            else rw::gl3::skinRenderCB(atomic,view);
        };
        const bool batch=PAL4_NATIVE_ACTOR_SKIN_BATCH_EMPTY&&appearance.empty()&&
                         (!lighting||!lighting->UsesMaterialLighting());
#if PAL4_NATIVE_ACTOR_SKIN_TRACE
        if(appearance.empty()&&!impl_->skinTraceReported[index]){
            impl_->skinTraceReported[index]=true;
            std::fprintf(stderr,"PAL4_NATIVE_ACTOR_SKIN atomic=%zu meshes=%u empty_appearance=1 batched=%d callbacks=%u\n",
                index,header->numMeshes,int(batch),unsigned(batch ? (header->numMeshes?1:0) : header->numMeshes));
        }
#endif
        if(batch){
            draw(header);
            return;
        }
        for(unsigned mesh=0;mesh<header->numMeshes;++mesh){
            auto& material=*header->inst[mesh].material;
            const auto d=compact?mesh:node->meshDraws[mesh];
            if(!appearance.empty()&&!appearance[d].visible)continue;
            if(lighting)lighting->SelectMaterial(material);
            const auto color=material.color;const auto flags=geometry.flags;
            struct Restore {rw::Material& material;rw::Geometry& geometry;rw::RGBA color;rw::uint32 flags;~Restore(){material.color=color;geometry.flags=flags;}} restore{material,geometry,color,flags};
            if(!appearance.empty()){material.color=Color(appearance[d].color);if(appearance[d].modulate_material.value_or(true))geometry.flags|=rw::Geometry::MODULATE;else geometry.flags&=~rw::Geometry::MODULATE;}
            SkinUvScope uv(material,appearance.empty()?nullptr:&appearance[d]);
            auto view=*header;view.numMeshes=1;view.inst=header->inst+mesh;draw(&view);
        }
#elif defined(RW_VULKAN)
        auto* header=geometry.meshHeader;
        Check(header&&header->numMeshes==node->meshDraws.size(),"Vulkan actor: mesh layout changed after Build");
        std::optional<vulkan::ScopedAtomicAmbient> ambient;
        if(node->objectAmbient)ambient.emplace();
        if(appearance.empty()){
            atomic->render();
            return;
        }
        auto* meshes=header->getMeshes();
        // A per-mesh draw sees the original geometry and skin palette with a
        // single visible BinMesh range. Restore before releasing the callback
        // so shared geometry and deferred pose owners see the original mesh.
        std::vector<rw::uint32> counts;
        counts.reserve(header->numMeshes);
        for(unsigned mesh=0;mesh<header->numMeshes;++mesh)counts.push_back(meshes[mesh].numIndices);
        struct RestoreMeshes {
            rw::Mesh* meshes;
            const std::vector<rw::uint32>& counts;
            ~RestoreMeshes(){for(std::size_t i=0;i<counts.size();++i)meshes[i].numIndices=counts[i];}
        } restoreMeshes{meshes,counts};
        for(unsigned mesh=0;mesh<header->numMeshes;++mesh)meshes[mesh].numIndices=0;
        for(unsigned mesh=0;mesh<header->numMeshes;++mesh){
            const auto draw=compact?mesh:node->meshDraws[mesh];
            if(!appearance[draw].visible||!counts[mesh])continue;
            auto& material=*meshes[mesh].material;
            struct RestoreMaterial {
                rw::Material& material;
                rw::Geometry& geometry;
                rw::RGBA color;
                rw::uint32 flags;
                ~RestoreMaterial(){material.color=color;geometry.flags=flags;}
            } restore{material,geometry,material.color,geometry.flags};
            const auto& style=appearance[draw];
            material.color=Color(style.color);
            if(style.modulate_material.value_or(true))geometry.flags|=rw::Geometry::MODULATE;
            else geometry.flags&=~rw::Geometry::MODULATE;
            SkinUvScope uv(material,&style);
            meshes[mesh].numIndices=counts[mesh];
            atomic->render();
            meshes[mesh].numIndices=0;
        }
#endif
    }
}
}
