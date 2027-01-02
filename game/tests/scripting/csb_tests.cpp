#include "core/base/gbk.h"
#include "core/scripting/csb.h"
#include "core/scripting/csb_execution.h"
#include "core/resources/package.h"
#include "core/scripting/script_stack.h"
#include "core/scripting/script_immediate.h"
#include <fstream>
#include <bit>
#include <iostream>
#include <iterator>
#include <optional>
#include <sstream>
#include <stdexcept>
using namespace pal4::portable;
namespace {
void Check(bool value,const char* message="CSB contract failed"){if(!value)throw std::runtime_error(message);}
void Word(std::vector<std::uint8_t>& b,std::uint32_t value){for(unsigned i=0;i<4;++i)b.push_back(static_cast<std::uint8_t>(value>>(i*8)));}
void Text(std::vector<std::uint8_t>& b,std::string_view value){Word(b,static_cast<std::uint32_t>(value.size()));b.insert(b.end(),value.begin(),value.end());}
void Type(std::vector<std::uint8_t>& b){b.push_back(0);Word(b,69);Text(b,"");b.insert(b.end(),4,0);}
void Function(std::vector<std::uint8_t>& b,std::string_view name,int id,bool jump=false){
    Text(b,name);Type(b);Word(b,0);Word(b,static_cast<std::uint32_t>(id));Word(b,jump?14:6);
    if(jump){b.push_back(14);Word(b,0);}b.push_back(13);b.insert(b.end(),2,0);
    Word(b,0);Word(b,0);Text(b,"");Word(b,0);
}
std::vector<std::uint8_t> Fixture(){
    std::vector<std::uint8_t> b(4);Word(b,0);Word(b,0);Word(b,0);Word(b,0);
    Function(b,"@init",-1);Function(b,"@exit",-1);Word(b,1);Function(b,"Main",0,true);Word(b,1);Text(b,std::string_view("\xc4\xe3\xba\xc3\0",5));Word(b,0);
    const auto size=static_cast<std::uint32_t>(b.size()-4);for(unsigned i=0;i<4;++i)b[i]=static_cast<std::uint8_t>(size>>(i*8));return b;
}
template<class F> void Reject(F action){bool failed=false;try{action();}catch(const std::exception&){failed=true;}Check(failed);}
void Inspect(const CsbModule& module,std::string_view entry){
    const auto* f=module.Find(entry);if(!f)throw std::runtime_error("entry missing");
    std::array<std::uint64_t,123> counts{};std::uint64_t instructions=0;
    for(const auto& function:module.functions)for(const auto& i:function.instructions){++counts[i.opcode];++instructions;}
    std::cout<<"functions="<<module.functions.size()<<" strings="<<module.strings.size()<<" imports="<<module.imports.size()<<" instructions="<<instructions<<" entry="<<f->name<<" parameters="<<f->parameters.size()<<" stack="<<f->stack_slots<<'\n';
    for(const auto& i:f->instructions)std::cout<<"instruction "<<i.offset<<' '<<unsigned(i.opcode)<<' '<<i.operand<<'\n';
}
std::shared_ptr<CsbModule> StringAllocationFixture() {
    auto module=std::make_shared<CsbModule>();module->used_types={"string"};
    CsbFunction function;function.name="Main";function.result.token=69;function.stack_slots=1;
    const auto constructor=std::uint64_t(0xfffffff2u)<<32;
    function.instructions={{0,0,1,6,1},{6,6,7,6,1},{12,12,109,12,constructor},
        {24,24,4,6,1},{30,30,97,8,static_cast<std::uint32_t>(-154)},
        {38,38,7,6,1},{44,44,110,4,0},{48,48,13,6,0}};
    module->functions.push_back(std::move(function));return module;
}
struct StringAllocationHost:IScriptServices {
    bool fail{};unsigned calls{};
    ScriptResponse Invoke(const ScriptCall& call) override {
        Check(call.system_id==154 && call.arguments.size()==1 &&
            std::get<std::string>(call.arguments[0]).empty());
        ++calls;if(fail)throw std::runtime_error("controlled allocation callback failure");
        return {true,false};
    }
};
void CheckStringFailureContext() {
    auto module=std::make_shared<CsbModule>();
    CsbFunction call;call.name="Main";call.result.token=69;call.stack_slots=1;
    call.instructions={{0,0,2,8,123456789u}, // corrupt argument, not a string
                       {8,8,97,8,static_cast<std::uint32_t>(-154)},{16,16,13,6,0}};
    module->functions.push_back(std::move(call));
    ScriptGlobals globals{};
    StringAllocationHost host;
    CsbExecution execution(module,"Main",globals,host);
    Check(execution.Execute()==ScriptState::failed && !host.calls);
    const auto& error=execution.Error();
    Check(error.find("instruction 1: legacy string reference required")!=std::string::npos &&
          error.find("opcode=97 service=154 prior_opcode=2 cell=number")!=std::string::npos &&
          error.find("123456789")==std::string::npos,"CSB type failure must identify the operation without argument data");
}
void CheckQ01OpeningStrings(std::shared_ptr<const CsbModule> module) {
    struct Host final : IScriptServices {
        ScriptImmediateState immediate;
        unsigned wj_calls{}, dialogue_calls{};
        std::uint32_t ImmediateMode() const override { return immediate.Current(); }
        ScriptResponse Invoke(const ScriptCall& call) override {
            if (call.system_id == 55) immediate.Begin();
            else if (call.system_id == 56) immediate.End();
            if (call.system_id == 133) {
                if (call.arguments == std::vector<ScriptValue>{std::string("WJ001"), std::int32_t{1}})
                    ++wj_calls;
                return {std::int32_t{1}, false};
            }
            if (call.system_id == 240) {
                Check(call.arguments.size() == 2 &&
                      std::holds_alternative<std::string>(call.arguments[0]) &&
                      std::holds_alternative<std::string>(call.arguments[1]),
                      "Q01 dialogue arguments are not strings");
                ++dialogue_calls;
            }
            if (call.system_id == 287 || call.system_id == 288) return {std::int32_t{1}, false};
            return {};
        }
    } host;
    ScriptGlobals globals{}; globals[0] = 10100;
    CsbExecution execution(module, "func2001", globals, host, DecodeGbk);
    for (unsigned step = 0; step < 1000 && host.dialogue_calls < 2; ++step) {
        const auto state = execution.Execute(100000, ScriptRunMode::original_steps);
        if (state == ScriptState::failed) throw std::runtime_error(execution.Error());
        if (state == ScriptState::finished) break;
    }
    Check(host.wj_calls >= 2 && host.dialogue_calls >= 2,
          "Q01 opening did not pass both WJ001 calls and original dialogue");
}
void CheckIntegerConversionOpcode(std::uint8_t opcode,std::uint32_t input,std::int32_t expected) {
    auto module=std::make_shared<CsbModule>();CsbFunction function;
    function.name="Main";function.result.token=69;
    function.instructions={{0,0,2,8,input},{8,8,opcode,4,0},
        {12,12,100,8,static_cast<std::uint32_t>(-1)},{20,20,13,6,0}};
    module->functions.push_back(std::move(function));ScriptGlobals globals{};
    StringAllocationHost host;CsbExecution execution(module,"Main",globals,host);
    Check(execution.Execute()==ScriptState::finished && globals[0]==expected,
        "legacy integer conversion failed");
}
void CheckImmediateOpcode(std::uint8_t opcode,std::uint32_t input,std::uint32_t operand,std::int32_t expected) {
    auto module=std::make_shared<CsbModule>();CsbFunction function;function.name="Main";function.result.token=69;
    function.instructions={{0,0,2,8,input},{8,8,opcode,8,operand},
        {16,16,100,8,static_cast<std::uint32_t>(-1)},{24,24,13,6,0}};
    module->functions.push_back(std::move(function));ScriptGlobals globals{};StringAllocationHost host;
    CsbExecution execution(module,"Main",globals,host);
    Check(execution.Execute()==ScriptState::finished && globals[0]==expected,"legacy immediate arithmetic failed");
}
void CheckSubtractImmediateOpcode(std::uint32_t input,std::uint32_t operand,std::int32_t expected) {
    CheckImmediateOpcode(102,input,operand,expected);
    const auto bits=[](float f){return std::bit_cast<std::uint32_t>(f);};
    CheckImmediateOpcode(103,bits(-2.f),bits(1.f),-1);
    CheckImmediateOpcode(103,bits(-0.f),bits(0.f),0);
    CheckImmediateOpcode(103,bits(3.f),bits(2.f),1);
    CheckImmediateOpcode(103,0x7fc00000u,bits(1.f),1);
}
void CheckIntegerBinaryOpcode(std::uint8_t opcode,std::int32_t left,std::int32_t right,
                              std::optional<std::int32_t> expected) {
    auto module=std::make_shared<CsbModule>();CsbFunction function;
    function.name="Main";function.result.token=69;
    function.instructions={{0,0,2,8,std::bit_cast<std::uint32_t>(left)},
        {8,8,2,8,std::bit_cast<std::uint32_t>(right)},{16,16,opcode,4,0},
        {20,20,100,8,static_cast<std::uint32_t>(-1)},{28,28,13,6,0}};
    module->functions.push_back(std::move(function));ScriptGlobals globals{};
    StringAllocationHost host;CsbExecution execution(module,"Main",globals,host);
    const auto state=execution.Execute();
    if(expected)Check(state==ScriptState::finished && globals[0]==*expected,"legacy binary integer result");
    else Check(state==ScriptState::failed && globals[0]==0,"legacy invalid integer division did not trap");
}
void CheckQ06Distance(float scale,std::optional<float> expected) {
    // (2.5 - 5.5) * 50 / (sqrt(3 * 3 + 4 * 4) * scale).
    // Scale by +/-0 to exercise the original VM's raw-word zero check.
    const auto bits=[](float value){return std::bit_cast<std::uint32_t>(value);};
    auto module=std::make_shared<CsbModule>();CsbFunction function;
    function.name="Main";function.result.token=69;
    function.instructions={{0,0,2,8,bits(2.5f)},{8,8,105,8,bits(5.5f)},
        {16,16,2,8,bits(50.f)},{24,24,35,4,0},
        {28,28,2,8,bits(3.f)},{36,36,2,8,bits(3.f)},{44,44,35,4,0},
        {48,48,2,8,bits(4.f)},{56,56,2,8,bits(4.f)},{64,64,35,4,0},
        {68,68,33,4,0},{72,72,97,8,static_cast<std::uint32_t>(-48)},
        {80,80,88,4,0},{84,84,2,8,bits(scale)},{92,92,35,4,0},
        {96,96,36,4,0},{100,100,100,8,static_cast<std::uint32_t>(-1)},{108,108,13,6,0}};
    module->functions.push_back(std::move(function));ScriptGlobals globals{};
    StringAllocationHost host;CsbExecution execution(module,"Main",globals,host);
    const auto state=execution.Execute();
    if(expected)Check(state==ScriptState::finished && globals[0]==std::bit_cast<std::int32_t>(*expected),
        "Q06 float arithmetic or sqrtf result");
    else Check(state==ScriptState::failed && execution.Error().find("float divide by zero")!=std::string::npos,
        "Q06 float division by +0 should trap");
}
void CheckQ06Walk(std::shared_ptr<const CsbModule> module) {
    struct Host final:IScriptServices {
        // A 3,-4 displacement from each origin must become 33,-44 after walking.
        float x{},z{};
        std::vector<int> calls;
        ScriptResponse Invoke(const ScriptCall& call) override {
            calls.push_back(call.system_id);
            if(call.system_id==191)return {x+3.f,false};
            if(call.system_id==193)return {z-4.f,false};
            if(call.system_id==259) {
                Check(call.arguments==std::vector<ScriptValue>{x+33.f,283.f,z-44.f,true},
                    "unexpected Q06 walk target");
                return {{},true};
            }
            return {};
        }
    };
    const auto walk=[&](const char* function,int story,unsigned x,unsigned z) {
        Host host;
        host.x=std::bit_cast<float>(x);host.z=std::bit_cast<float>(z);
        ScriptGlobals globals{};globals[0]=story;
        CsbExecution execution(module,function,globals,host,DecodeGbk);
        Check(execution.Execute()==ScriptState::suspended && execution.PauseReason()==ScriptPause::service &&
              host.calls==std::vector<int>{74,55,191,193,56,259},"Q06 did not reach walk service");
        Check(execution.Execute()==ScriptState::finished && host.calls==std::vector<int>{74,55,191,193,56,259,75},
              "Q06 did not unlock player after walk");
    };
    walk("func7002",71400,0x466b9c06u,0xc5c18661u);
    // Both Q06Q and Q06QY can reach instruction 15 (opcode 105).
    for(int story:{70400,71400,80600})walk("func7003",story,0x466f30a5u,0xc5a1a5eeu);
    walk("func7004",71400,0x467612edu,0xc5aac517u);
}
void CheckM11IntToFloat(std::int32_t input,std::uint32_t expected_bits) {
    auto module=std::make_shared<CsbModule>();
    CsbFunction function;function.name="Main";function.result.token=69;function.stack_slots=1;
    // Original M11 func7001 offsets 348..396: call int giGetRandnum,
    // push its return, convert, store/reload the local, call float SetAng.
    function.instructions={{0,0,1,6,1},{6,6,2,8,360},{14,14,2,8,1},
        {22,22,97,8,static_cast<std::uint32_t>(-89)},{30,30,88,4,0},
        {34,34,32,4,0},{38,38,8,6,1},{44,44,108,4,0},{48,48,4,6,1},
        {54,54,97,8,static_cast<std::uint32_t>(-253)},{62,62,13,6,0}};
    module->functions.push_back(std::move(function));
    struct Host final:IScriptServices {
        std::int32_t value{};
        std::uint32_t expected{};
        unsigned calls{};
        ScriptResponse Invoke(const ScriptCall& call)override{
            if(calls++==0){
                Check(call.system_id==89 && call.arguments.size()==2 &&
                      std::get<std::int32_t>(call.arguments[0])==1 && std::get<std::int32_t>(call.arguments[1])==360,
                      "M11 RNG argument order");
                return {value,false};
            }
            Check(call.system_id==253 && call.arguments.size()==1 &&
                  std::bit_cast<std::uint32_t>(std::get<float>(call.arguments[0]))==expected,
                  "M11 angle did not receive signed int converted to float");
            return {};
        }
    } host;
    host.value=input;host.expected=expected_bits;
    ScriptGlobals globals{};CsbExecution execution(module,"Main",globals,host);
    Check(execution.Execute()==ScriptState::finished && host.calls==2,"M11 int-to-float callback chain failed");
}
void CheckWineDoubleArithmetic() {
    auto module=std::make_shared<CsbModule>();CsbFunction function;
    function.name="Main";function.result.token=69;
    const auto bits=[](double value){return std::bit_cast<std::uint64_t>(value);};
    function.instructions={{0,0,2,8,std::bit_cast<std::uint32_t>(-6)},{8,8,82,4,0},
        {12,12,66,12,bits(3.0)},{24,24,75,4,0},
        {28,28,66,12,bits(4.0)},{40,40,74,4,0},
        {44,44,66,12,bits(10.0)},{56,56,72,4,0},
        {60,60,66,12,bits(3.0)},{72,72,78,4,0},
        {76,76,100,8,static_cast<std::uint32_t>(-1)},{84,84,13,6,0}};
    module->functions.push_back(std::move(function));ScriptGlobals globals{};
    StringAllocationHost host;CsbExecution execution(module,"Main",globals,host);
    Check(execution.Execute()==ScriptState::finished && globals[0]==-1,
        "legacy signed conversion, double arithmetic and comparison stack widths");
}
void CheckStringConcatOperandOrder() {
    auto module=std::make_shared<CsbModule>();
    module->strings={DecodeGbk("\xce\xe5"),DecodeGbk("\xca\xae"),DecodeGbk("\xbe\xc5")}; // five, ten, nine
    CsbFunction function;function.name="Main";function.result.token=69;function.stack_slots=1;
    // Like func7006's two CALLSYS -26 instructions, put the first CDECL
    // argument on top, and pass the first result as the next call's first arg.
    const auto concat=static_cast<std::uint32_t>(-26);
    function.instructions={{0,0,1,6,1},
        {6,6,90,6,0},{12,12,0,6,1},{18,18,90,6,1},{24,24,0,6,1},{30,30,90,6,2},{36,36,0,6,1},
        {42,42,97,8,concat},{50,50,112,6,1},{56,56,4,6,1},
        {62,62,97,8,concat},{70,70,112,6,1},{76,76,4,6,1},
        {82,82,97,8,static_cast<std::uint32_t>(-154)},{90,90,13,6,0}};
    module->functions.push_back(std::move(function));
    struct Host final:IScriptServices {
        unsigned calls{};
        ScriptResponse Invoke(const ScriptCall& call) override {
            Check(call.system_id==154 && call.arguments.size()==1,"unexpected string test observer");
            Check(std::get<std::string>(call.arguments.front())==DecodeGbk("\xbe\xc5\xca\xae\xce\xe5"),
                  "CDECL string concat should produce 95, not 59");
            ++calls;return {true,false};
        }
    } host;
    // Raw constants are already typed strings on the stack; this test avoids
    // conflating the string factory ABI with the concat operand order.
    ScriptGlobals globals{};CsbExecution execution(module,"Main",globals,host);
    Check(execution.Execute()==ScriptState::finished && host.calls==1,"legacy string concatenation did not reach observer");
}
void CheckDoubleCameraPitchExpression(float pitch,float expected) {
    auto module=std::make_shared<CsbModule>();CsbFunction function;
    function.name="Main";function.result.token=69;
    function.instructions={{0,0,2,8,std::bit_cast<std::uint32_t>(pitch)},
        {8,8,84,4,0},{12,12,66,12,std::bit_cast<std::uint64_t>(7.0)},
        {24,24,73,4,0},{28,28,81,4,0},
        {32,32,100,8,static_cast<std::uint32_t>(-1)},{40,40,13,6,0}};
    module->functions.push_back(std::move(function));ScriptGlobals globals{};StringAllocationHost host;
    CsbExecution execution(module,"Main",globals,host);
    Check(execution.Execute()==ScriptState::finished && std::bit_cast<float>(globals[0])==expected,
          "mixed-precision legacy pitch expression failed");
}
void CheckIndexedJumpOpcode(std::uint32_t index,std::int32_t expected) {
    auto module=std::make_shared<CsbModule>();CsbFunction function;function.name="Main";function.result.token=69;
    function.instructions={{0,0,2,8,index},{8,8,85,4,0},{12,12,14,8,8},{20,20,14,8,22},
        {28,28,2,8,111},{36,36,100,8,static_cast<std::uint32_t>(-1)},{44,44,13,6,0},
        {50,50,2,8,222},{58,58,100,8,static_cast<std::uint32_t>(-1)},{66,66,13,6,0}};
    module->functions.push_back(std::move(function));ScriptGlobals globals{};StringAllocationHost host;
    CsbExecution execution(module,"Main",globals,host);
    Check(execution.Execute()==ScriptState::finished && globals[0]==expected,"legacy JMPP jump table failed");
}
void CheckReferenceByteOps() {
    auto module=std::make_shared<CsbModule>();CsbFunction function;
    function.name="Main";function.result.token=69;
    function.instructions={{0,0,1,6,1},{6,6,2,8,0x1234u},{14,14,7,6,1},
        {20,20,57,4,0},{24,24,0,6,1},{30,30,7,6,1},{36,36,116,6,0},
        {42,42,100,8,static_cast<std::uint32_t>(-1)},{50,50,13,6,0}};
    module->functions.push_back(std::move(function));ScriptGlobals globals{};
    StringAllocationHost host;CsbExecution execution(module,"Main",globals,host);
    Check(execution.Execute()==ScriptState::finished && globals[0]==0x34,
        "BC_WRT1/BC_RD1 reference semantics failed");
}
void CheckModuleInitialization() {
    auto module=std::make_shared<CsbModule>();
    module->global_slots=2;
    module->initialize.instructions={{0,0,99,8,0xffffffffu},{8,0,95,8,100200},
        {16,0,19,4,0},{20,0,65,8,1},{28,0,57,4,0},{32,0,0,6,1},
        {38,0,2,8,7},{46,0,100,8,0},{54,0,13,6,0}};
    module->finalize.instructions={{0,0,13,6,0}};
    CsbFunction main;main.name="Main";main.result.token=69;
    main.instructions={{0,0,99,8,1},{8,0,100,8,0xffffffffu},
        {16,0,65,8,0},{24,0,30,4,0},{28,0,0,6,1},{34,0,13,6,0}};
    module->functions.push_back(main);
    ScriptGlobals globals{};globals[0]=100100;StringAllocationHost host;
    auto state=std::make_shared<CsbModuleState>();
    CsbExecution::InitializeModule(module,globals,host,{},state);
    Check(state->initialized && state->globals==std::vector<std::uint32_t>({7,1}),"module init must evaluate actual global values");
    globals[0]=200000;
    CsbExecution first(module,"Main",globals,host,{},state);
    Check(first.Execute()==ScriptState::finished && globals[0]==1 && state->globals[0]==8,"entry uses shared module globals");
    CsbExecution second(module,"Main",globals,host,{},state);
    Check(second.Execute()==ScriptState::finished && state->globals[0]==9 && state->globals[1]==1,"module initialization runs only once");
    auto invalid=std::make_shared<CsbModule>(*module);invalid->imports.push_back({});
    Reject([&]{CsbExecution bad(invalid,"Main",globals,host);});
}
}
int main(int argc,char** argv){
    try {
        if(argc==3 && std::string_view(argv[2])=="--q01-opening") {
            std::ifstream input(argv[1],std::ios::binary);PackageReader package(input);
            CheckQ01OpeningStrings(std::make_shared<const CsbModule>(ReadCsb(package.Read("Q01.csb"))));
            std::cout<<"original Q01 opening string calls passed at story 10100\n";return 0;
        }
        if(argc==3 && std::string_view(argv[2])=="--q06-walk") {
            std::ifstream input(argv[1],std::ios::binary);PackageReader package(input);
            CheckQ06Walk(std::make_shared<const CsbModule>(ReadCsb(package.Read("Q06.csb"))));
            std::cout<<"original Q06 func7002/7003/7004 walks passed (70400/71400/80600)\n";return 0;
        }
        if(argc==3 && std::string_view(argv[2])=="--q04-init") {
            std::ifstream input(argv[1],std::ios::binary);PackageReader package(input);
            auto module=std::make_shared<const CsbModule>(ReadCsb(package.Read("Q04.csb")));
            ScriptGlobals globals{};globals[0]=100200;StringAllocationHost host;
            auto state=std::make_shared<CsbModuleState>();
            CsbExecution::InitializeModule(module,globals,host,DecodeGbk,state);
            Check(state->globals==std::vector<std::uint32_t>({0,1,1,1}),"original Q04 global initialization at story 100200");
            std::cout<<"original Q04 init passed at story 100200\n";return 0;
        }
        if(argc==5 && std::string_view(argv[3])=="--extract") {
            std::ifstream input(argv[1],std::ios::binary);PackageReader package(input);
            const auto bytes=package.Read(argv[2]);std::ofstream output(argv[4],std::ios::binary|std::ios::trunc);
            if(!output.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size())))
                throw std::runtime_error("cannot write extracted CSB");
            std::cout<<"extracted "<<bytes.size()<<" CSB bytes\n";return 0;
        }
        if((argc==5 || argc==6) && std::string_view(argv[4])=="--steps"){
            std::ifstream input(argv[1],std::ios::binary);PackageReader package(input);
            auto module=std::make_shared<const CsbModule>(ReadCsb(package.Read(argv[2])));
            struct Recording final:IScriptServices {
                ScriptImmediateState immediate;std::string trace;unsigned frame{},calls{};
                std::uint32_t ImmediateMode() const override{return immediate.Current();}
                ScriptResponse Invoke(const ScriptCall& call) override {
                    ++calls;trace+="step "+std::to_string(frame)+" "+EncodeScriptCall(call);
                    if(call.system_id==55)immediate.Begin();else if(call.system_id==56)immediate.End();
                    if(call.system_id==133 || call.system_id==287 || call.system_id==288)return {std::int32_t(1),false};return {};
                }
            } recording;
            ScriptGlobals globals{};if(argc==6)globals[0]=std::stoi(argv[5]);CsbExecution execution(module,argv[3],globals,recording,DecodeGbk);
            for(unsigned frame=1;frame<=10000;++frame){
                recording.frame=frame;const auto state=execution.Execute(1000000,ScriptRunMode::original_steps);
                recording.trace+="frame "+std::to_string(frame)+" mode "+std::to_string(recording.ImmediateMode())+" saved "+std::to_string(recording.immediate.Saved())+" story "+std::to_string(globals[0])+" calls "+std::to_string(recording.calls)+" state "+(state==ScriptState::finished?"finished":state==ScriptState::suspended?"suspended":"failed")+"\n";
                if(state==ScriptState::failed){std::cout<<recording.trace;throw std::runtime_error(execution.Error());}
                if(state==ScriptState::finished){std::cout<<recording.trace<<"final "<<globals[0]<<'\n';return 0;}
            }throw std::runtime_error("legacy step fixture frame limit exceeded");
        }
        if((argc==5 || argc==6) && std::string_view(argv[4])=="--execute") {
            std::ifstream input(argv[1],std::ios::binary);PackageReader package(input);
            auto module=std::make_shared<CsbModule>(ReadCsb(package.Read(argv[2])));
            struct Recording:IScriptServices {
                unsigned calls{};std::string trace;
                ScriptResponse Invoke(const ScriptCall& call) override {
                    ++calls;trace+=EncodeScriptCall(call);
                    // Same explicit query fixtures as the source/stack opening oracle.
                    if(call.system_id==133 || call.system_id==287 || call.system_id==288)return {std::int32_t(1),true};
                    return {{},true};
                }
            } recording;
            ScriptGlobals globals{};if(argc==6)globals[0]=std::stoi(argv[5]);CsbExecution execution(module,argv[3],globals,recording,DecodeGbk);
            for(unsigned tick=0;tick<10001;++tick) {
                const auto state=execution.Execute(10000);
                if(state==ScriptState::failed){std::cout<<recording.trace;throw std::runtime_error(execution.Error());}
                if(state==ScriptState::finished){std::cout<<recording.trace<<"final "<<globals[0]<<'\n';return 0;}
            }
            throw std::runtime_error("legacy execution call budget exhausted");
        }
        if(argc==4){std::ifstream input(argv[1],std::ios::binary);PackageReader package(input);Inspect(ReadCsb(package.Read(argv[2])),argv[3]);return 0;}
        const auto fixture=Fixture();const auto module=ReadCsb(fixture);
        Check(module.functions.size()==1 && module.Find("Main") && !module.Find("missing"));
        Check(module.Find("Main")->instructions[1].offset==8 && module.Find("Main")->instructions[1].file_offset>8);
        Check(module.strings[0]==std::string("\xc4\xe3\xba\xc3\0",5));
        CheckIntegerConversionOpcode(42,std::bit_cast<std::uint32_t>(-150.75f),-150);
        CheckSubtractImmediateOpcode(5u,1u,4);
        CheckSubtractImmediateOpcode(0u,1u,-1);
        CheckSubtractImmediateOpcode(0x80000000u,1u,2147483647);
        CheckIntegerBinaryOpcode(23,95,4,99);
        CheckIntegerBinaryOpcode(23,INT32_MAX,1,INT32_MIN);
        CheckIntegerBinaryOpcode(24,99,4,95);
        CheckIntegerBinaryOpcode(26,-19,10,-1);
        CheckIntegerBinaryOpcode(27,-19,10,-9);
        CheckIntegerBinaryOpcode(26,1,0,std::nullopt);
        CheckIntegerBinaryOpcode(27,INT32_MIN,-1,std::nullopt);
        CheckM11IntToFloat(359,0x43b38000u);
        CheckM11IntToFloat(-1,0xbf800000u);
        CheckM11IntToFloat(INT32_MIN,0xcf000000u);
        CheckM11IntToFloat(INT32_MAX,0x4f000000u);
        CheckWineDoubleArithmetic();
        CheckQ06Distance(1.f,-30.f);
        CheckQ06Distance(0.f,std::nullopt);
        CheckQ06Distance(-0.f,std::bit_cast<float>(0x7f800000u));
        CheckStringConcatOperandOrder();
        CheckStringFailureContext();
        CheckDoubleCameraPitchExpression(29.5f,22.5f);
        CheckDoubleCameraPitchExpression(3.25f,-3.75f);
        CheckIndexedJumpOpcode(0u,111);
        CheckIndexedJumpOpcode(1u,222);
        CheckIntegerConversionOpcode(42,std::bit_cast<std::uint32_t>(-149.75f),-149);
        CheckIntegerConversionOpcode(42,std::bit_cast<std::uint32_t>(37.9f),37);
        CheckIntegerConversionOpcode(53,0x80u,-128);
        CheckIntegerConversionOpcode(54,0x8001u,-32767);
        CheckIntegerConversionOpcode(55,0x1234ff80u,0x80);
        CheckIntegerConversionOpcode(56,0x1234ff80u,0xff80);
        CheckReferenceByteOps();
        CheckModuleInitialization();
        for(std::size_t i=0;i<fixture.size();++i)Reject([&]{ReadCsb(std::span(fixture).first(i));});
        auto bad=fixture;bad.push_back(0);Reject([&]{ReadCsb(bad);});
        const auto offset=module.Find("Main")->instructions[0].file_offset;
        bad=fixture;bad[offset]=123;Reject([&]{ReadCsb(bad);});
        bad=fixture;bad[offset+1]=1;Reject([&]{ReadCsb(bad);});
        bad=fixture;bad[offset+1]=0xff;bad[offset+2]=0xff;bad[offset+3]=0xff;bad[offset+4]=0xff;Reject([&]{ReadCsb(bad);});
        for(unsigned op=0;op<123;++op)Check(CsbInstructionBytes(static_cast<std::uint8_t>(op))>=4);
        Reject([]{CsbInstructionBytes(255);});
        struct Empty:IScriptServices {ScriptResponse Invoke(const ScriptCall&) override {throw std::runtime_error("unexpected service");}} empty;
        ScriptGlobals globals{};auto shared=std::make_shared<CsbModule>(module);
        CsbExecution small(shared,"Main",globals,empty);
        Check(small.Execute(1)==ScriptState::suspended && small.PauseReason()==ScriptPause::budget);
        Check(small.Execute(1)==ScriptState::finished);Reject([&]{small.Execute();});
        shared->functions[0].instructions={{0,0,97,8,static_cast<std::uint32_t>(-237)},
            {8,0,2,8,123},{16,0,100,8,0xffffffffu},{24,0,13,6,0}};
        struct Pause:IScriptServices {unsigned calls{};ScriptResponse Invoke(const ScriptCall& call) override {Check(call.system_id==237);++calls;return {{},true};}} pause;
        CsbExecution resumed(shared,"Main",globals,pause);
        Check(resumed.Execute()==ScriptState::suspended && resumed.PauseReason()==ScriptPause::service && globals[0]==0);
        Check(resumed.Execute()==ScriptState::finished && globals[0]==123 && pause.calls==1);
        CsbExecution failed(shared,"Main",globals,empty);Check(failed.Execute()==ScriptState::failed);Reject([&]{failed.Execute();});
        shared->functions[0].instructions[0].opcode=122;CsbExecution unsupported(shared,"Main",globals,pause);
        Check(unsupported.Execute()==ScriptState::failed && pause.calls==1);
        shared->functions[0].instructions={{0,0,12,8,1},{8,0,13,6,0}};
        CsbFunction helper;helper.name="Helper";helper.id=1;helper.result.token=69;
        helper.instructions={{0,0,97,8,static_cast<std::uint32_t>(-237)},{8,0,13,6,0}};shared->functions.push_back(helper);
        CsbExecution nested(shared,"Main",globals,pause);
        Check(nested.Execute()==ScriptState::suspended && pause.calls==2);
        Check(nested.Execute()==ScriptState::finished && pause.calls==2);
        shared->functions[0].instructions={{0,0,2,8,42},{8,0,12,8,1},{16,0,88,4,0},{20,0,100,8,0xffffffffu},{28,0,13,6,0}};
        shared->functions[1].instructions={{0,0,4,6,0},{6,0,86,4,0},{10,0,13,6,1}};
        CsbType integer;integer.token=62;shared->functions[1].parameters={integer};shared->functions[1].result=integer;
        CsbExecution arguments(shared,"Main",globals,empty);Check(arguments.Execute()==ScriptState::finished && globals[0]==42);
        // SET8 must preserve both halves and the original low-word-first stack.
        struct Wait:IScriptServices {
            unsigned calls{};
            ScriptResponse Invoke(const ScriptCall& call) override {
                Check(call.system_id==239 && call.arguments.size()==1);
                Check(std::get<double>(call.arguments[0])==-1.23456789012345);
                ++calls;return {{},true};
            }
        } wait;
        shared->functions[0].instructions={{0,0,66,12,std::bit_cast<std::uint64_t>(-1.23456789012345)},
            {12,0,97,8,static_cast<std::uint32_t>(-239)},{20,0,13,6,0}};
        CsbExecution wide(shared,"Main",globals,wait);
        Check(wide.Execute()==ScriptState::suspended && wide.PauseReason()==ScriptPause::service && wait.calls==1);
        Check(wide.Execute()==ScriptState::finished && wait.calls==1);
        {
            ScriptGlobals allocated_globals{};StringAllocationHost allocated_host;
            CsbExecution allocated(StringAllocationFixture(),"Main",allocated_globals,allocated_host);
            Check(allocated.Execute()==ScriptState::finished && allocated_host.calls==1,
                "BC_ALLOC/BC_FREE string lifecycle failed");
        }
        {
            ScriptGlobals failed_globals{};StringAllocationHost failed_host;failed_host.fail=true;
            CsbExecution failed(StringAllocationFixture(),"Main",failed_globals,failed_host);
            Check(failed.Execute()==ScriptState::failed && failed_host.calls==1 &&
                failed.Error().find("controlled allocation callback failure")!=std::string::npos,
                "BC_ALLOC exception cleanup failed");
        }
        struct Host:IScriptContextServices {ScriptResponse Invoke(const ScriptRequest&) override {throw std::runtime_error("unexpected stack service");}} host;
        ScriptStack stack(globals);stack.LoadCsb("original",fixture);Check(bool(stack.Push("original","void Main()",host)));
        Reject([&]{stack.LoadCsb("original",fixture);});
        Check(stack.Tick(0,1)==ScriptState::suspended && stack.WaitKind()==ScriptWaitKind::none);
        Check(stack.Tick(0,1)==ScriptState::finished && stack.PopFinished());
        Check(bool(stack.Push("original","void Main()",host)));stack.Clear();Check(stack.Depth()==0);
        std::cout<<"CSB exact lengths, wire widths, raw GBK, instructions, jumps and truncation passed\n";
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
