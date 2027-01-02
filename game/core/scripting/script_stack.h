#pragma once
#include "core/scripting/script.h"
#include <optional>

namespace pal4::portable {
struct ScriptToken {
    std::uint64_t context{},sequence{};
    bool operator==(const ScriptToken&) const = default;
};
struct ScriptRequest {ScriptToken token;const ScriptCall& call;};
class IScriptContextServices {
public:
    virtual ~IScriptContextServices()=default;
    virtual void OnCall(const ScriptRequest&) {}
    // Arguments are borrowed for this call. Async services must copy them.
    virtual ScriptResponse Invoke(const ScriptRequest& request)=0;
};
enum class ScriptWaitKind {none,delay,external};

// One game thread owns the stack. Complete external operations on that thread,
// outside Tick. Pending() is the current blocking operation; a deferred IMM
// NPC end may also complete before the frame reaches giIMMEnd.
class ScriptStack {
public:
    explicit ScriptStack(ScriptGlobals& globals);
    ~ScriptStack();
    ScriptStack(const ScriptStack&)=delete;
    ScriptStack& operator=(const ScriptStack&)=delete;
    void Compile(std::string_view module,std::string_view source);
    void LoadCsb(std::string_view module,std::span<const std::uint8_t> bytes,
        std::function<std::string(std::string_view)> decoder={});
    std::optional<std::uint64_t> Push(std::string_view module,std::string_view declaration,IScriptContextServices& services);
    // Called only for an external wait; false means cancellation did not occur.
    // The callback must not mutate this stack and must not throw after cancelling.
    using CancelExternalWait=std::function<bool(ScriptToken)>;
    std::optional<std::uint64_t> PushPreempting(std::string_view module,std::string_view declaration,
        IScriptContextServices& services,const CancelExternalWait& cancel_external={});
    ScriptState Tick(double elapsed,std::uint32_t statement_budget=10000,ScriptRunMode mode=ScriptRunMode::until_wait);
    bool Complete(ScriptToken token,std::string_view error={});
    bool ContainsActive(std::string_view module,std::string_view declaration) const;
    // Actual VM call frames, including nested calls in suspended contexts.
    bool ContainsCall(std::string_view module,std::string_view declaration) const;
    bool HasFunction(std::string_view module,std::string_view declaration) const;
    bool HasActiveModule(std::string_view module) const;
    bool HasActiveContext(std::uint64_t id) const;
    void UnloadModule(std::string_view module);
    bool PopFinished();
    void Clear();
    void ClearExceptCurrent(ScriptToken current, const CancelExternalWait& cancel_external);
    std::size_t Depth() const;
    std::uint64_t TopId() const;
    ScriptState State() const;
    ScriptWaitKind WaitKind() const;
    std::optional<ScriptToken> Pending() const;
    const std::string& Error() const;
    std::string DebugReport() const;
    std::uint32_t ImmediateMode() const;
    std::uint32_t SavedImmediateMode() const;
    std::uint64_t StepYields() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
struct ChapterStackContract {
    std::uint32_t calls{},scene_initializers{};
    std::int32_t story{};
    double simulation_seconds{};
};
// Runs verified source with real giWait countdowns and nested scene contexts;
// remaining services are recording fixtures, not gameplay implementations.
ChapterStackContract VerifyChapterStackContract(std::string_view source,
    std::string_view opening_trace,std::string_view destination_trace);
} // namespace pal4::portable
