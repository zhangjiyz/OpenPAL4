#include "combat_model_pool_internal.h"
#include "core/resources/legacy_crc32.h"

namespace pal4::portable {
std::optional<std::vector<std::uint8_t>> CombatModelPool::Impl::ReadAnimationMember(
    ArenaSource& source,std::string_view member){
    const auto separator=member.find_last_of("/\\");
    if(separator==member.npos || !separator || separator+1==member.size())
        throw std::invalid_argument("invalid Combat model member");
    const auto model=member.substr(0,separator),file=member.substr(separator+1);
    auto data=source.ReadObjectMember("gamedata\\PALActor\\"+std::string(model)+"\\",file);
    if(model!="104" || file!="T06.amf" || !data || data->size()!=1728)return data;

    // Retail Lingsha (Qionghua garb): T06 contains the same five effects
    // as 103, but omits the eight ATK records that drive stunt 5512.
    // Match both original files, never replace a modded or repaired track.
    // Keep 104's mesh, ANM and AMD; only use the complete event stream.
    LegacyCrc32 crc;
    if(crc.ComputeAndStore(data->data(),1728)!=0x13c90641u)return data;
    auto complete=source.ReadObjectMember("gamedata\\PALActor\\103\\",file);
    if(complete && complete->size()==4384 && crc.ComputeAndStore(complete->data(),4384)==0xcd6ce9d9u)
        return complete;
    return data;
}

CombatModelPool::CombatModelPool(std::shared_ptr<ArenaSource> source,ICombatModelLifecycle& lifecycle)
    :impl_(std::make_unique<Impl>(std::move(source),lifecycle)){}
CombatModelPool::CombatModelPool(std::shared_ptr<ArenaSource> source,ICombatModelLifecycle& lifecycle,
    CombatActorRenderBindingFactory bindings)
    :impl_(std::make_unique<Impl>(std::move(source),lifecycle,std::move(bindings))){
    if(!impl_->render_bindings)throw std::invalid_argument("Combat renderer binding factory is required");
}
CombatModelPool::~CombatModelPool(){try{Clear();}catch(...){std::terminate();}}
std::size_t CombatModelPool::CachedCount() const noexcept{return impl_->cache.size();}
void CombatModelPool::Clear(){if(impl_->busy)throw std::logic_error("Combat model pool busy");while(!impl_->cache.empty())impl_->EvictOldest();}

}
