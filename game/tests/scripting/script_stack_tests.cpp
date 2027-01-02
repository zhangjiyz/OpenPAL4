#include "core/scripting/script_stack.h"
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>
using namespace pal4::portable;
void Check(bool condition,const char* message) {if(!condition)throw std::runtime_error(message);}
void Reject(const std::function<void()>& operation) {
    bool rejected=false;try{operation();}catch(const std::logic_error&){rejected=true;}Check(rejected,"unsafe stack operation accepted");
}
struct Host:IScriptContextServices {
    std::vector<ScriptToken> requests;
    ScriptResponse Invoke(const ScriptRequest& request) override {
        requests.push_back(request.token);
        if(request.call.system_id==288)return {std::int32_t{1},true}; // giCameraRunSingle
        return {{},true};
    }
};
// M19 func2002: the NPC end is queued until IMMEnd, but the camera
// suspends inside the same block. Either service can finish first.
void CheckImmediateNpcAndCamera(bool npc_first) {
    ScriptGlobals globals{};
    Host host;
    ScriptStack stack(globals);
    stack.Compile("m19",R"(void Main(){
        giIMMBegin();
        giNpcEndAction("MN001",false);
        giCameraRunSingle("003",true);
        giIMMEnd();
        global_mvar++;
    })");
    Check(stack.Push("m19","void Main()",host) && stack.Tick(0)==ScriptState::suspended &&
          host.requests.size()==2 && stack.ImmediateMode()==1,"M19 did not reach the camera wait");
    const auto npc=host.requests[0],camera=host.requests[1];
    Check(stack.Pending()==camera && !stack.Complete({npc.context+1,npc.sequence}),
          "M19 wrong context matched the NPC wait");
    if(npc_first){
        Check(stack.Complete(npc),"NPC action completion lost its script wait");
        Check(!stack.Complete(npc) && stack.Pending()==camera &&
              stack.Tick(0)==ScriptState::suspended && globals[0]==0,"NPC completion released camera");
    }
    Check(stack.Complete(camera) && !stack.Complete(camera),"camera completion not single-use");
    if(!npc_first){
        Check(stack.Tick(0)==ScriptState::suspended && stack.Pending()==npc &&
              stack.ImmediateMode()==0 && globals[0]==0,"IMMEnd skipped unfinished NPC");
        Check(stack.Complete(npc),"IMMEnd lost NPC wait");
    }
    Check(stack.Tick(0)==ScriptState::finished && !stack.Pending() && !stack.Complete(npc) &&
          globals[0]==1 && host.requests.size()==2,"M19 did not resume exactly once");
}
// Separate a line being queued from the service acknowledging its completion.
// Exercise the real script stack, not rendering or audio playback.
void CheckDialogueContinuation() {
    struct Dialogue final : IScriptContextServices {
        int lines{}, waits{};
        ScriptResponse Invoke(const ScriptRequest& request) override {
            const auto& call = request.call;
            if (call.system_id == 240) { // giTalk
                Check(call.arguments.size()==2 &&
                      std::get<std::string>(call.arguments[0])=="Q01.line" &&
                      std::get<std::string>(call.arguments[1])=="voice01", "wrong dialogue payload");
                ++lines;
                return {};
            }
            Check(call.system_id==244 && lines==1, "expected giTalkWait after dialogue");
            ++waits;
            return {{},true};
        }
    } dialog;
    ScriptGlobals globals{};
    ScriptStack stack(globals);
    stack.Compile("dialogue",R"(void Main(){
        global_mvar=10;giTalk("Q01.line","voice01");giTalkWait();global_mvar+=7;
    })");
    Check(stack.Push("dialogue","void Main()",dialog) && stack.Tick(0)==ScriptState::suspended &&
          stack.WaitKind()==ScriptWaitKind::external && stack.Pending(), "dialogue did not wait");
    const auto token=*stack.Pending();
    Check(!stack.Complete({token.context,token.sequence+1}) &&
          stack.Tick(5)==ScriptState::suspended && globals[0]==10,"dialogue resumed without its token");
    Check(stack.Complete(token) && !stack.Complete(token), "dialogue completion not single-use");
    Check(stack.Tick(0)==ScriptState::finished && globals[0]==17 &&
          dialog.lines==1 && dialog.waits==1 && stack.PopFinished(), "dialogue replayed or lost continuation");
    std::cout<<"dialogue: lines=1 waits=1 wrong_and_duplicate_rejected=1 progress=10->17\n";
}
int main() {
    try {
        CheckDialogueContinuation();
        CheckImmediateNpcAndCamera(true);
        CheckImmediateNpcAndCamera(false);
        ScriptGlobals globals{};Host host;ScriptStack stack(globals);
        {
            ScriptGlobals batch_globals{};Host batch_host;ScriptStack batch(batch_globals);
            batch.Compile("imm",R"(void Main(){giIMMBegin();giNpcEndAction("MN004",false);giNpcEndAction("MN003",false);giNpcEndAction("MN002",false);giIMMEnd();global_mvar=77;})");
            Check(bool(batch.Push("imm","void Main()",batch_host)),"IMM test did not start");
            Check(batch.Tick(0)==ScriptState::suspended && batch_host.requests.size()==3 && batch_globals[0]==0,"IMM did not register all end actions before waiting");
            Check(batch.Pending()==batch_host.requests.back(),"IMM did not wait for tail action");
            Check(!batch.Complete(batch_host.requests.front()),"IMM accepted non-tail completion");
            Check(batch.Complete(batch_host.requests.back()) && batch.Tick(0)==ScriptState::finished && batch_globals[0]==77,"IMM tail completion did not resume");
        }
        stack.Compile("test",R"(
            int runs=0;
            void Outer(){runs++;global_mvar=1;giArenaLoad("Q01","N01","",true);global_mvar+=runs*100;giPlayMovie("x");global_mvar+=1000;}
            void Inner(){runs++;global_mvar+=10;giWait(0.5);global_mvar+=20;}
            void Zero(){giWait(0);global_mvar++;giWait(-1);global_mvar++;}
            void Loop(){while(true){global_mvar++;}}
            void Fail(){int a=0;int b=1/a;global_mvar=b;}
            void Nested(){giWait(0);}
            void Entry(){Nested();}
        )");
        Check(!stack.Push("test","void Missing()",host) && stack.Depth()==0,"missing init changed stack");
        const auto outer=stack.Push("test","void Outer()",host);
        Check(outer && stack.Tick(0)==ScriptState::suspended && globals[0]==1,"outer did not suspend at load");
        Check(stack.ContainsActive("TEST","void OUTER()") && !stack.ContainsActive("test","void Missing()"),"active module query mismatch");
        const auto loading=*stack.Pending();
        Check(!stack.Push("test","void M01_2_init()",host) && stack.Depth()==1 &&
              stack.TopId()==*outer && stack.Pending()==loading && globals[0]==1,
              "absent optional scene initializer changed the suspended caller");
        const auto loading_report=stack.DebugReport();
        Check(loading_report.find("s:513031")!=std::string::npos && loading_report.find("\"recent_calls\":[\"call ")!=std::string::npos,
              "service history missing from diagnostics");
        Check(stack.Tick(100)==ScriptState::suspended && globals[0]==1,"external service resumed before completion");
        Reject([&]{stack.PopFinished();});
        Reject([&]{stack.Compile("test","void Other(){}");});
        stack.Compile("destination","void Init(){}");
        const auto inner=stack.Push("test","void Inner()",host);
        Check(inner && stack.Depth()==2 && stack.TopId()!=*outer,"nested context not created");
        Check(!stack.Push("TEST","void OUTER()",host) && stack.Depth()==2,"active lower duplicate accepted");
        Check(stack.Tick(0)==ScriptState::suspended && stack.WaitKind()==ScriptWaitKind::delay && globals[0]==11,"real giWait did not suspend");
        Check(!stack.Complete(*stack.Pending()),"external completion bypassed a time wait");
        Check(stack.Complete(loading),"lower scene-load completion lost");
        Check(stack.Tick(.25)==ScriptState::suspended && globals[0]==11,"delay finished early");
        Check(stack.Tick(.25)==ScriptState::finished && globals[0]==31,"delay did not finish at duration");
        Check(stack.PopFinished() && stack.TopId()==*outer,"caller context identity lost");
        Check(stack.Tick(0)==ScriptState::suspended && globals[0]==231,"caller restarted or module state was copied");
        const auto movie=*stack.Pending();
        Check(movie.context==*outer && movie.sequence>loading.sequence,"request token not advanced");
        Check(!stack.Complete(loading) && !stack.Complete(loading),"stale load completion released movie wait");
        Check(stack.Complete(movie) && !stack.Complete(movie),"completion was not consumed once");
        Check(stack.Tick(0)==ScriptState::finished && globals[0]==1231,"caller continuation failed");
        Check(stack.PopFinished() && stack.State()==ScriptState::idle,"base context not retired");
        stack.Compile("timed","void Callback(){}");
        Check(stack.Push("test","void Entry()",host) && stack.Tick(0)==ScriptState::suspended,
              "nested call fixture did not suspend");
        Check(stack.ContainsCall("TEST","void Nested()") && stack.ContainsCall("test","void Entry()") &&
              !stack.ContainsCall("destination","void Nested()") && !stack.ContainsActive("test","void Nested()"),
              "nested call observation or entry semantics mismatch");
        Check(stack.Tick(0)==ScriptState::finished && !stack.ContainsCall("test","void Nested()") && stack.PopFinished(),
              "finished nested call remained active");
        const auto timed=stack.Push("timed","void Callback()",host);
        Check(timed && stack.HasActiveModule("TIMED"),"active callback module was not tracked");
        Reject([&]{stack.UnloadModule("timed");});
        Check(stack.Tick(0)==ScriptState::finished && stack.PopFinished(),"callback module did not finish");
        Check(!stack.HasActiveModule("timed"),"finished callback remained active");
        stack.UnloadModule("timed");
        Check(!stack.Push("timed","void Callback()",host),"retired callback module remained loaded");
        const auto zero=stack.Push("test","void Zero()",host);
        Check(zero && stack.Tick(0)==ScriptState::suspended && globals[0]==1231,"zero wait did not yield a frame");
        Check(stack.Tick(0)==ScriptState::suspended && globals[0]==1232,"negative wait did not yield a frame");
        Check(stack.Tick(0)==ScriptState::finished && globals[0]==1233,"nonpositive delays did not release");
        stack.PopFinished();
        stack.Push("test","void Loop()",host);
        Check(stack.Tick(0,10)==ScriptState::suspended && stack.WaitKind()==ScriptWaitKind::none,"budget pause treated as service wait");
        const auto count=globals[0];stack.Tick(0,10);Check(globals[0]>count,"budget continuation did not advance");
        Reject([&]{stack.Tick(-1);});Reject([&]{stack.Tick(std::numeric_limits<double>::infinity());});
        stack.Clear();Check(stack.Depth()==0 && !stack.Complete(movie),"clear left a stale operation");
        const auto failing=stack.Push("test","void Fail()",host);
        Check(failing && *failing>*outer && stack.Tick(0)==ScriptState::failed && !stack.Error().empty(),"script failure not retained");
        const auto failure_report=stack.DebugReport();
        Check(failure_report.find("void Fail()")!=std::string::npos && failure_report.find("\"source_line\":")!=std::string::npos &&
              failure_report.find("Divide by zero")!=std::string::npos,"failed context diagnostics missing execution location or error");
        Reject([&]{stack.PopFinished();});Reject([&]{stack.Push("test","void Zero()",host);});stack.Clear();

        struct ClearOtherContexts : IScriptContextServices {
            ScriptStack& stack;
            std::optional<ScriptToken> cancelled;
            explicit ClearOtherContexts(ScriptStack& value):stack(value) {}
            ScriptResponse Invoke(const ScriptRequest& request) override {
                Check(request.call.system_id==177,"unexpected script cache service");
                stack.ClearExceptCurrent(request.token,[this](ScriptToken token){
                    cancelled=token;
                    return true;
                });
                return {};
            }
        } clear_others(stack);
        stack.Compile("cache",R"(void ClearOthers(){giScriptClearCTXButCurrent();global_mvar=77;})");
        Check(stack.Push("test","void Outer()",host) && stack.Tick(0)==ScriptState::suspended,
              "script cache fixture did not suspend the old context");
        const auto old_wait=stack.Pending();
        Check(bool(stack.Push("cache","void ClearOthers()",clear_others)),"script cache caller did not start");
        const auto cache_state=stack.Tick(0);
        if(cache_state==ScriptState::failed)throw std::runtime_error(stack.Error());
        Check(cache_state==ScriptState::finished && stack.Depth()==1 && globals[0]==77 &&
              clear_others.cancelled==old_wait,"script cache did not cancel the old context and continue the active one");
        Check(old_wait && !stack.Complete(*old_wait) && stack.PopFinished(),"cancelled context remained usable");

        struct Reentrant:IScriptContextServices {
            ScriptStack& stack;
            explicit Reentrant(ScriptStack& value):stack(value) {}
            ScriptResponse Invoke(const ScriptRequest& request) override {
                Reject([&]{stack.Clear();});Reject([&]{stack.Complete(request.token);});
                Reject([&]{stack.Tick(0);});Reject([&]{stack.Push("test","void Zero()",*this);});
                Reject([&]{stack.PushPreempting("test","void Zero()",*this);});return {};
            }
        } reentrant(stack);
        stack.Compile("callback","void Main(){giNewGame();global_mvar=7;}");
        stack.Push("callback","void Main()",reentrant);Check(stack.Tick(0)==ScriptState::finished && globals[0]==7,"reentrant guard corrupted stack");stack.Clear();

        stack.Compile("preempt",R"(
            void Delay(){global_mvar=10;giWait(100);global_mvar=11;}
            void External(){global_mvar=20;giPlayMovie("x");global_mvar=21;}
            void Child(){global_mvar+=100;}
            void WaitingChild(){giPlayMovie("child");global_mvar+=100;}
        )");
        Check(stack.Push("preempt","void Delay()",host).has_value(),"delay fixture missing");
        Check(stack.Tick(0)==ScriptState::suspended,"delay fixture did not wait");
        const auto delay_token=*stack.Pending();
        Check(!stack.PushPreempting("preempt","void Missing()",host) && stack.Pending()==delay_token,
              "missing entry changed delay");
        Check(stack.PushPreempting("preempt","void Child()",host).has_value(),"delay preemption failed");
        Check(!stack.Complete(delay_token),"cancelled delay token remained valid");
        Check(stack.Tick(0)==ScriptState::finished && stack.PopFinished(),"child did not finish");
        Check(stack.Tick(0)==ScriptState::finished && globals[0]==11,"delay replayed after preemption");
        stack.PopFinished();
        Check(stack.Push("preempt","void External()",host).has_value() && stack.Tick(0)==ScriptState::suspended,
              "external fixture did not wait");
        const auto old=*stack.Pending();
        Reject([&]{stack.PushPreempting("preempt","void Child()",host);});
        Check(stack.Pending()==old && stack.Depth()==1,"unbound cancellation changed wait");
        bool cancelled=false;
        const auto cancel=[&](ScriptToken token){
            Check(token==old,"wrong external cancellation token");
            Reject([&]{stack.Complete(token);});cancelled=true;return true;
        };
        Check(!stack.PushPreempting("preempt","void Missing()",host,cancel) && !cancelled && stack.Pending()==old,
              "missing entry cancelled external operation");
        bool failed_cancel=false;
        try {stack.PushPreempting("preempt","void Child()",host,[](ScriptToken){return false;});}
        catch(const std::runtime_error&){failed_cancel=true;}
        Check(failed_cancel && stack.Pending()==old && stack.Depth()==1,"failed cancellation changed stack");
        Check(stack.PushPreempting("preempt","void WaitingChild()",host,cancel).has_value() && cancelled,
              "external cancellation was not dispatched");
        Check(!stack.Complete(old),"stale external callback affected new frame");
        Check(stack.Tick(0)==ScriptState::suspended,"child external wait missing");
        const auto child_token=*stack.Pending();
        Check(!stack.Complete(old) && stack.Pending()==child_token,"old callback changed child wait");
        Check(stack.Complete(child_token) && stack.Tick(0)==ScriptState::finished && stack.PopFinished(),"external child did not finish");
        Check(!stack.Complete(old) && stack.Tick(0)==ScriptState::finished && globals[0]==21,
              "external wait replayed or stale callback resumed it");
        stack.PopFinished();

        struct Service:IScriptServices {ScriptResponse Invoke(const ScriptCall&) override {return {{},true};}} service;
        auto owner=std::make_unique<ScriptSession>(globals,service);
        owner->Compile("life","void Main(){giNewGame();global_mvar=9;}");
        auto child=owner->Fork(service);child->Start("life","void Main()");owner.reset();
        Check(child->Execute()==ScriptState::suspended,"shared SDK or bindings died with creator");
        bool invalid_source=false;try{child->Compile("invalid","void Bad( {");}catch(const std::runtime_error&){invalid_source=true;}
        Check(invalid_source,"shared engine diagnostics unavailable after creator destruction");
        bool invalid_initializer=false;
        try{child->Compile("global_call","int value=giCameraPrepare(\"MC001\");");}catch(const std::runtime_error&){invalid_initializer=true;}
        Check(invalid_initializer,"module initializer executed an unowned game service");
        Check(child->Execute()==ScriptState::finished && globals[0]==9,"child resume failed after creator destruction");
        child->Start("life","void Main()");child->Cancel();
        child->Compile("life","void Main(){global_mvar=10;}");child->Start("life","void Main()");
        Check(child->Execute()==ScriptState::finished && globals[0]==10,"cancel leaked active module ownership");
        std::cout<<"nested contexts, time waits, operation tokens, shared modules, cancellation and lifetime contracts passed\n";
    } catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
