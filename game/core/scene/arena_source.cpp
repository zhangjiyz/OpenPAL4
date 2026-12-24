#include "core/resources/game_path.h"
#include "core/scene/arena_source.h"
#include "core/base/low_memory.h"
#include "core/scene/compact_texture.h"
#include "core/characters/actor_dff_source.h"
#include "core/resources/package.h"
#include "core/resources/clump_environment.h"
#include "core/resources/dff_collision.h"
#include "core/effects/image_texture.h"
#include "core/resources/texture_blocks.h"
#include "core/scene/bsp_scene.h"
#include "core/effects/world_material_filtering.h"
#include "core/characters/original_actor.h"
#include "core/characters/original_animation.h"
#include "core/effects/shadow_atomic_flags.h"
#include <algorithm>
#include <cstdint>
#include <deque>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <stdexcept>
#include <tuple>
#include <utility>
namespace pal4::portable {
namespace {
bool SafeActorComponent(std::string_view value){return !value.empty() && value.size()<=64 && value.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")==value.npos;}
}
struct ArenaSource::Impl {
    std::filesystem::path game_data,cache;ArenaAssetReader development;bool original_only{};
    std::shared_ptr<ShadowHookNames> shadow_names;
    std::unique_ptr<std::ifstream> stream;std::unique_ptr<PackageReader> package;
    struct ReadRecord {std::string member,source;std::size_t bytes{};};
    static constexpr std::size_t record_limit=4096;
    std::deque<ReadRecord> records;
    std::uint64_t dropped_records{};
    std::uint64_t animation_catalog_scans{},animation_catalog_cache_hits{};
    std::uint64_t animation_name_list_loads{},animation_names_enumerated{},animation_find_probes{};
    std::uint64_t animation_store_cache_hits{},animation_store_cache_creations{};
    std::map<std::tuple<const void*,std::string,std::vector<std::uint32_t>>,
        std::weak_ptr<OriginalAnimationStore>> animation_stores;
    std::uint64_t texture_cache_hits{},texture_cache_misses{},texture_cache_insertions{},texture_cache_evictions{};
    static constexpr std::size_t texture_cache_byte_limit=16u*1024u*1024u;
    static constexpr std::size_t texture_cache_entry_limit=128;
    std::uint64_t texture_cache_clock{};
    void Record(std::string member,std::string source,std::size_t bytes){
        if(records.size()==record_limit){records.pop_front();if(dropped_records<std::numeric_limits<std::uint64_t>::max())++dropped_records;}
        records.push_back({std::move(member),std::move(source),bytes});
    }
    struct Original {
        enum class TextureDecodeMode : std::uint8_t { fallback_auto, exact_png };
        struct CachedTexture {std::shared_ptr<const Texture> image;std::size_t bytes{};std::uint64_t last_use{};};
        using TextureMap=std::map<std::pair<std::string,TextureDecodeMode>,CachedTexture>;
        std::ifstream stream;PackageReader reader;
        std::optional<std::vector<std::string>> listed_files;
        std::vector<std::string> animation_files;
        bool animation_files_initialized{};
        std::map<std::string,std::vector<std::string>,std::less<>> animation_names;
        TextureMap textures;
        static std::ifstream Open(const std::filesystem::path& path){
            const auto resolved=ResolveOriginalPath(path);std::ifstream input(resolved,std::ios::binary);
            if(!input)throw std::runtime_error("cannot open original resource package: "+resolved.string());
            return input;
        }
        explicit Original(const std::filesystem::path& path):stream(Open(path)),reader(stream){}
        static std::size_t TextureBytes(const Texture& image) {
            auto total=image.rgba.size();
            if(image.blocks)for(const auto& level:image.blocks->levels){
                if(level.size()>std::numeric_limits<std::size_t>::max()-total)return std::numeric_limits<std::size_t>::max();
                total+=level.size();
            }
            return total;
        }
        const std::vector<std::string>& AnimationNames(const std::string& prefix,
            std::uint64_t& scans,std::uint64_t& cache_hits,std::uint64_t& list_loads,
            std::uint64_t& names_enumerated,std::uint64_t& find_probes) {
            if(const auto cached=animation_names.find(prefix);cached!=animation_names.end()){
                ++cache_hits;return cached->second;
            }
            ++scans;
            if(!listed_files){listed_files=reader.ListFiles();++list_loads;names_enumerated+=listed_files->size();}
            if(!animation_files_initialized){
                for(auto file:*listed_files){
                    if(file.size()<=4)continue;
                    auto extension=file.substr(file.size()-4);
                    for(auto& c:extension)if(c>='A' && c<='Z')c=static_cast<char>(c-'A'+'a');
                    if(extension==".anm")animation_files.push_back(std::move(file));
                }
                animation_files_initialized=true;
            }
            std::map<std::string,std::string> names;
            for(auto file:animation_files){
                ++find_probes;
                if(!reader.Find(prefix+file))continue;
                file.resize(file.size()-4);if(!SafeActorComponent(file))throw std::runtime_error("invalid original animation filename");
                auto key=file;for(auto& c:key)if(c>='a' && c<='z')c=static_cast<char>(c-'a'+'A');names.emplace(key,std::move(file));
            }
            if(names.size()>128)throw std::runtime_error("too many original actor animations");
            std::vector<std::string> result;result.reserve(names.size());
            for(const auto& entry:names)result.push_back(entry.second);
            return animation_names.emplace(prefix,std::move(result)).first->second;
        }
    };
    std::map<std::string,std::shared_ptr<Original>> originals;
    using ActorDffKey=std::pair<std::string,std::string>;
    static constexpr std::size_t actor_dff_provenance_limit=256;
    std::map<ActorDffKey,std::weak_ptr<const ActorDffSource>> actor_dff_provenance;
    void RememberActorDff(const std::string& package_name,const std::string& prefix,std::string_view model,
                          const std::shared_ptr<const ActorDffSource>& source) {
        std::erase_if(actor_dff_provenance,[](const auto& entry){return entry.second.expired();});
        const ActorDffKey key{package_name,prefix+std::string(model)+".dff"};
        if(actor_dff_provenance.contains(key) || actor_dff_provenance.size()<actor_dff_provenance_limit)
            actor_dff_provenance.insert_or_assign(key,source);
    }
    std::size_t TextureCacheBytes() const {
        std::size_t total=0;for(const auto& [package_name,archive]:originals){(void)package_name;for(const auto& [key,entry]:archive->textures){(void)key;total+=entry.bytes;}}
        return total;
    }
    std::size_t TextureCacheEntries() const {
        std::size_t total=0;for(const auto& [package_name,archive]:originals){(void)package_name;total+=archive->textures.size();}
        return total;
    }
    std::shared_ptr<const Texture> FindTexture(Original& archive,const std::string& request,Original::TextureDecodeMode mode) {
        const auto found=archive.textures.find({request,mode});
        if(found==archive.textures.end()){++texture_cache_misses;return {};}
        ++texture_cache_hits;found->second.last_use=++texture_cache_clock;return found->second.image;
    }
    void EvictOldestTexture() {
        Original* owner=nullptr;Original::TextureMap::iterator victim;
        for(auto& [package_name,archive]:originals){(void)package_name;
            for(auto it=archive->textures.begin();it!=archive->textures.end();++it)
                if(!owner || it->second.last_use<victim->second.last_use){owner=archive.get();victim=it;}
        }
        if(!owner)return;
        owner->textures.erase(victim);++texture_cache_evictions;
    }
    std::shared_ptr<const Texture> RememberTexture(Original& archive,const std::string& request,
        Original::TextureDecodeMode mode,Texture&& image) {
        const auto bytes=Original::TextureBytes(image);
        if(!bytes || bytes>texture_cache_byte_limit)return {};
        const auto key=std::make_pair(request,mode);
        if(const auto found=archive.textures.find(key);found!=archive.textures.end()){
            found->second.last_use=++texture_cache_clock;return found->second.image;
        }
        while(TextureCacheEntries()>=texture_cache_entry_limit || TextureCacheBytes()>texture_cache_byte_limit-bytes) {
            if(!TextureCacheEntries())return {};
            EvictOldestTexture();
        }
        auto cached=std::make_shared<const Texture>(std::move(image));
        archive.textures.emplace(key,Original::CachedTexture{cached,bytes,++texture_cache_clock});
        ++texture_cache_insertions;return cached;
    }
    std::shared_ptr<const Texture> ReadReflection(const std::string& member){
        if(!originals.contains("matfx.cpk")){
            const auto path=ResolveOriginalPath(game_data/"matfx.cpk");
            if(!std::filesystem::exists(path))return {};
            originals.emplace("matfx.cpk",std::make_shared<Original>(path));
        }
        auto& archive=originals.at("matfx.cpk");
        const auto mode=Original::TextureDecodeMode::fallback_auto;
        if(auto cached=FindTexture(*archive,member,mode))return cached;
        const auto data=archive->reader.ReadIfPresent(member);
        if(!data)return {}; // LoadTexture2 leaves reflection disabled on a missing image.
        Record(member,"matfx.cpk",data->size());
        auto image=DecodeOriginalTexture(*data,member.ends_with(".dds"));
        image.filter=TextureFilter::linear;
        image.address=TextureAddress::repeat;
        if(auto cached=RememberTexture(*archive,member,mode,std::move(image)))return cached;
        return std::make_shared<const Texture>(std::move(image));
    }
    Impl(std::filesystem::path g,std::filesystem::path c,ArenaAssetReader d):game_data(std::move(g)),cache(std::move(c)),development(std::move(d)){}
};
ArenaSource::ArenaSource(std::filesystem::path game,std::filesystem::path cache,ArenaAssetReader dev):impl_(std::make_shared<Impl>(std::move(game),std::move(cache),std::move(dev))){}
ArenaSource::ArenaSource(std::filesystem::path game):impl_(std::make_shared<Impl>(std::move(game),std::filesystem::path{},ArenaAssetReader{})){impl_->original_only=true;}
ArenaSource::~ArenaSource()=default;
namespace {
std::string ComponentPath(std::string_view value) {
    try{return NormalizeOriginalArenaMember(value);}
    catch(const std::exception& error){
        constexpr char hex[]="0123456789abcdef";std::string encoded;
        for(const unsigned char byte:value.substr(0,256)){encoded.push_back(hex[byte>>4]);encoded.push_back(hex[byte&15]);}
        throw std::invalid_argument(std::string(error.what())+" hex="+encoded+" length="+std::to_string(value.size()));
    }
}
std::pair<std::string,std::string> OriginalDirectory(std::string_view directory){
    auto path=ComponentPath(directory);std::string lower=path;std::transform(lower.begin(),lower.end(),lower.begin(),[](char c){return c>='A' && c<='Z'?static_cast<char>(c+'a'-'A'):c;});
    if(!lower.starts_with("gamedata\\"))throw std::invalid_argument("resource directory is outside gamedata");
    std::string package,prefix;
    if(lower.starts_with("gamedata\\palobject\\")){package="palobject.cpk";prefix=path.substr(19);}
    else if(lower.starts_with("gamedata\\palweapon\\")){package="palweapon.cpk";prefix=path.substr(19);}
    else if(lower.starts_with("gamedata\\palactor\\")){package="palactor.cpk";prefix=path.substr(18);}
    else if(lower.starts_with("gamedata\\palworld\\combatworld\\")){
        constexpr std::string_view base="gamedata\\palworld\\combatworld\\";
        const auto end=path.find('\\',base.size());
        if(end==std::string::npos || end==base.size())throw std::invalid_argument("incomplete Combat world directory");
        package="PALWorld/CombatWorld/"+lower.substr(base.size(),end-base.size())+".cpk";
        prefix=path.substr(base.size());
    }
    else if(lower.starts_with("gamedata\\palworld\\")){const auto end=path.find('\\',18);if(end==std::string::npos || end==18)throw std::invalid_argument("incomplete world directory");package="PALWorld/"+lower.substr(18,end-18)+".cpk";prefix=path.substr(end+1);}
    else throw std::invalid_argument("unsupported original resource package");
    if(!prefix.empty() && prefix.back()!='\\')prefix+='\\';
    return {package,prefix};
}
}
std::optional<std::vector<std::uint8_t>> ArenaSource::ReadSceneMember(std::string_view member) {
    auto& s=*impl_;const auto original=ComponentPath(member);
    if(!s.package){s.stream=std::make_unique<std::ifstream>(ResolveOriginalPath(s.game_data/"scenedata.cpk"),std::ios::binary);if(!*s.stream)throw std::runtime_error("cannot open original scenedata.cpk");s.package=std::make_unique<PackageReader>(*s.stream);}
    auto data=s.package->ReadIfPresent(original);if(!data)return {};
    s.Record(original,"scenedata.cpk",data->size());return data;
}
CollisionMesh ArenaSource::ReadOriginalCollision(std::string_view world,std::string_view scene) {
    const auto name=[](std::string_view value){return !value.empty() && value.size()<=64 && value.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_")==std::string_view::npos;};
    if(!name(world) || !name(scene))throw std::invalid_argument("invalid collision scene name");
    const auto base=std::string(world)+"\\"+std::string(scene)+"\\"+std::string(scene);
    auto floor=ReadSceneMember(base+"_floor.dff"),wall=ReadSceneMember(base+"_wall.dff");
    const auto upper=[](std::string_view value){std::string result(value);for(auto& c:result)if(c>='a'&&c<='z')c=static_cast<char>(c-'a'+'A');return result;};
    // Original Q06JH has its own floor and scene, but no wall member. RW
    // loads the movement clumps independently and leaves a missing wall null.
    // Keep every other missing pair strict until its own archive is evidenced.
    const bool known_wall_absent=upper(world)=="Q06" && upper(scene)=="Q06JH";
    if(!floor || (!wall && !known_wall_absent))throw std::runtime_error("original collision DFF is missing: "+base);
    CollisionMesh mesh;
    try{mesh.floor=ReadDffCollision(*floor);}catch(const std::exception& e){throw std::runtime_error(base+"_floor.dff: "+e.what());}
    if(wall)try{mesh.wall=ReadDffCollision(*wall);}catch(const std::exception& e){throw std::runtime_error(base+"_wall.dff: "+e.what());}
    if(mesh.floor.empty() || mesh.floor.size()+mesh.wall.size()>1000000)throw std::runtime_error("invalid original collision triangle count");
    return mesh;
}
OriginalSceneArchivePresence ArenaSource::ReadOriginalSceneArchivePresence(std::string_view world,std::string_view scene) const {
    const auto safe=[](std::string_view value){return !value.empty() && value.size()<=64 && value.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_")==std::string_view::npos;};
    if(!safe(world) || !safe(scene))throw std::invalid_argument("invalid scene archive presence request");
    const auto scene_world=std::string(world)+"\\"+std::string(scene)+"\\";
    auto [package,prefix]=OriginalDirectory("gamedata\\PALWorld\\"+std::string(world)+"\\"+std::string(scene)+"\\");
    const auto& s=*impl_;
    const auto world_archive=s.originals.find(package);
    if(!s.package || world_archive==s.originals.end() || !world_archive->second)
        throw std::logic_error("scene archive presence requires mounted scene and world archives");
    const auto floor=s.package->Find(ComponentPath(scene_world+std::string(scene)+"_floor.dff"));
    const auto bsp=world_archive->second->reader.Find(prefix+std::string(scene)+".bsp");
    if(!floor || !bsp)throw std::runtime_error("original floor/world package member is missing");
    return {
        bool(s.package->Find(ComponentPath(scene_world+std::string(scene)+"_intri.dff"))),
        bool(s.package->Find(ComponentPath(scene_world+"MiniMap.df"))),
        bool(world_archive->second->reader.Find(prefix+"MiniMap.df"))
    };
}
ArenaDescription ArenaSource::ReadOriginalDescription(std::string_view world,std::string_view scene,std::span<const OriginalSceneDefinition> scenes,std::string_view physical_scene) {
    const auto safe=[](std::string_view value){return !value.empty() && value.size()<=64 && value.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")==value.npos;};
    if(physical_scene.empty())physical_scene=scene;
    if(!safe(world) || !safe(scene) || !safe(physical_scene))throw std::invalid_argument("invalid original scene name");
    auto upper=[](std::string value){for(auto& c:value)if(c>='a' && c<='z')c=static_cast<char>(c-'a'+'A');return value;};
    const auto wanted_world=upper(std::string(world)),wanted_scene=upper(std::string(scene));ArenaDescription result;bool found=false;
    for(const auto& entry:scenes)if(upper(entry.world)==wanted_world && upper(entry.scene)==wanted_scene){if(found)throw std::runtime_error("duplicate original scene definition");found=true;result.id=entry.id;result.type=entry.type;result.earthball=entry.earthball;result.world=std::string(world);result.scene=std::string(physical_scene);result.title=entry.title;}
    if(!found)throw std::runtime_error("original scene definition missing");
    auto& s=*impl_;if(!s.package){s.stream=std::make_unique<std::ifstream>(ResolveOriginalPath(s.game_data/"scenedata.cpk"),std::ios::binary);if(!*s.stream)throw std::runtime_error("cannot open original scenedata.cpk");s.package=std::make_unique<PackageReader>(*s.stream);}
    std::map<std::string,std::string> candidates;
    const auto camera_directory=result.world+"\\"+result.scene+"\\";
    for(auto file:s.package->ListFiles()){if(file.size()<=4 || upper(file.substr(file.size()-4))!=".CAM" || !safe(file.substr(0,file.size()-4)))continue;const auto key=upper(file);if(s.package->Find(camera_directory+file))candidates.emplace(key,file);}
    if(candidates.size()>256)throw std::runtime_error("too many original cameras");
    for(const auto& entry:candidates)result.camera_files.push_back(entry.second);
    std::string lower=std::string(world);for(auto& c:lower)if(c>='A' && c<='Z')c=static_cast<char>(c-'A'+'a');const auto package="PALWorld/"+lower+".cpk";auto& source=s.originals[package];if(!source)source=std::make_unique<Impl::Original>(s.game_data/package);
    for(const auto* kind:{"trans","clip","clipNA","water","sky"})if(source->reader.Find(std::string(physical_scene)+"\\"+std::string(physical_scene)+"_"+kind+".dff"))result.environment_files.emplace_back(kind);
    result.object_collision_cache=true;result.event_collision_cache=true;return result;
}
Scene ArenaSource::ReadOriginalEnvironment(std::string_view world,std::string_view scene,std::string_view kind) {
    if(kind!="trans" && kind!="clip" && kind!="clipNA" && kind!="water" && kind!="sky")throw std::invalid_argument("invalid environment layer");
    const auto safe=[](std::string_view value){return !value.empty() && value.size()<=64 && value.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")==value.npos;};
    if(!safe(world) || !safe(scene))throw std::invalid_argument("invalid environment scene name");
    const auto directory="gamedata\\PALWorld\\"+std::string(world)+"\\"+std::string(scene)+"\\";
    const auto filename=std::string(scene)+"_"+std::string(kind)+".dff";auto dff=ReadObjectMember(directory,filename);
    if(!dff)throw std::runtime_error("original environment DFF missing: "+filename);
    Scene result;
    try{result=ReadDffEnvironment(*dff,[&](std::string_view name){return ReadOriginalTexture(directory,name);},
                                  true,true,kind!="water"&&kind!="sky",directory+filename);}
    catch(const std::exception& e){throw std::runtime_error(directory+std::string(scene)+"_"+std::string(kind)+".dff: "+e.what());}
    const auto bytes=ReadObjectMember(directory,"world.flr");
    const auto modes=ReadWorldMaterialModes(bytes?std::optional<std::span<const std::uint8_t>>(*bytes):std::nullopt);
    const auto slot=kind=="trans"?1:kind=="clip"?2:kind=="clipNA"?3:kind=="water"?4:5;
    if(auto uva=ReadObjectMember(directory,std::string(scene)+"_"+std::string(kind)+".uva"))
        result.uv_dictionary=std::make_shared<const std::vector<std::uint8_t>>(std::move(*uva));
    PrepareWorldTextureFiltering(result,modes[slot]);return result;
}
Texture ArenaSource::ReadOriginalTexture(std::string_view directory,std::string_view name) {
    auto texture=TryReadOriginalTexture(directory,name);
    if(!texture)throw std::runtime_error("original world texture missing: "+std::string(name));
    return std::move(*texture);
}
std::optional<Texture> ArenaSource::TryReadOriginalTexture(std::string_view directory,std::string_view name) {
    auto [package,prefix]=OriginalDirectory(directory);
    const auto texture_name=NormalizeOriginalTextureName(name);
    const auto first_candidate=texture_name+".dds";
    const auto key=prefix+texture_name;auto& source=impl_->originals[package];
    if(!source)source=std::make_shared<Impl::Original>(impl_->game_data/package);
    const auto mode=Impl::Original::TextureDecodeMode::fallback_auto;
    if(auto cached=impl_->FindTexture(*source,key,mode))return *cached;
    const auto read_texture=[&](std::string_view candidate){
        const auto member=prefix+std::string(candidate);
        auto data=source->reader.ReadIfPresent(member);
        if(data)impl_->Record(member,package,data->size());
        return data;
    };
    auto data=read_texture(first_candidate);
    if(!data)data=read_texture(texture_name+".png");
    if(!data)data=read_texture(texture_name);
    if(!data)return {};
    const bool dds=data->size()>=4 && (*data)[0]=='D' && (*data)[1]=='D' && (*data)[2]=='S' && (*data)[3]==' ';
    auto decoded=DecodeOriginalTexture(*data,dds);
    if(LowMemoryMode())CompactSceneTexture(decoded,128);
    if(auto cached=impl_->RememberTexture(*source,key,mode,std::move(decoded)))return *cached;
    return decoded;
}
Scene ArenaSource::ReadOriginalWorld(std::string_view world,std::string_view scene) {
    const auto safe=[](std::string_view value){return !value.empty() && value.size()<=64 && value.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")==value.npos;};
    if(!safe(world) || !safe(scene))throw std::invalid_argument("invalid world scene name");
    const auto directory="gamedata\\PALWorld\\"+std::string(world)+"\\"+std::string(scene)+"\\";
    auto bsp=ReadObjectMember(directory,std::string(scene)+".bsp");auto config=ReadObjectMember(directory,std::string(scene)+"_ltMap.cfg");
    if(!bsp)throw std::runtime_error("original BSP missing: "+directory+std::string(scene)+".bsp");
    // Original RpMaterialStreamRead keeps the material when TextureStreamRead
    // returns null. Missing diffuse resources therefore have no texture binding;
    // corrupt present images still propagate their decoder error.
    const auto texture=[&](std::string_view name){return TryReadOriginalTexture(directory,name);};
    Scene result;
    const auto lighting=config?std::optional<std::span<const std::uint8_t>>(*config):std::nullopt;
    try{result=ReadBspScene(*bsp,lighting,texture,texture);}catch(const std::exception& e){throw std::runtime_error(directory+std::string(scene)+".bsp: "+e.what());}
    const auto bytes=ReadObjectMember(directory,"world.flr");
    const auto modes=ReadWorldMaterialModes(bytes?std::optional<std::span<const std::uint8_t>>(*bytes):std::nullopt);
    if(auto uva=ReadObjectMember(directory,std::string(scene)+".uva"))
        result.uv_dictionary=std::make_shared<const std::vector<std::uint8_t>>(std::move(*uva));
    PrepareWorldTextureFiltering(result,modes[0]);return result;
}
Actor ArenaSource::ReadOriginalActorResource(std::string_view directory,std::string_view model,std::string_view variant,bool lazy_animations) {
    const auto safe=[](std::string_view value){return !value.empty() && value.size()<=64 && value.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")==value.npos;};
    if(!safe(model) || (!variant.empty() && !safe(variant)))throw std::invalid_argument("invalid actor resource name");
    Actor actor;std::vector<std::uint32_t> hierarchy;
    {
        auto dff=ReadObjectMember(directory,std::string(model)+".dff");if(!dff)throw std::runtime_error("original actor DFF missing: "+std::string(model));
        std::optional<std::vector<std::uint8_t>> replacement;std::shared_ptr<const Texture> cached_replacement;
        std::shared_ptr<Impl::Original> texture_archive;std::string replacement_key;
        if(!variant.empty()){
            auto [package,prefix]=OriginalDirectory(directory);
            replacement_key=prefix+ComponentPath(std::string(variant)+".png");auto& source=impl_->originals[package];
            if(!source)source=std::make_shared<Impl::Original>(impl_->game_data/package);
            texture_archive=source;
            cached_replacement=impl_->FindTexture(*texture_archive,replacement_key,Impl::Original::TextureDecodeMode::exact_png);
            if(!cached_replacement)replacement=ReadObjectMember(directory,std::string(variant)+".png");
        }
        const bool has_replacement=bool(cached_replacement)||replacement.has_value();
        const auto [source_package,source_prefix]=OriginalDirectory(directory);
        const bool original_495=source_package=="palactor.cpk" && source_prefix=="495\\" && model=="495";
        try{actor=ReadOriginalActor(*dff,[&](std::string_view name){return ReadOriginalTexture(directory,name);},
            has_replacement?variant:std::string_view{},[&]{
                if(cached_replacement)return *cached_replacement;
                auto decoded=DecodeOriginalTexture(*replacement,false);
                if(LowMemoryMode())CompactSceneTexture(decoded,128);
                if(auto cached=impl_->RememberTexture(*texture_archive,replacement_key,Impl::Original::TextureDecodeMode::exact_png,
                    std::move(decoded)))return *cached;
                return decoded;
            },false,nullptr,{},source_package=="palobject.cpk" ? ActorDffGeometryPolicy::scene_object :
                                                ActorDffGeometryPolicy::strict,[&](std::string_view name){
                // Shipped PALActor 495 names this nonexistent material image;
                // RW accepts the null texture and retains the original material.
                // Decode failures and every other missing texture remain errors.
                if(!original_495 || name!="Map #36")return false;
                return !TryReadOriginalTexture(directory,name).has_value();
            });}
        catch(const std::exception& e){throw std::runtime_error(std::string(directory)+std::string(model)+".dff: "+e.what());}
        auto [package,prefix]=OriginalDirectory(directory);
        // VK's environment path requires a rigid, lit, prelit clump with normals.
        // Keep other material pipelines on their existing path.
        if(package=="palobject.cpk" && has_replacement &&
           std::ranges::none_of(actor.dff_source->geometry_skinned,[](bool skin){return skin;}) &&
           std::ranges::all_of(actor.render_bindings->geometry_flags,[](auto flags){return (flags&0x38u)==0x38u;})){
            const auto name=std::string(model)+"_"+std::string(variant)+".eff";
            try{
                if(const auto config=ReadObjectMember(directory,name)){
                    const auto env=ReadClumpEnvironment(*config,true);
                    if(env && env->coefficient>0.f){
                        if(auto map=impl_->ReadReflection(env->member)){
                            auto bound=std::make_shared<ActorDffSource>(*actor.dff_source);
                            bound->environment=std::move(map);
                            bound->environment_coefficient=env->coefficient;
                            actor.dff_source=std::move(bound);
                        }
                    }
                }
            }catch(const std::exception& e){
                throw std::runtime_error(std::string(directory)+name+": "+e.what());
            }
        }
        impl_->RememberActorDff(package,prefix,model,actor.dff_source);
        // ReadOriginalActor already parsed this DFF's own HAnim mapping.
        hierarchy=actor.dff_source->hierarchy;
    }
    PrepareActorTextureFiltering(actor);
    PrepareActorGeometryFlags(actor);
    if(hierarchy.empty())return actor;
    if(lazy_animations){
        auto catalog=CreateOriginalAnimations(directory,std::move(hierarchy));
        for(const auto& name:catalog.names)actor.clips.push_back({name,0,{}});
        actor.clip_loader=[store=std::move(catalog.store)](std::string_view name){return store->Get(name);};
        return actor;
    }
    auto [package,prefix]=OriginalDirectory(directory);auto& source=impl_->originals.at(package);const auto& names=source->AnimationNames(prefix,impl_->animation_catalog_scans,impl_->animation_catalog_cache_hits,impl_->animation_name_list_loads,impl_->animation_names_enumerated,impl_->animation_find_probes);
    std::uint64_t key_bytes=0;
    for(const auto& name:names){auto data=ReadObjectMember(directory,name+".anm");if(!data)throw std::runtime_error("original actor animation disappeared");auto clip=ReadOriginalAnimation(*data,name,hierarchy);for(const auto& track:clip.tracks){key_bytes+=std::uint64_t(track.keys.size())*sizeof(AnimationKey);if(key_bytes>256ull*1024*1024)throw std::runtime_error("original actor animation budget exceeded");}actor.clips.push_back(std::move(clip));}
    return actor;
}
ObjectCollisionGeometry ArenaSource::ReadOriginalObjectCollision(const SceneGob& gob,
    const std::shared_ptr<const ActorDffSource>& actor_dff_source) {
    if(!SafeActorComponent(gob.model))throw std::invalid_argument("invalid original object collision model");
    auto [package,prefix]=OriginalDirectory(gob.resource_directory);
    const auto member=prefix+gob.model+".dff";
    const auto found=impl_->actor_dff_provenance.find({package,member});
    if(actor_dff_source && found!=impl_->actor_dff_provenance.end() && found->second.lock()==actor_dff_source)
        try{return ReadDffObjectCollision(actor_dff_source->bytes,false,ObjectMorphPolicy::base_target);}catch(const std::exception& e){throw std::runtime_error(member+" collision: "+e.what());}
    const auto bytes=ReadObjectMember(gob.resource_directory,gob.model+".dff");
    if(!bytes)throw std::runtime_error("original object collision DFF is missing: "+gob.model);
    try{return ReadDffObjectCollision(*bytes,false,ObjectMorphPolicy::base_target);}catch(const std::exception& e){throw std::runtime_error(member+" collision: "+e.what());}
}
std::optional<Actor> ArenaSource::ReadOriginalShadowActorResource(std::string_view directory,std::string_view model,const Actor& main) {
    if(!SafeActorComponent(model))throw std::invalid_argument("invalid shadow actor resource name");
    const auto dff=ReadObjectMember(directory,std::string(model)+"_shadow.dff");if(!dff)return {};
    const auto mainDff=ReadObjectMember(directory,std::string(model)+".dff");
    if(!mainDff)throw std::runtime_error("shadow actor main DFF missing");
    const auto mainHierarchy=ReadDffAnimationHierarchy(*mainDff);
    if(mainHierarchy.empty())throw std::runtime_error("shadow skin requires its original main HAnim hierarchy");
    auto shadow=ReadOriginalActor(*dff,[&](std::string_view name){return ReadOriginalTexture(directory,name);},{},{},true,&main,mainHierarchy);
    // No PrepareActorTextureFiltering/GeometryFlags here: original LoadShadow
    // loads a separate dictionary and bypasses main-clump preparation.
    return shadow;
}
OriginalAnimationCatalog ArenaSource::OpenOriginalAnimations(std::string_view directory,std::string_view model) {
    if(!SafeActorComponent(model))throw std::invalid_argument("invalid actor resource name");
    const auto dff=ReadObjectMember(directory,std::string(model)+".dff");
    if(!dff)throw std::runtime_error("original actor DFF missing: "+std::string(model));
    return CreateOriginalAnimations(directory,ReadDffAnimationHierarchy(*dff));
}
std::shared_ptr<ShadowHookNames> ArenaSource::ReadOriginalShadowHookNames(){
    if(!impl_->shadow_names){
        auto names=std::make_shared<ShadowHookNames>();
        if(!names->Load(ResolveOriginalPath(impl_->game_data/"Common/rpHookNameTable.hnt")))throw std::runtime_error("original shadow hook names missing");
        impl_->shadow_names=std::move(names);
    }
    return impl_->shadow_names;
}
OriginalAnimationCatalog ArenaSource::CreateOriginalAnimations(std::string_view directory,std::vector<std::uint32_t> hierarchy) {
    if(hierarchy.empty())return {};
    auto [package,prefix]=OriginalDirectory(directory);
    auto& cached=impl_->originals[package];if(!cached)cached=std::make_shared<Impl::Original>(impl_->game_data/package);
    auto archive=cached;
    OriginalAnimationCatalog result;result.names=archive->AnimationNames(prefix,impl_->animation_catalog_scans,impl_->animation_catalog_cache_hits,impl_->animation_name_list_loads,impl_->animation_names_enumerated,impl_->animation_find_probes);
    const auto key=std::make_tuple(static_cast<const void*>(archive.get()),prefix,hierarchy);
    std::erase_if(impl_->animation_stores,[](const auto& entry){return entry.second.expired();});
    if(const auto found=impl_->animation_stores.find(key);found!=impl_->animation_stores.end())
        result.store=found->second.lock();
    if(result.store)++impl_->animation_store_cache_hits;
    else {
        std::weak_ptr<Impl> observer=impl_;
        result.store=std::make_shared<OriginalAnimationStore>(std::move(hierarchy),result.names,
            [archive,prefix,package,observer](std::string_view name){
                const auto member=prefix+std::string(name)+".anm";auto data=archive->reader.Read(member);
                if(auto owner=observer.lock())owner->Record(member,package,data.size());
                return data;
            });
        impl_->animation_stores.insert_or_assign(key,result.store);
        ++impl_->animation_store_cache_creations;
    }
    return result;
}
std::optional<std::vector<std::uint8_t>> ArenaSource::ReadObjectMember(std::string_view directory,std::string_view member) {
    auto [package,prefix]=OriginalDirectory(directory);auto file=ComponentPath(member);
    auto& s=*impl_;auto& source=s.originals[package];if(!source)source=std::make_shared<Impl::Original>(s.game_data/package);
    const auto original=prefix+file;auto data=source->reader.ReadIfPresent(original);if(!data)return {};
    s.Record(original,package,data->size());return data;
}
std::size_t ArenaSource::ReleaseUnusedArchives() {
    auto& archives=impl_->originals;std::size_t released=0;
    if(impl_->package || impl_->stream){impl_->package.reset();impl_->stream.reset();++released;}
    for(auto it=archives.begin();it!=archives.end();){
        if(!it->second || it->second.use_count()==1){
            const auto& package=it->first;
            std::erase_if(impl_->actor_dff_provenance,[&](const auto& entry){return entry.first.first==package;});
            it=archives.erase(it);++released;
        }
        else ++it;
    }
    return released;
}
std::vector<std::uint8_t> ArenaSource::Read(std::string_view member) {
    if(!member.starts_with("arena/") || member.size()>256 || member.find("..")!=std::string_view::npos || member.find("//")!=std::string_view::npos || member.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-/.")!=std::string_view::npos)
        throw std::invalid_argument("invalid arena resource member");
    const auto first=member.find('/',6),second=first==std::string_view::npos?first:member.find('/',first+1);
    if(first==std::string_view::npos || second==std::string_view::npos || first==6 || second==first+1 || second+1==member.size())throw std::invalid_argument("incomplete arena resource member");
    const auto suffix=std::filesystem::path(member).extension().string();auto& s=*impl_;
    std::vector<std::uint8_t> data;std::string source;
    if(suffix==".npc" || suffix==".gob" || suffix==".mst" || suffix==".pwy" || suffix==".evf" || suffix==".cam") {
        if(!s.package){
            s.stream=std::make_unique<std::ifstream>(ResolveOriginalPath(s.game_data/"scenedata.cpk"),std::ios::binary);
            if(!*s.stream)throw std::runtime_error("cannot open original scenedata.cpk");
            s.package=std::make_unique<PackageReader>(*s.stream);
        }
        std::string original(member.substr(6));std::replace(original.begin(),original.end(),'/','\\');
        data=s.package->Read(original);source="scenedata.cpk";
    } else {
        if(suffix!=".p4d" && suffix!=".p4s" && suffix!=".p4c" && suffix!=".p4a" && suffix!=".p4g")throw std::invalid_argument("unsupported arena cache member");
        if(s.original_only)throw std::runtime_error("converted arena resources are disabled in original-only mode");
        const auto path=s.cache/std::string(member);
        if(std::filesystem::exists(path)){
            std::ifstream input(path,std::ios::binary|std::ios::ate);if(!input)throw std::runtime_error("cannot open arena cache "+std::string(member));
            const auto length=input.tellg();if(length<=0 || length>384ll*1024*1024)throw std::runtime_error("invalid arena cache length "+std::string(member));
            data.resize(static_cast<std::size_t>(length));input.seekg(0);
            if(!input.read(reinterpret_cast<char*>(data.data()),static_cast<std::streamsize>(data.size())))throw std::runtime_error("truncated arena cache "+std::string(member));
            source="user-cache";
        } else if(s.development){data=s.development(member);source="development-assets";}
        else throw std::runtime_error("missing arena cache "+std::string(member));
    }
    s.Record(std::string(member),source,data.size());return data;
}
void ArenaSource::WriteReport(std::ostream& out) const {
    out<<"{\"reads\":[";bool first=true;
    for(const auto& r:impl_->records){if(!first)out<<',';first=false;out<<"{\"member\":"<<std::quoted(r.member)<<",\"source\":"<<std::quoted(r.source)<<",\"bytes\":"<<r.bytes<<'}';}
    out<<"],\"dropped_reads\":"<<impl_->dropped_records<<",\"animation_catalog_scans\":"<<impl_->animation_catalog_scans
       <<",\"animation_catalog_cache_hits\":"<<impl_->animation_catalog_cache_hits
       <<",\"animation_name_list_loads\":"<<impl_->animation_name_list_loads
       <<",\"animation_names_enumerated\":"<<impl_->animation_names_enumerated
       <<",\"animation_find_probes\":"<<impl_->animation_find_probes
       <<",\"animation_store_cache_hits\":"<<impl_->animation_store_cache_hits
       <<",\"animation_store_cache_creations\":"<<impl_->animation_store_cache_creations
       <<",\"original_texture_cache_hits\":"<<impl_->texture_cache_hits
       <<",\"original_texture_cache_misses\":"<<impl_->texture_cache_misses
       <<",\"original_texture_cache_insertions\":"<<impl_->texture_cache_insertions
       <<",\"original_texture_cache_evictions\":"<<impl_->texture_cache_evictions;
    out<<",\"original_texture_cache_entries\":"<<impl_->TextureCacheEntries()
       <<",\"original_texture_cache_bytes\":"<<impl_->TextureCacheBytes()
       <<",\"cache_invalidation_implemented\":false}";
}
}
