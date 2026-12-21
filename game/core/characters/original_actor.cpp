#include "core/characters/original_actor.h"
#include "core/characters/actor_dff_source.h"
#include "core/characters/original_animation.h"
#include "../effects/rw_binary.h"
#include "core/compat/rw_plugin_8451.h"
#include <algorithm>
#include <limits>
#include <map>
#include <set>
namespace pal4::portable {
namespace {
using namespace rw;
struct Triangle {std::uint16_t a,b,c,material;};
struct Skin {std::vector<std::array<std::uint8_t,4>> indices;std::vector<std::array<float,4>> weights;std::vector<Matrix> inverse;};
struct Geometry {std::vector<std::array<float,3>> points,normals;std::vector<std::uint32_t> colors;std::vector<std::array<float,2>> uv;std::vector<Triangle> triangles;std::vector<Material> materials;std::vector<std::uint32_t> material_ids;std::array<float,4> sphere{};std::optional<Skin> skin;bool empty_effect_morph{};};
struct Atomic {std::uint32_t frame,geometry,flags;};
void AddBudget(std::uint64_t& budget,std::uint64_t size){constexpr std::uint64_t limit=16ull*1024*1024;Need(size<=limit-budget,"actor user data exceeds budget");budget+=size;}
std::vector<ActorUserDataArray> ReadUserData(const Input& in,Chunk chunk,std::uint64_t& budget){
    auto p=chunk.begin;Range(p,4,chunk.end);const auto count=in.U32(p);p+=4;Need(count<=4096,"invalid DFF user data count");
    AddBudget(budget,std::uint64_t(count)*sizeof(ActorUserDataArray));std::vector<ActorUserDataArray> arrays;arrays.reserve(count);
    for(unsigned i=0;i<count;++i){Range(p,4,chunk.end);const auto length=in.U32(p);p+=4;Range(p,length,chunk.end);AddBudget(budget,std::uint64_t(length)+1);
        ActorUserDataArray array;array.name=in.Text(p,p+length);p+=length;Range(p,8,chunk.end);array.format=in.U32(p);const auto values=in.U32(p+4);p+=8;Need(values<=65536,"invalid DFF user data values");
        if(array.format==3){AddBudget(budget,std::uint64_t(values)*sizeof(std::string));array.strings.reserve(values);for(unsigned j=0;j<values;++j){Range(p,4,chunk.end);const auto n=in.U32(p);p+=4;Range(p,n,chunk.end);AddBudget(budget,std::uint64_t(n)+1);array.strings.push_back(in.Text(p,p+n));p+=n;}}
        else {Need(array.format==1 || array.format==2,"unsupported DFF user data type");Range(p,std::size_t(values)*4,chunk.end);AddBudget(budget,std::uint64_t(values)*sizeof(std::uint32_t));array.words.reserve(values);for(unsigned j=0;j<values;++j){array.words.push_back(in.U32(p));p+=4;}}
        arrays.push_back(std::move(array));
    }
    Need(p==chunk.end,"extra DFF user data");return arrays;
}
bool HasHook(const std::vector<ActorUserDataArray>& arrays,std::string_view prefix,bool hide){
    for(const auto& array:arrays)if(array.format==3){Need(array.strings.size()<=1,"multi-string hook user data is unverified");if(!array.strings.empty() && (!hide || array.strings[0].size()>5) && pal4::RwHookPrefixMatches(array.strings[0],prefix))return true;}
    return false;
}
Matrix Affine(const Input& in,std::size_t p){Matrix matrix{};for(unsigned i=0;i<16;++i)matrix[i]=static_cast<float>(in.Float(p+i*4));matrix[3]=matrix[7]=matrix[11]=0;matrix[15]=1;return matrix;}
bool EmptyEffectMorph(const Input& in,std::size_t begin,std::size_t end,unsigned vertices){
    // Retail hudie.dff stores two empty morphs with the exact same invalid
    // center and position bits, radius +0, and no projectable vertex.
    constexpr std::uint32_t sentinel=0x7ffffffau;
    if(!vertices || in.U32(begin)!=sentinel || in.U32(begin+4)!=sentinel ||
       in.U32(begin+8)!=sentinel || in.U32(begin+12)!=0 || in.U32(begin+16)!=1)return false;
    const auto count=std::size_t(vertices)*3;
    Range(begin+24,count*4,end);
    for(std::size_t i=0;i<count;++i)if(in.U32(begin+24+i*4)!=sentinel)return false;
    return true;
}
}
Actor ReadOriginalActor(std::span<const std::uint8_t> bytes,const std::function<Texture(std::string_view)>& texture,std::string_view diffuse_override,const std::function<Texture()>& override_texture,bool preserve_texture_sampler,const Actor* skin_source,std::span<const std::uint32_t> source_hierarchy,ActorDffGeometryPolicy geometry_policy){
    return ReadOriginalActor(bytes,texture,diffuse_override,override_texture,preserve_texture_sampler,skin_source,source_hierarchy,geometry_policy,{});
}
Actor ReadOriginalActor(std::span<const std::uint8_t> bytes,const std::function<Texture(std::string_view)>& texture,std::string_view diffuse_override,const std::function<Texture()>& override_texture,bool preserve_texture_sampler,const Actor* skin_source,std::span<const std::uint32_t> source_hierarchy,ActorDffGeometryPolicy geometry_policy,const std::function<bool(std::string_view)>& absent_texture){
    Input in(bytes);const auto root=in.ReadChunk(0,in.Size());Need(root.id==0x10 && root.end==in.Size(),"invalid actor DFF");const auto children=in.Children(root);const auto frame_chunks=in.Children(First(children,0x0e));const auto fs=First(frame_chunks,1);Range(fs.begin,4,fs.end);const auto frame_count=in.U32(fs.begin);Need(frame_count && frame_count<=1024,"invalid actor DFF frame count");Range(fs.begin+4,std::size_t(frame_count)*56,fs.end);
    Actor result;result.bind_normals.emplace();result.frames.reserve(frame_count);
    for(unsigned i=0;i<frame_count;++i){const auto p=fs.begin+4+std::size_t(i)*56;ActorFrame f{};f.parent=std::bit_cast<std::int32_t>(in.U32(p+48));Need(f.parent>=-1 && f.parent<static_cast<std::int32_t>(i),"invalid actor DFF frame parent");for(unsigned c=0;c<4;++c)for(unsigned r=0;r<3;++r)f.local[c*4+r]=static_cast<float>(in.Float(p+c*12+r*4));f.local[15]=1;result.frames.push_back(f);}
    Need((skin_source!=nullptr)==!source_hierarchy.empty(),"external actor skin source requires its original HAnim mapping");
    const auto hierarchy=skin_source?std::vector<std::uint32_t>(source_hierarchy.begin(),source_hierarchy.end()):ReadDffAnimationHierarchy(bytes);
    if(skin_source){std::vector<Matrix> bind;SampleActorClipFrames(*skin_source,nullptr,0,AnimationTimeMode::loop,bind);result.borrowed_skin_bind_frames=std::move(bind);}
    auto& bindings=result.render_bindings.emplace();bindings.material_surface_properties.emplace();bindings.material_uv_animations.emplace();auto& bounds=result.bind_vertices.emplace();std::uint64_t uv_budget=0;
    const auto gl=in.Children(First(children,0x1a));const auto gs=First(gl,1);Range(gs.begin,4,gs.end);const auto expected=in.U32(gs.begin);Need(expected && expected<=8192,"invalid actor geometry count");std::uint64_t user_budget=0;AddBudget(user_budget,std::uint64_t(expected)*sizeof(std::vector<ActorUserDataArray>));auto& user_data=bindings.geometry_user_data.emplace();user_data.reserve(expected);auto& atomic_frames=bindings.atomic_frames.emplace();std::vector<Geometry> geometries;std::size_t bound_count=0;
    for(const auto gc:gl){if(gc.id!=0x0f)continue;const auto parts=in.Children(gc);const auto s=First(parts,1);Range(s.begin,16,s.end);const auto flags=in.U32(s.begin),nt=in.U32(s.begin+4),nv=in.U32(s.begin+8),nm=in.U32(s.begin+12);Need((flags&2) && nm && nm<=1024 && nt<=1000000 && nv<=1000000 && bound_count+nv<=3000000,"invalid actor DFF geometry");bound_count+=nv;Geometry g;auto p=s.begin+16;
        if(flags&8){Range(p,std::size_t(nv)*4,s.end);for(unsigned i=0;i<nv;++i)g.colors.push_back(in.U32(p+i*4));p+=std::size_t(nv)*4;}
        unsigned uv=(flags>>16)&255;if(!uv)uv=(flags&0x80)?2:((flags&4)?1:0);Range(p,std::size_t(nv)*uv*8,s.end);if(uv)for(unsigned i=0;i<nv;++i)g.uv.push_back({std::bit_cast<float>(in.U32(p+i*8)),std::bit_cast<float>(in.U32(p+i*8+4))});p+=std::size_t(nv)*uv*8;
        // Original 788A09..788A23 decodes stream words (v1,v0,material,v2).
        // Match librw Geometry::streamRead; source winding is not host endianness.
        Range(p,std::size_t(nt)*8,s.end);for(unsigned i=0;i<nt;++i){const auto q=p+i*8;g.triangles.push_back({in.U16(q+2),in.U16(q),in.U16(q+6),in.U16(q+4)});}p+=std::size_t(nt)*8;
        for(unsigned m=0;m<nm;++m){
            Range(p,24,s.end);
            if(m==0){
                g.empty_effect_morph=geometry_policy==ActorDffGeometryPolicy::effect_clump && nm==1 && EmptyEffectMorph(in,p,s.end,nv);
                if(!g.empty_effect_morph)for(unsigned i=0;i<4;++i)g.sphere[i]=static_cast<float>(in.Float(p+i*4));
            }
            const auto positions=in.U32(p+16),normals=in.U32(p+20);p+=24;
            if(positions){Range(p,std::size_t(nv)*12,s.end);if(!m&&!g.empty_effect_morph)for(unsigned i=0;i<nv;++i)g.points.push_back({static_cast<float>(in.Float(p+i*12)),static_cast<float>(in.Float(p+i*12+4)),static_cast<float>(in.Float(p+i*12+8))});p+=std::size_t(nv)*12;}
            if(normals){Range(p,std::size_t(nv)*12,s.end);if(!m)for(unsigned i=0;i<nv;++i)g.normals.push_back({static_cast<float>(in.Float(p+i*12)),static_cast<float>(in.Float(p+i*12+4)),static_cast<float>(in.Float(p+i*12+8))});p+=std::size_t(nv)*12;}
        }
        Need(p==s.end && (g.empty_effect_morph || g.points.size()==nv) && g.sphere[3]>=0,"invalid actor DFF morph target");Need(!(flags&0x10u) || g.normals.size()==nv,"actor DFF NORMALS flag requires first-morph normals");
        const auto material_chunk=First(parts,8);g.materials=ReadMaterials(in,material_chunk);const auto material_header=First(in.Children(material_chunk),1);for(unsigned i=0;i<g.materials.size();++i){const auto ref=std::bit_cast<std::int32_t>(in.U32(material_header.begin+4+i*4));if(ref<0){g.material_ids.push_back(static_cast<std::uint32_t>(bindings.materials.size()));bindings.materials.push_back(g.materials[i].color);bindings.material_surface_properties->push_back(g.materials[i].surface_properties);AddBudget(uv_budget,sizeof(std::array<std::string,8>));for(const auto& name:g.materials[i].uv_animations)AddBudget(uv_budget,name.size());bindings.material_uv_animations->push_back(g.materials[i].uv_animations);}else{Need(std::size_t(ref)<g.material_ids.size(),"invalid shared actor material");g.material_ids.push_back(g.material_ids[ref]);}}
        if(g.empty_effect_morph)for(const auto& t:g.triangles)
            Need(t.a<nv && t.b<nv && t.c<nv && t.material<g.materials.size(),"invalid actor DFF triangle");
        for(const auto part:parts)if(part.id==3)for(const auto plugin:in.Children(part))if(plugin.id==0x116){Need(!g.skin,"duplicate actor skin");Range(plugin.begin,4,plugin.end);const auto bone_count=in.U8(plugin.begin),used=in.U8(plugin.begin+1);Need(bone_count && used && bone_count<=hierarchy.size(),"unsupported actor skin hierarchy");p=plugin.begin+4;Range(p,used,plugin.end);p+=used;Range(p,std::size_t(nv)*4+std::size_t(nv)*16+std::size_t(bone_count)*64,plugin.end);Skin skin;for(unsigned i=0;i<nv;++i){std::array<std::uint8_t,4> bones{};for(unsigned j=0;j<4;++j)bones[j]=in.U8(p+i*4+j);skin.indices.push_back(bones);}p+=std::size_t(nv)*4;for(unsigned i=0;i<nv;++i){std::array<float,4> weights{};float total=0;for(unsigned j=0;j<4;++j){weights[j]=static_cast<float>(in.Float(p+i*16+j*4));Need(weights[j]>=0 && (weights[j]==0 || skin.indices[i][j]<bone_count),"invalid actor skin weight");total+=weights[j];}Need(std::abs(total-1)<=.002f,"invalid actor skin weight sum");skin.weights.push_back(weights);}p+=std::size_t(nv)*16;for(unsigned i=0;i<bone_count;++i)skin.inverse.push_back(Affine(in,p+i*64));g.skin=std::move(skin);}
        std::vector<ActorUserDataArray> geometry_user_data;bool seen_user_data=false;
        for(const auto part:parts)if(part.id==3)for(const auto plugin:in.Children(part))if(plugin.id==0x11f){Need(!seen_user_data,"duplicate geometry user data plugin");seen_user_data=true;geometry_user_data=ReadUserData(in,plugin,user_budget);}
        user_data.push_back(std::move(geometry_user_data));bindings.geometry_materials.push_back(g.material_ids);bindings.geometry_flags.push_back(flags & ~0x00ff0000u);bounds.push_back(g.points);geometries.push_back(std::move(g));}
    Need(geometries.size()==expected,"actor DFF geometry count mismatch");std::set<std::string> original_textures;for(const auto& geometry:geometries)for(const auto& material:geometry.materials)if(!material.texture.empty())original_textures.insert(material.texture);bool replace=false;
    if(!diffuse_override.empty() && (original_textures.size()!=1 || *original_textures.begin()!=diffuse_override)){Need(original_textures.size()==1 && bool(override_texture),"actor texture override requires a uniform clump and image");replace=true;}
    std::vector<Atomic> atomics;for(const auto child:children)if(child.id==0x14){const auto s=First(in.Children(child),1);Range(s.begin,16,s.end);Atomic a{in.U32(s.begin),in.U32(s.begin+4),in.U32(s.begin+8)};Need(a.frame<result.frames.size() && a.geometry<geometries.size(),"invalid actor DFF atomic");atomics.push_back(a);}Need(!atomics.empty() && atomics.size()<=8192,"invalid actor DFF atomic count");
    AddBudget(user_budget,std::uint64_t(atomics.size())*sizeof(std::uint32_t));atomic_frames.reserve(atomics.size());
    for(auto it=atomics.rbegin();it!=atomics.rend();++it){const auto& g=geometries[it->geometry];Need(g.empty_effect_morph || !g.points.empty(),"empty actor atomic bounds geometry");result.atomic_spheres.push_back({it->frame,g.sphere,g.empty_effect_morph});bindings.atomics.push_back({it->geometry,it->flags});atomic_frames.push_back(it->frame);}
    std::map<std::string,std::int32_t> textures;std::uint64_t image_bytes=0;
    auto texture_id=[&](const std::string& name,std::uint32_t sampler,const std::string& mask){if(name.empty())return std::int32_t(-1);Need(bool(texture) && name.size()<=255 && name.find_first_of("\\/:")==name.npos && name.find("..") == name.npos,"invalid actor texture name");std::string key=name;for(auto& c:key)if(c>='A' && c<='Z')c=static_cast<char>(c-'A'+'a');if(auto it=textures.find(key);it!=textures.end())return it->second;if(absent_texture && absent_texture(name)){textures.emplace(key,-1);return std::int32_t(-1);}auto image=replace && name==diffuse_override?override_texture():texture(name);
        if(!mask.empty() && !image.original_dds){
            Need(mask.size()<=255 && mask.find_first_of("\\/:")==mask.npos && mask.find("..")==mask.npos,"invalid actor texture mask name");
            auto alpha=texture(mask);Need(alpha.width==image.width && alpha.height==image.height && alpha.rgba.size()==image.rgba.size(),"actor texture mask dimensions differ");
            image.alpha=false;for(std::size_t i=0;i<image.rgba.size();i+=4){image.rgba[i+3]=std::max({alpha.rgba[i],alpha.rgba[i+1],alpha.rgba[i+2]});image.alpha|=image.rgba[i+3]!=255;}image.blocks.reset();
        }
        if(preserve_texture_sampler){
            const auto filter=sampler&255u,u=(sampler>>8)&15u;
            auto v=(sampler>>12)&15u;if(!v)v=u;
            Need(filter>=1 && filter<=6 && u==v && (u==1 || u==3),"unsupported original actor texture sampler");
            constexpr std::array filters{TextureFilter::nearest,TextureFilter::linear,TextureFilter::nearest_mipmap_nearest,
                TextureFilter::linear_mipmap_nearest,TextureFilter::nearest_mipmap_linear,TextureFilter::trilinear};
            image.filter=filters[filter-1];image.address=u==3?TextureAddress::clamp:TextureAddress::repeat;
        }
        const auto size=std::uint64_t(image.width)*image.height*4;Need(image.width && image.height && image.width<=4096 && image.height<=4096 && image.rgba.size()==size && image_bytes+size<=256ull*1024*1024,"invalid actor texture");image_bytes+=size;const auto id=static_cast<std::int32_t>(result.mesh.textures.size());Need(id<4096,"too many actor textures");result.mesh.textures.push_back(std::move(image));textures.emplace(key,id);return id;};
    // RW texture stream loading walks geometry materials before Atomics;
    // dictionary cache hits retain the first texture sampler (refCount > 1).
    auto original=std::make_shared<ActorDffSource>();original->bytes.assign(bytes.begin(),bytes.end());original->hierarchy=hierarchy;
    original->scene_object=geometry_policy==ActorDffGeometryPolicy::scene_object;
    original->geometry_skinned.reserve(geometries.size());
    for(const auto& geometry:geometries){
        original->geometry_skinned.push_back(geometry.skin.has_value());
        for(const auto& material:geometry.materials)
            if(!material.texture.empty()){
                const auto id=texture_id(replace?std::string(diffuse_override):material.texture,material.texture_sampler,material.texture_mask);
                original->textures.push_back({material.texture,static_cast<std::uint32_t>(id),material.texture_mask});
            }
    }
    auto palette_id=[&](std::uint32_t frame,const Matrix& matrix){Need(frame<ActorSkinFrameCount(result),"invalid actor skin frame");for(std::size_t i=0;i<result.palettes.size();++i)if(result.palettes[i].frame==frame && result.palettes[i].inverse_bind==matrix)return static_cast<std::uint32_t>(i);Need(result.palettes.size()<65536,"too many actor palettes");result.palettes.push_back({frame,matrix});return static_cast<std::uint32_t>(result.palettes.size()-1);};
    const Matrix identity{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};result.mesh.saturation={1,1,1};result.mesh.minimum.fill(std::numeric_limits<float>::infinity());result.mesh.maximum.fill(-std::numeric_limits<float>::infinity());
    for(std::size_t ai=0;ai<atomics.size();++ai){const auto& a=atomics[ai];if(HasHook(user_data[a.geometry],"hook_",true) || !(a.flags&4))continue;const auto& g=geometries[a.geometry];if(g.empty_effect_morph)continue;std::vector<std::uint32_t> palette;if(g.skin){for(std::size_t i=0;i<g.skin->inverse.size();++i)palette.push_back(palette_id(hierarchy[i],g.skin->inverse[i]));}else palette.push_back(palette_id(a.frame,identity));
        struct Group {std::uint32_t material;std::vector<std::uint16_t> indices;};std::vector<Group> groups;
        for(const auto& t:g.triangles){Need(t.a<g.points.size() && t.b<g.points.size() && t.c<g.points.size() && t.material<g.materials.size(),"invalid actor DFF triangle");auto it=std::find_if(groups.begin(),groups.end(),[&](const auto& group){return group.material==t.material;});if(it==groups.end()){groups.push_back({t.material,{}});it=groups.end()-1;}it->indices.insert(it->indices.end(),{t.a,t.b,t.c});}
        for(const auto& group:groups){Need(!group.indices.empty() && result.mesh.vertices.size()+group.indices.size()<=3000000 && image_bytes+(result.mesh.vertices.size()+group.indices.size())*(sizeof(Vertex)+sizeof(SkinInfluence)+sizeof(std::array<float,3>))<=256ull*1024*1024,"actor DFF memory budget exceeded");const auto& material=g.materials[group.material];Draw draw{};draw.first=static_cast<std::uint32_t>(result.mesh.vertices.size());draw.count=static_cast<std::uint32_t>(group.indices.size());draw.diffuse=texture_id(replace && !material.texture.empty()?std::string(diffuse_override):material.texture,material.texture_sampler,material.texture_mask);draw.lightmap=-1;draw.uv_animations=material.uv_animations;for(unsigned j=0;j<4;++j)draw.color[j]=material.color[j]/255.f;
            for(const auto index:group.indices){Vertex v{};for(unsigned j=0;j<3;++j){v.position[j]=g.points[index][j];result.mesh.minimum[j]=std::min(result.mesh.minimum[j],v.position[j]);result.mesh.maximum[j]=std::max(result.mesh.maximum[j],v.position[j]);}if(!g.uv.empty())for(unsigned j=0;j<2;++j)v.uv0[j]=g.uv[index][j];const auto color=g.colors.empty()?0xffffffffu:g.colors[index];for(unsigned j=0;j<4;++j)v.color[j]=float((color>>(j*8))&255)/255.f;SkinInfluence influence{};if(g.skin){influence.weights=g.skin->weights[index];for(unsigned j=0;j<4;++j)influence.bones[j]=influence.weights[j]>0?palette[g.skin->indices[index][j]]:0;}else{influence.bones[0]=palette[0];influence.weights[0]=1;}result.mesh.vertices.push_back(v);result.influences.push_back(influence);result.bind_normals->push_back(g.normals.empty()?std::array<float,3>{}:g.normals[index]);}
            result.mesh.draws.push_back(draw);bindings.draws.push_back({static_cast<std::uint32_t>(atomics.size()-1-ai),group.material});}}
    Need(!result.mesh.vertices.empty() && !result.palettes.empty(),"actor DFF has no visible geometry");result.dff_source=std::move(original);return result;
}
std::optional<std::uint32_t> FindActorHookAtomic(const Actor& actor,std::string_view name){
    Need(actor.render_bindings && actor.render_bindings->geometry_user_data && actor.render_bindings->atomic_frames,"actor hook metadata absent");const auto& b=*actor.render_bindings;
    Need(b.geometry_user_data->size()==b.geometry_materials.size() && b.atomic_frames->size()==b.atomics.size(),"invalid actor hook metadata");
    for(std::size_t i=0;i<b.atomics.size();++i){const auto geometry=b.atomics[i].geometry;Need(geometry<b.geometry_user_data->size() && (*b.atomic_frames)[i]<actor.frames.size(),"invalid actor hook reference");if(HasHook((*b.geometry_user_data)[geometry],name,false))return static_cast<std::uint32_t>(i);}
    return {};
}
std::optional<std::uint32_t> FindActorHookFrame(const Actor& actor,std::string_view name){const auto atomic=FindActorHookAtomic(actor,name);if(!atomic)return {};return actor.render_bindings->atomic_frames->at(*atomic);}
}
