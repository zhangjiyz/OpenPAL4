#pragma once
#include "core/combat/combat_player_model_cache.h"
#include <array>
#include <functional>
#include <memory>
#include <string>

namespace pal4::portable {
class ArenaSource;
class EffectTextures;
class ParticleRandom;
class RenderBackend;
class ActorRenderer;
class SceneRenderQueue;
struct PlayerSlot;
struct EquipmentInstance;
struct CombatHandLoadRequest {
    bool right{};
    std::string hook;
    // Model, texture, primary/dialog/secondary effect text, in original order.
    std::array<std::string,5> text;
    std::uint32_t role_slot{};
    // true selects the original PALWeapon package; false selects PALObject.
    bool alternate_resource{true};
};
class ICombatPlayerHandModels {
public:
    virtual ~ICombatPlayerHandModels()=default;
    // Must own the actual component resource and parent-frame association.
    virtual std::uint32_t Load(CombatPlayerModel&,ICombatSceneModel&,const CombatHandLoadRequest&)=0;
};
// Owns original PALWeapon hand assets and their GPU renderers through the
// Player body's ICombatChildResources lifetime.
class CombatPlayerHandModels final:public ICombatPlayerHandModels {
public:
    explicit CombatPlayerHandModels(RenderBackend&);
    CombatPlayerHandModels(RenderBackend&,std::shared_ptr<ArenaSource>);
    ~CombatPlayerHandModels() override;
    CombatPlayerHandModels(const CombatPlayerHandModels&)=delete;
    CombatPlayerHandModels& operator=(const CombatPlayerHandModels&)=delete;
    // Bind the actual Combat world lease before actor creation. Every hand
    // resource must be destroyed before that lease is unbound.
    using HefReader=std::function<std::optional<std::vector<std::uint8_t>>(std::string_view)>;
    void BindHefServices(EffectTextures&,HefReader,ParticleRandom* = nullptr);
    void BindSource(std::shared_ptr<ArenaSource>);
    void UnbindSource();
    [[nodiscard]] bool HasSource() const noexcept;
    std::uint32_t Load(CombatPlayerModel&,ICombatSceneModel&,
                       const CombatHandLoadRequest&) override;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
class CombatPlayerEquipment final:public IPlayerCacheActivation {
public:
    // 539EA0 reads the current story (90DEC0), not a build version.
    CombatPlayerEquipment(ICombatPlayerHandModels&,std::function<std::int32_t()> story);
    void RefreshEquipment(CombatPlayerModel&,ICombatSceneModel&) override;
private:
    ICombatPlayerHandModels& hands_;std::function<std::int32_t()> story_;bool busy_{};
};
class ScenePlayerWeaponVisuals {
public:
    virtual ~ScenePlayerWeaponVisuals()=default;
    virtual void Render(SceneRenderQueue&)=0;
    virtual void Advance(float)=0;
};
std::unique_ptr<ScenePlayerWeaponVisuals> LoadScenePlayerWeaponVisuals(
    RenderBackend&,ActorRenderer&,std::shared_ptr<ArenaSource>,const PlayerSlot&,
    std::span<const EquipmentInstance>,EffectTextures*,CombatPlayerHandModels::HefReader,
    ParticleRandom* = nullptr);
}
