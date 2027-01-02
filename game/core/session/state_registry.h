#pragma once
#include "core/combat/combat_state_lifecycle.h"
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>

namespace pal4::portable {
class CombatRuntimeOwner;
class ChapterStateRegistry;

// The actual host provides these operations; an unbound cursor, clock or game
// state is an error, not a successful transition.
class IChapterStateHost {
public:
    virtual ~IChapterStateHost()=default;
    virtual void RegisterStateLabelCleanup(std::uint32_t callback)=0;
    virtual void SetDefaultCursor()=0;
    virtual void LogStateExchange(std::string_view from,std::string_view to,std::uint32_t line)=0;
    virtual std::uint32_t TimeGetTime()=0;
    virtual void WriteGameStateWord(std::uint32_t offset,std::uint32_t value)=0;
    virtual void ValidateCombatServices() const=0;
    // Must verify that partial UI/camera/actor and other host Entry work has
    // actually been cleaned after a fault; it may throw while anything remains.
    virtual void ValidateCombatCleanup() const=0;
};
class IChapterState {
public:
    virtual ~IChapterState()=default;
    // Stable for the entire registered lifetime.
    [[nodiscard]] virtual std::uint32_t Id() const noexcept=0;
    virtual bool Enter(std::uint32_t previous,std::uint32_t argument)=0;
    virtual void Leave(std::uint32_t next)=0;
    virtual std::uint32_t Update(float elapsed)=0;
    virtual void Render(std::uint32_t frame)=0;
    [[nodiscard]] virtual bool NeedsLeave() const noexcept=0;
    [[nodiscard]] virtual bool CanRetire() const noexcept=0;
};

// PALGameIV owns state objects. Handles are local logical IDs; callbacks are
// synchronous and objects and the host must remain alive during dispatch.
class ChapterStateRegistry final {
public:
    struct FrameUpdate { std::uint32_t result{}; bool render{}; };
    explicit ChapterStateRegistry(IChapterStateHost&);
    ~ChapterStateRegistry();
    ChapterStateRegistry(const ChapterStateRegistry&)=delete;
    ChapterStateRegistry& operator=(const ChapterStateRegistry&)=delete;
    [[nodiscard]] CombatStateOwnerGeneration Register(std::shared_ptr<IChapterState>);
    [[nodiscard]] bool IsRegistered(std::uint32_t id,CombatStateOwnerGeneration generation) const;
    [[nodiscard]] std::optional<std::uint32_t> CurrentStateId() const;
    [[nodiscard]] bool Faulted() const noexcept;
    [[nodiscard]] bool Transition(std::uint32_t id,std::uint32_t argument);
    [[nodiscard]] std::uint32_t Update(float elapsed);
    [[nodiscard]] FrameUpdate UpdateFrame(float elapsed);
    [[nodiscard]] const IChapterState* CurrentStateIdentity() const;
    void Render(std::uint32_t frame);
    // After a fault, perform the remaining actual Leave if one is still due.
    // The host supplies the real shutdown/next state ID.
    void LeaveFaulted(std::uint32_t next);
    // The platform owns the next state outside this chapter registry.
    void LeaveForShutdown(std::uint32_t next);
    // Close the old chapter registry while transferring its active Logo to
    // the application loop. The caller takes responsibility for Logo Leave.
    [[nodiscard]] std::shared_ptr<IChapterState> TransferLogoForShutdown(const IChapterState& expected);
    // Unbind only after host has stopped dispatching and retired active services.
    void Shutdown();
private:
    friend class ChapterCombatState;
    [[nodiscard]] bool Matches(std::uint32_t,CombatStateOwnerGeneration,const IChapterState*) const;
    struct Impl;std::unique_ptr<Impl> impl_;
};

// Register this actual state object first, then construct CombatRuntimeOwner
// with it as readiness verifier and bind that owner before any state dispatch.
class ChapterCombatState final : public IChapterState,public ICombatStateReadiness {
public:
    ChapterCombatState(ChapterStateRegistry&,IChapterStateHost&);
    void Prepare(CombatStateOwnerGeneration);
    void Bind(CombatStateOwnerGeneration,CombatRuntimeOwner&);
    // Call after registry shutdown and owner retirement, before destroying it.
    void Unbind();
    [[nodiscard]] bool NeedsFaultCleanup() const noexcept { return needs_fault_cleanup_; }
    void AcknowledgeFaultCleanup();
    std::uint32_t Id() const noexcept override{return 3;}
    bool Enter(std::uint32_t previous,std::uint32_t argument) override;
    void Leave(std::uint32_t next) override;
    std::uint32_t Update(float elapsed) override;
    void Render(std::uint32_t frame) override;
    [[nodiscard]] bool NeedsLeave() const noexcept override{return entered_;}
    [[nodiscard]] bool CanRetire() const noexcept override;
    void ValidateRegisteredCombatOwner(CombatStateOwnerGeneration,std::uint32_t) const override;
    bool IsRegisteredCombatOwner(CombatStateOwnerGeneration,std::uint32_t) const override;
private:
    ChapterStateRegistry& registry_;IChapterStateHost& host_;
    CombatRuntimeOwner* owner_{};CombatStateOwnerGeneration generation_{};
    bool entered_{},needs_fault_cleanup_{};
};
}
