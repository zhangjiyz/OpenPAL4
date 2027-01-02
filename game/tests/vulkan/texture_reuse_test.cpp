#include "../../render/vulkan/effect_texture_cache.h"
#include "../../render/vulkan/sampled_image_retry.h"
#include "../../render/vulkan/texture_upload_pool.h"
#include <stdexcept>

namespace {
void Check(bool condition) {
    if(!condition)throw std::logic_error("Vulkan texture reuse contract failed");
}
using namespace pal4::vulkan;
constexpr auto limits=pal4::performance::policy;

constexpr bool ValidBudgets(){
    using namespace pal4::performance;
    for(const auto& p:{handheld,android,windows,linuxDesktop,macOS,iOS,fallback}){
        if(p.retainLeaderMovement &&
           (!p.leaderMovementWarmBytes || p.leaderMovementWarmBytes>p.leaderClipBytes))return false;
        if(p.patrolReads && (!p.patrolMemberBytes || p.patrolMemberBytes>p.patrolBytes))return false;
        if(p.reuseUploads && (p.uploadSlots<4 || !p.uploadMaxBytes ||
                             p.uploadMaxBytes>p.uploadBudgetBytes))return false;
        if(p.reuseEffects && (!p.effectTextureSlots || !p.effectTextureMaxBytes))return false;
        if(p.warmTextureBytes && p.warmTextureFrames<120)return false;
    }
    return true;
}
static_assert(ValidBudgets());

void CheckTiling(){
    namespace perf=pal4::performance;
    auto baseline=perf::android;
    baseline.reuseUploads=baseline.reuseEffects=false;
    baseline.warmTextureBytes=0;
    for(bool ui:{false,true})for(bool cached:{false,true})
        for(bool optimal:{false,true})for(bool linear:{false,true}){
            const bool oldAndroid=optimal && ((cached && !ui) || !linear);
            Check(UseOptimalTextureUpload(baseline,ui,cached,optimal,linear)==oldAndroid);
            Check(UseOptimalTextureUpload(perf::android,ui,cached,optimal,linear)==oldAndroid);
            Check(UseOptimalTextureUpload(perf::handheld,ui,cached,optimal,linear)==
                  (optimal && (ui || cached || !linear)));
            Check(UseOptimalTextureUpload(perf::fallback,ui,cached,optimal,linear)==(optimal && !linear));
        }
}

void CheckEffects() {
    EffectTextureCache<int> cache;
    int builds=0;
    const auto create=[&]{return std::make_shared<int>(++builds);};
    pal4::portable::Texture image{8,8,{},true};
    image.rgba.resize(256,7);
    auto first=cache.Acquire(image,create);
    auto copy=image;
    copy.rgba.Edit()[0]=7;
    if(!limits.reuseEffects){
        Check(first!=cache.Acquire(copy,create) && builds==2);
        return;
    }
    Check(first==cache.Acquire(copy,create) && builds==1);
    // Same sampled hash, different unsampled byte.
    copy.rgba.Edit()[0]=8;
    bool failed=false;
    try {
        cache.Acquire(copy,[]() -> std::shared_ptr<int> {
            throw std::runtime_error("failed effect texture creation");
        });
    } catch(const std::runtime_error&){failed=true;}
    Check(failed && first==cache.Acquire(image,create) && builds==1);
    auto other=cache.Acquire(copy,create);
    Check(other!=first && *first==1 && *other==2);
    copy.filter=pal4::portable::TextureFilter::nearest;
    auto nearest=cache.Acquire(copy,create);
    Check(nearest!=other);
    copy.address=pal4::portable::TextureAddress::clamp;
    auto clamped=cache.Acquire(copy,create);
    Check(clamped!=nearest);
    const std::weak_ptr<int> released=clamped;
    clamped.reset();
    Check(released.expired());
    Check(*cache.Acquire(copy,create)==5);

    // Entries never escape their backend. Rebuilding or evicting a hint
    // must not invalidate a texture still owned by the old effect.
    EffectTextureCache<int> another;
    Check(first!=another.Acquire(image,create) && *first==1);
    auto large=image;
    large.width=256;
    large.height=static_cast<std::uint32_t>(limits.effectTextureMaxBytes/(4*large.width));
    large.rgba.resize(large.width*large.height*4,0);
    Check(large.rgba.size()==limits.effectTextureMaxBytes);
    auto atLimit=cache.Acquire(large,create);
    Check(atLimit==cache.Acquire(large,create));
    ++large.height;
    large.rgba.resize(large.width*large.height*4,0);
    auto bypassed=cache.Acquire(large,create);
    Check(bypassed!=cache.Acquire(large,create));
}

void CheckSampledImagePressure(){
    constexpr auto oom=VK_ERROR_OUT_OF_DEVICE_MEMORY;
    for(const auto use:{SampledImageUse::prewarm,SampledImageUse::draw}){
        for(const auto first:{VK_SUCCESS,oom,VK_ERROR_OUT_OF_HOST_MEMORY,VK_ERROR_DEVICE_LOST,VK_ERROR_TOO_MANY_OBJECTS}){
            for(const auto second:{VK_SUCCESS,oom,VK_ERROR_DEVICE_LOST}){
                unsigned attempts=0,reclaims=0;
                const auto result=AllocateSampledImage(use,[&]{
                    Check(attempts==reclaims);
                    return ++attempts==1?first:second;
                },[&]{Check(attempts==1 && !reclaims);++reclaims;});
                const bool retry=use==SampledImageUse::draw && first==oom;
                Check(attempts==(retry?2u:1u) && reclaims==(retry?1u:0u));
                Check(result==(retry?second:first));
            }
        }
    }
    unsigned attempts=0;
    bool failed=false;
    try{
        (void)AllocateSampledImage(SampledImageUse::draw,[&]{++attempts;return oom;},
                                   []{throw std::runtime_error("queue drain failed");});
    }catch(const std::runtime_error&){failed=true;}
    Check(failed && attempts==1);
    for(const auto slots:{2u,4u}){
        Check(!CanReclaimSampledImage(0,0,slots,false));
        Check(!CanReclaimSampledImage(10,10,slots,true));
        Check(!CanReclaimSampledImage(10,11,slots,false));
        Check(CanReclaimSampledImage(10,9,slots,true));
        for(unsigned age=0;age<=slots+1;++age)
            Check(CanReclaimSampledImage(10,10-age,slots,false)==(age>=slots));
    }
}

void CheckUploads(){
    // No device calls: simulate already retired, inert blocks.
    TextureUploadPool uploads;
    const auto keep=[&](VkDeviceSize bytes,VkDeviceSize allocated=0) {
        TextureUpload t;
        t.capacity=bytes;
        t.allocated=allocated?allocated:bytes;
        const bool stored=uploads.KeepCompleted(t);
        Check(t.capacity==(stored?0:bytes));
        Check(t.allocated==(stored?0:(allocated?allocated:bytes)));
        return stored;
    };
    if(!limits.reuseUploads){
        Check(!keep(4096) && !uploads.Take(1).capacity);
        return;
    }
    Check(keep(65536) && keep(8192));
    Check(!uploads.Take(65537).capacity);
    Check(uploads.Take(4096).capacity==8192);
    Check(uploads.Take(65536).capacity==65536);
    Check(!keep(0) && !keep(4096,2048));
    Check(!keep(limits.uploadMaxBytes+1));
    Check(keep(limits.uploadMaxBytes));
    Check(uploads.Take(limits.uploadMaxBytes).capacity==limits.uploadMaxBytes);
    // Account for memory requirements rounded above the payload.
    Check(keep(4096,limits.uploadBudgetBytes) && !keep(4096));
    Check(uploads.Take(1).allocated==limits.uploadBudgetBytes);
    constexpr auto reserved=limits.uploadSlots/4;
    for(std::size_t i=0;i<limits.uploadSlots-reserved;++i)Check(keep(4096));
    Check(!keep(65536));
    for(std::size_t i=0;i<reserved;++i)Check(keep(208*207*4));
    Check(!keep(208*207*4));
    for(std::size_t i=0;i<limits.uploadSlots;++i)Check(uploads.Take(1).capacity!=0);
    Check(!uploads.Take(1).capacity);
}
}

int main(){
    CheckTiling();
    CheckEffects();
    CheckSampledImagePressure();
    CheckUploads();
}
