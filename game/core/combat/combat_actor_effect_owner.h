#pragma once
#include "core/characters/actor_manager_effect_setup.h"
#include "core/characters/actor_manager_effect_cleanup.h"
#include <memory>

namespace pal4 {class NativeScriptEventRouter;}
namespace pal4::portable {
class CombatActorRegistry;class ObjectMemory;class EffectPlayback;
struct CombatActorAttachedEffect {std::uint32_t actor{},id{},group{};};
// The registry, actual Combat effect group, router and memory outlive this
// owner. Actor images come from the session's CombatActorStartMotion owner.
class CombatActorEffectOwner final {
public:
    CombatActorEffectOwner(CombatActorRegistry&,EffectPlayback&,pal4::NativeScriptEventRouter&,ObjectMemory&);
    ~CombatActorEffectOwner();
    CombatActorEffectOwner(const CombatActorEffectOwner&)=delete;
    CombatActorEffectOwner& operator=(const CombatActorEffectOwner&)=delete;
    pal4::IActorManagerEffectSetupRuntime& Setup(std::uint32_t actor,std::uint32_t image);
    pal4::IActorManagerEffectCleanupRuntime& Cleanup(std::uint32_t actor,std::uint32_t image);
    // The caller owns the returned effect handle and must release it before
    // retiring this actor's attachment entry.
    pal4::ActorEffectHandle CreateNamed(std::uint32_t actor,std::uint32_t image,
                                        std::string_view resource,std::string_view hook);
    // Existing actor setup supplies the image used by original slot 384.
    pal4::ActorEffectHandle CreateNamedForRegistered(std::uint32_t actor,
                                                      std::string_view resource,std::string_view hook);
    void RegisterDynamic(std::uint32_t actor,std::int32_t key,std::uint32_t effect,std::uint32_t group);
    // Binds the same live actor facet used by attachments to an existing effect
    // in this Combat group. The effect owns the actor lease until cached/released.
    void BindLiveTarget(std::uint32_t actor,std::uint32_t effect,std::uint32_t group);
    // Call before this group's Advance. Uses the actual current animated hook.
    void SyncAttachments();
    // Used during full Combat group teardown, before actor leases retire.
    void ClearOwnedEffects();
    void MarkSkillChanged(std::uint32_t actor);
    void ReplaceDynamicSkill(std::uint32_t actor,std::int32_t key,std::string_view resource,std::string_view hook);
    void ReleaseDynamicSkill(std::uint32_t actor,std::int32_t key);
    bool Uses(const CombatActorRegistry&) const noexcept;
    void RetireAll();
    bool OwnsAttachPayload(std::uint32_t) const noexcept;
    CombatActorAttachedEffect AttachPayload(std::uint32_t) const;
private:struct Impl;std::unique_ptr<Impl> impl_;
};
}
