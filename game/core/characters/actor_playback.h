#pragma once
#include "core/characters/actor.h"
#include "core/characters/actor_pose_events.h"
#include "core/characters/animation_string_table.h"
#include <functional>
#include <array>
#include <cstdint>
#include <iosfwd>
#include <memory>
#include <span>
namespace pal4::portable {
using ActorMemberReader=std::function<std::optional<std::vector<std::uint8_t>>(std::string_view)>;
using ActorMessageCallback=std::function<void(std::span<const std::byte>)>;
using ActorClipLoader=std::function<std::shared_ptr<const AnimationClip>(std::string_view)>;
class ActorPlayback {
public:
    ActorPlayback(const Actor& actor,std::string model,ActorMemberReader read,ActorMessageCallback fallback={},bool retain_source_for_diagnostics=false,ActorClipLoader clip_loader={},ActorPoseConsumer pose_consumer={});
    ~ActorPlayback();
    ActorPlayback(const ActorPlayback&)=delete;
    ActorPlayback& operator=(const ActorPlayback&)=delete;
    // 借用实际对象的31-word内嵌动画视图。调用方保留vtable和集合头字节，
    // 动作/暂停/HOLD等其余字段由此播放器独占发布；解绑后才能释放视图。
    std::uint64_t BindAnimationImage(std::span<std::uint32_t,31>,std::uint32_t logical_address,std::uint32_t clump_token);
    // 正常解绑恢复绑定前全部31个word。外部覆盖时仅解除借用并返回false，
    // 不覆盖错误现场；调用方不可将未恢复图像直接交给原动画析构。
    bool UnbindAnimationImage(std::uint64_t binding);
    bool OwnsAnimationImage(std::uint64_t binding) const;
    // Graphics retirement only: retain game state and the last published pose,
    // release the native producer. Mutations are rejected until rebind. Neither
    // operation emits events or samples a pose. The owner must restore the native
    // resource's exact state before rebind; rebind itself does not reconstruct it.
    void DetachPoseConsumer();
    void RebindPoseConsumer(ActorPoseConsumer consumer);
    [[nodiscard]] bool PoseConsumerRequired() const noexcept;
    [[nodiscard]] bool PoseConsumerDetached() const noexcept;
    [[nodiscard]] bool CanDetachPoseConsumer() const noexcept;
    [[nodiscard]] bool CanRebindPoseConsumer() const noexcept;
    bool Select(std::string_view action);
    bool SelectCaseInsensitive(std::string_view action);
    bool SelectBlended(std::string_view action,float seconds);
    void Advance(float elapsed);
    ActorTimeSnapshot PrepareAdvance(float elapsed) const;
    void AdvancePrepared(float elapsed,const ActorTimeJob* prepared);
    // Original render-side embedded-animation callback; does not advance time.
    bool ProcessRenderAnimation(std::uint32_t camera);
    void SetRestart(bool enabled);
    [[nodiscard]] std::uint32_t RestartFlag() const;
    void SetRestartFlagBits(std::uint32_t value);
    void SetPause(bool enabled);
    // Combat action owners bind their AMF consumer after a model is created.
    // The fallback slot remains exclusive while this callback is installed.
    void BindMessageCallback(ActorMessageCallback callback);
    // Named AMF listeners, independent of HOLD and the task fallback (JO/JL).
    void BindFootsteps(std::function<void(unsigned)> callback);
    void SubscribeMessageCallback(const void* owner,ActorMessageCallback callback);
    void UnsubscribeMessageCallback(const void* owner);
    void UnbindMessageCallback();
    void Seek(float seconds);
    float Duration() const;
    bool Completed() const;
    void AttachHoldListener();
    void RemoveHoldListener();
    std::string_view MessageName() const;
    std::string_view Action() const;
    // Snapshot the current action's already-loaded original AMD entry. The
    // snapshot remains valid if a later animation replaces the current one.
    [[nodiscard]] std::optional<pal4::AnimationStringTableData> MessageParameters(std::string_view name) const;
    int Clip() const;
    [[nodiscard]] std::string_view ModelName() const noexcept;
    float Time() const;
    void Sample(std::vector<Vertex>& output,std::vector<Matrix>* frames=nullptr);
    void SampleFrames(std::vector<Matrix>& frames);
    void WriteReport(std::ostream& output,bool include_source=true) const;
private:struct Impl;std::unique_ptr<Impl> impl_;
};
}
