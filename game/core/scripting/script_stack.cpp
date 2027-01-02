#include "core/scripting/script_stack.h"
#include "core/scripting/script_immediate.h"
#include "core/base/diagnostic_snapshots.h"
#include <deque>
#include <bit>
#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <stdexcept>

namespace pal4::portable {
namespace {
bool Equal(std::string_view a,std::string_view b) {
    const auto lower=[](unsigned char c){return c>='A' && c<='Z'?c+('a'-'A'):c;};
    return a.size()==b.size() && std::equal(a.begin(),a.end(),b.begin(),[&](auto x,auto y){return lower(x)==lower(y);});
}
bool Active(ScriptState state) {return state==ScriptState::prepared || state==ScriptState::suspended;}
}
struct ScriptStack::Impl {
    struct Unbound:IScriptServices {
        ScriptResponse Invoke(const ScriptCall&) override {throw std::logic_error("stack compiler context cannot execute");}
    } unbound;
    ScriptSession compiler;
    struct Frame:IScriptServices {
        std::uint64_t id,sequence{};
        IScriptContextServices& services;
        std::string module,declaration;
        ScriptWaitKind wait{};
        std::optional<ScriptToken> pending;
        std::optional<ScriptToken> immediate_end_wait;
        double remaining{};
        std::unique_ptr<ScriptSession> session;
        ScriptImmediateState immediate;std::uint64_t step_yields{};
        std::deque<std::string> recent_calls;
        std::uint32_t ImmediateMode() const override{return immediate.Current();}
        Frame(std::uint64_t value,IScriptContextServices& host):id(value),services(host) {}
        ScriptResponse Invoke(const ScriptCall& call) override {
            if(wait!=ScriptWaitKind::none)throw std::logic_error("script invoked a service while waiting");
            if(sequence==std::numeric_limits<std::uint64_t>::max())throw std::overflow_error("script request sequence exhausted");
            const ScriptToken token{id,++sequence};
            recent_calls.push_back(EncodeScriptCall(call));if(recent_calls.size()>16)recent_calls.pop_front();
            services.OnCall({token,call});
            if(call.system_id==55 || call.system_id==56){
                if(!call.arguments.empty())throw std::runtime_error("invalid immediate mode arguments");
                if(call.system_id==55)immediate.Begin();else {
                    immediate.End();
                    if(immediate.Current()!=1 && immediate_end_wait){wait=ScriptWaitKind::external;pending=immediate_end_wait;immediate_end_wait.reset();return {{},true};}
                }
                return {};
            }
            if(call.system_id==239) {
                if(call.arguments.size()!=1)throw std::runtime_error("invalid giWait arguments");
                remaining=std::get<double>(call.arguments[0]);
                if(!std::isfinite(remaining))throw std::runtime_error("nonfinite script delay");
                wait=ScriptWaitKind::delay;pending=token;return {{},true};
            }
            auto response=services.Invoke({token,call});
            if(response.suspend && call.system_id==273 && immediate.Current()==1){immediate_end_wait=token;return {response.value,false};}
            if(response.suspend){wait=ScriptWaitKind::external;pending=token;}
            return response;
        }
    };
    std::vector<std::unique_ptr<Frame>> frames;
    std::vector<std::unique_ptr<Frame>> retired_during_callback;
    std::uint64_t next_id{};
    bool executing{};
    std::string empty_error;
    explicit Impl(ScriptGlobals& globals):compiler(globals,unbound) {}
    void Inactive() const {if(executing)throw std::logic_error("cannot mutate an executing script stack");}
};
ScriptStack::ScriptStack(ScriptGlobals& globals):impl_(std::make_unique<Impl>(globals)) {}
ScriptStack::~ScriptStack()=default;
void ScriptStack::Compile(std::string_view module,std::string_view source) {
    impl_->Inactive();impl_->compiler.Compile(module,source);
}
void ScriptStack::LoadCsb(std::string_view module,std::span<const std::uint8_t> bytes,std::function<std::string(std::string_view)> decoder) {
    impl_->Inactive();impl_->compiler.LoadCsb(module,bytes,std::move(decoder));
}
std::optional<std::uint64_t> ScriptStack::Push(std::string_view module,std::string_view declaration,IScriptContextServices& services) {
    auto& self=*impl_;self.Inactive();
    for(const auto& frame:self.frames)
        if(Active(frame->session->State()) && Equal(module,frame->module) && Equal(declaration,frame->declaration))return {};
    if(!self.compiler.HasFunction(module,declaration))return {};
    if(!self.frames.empty() && !Active(self.frames.back()->session->State()))
        throw std::logic_error("completed or failed script top must be retired before push");
    if(self.next_id==std::numeric_limits<std::uint64_t>::max())throw std::overflow_error("script context ID exhausted");
    auto frame=std::make_unique<Impl::Frame>(++self.next_id,services);
    frame->module=module;frame->declaration=declaration;frame->session=self.compiler.Fork(*frame);
    frame->session->Start(module,declaration);
    const auto id=frame->id;self.frames.push_back(std::move(frame));return id;
}
std::optional<std::uint64_t> ScriptStack::PushPreempting(std::string_view module,std::string_view declaration,
    IScriptContextServices& services,const CancelExternalWait& cancel_external) {
    auto& self=*impl_;self.Inactive();
    for(const auto& frame:self.frames)
        if(Active(frame->session->State()) && Equal(module,frame->module) && Equal(declaration,frame->declaration))return {};
    if(!self.compiler.HasFunction(module,declaration))return {};
    if(!self.frames.empty() && !Active(self.frames.back()->session->State()))
        throw std::logic_error("completed or failed script top must be retired before push");
    if(self.next_id==std::numeric_limits<std::uint64_t>::max())throw std::overflow_error("script context ID exhausted");
    auto frame=std::make_unique<Impl::Frame>(self.next_id+1,services);
    frame->module=module;frame->declaration=declaration;frame->session=self.compiler.Fork(*frame);
    frame->session->Start(module,declaration);
    self.frames.reserve(self.frames.size()+1);
    if(!self.frames.empty()) {
        auto& previous=*self.frames.back();
        if(previous.wait==ScriptWaitKind::external) {
            if(!cancel_external || !previous.pending)throw std::logic_error("external wait cancellation is unavailable");
            struct Guard {bool& flag;explicit Guard(bool& value):flag(value){flag=true;}~Guard(){flag=false;}} guard(self.executing);
            if(!cancel_external(*previous.pending))throw std::runtime_error("external wait cancellation failed");
        }
        previous.wait=ScriptWaitKind::none;previous.pending.reset();previous.remaining=0;
    }
    const auto id=++self.next_id;self.frames.push_back(std::move(frame));return id;
}
ScriptState ScriptStack::Tick(double elapsed,std::uint32_t budget,ScriptRunMode mode) {
    auto& self=*impl_;self.Inactive();
    if(!std::isfinite(elapsed) || elapsed<0 || !budget)throw std::invalid_argument("invalid script frame time or budget");
    if(self.frames.empty())return ScriptState::idle;
    auto& frame=*self.frames.back();
    if(!Active(frame.session->State()))return frame.session->State();
    if(frame.wait==ScriptWaitKind::external)return ScriptState::suspended;
    if(frame.wait==ScriptWaitKind::delay) {
        // Same remaining-time rule as ScriptWaitHandler::Update (IDA 5dfad0).
        frame.remaining-=elapsed;
        if(frame.remaining>0)return ScriptState::suspended;
        frame.remaining=0;frame.wait=ScriptWaitKind::none;frame.pending.reset();
    }
    struct Guard {
        Impl& stack;
        explicit Guard(Impl& value):stack(value){stack.executing=true;}
        ~Guard(){stack.executing=false;stack.retired_during_callback.clear();}
    } guard(self);
    const auto state=frame.session->Execute(budget,mode);
    if(frame.session->PauseReason()==ScriptPause::step)++frame.step_yields;
    return state;
}
bool ScriptStack::Complete(ScriptToken token,std::string_view error) {
    auto& self=*impl_;self.Inactive();
    for(auto& frame:self.frames) {
        if(frame->id!=token.context || !Active(frame->session->State()))continue;
        // giNpcEndAction inside IMM is joined at giIMMEnd. It may finish
        // while another service (M19's camera 003) still owns the wait.
        if(frame->immediate_end_wait==token) {
            frame->immediate_end_wait.reset();
        } else if(frame->wait==ScriptWaitKind::external && frame->pending==token) {
            frame->wait=ScriptWaitKind::none;
            frame->pending.reset();
        } else {
            return false;
        }
        if(!error.empty())frame->session->Fail(std::string(error));
        return true;
    }
    return false;
}
bool ScriptStack::ContainsActive(std::string_view module,std::string_view declaration) const {
    for(const auto& frame:impl_->frames)if(Active(frame->session->State()) && Equal(module,frame->module) && Equal(declaration,frame->declaration))return true;
    return false;
}
bool ScriptStack::ContainsCall(std::string_view module,std::string_view declaration) const {
    for(const auto& frame:impl_->frames)
        if(Active(frame->session->State()) && Equal(module,frame->module) &&
           frame->session->ContainsCall(frame->module,declaration))return true;
    return false;
}
bool ScriptStack::HasActiveContext(std::uint64_t id) const {
    for(const auto& frame:impl_->frames)if(frame->id==id && Active(frame->session->State()))return true;
    return false;
}
bool ScriptStack::HasActiveModule(std::string_view module) const {
    for(const auto& frame:impl_->frames)if(Active(frame->session->State()) && Equal(module,frame->module))return true;
    return false;
}
bool ScriptStack::HasFunction(std::string_view module,std::string_view declaration) const {
    return impl_->compiler.HasFunction(module,declaration);
}
void ScriptStack::UnloadModule(std::string_view module) {
    impl_->Inactive();
    if(HasActiveModule(module))throw std::logic_error("cannot unload a module with an active script context");
    impl_->compiler.UnloadModule(module);
}
bool ScriptStack::PopFinished() {
    auto& self=*impl_;self.Inactive();
    if(self.frames.empty())return false;
    if(self.frames.back()->session->State()!=ScriptState::finished)throw std::logic_error("cannot retire an unfinished script context");
    self.frames.pop_back();return true;
}
void ScriptStack::Clear() {
    auto& self=*impl_;self.Inactive();
    for(auto& frame:self.frames)frame->session->Cancel();
    self.frames.clear();
}
void ScriptStack::ClearExceptCurrent(ScriptToken current, const CancelExternalWait& cancel_external) {
    auto& self=*impl_;
    if(!self.executing || self.frames.empty() || self.frames.back()->id!=current.context)
        throw std::logic_error("script cache requires the active script context");
    // Detach now, but release the SDK contexts only after the active VM unwinds.
    self.retired_during_callback.reserve(self.retired_during_callback.size()+self.frames.size()-1);
    while(self.frames.size()>1) {
        auto previous=std::prev(self.frames.end(),2);
        auto& frame=**previous;
        if(frame.wait==ScriptWaitKind::external &&
           (!frame.pending || !cancel_external || !cancel_external(*frame.pending)))
            throw std::runtime_error("script cache could not cancel an external wait");
        self.retired_during_callback.push_back(std::move(*previous));
        self.frames.erase(previous);
    }
}
std::size_t ScriptStack::Depth() const {return impl_->frames.size();}
std::uint64_t ScriptStack::TopId() const {return impl_->frames.empty()?0:impl_->frames.back()->id;}
ScriptState ScriptStack::State() const {return impl_->frames.empty()?ScriptState::idle:impl_->frames.back()->session->State();}
ScriptWaitKind ScriptStack::WaitKind() const {return impl_->frames.empty()?ScriptWaitKind::none:impl_->frames.back()->wait;}
std::optional<ScriptToken> ScriptStack::Pending() const {return impl_->frames.empty()?std::nullopt:impl_->frames.back()->pending;}
const std::string& ScriptStack::Error() const {return impl_->frames.empty()?impl_->empty_error:impl_->frames.back()->session->Error();}
std::string ScriptStack::DebugReport() const {
    std::ostringstream out;out<<"{\"schema\":1,\"error\":"<<JsonText(Error())<<",\"contexts\":[";bool first=true;
    for(const auto& frame:impl_->frames){
        if(!first)out<<',';
        first=false;
        out<<"{\"id\":"<<frame->id<<",\"module\":"<<JsonText(frame->module)<<",\"entry\":"<<JsonText(frame->declaration)
            <<",\"state\":"<<static_cast<unsigned>(frame->session->State())<<",\"wait_kind\":"<<static_cast<unsigned>(frame->wait)
            <<",\"wait_remaining\":"<<(std::isfinite(frame->remaining)?std::to_string(frame->remaining):"null")<<",\"wait_remaining_bits\":"<<std::bit_cast<std::uint64_t>(frame->remaining)<<",\"sequence\":"<<frame->sequence<<",\"frames\":[";
        bool first_location=true;for(const auto& location:frame->session->DebugFrames()){
            if(!first_location)out<<',';
            first_location=false;
            out<<"{\"function\":"<<JsonText(location.function)<<",\"function_id\":"<<location.function_id
                <<",\"instruction\":"<<location.instruction<<",\"bytecode_offset\":"<<location.bytecode_offset
                <<",\"opcode\":"<<location.opcode<<",\"source_line\":"<<location.source_line<<'}';
        }
        out<<"],\"recent_calls\":[";bool first_call=true;for(const auto& call:frame->recent_calls){if(!first_call)out<<',';first_call=false;out<<JsonText(call);}out<<"]}";
    }
    out<<"]}";return out.str();
}
std::uint32_t ScriptStack::ImmediateMode() const{return impl_->frames.empty()?0:impl_->frames.back()->immediate.Current();}
std::uint32_t ScriptStack::SavedImmediateMode() const{return impl_->frames.empty()?0:impl_->frames.back()->immediate.Saved();}
std::uint64_t ScriptStack::StepYields() const{return impl_->frames.empty()?0:impl_->frames.back()->step_yields;}
} // namespace pal4::portable
