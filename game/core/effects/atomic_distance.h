#pragma once
#include "core/characters/actor.h"
#include "core/characters/actor_atomic_appearance.h"
#include <memory>
#include <span>
#include <map>

namespace pal4::portable {
struct ClumpDistanceSource;
// 引擎开关跨场景保持；实例的材质与插件状态跨GPU重建保持。
class DistanceOptimization {
public:
    DistanceOptimization();
    ~DistanceOptimization();
    DistanceOptimization(const DistanceOptimization&)=delete;
    DistanceOptimization& operator=(const DistanceOptimization&)=delete;
    void SetEnabled(bool enabled);
    void SetScaleOption(std::uint32_t option);
    void SetRenderMultiplier(unsigned multiplier);
    bool Enabled() const;
    float Threshold() const;
    void WriteReport(std::ostream& output) const;
private:
    friend class AtomicDistanceInstance;
    struct Impl;std::unique_ptr<Impl> impl_;
};
class AtomicDistanceInstance {
public:
    // 借用Actor，须比本实例长寿；旧缓存缺少映射时明确拒绝。
    AtomicDistanceInstance(const Actor& actor,DistanceOptimization& engine);
    AtomicDistanceInstance(const ClumpDistanceSource& source,DistanceOptimization& engine);
    ~AtomicDistanceInstance();
    AtomicDistanceInstance(const AtomicDistanceInstance&)=delete;
    AtomicDistanceInstance& operator=(const AtomicDistanceInstance&)=delete;
    std::span<const DrawAppearance> Evaluate(std::span<const Matrix> frames,const Matrix& model,
                                           std::array<float,3> camera);
    // World rendering selects geometric candidates before invoking8450. These
    // calls preserve material/plugin state for Atomics not visited this frame.
    void BeginWorldFrame(std::span<const Matrix> frames,std::array<float,3> camera);
    std::span<const DrawAppearance> EvaluateAtomic(std::size_t atomic);
    // Original actor callbacks consume the actual native Atomic LTM/camera
    // only when8450 requests them; no game-side matrix reconstruction.
    void BeginAtomicFrame();
    std::span<const DrawAppearance> EvaluateAtomic(const ActorAtomicContext&);
    std::span<const DrawAppearance> Appearance()const;
    bool CollisionAllowed(std::size_t atomic) const;
    // Applies the original clump-wide material color to this instance.
    void SetMaterialRgba(std::uint32_t rgba);
    bool SupportsMaterialFade() const noexcept;
    std::uint32_t GeometryFlags(std::size_t geometry) const;
    std::uint32_t MaterialRgba(std::size_t material) const;
    // Reapply the shared 8450 Atomic callbacks to this retained clump owner.
    void RegisterClump();
    void ResetClump();
    void WriteReport(std::ostream& output) const;
private:struct Impl;std::unique_ptr<Impl> impl_;
};
// Arena-owned CPU state. Rebinding an identical native resource after context
// loss retains plugin/material history; a different arena uses a new owner.
class EnvironmentDistanceState {
public:
    explicit EnvironmentDistanceState(DistanceOptimization& engine):engine_(engine){}
    struct Binding {
        std::shared_ptr<const ClumpDistanceSource> source;
        AtomicDistanceInstance instance;
        Binding(std::shared_ptr<const ClumpDistanceSource>,DistanceOptimization&);
    };
    std::shared_ptr<Binding> Bind(const std::string& kind,std::shared_ptr<const ClumpDistanceSource>);
private:
    DistanceOptimization& engine_;
    std::map<std::string,std::shared_ptr<Binding>> bindings_;
};
}
