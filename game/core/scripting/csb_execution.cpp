/*
 * Typed compatibility adaptation of instruction semantics from AngelScript
 * 2.2.0 source/as_context.cpp. This is an altered implementation, not the
 * original AngelScript engine. Original notice:
 *
 * AngelCode Scripting Library
 * Copyright (c) 2003-2005 Andreas Jönsson
 *
 * This software is provided 'as-is', without any express or implied
 * warranty. In no event will the authors be held liable for any
 * damages arising from the use of this software.
 *
 * Permission is granted to anyone to use this software for any
 * purpose, including commercial applications, and to alter it and
 * redistribute it freely, subject to the following restrictions:
 *
 * 1. The origin of this software must not be misrepresented; you
 *    must not claim that you wrote the original software. If you use
 *    this software in a product, an acknowledgment in the product
 *    documentation would be appreciated but is not required.
 * 2. Altered source versions must be plainly marked as such, and
 *    must not be misrepresented as being the original software.
 * 3. This notice may not be removed or altered from any source
 *    distribution.
 *
 * The original version of this library can be located at:
 * http://www.angelcode.com/angelscript/
 * Andreas Jönsson, andreas@angelcode.com
 */
#include "core/scripting/csb_execution.h"
#include <bit>
#include <cmath>
#include <sstream>
#include <stdexcept>

namespace pal4::portable {
namespace {
std::string_view Declaration(int id) {
    switch(id) {
#define PAL4_GAME_FUNCTION(number,text) case number:return text;
#include "game_function_catalog.inc"
#undef PAL4_GAME_FUNCTION
    default:throw std::runtime_error("unsupported legacy system function "+std::to_string(id));
    }
}
std::string Ascii(std::string_view text) {
    for(unsigned char c:text)if(c>=128)throw std::runtime_error("GBK decoder is required for legacy script text");
    return std::string(text);
}
}
struct CsbExecution::Impl {
    struct Reference {bool global{};std::size_t index{};bool module{};};
    using Text=std::shared_ptr<std::string>;
    using Cell=std::variant<std::uint32_t,Reference,Text>;
    std::shared_ptr<const CsbModule> module;
    std::shared_ptr<CsbModuleState> module_state;
    const CsbFunction* function{};
    ScriptGlobals& globals;IScriptServices& services;CsbTextDecoder decoder;
    std::vector<Cell> stack;
    std::size_t sp{},fp{},pc{};
    struct Frame {const CsbFunction* function;std::size_t pc,fp,sp;};
    std::vector<Frame> frames;
    Cell temporary{};Text object;
    std::uint64_t return_bits{};
    ScriptState state{ScriptState::prepared};ScriptPause pause{};std::string error;
    bool executing{},original_steps{},repeat_steps{};
    std::vector<ScriptDebugFrame> failure_frames;
    std::vector<ScriptDebugFrame> Snapshot() const {
        std::vector<ScriptDebugFrame> result;
        const auto append=[&](const CsbFunction* f,std::size_t next){
            if(!f)return;
            ScriptDebugFrame frame;frame.function=f->name;frame.function_id=f->id;
            if(next && next<=f->instructions.size()){
                const auto& instruction=f->instructions[next-1];frame.instruction=static_cast<std::int64_t>(next-1);
                frame.bytecode_offset=instruction.offset;frame.opcode=instruction.opcode;
            }
            result.push_back(std::move(frame));
        };
        for(const auto& frame:frames)append(frame.function,frame.pc);
        append(function,pc);return result;
    }
    Impl(std::shared_ptr<const CsbModule> m,ScriptGlobals& g,IScriptServices& s,CsbTextDecoder d,std::shared_ptr<CsbModuleState> state)
        :module(std::move(m)),module_state(std::move(state)),globals(g),services(s),decoder(d?std::move(d):Ascii),stack(65536),sp(stack.size()),fp(sp) {}
    Cell& Top(std::size_t offset=0) {
        if(offset>=stack.size()-sp)throw std::runtime_error("legacy operand stack underflow");return stack[sp+offset];
    }
    void Push(Cell value) {if(!sp)throw std::runtime_error("legacy stack overflow");stack[--sp]=std::move(value);}
    Cell Pop(){auto value=Top();stack[sp++]=std::uint32_t{};return value;}
    static std::uint32_t Number(const Cell& value) {
        if(!std::holds_alternative<std::uint32_t>(value))throw std::runtime_error("legacy numeric slot has a reference");
        return std::get<std::uint32_t>(value);
    }
    std::uint64_t PopQword() {
        const auto low=std::uint64_t(Number(Pop()));
        const auto high=std::uint64_t(Number(Pop()));
        return low|(high<<32);
    }
    void PushQword(std::uint64_t bits) {
        Push(static_cast<std::uint32_t>(bits>>32));
        Push(static_cast<std::uint32_t>(bits));
    }
    Cell& Local(std::int32_t offset) {
        const auto index=std::int64_t(fp)-offset;
        if(index<0 || index>=static_cast<std::int64_t>(stack.size()))throw std::runtime_error("legacy local outside stack");
        return stack[static_cast<std::size_t>(index)];
    }
    Cell Read(const Reference& r) {
        if(r.module)return module_state->globals.at(r.index);
        if(r.global)return static_cast<std::uint32_t>(globals.at(r.index));return stack.at(r.index);
    }
    void Write(const Reference& r,Cell value) {
        if(r.module){module_state->globals.at(r.index)=Number(value);return;}
        if(r.global)globals.at(r.index)=std::bit_cast<std::int32_t>(Number(value));else stack.at(r.index)=std::move(value);
    }
    void CleanupFailedState() noexcept {
        for(auto& cell:stack)cell=std::uint32_t{};
        temporary=std::uint32_t{};object.reset();frames.clear();
    }
    static Reference Ref(const Cell& value) {
        if(!std::holds_alternative<Reference>(value))throw std::runtime_error("legacy checked reference required");return std::get<Reference>(value);
    }
    Text String(const Cell& value) {
        const Cell selected=std::holds_alternative<Reference>(value)?Read(Ref(value)):value;
        const auto* text=std::get_if<Text>(&selected);
        if(text && *text)return *text;
        // Instruction indices differ between script packages. Report the VM
        // operation and cell kind, never the cell value or script strings.
        const auto& code=function->instructions;
        const auto& op=code.at(pc-1);
        std::ostringstream detail;
        detail<<"legacy string reference required (opcode="<<unsigned(op.opcode);
        if(op.opcode==97)detail<<" service="<<(0u-static_cast<std::uint32_t>(op.operand));
        if(pc>=2)detail<<" prior_opcode="<<unsigned(code[pc-2].opcode);
        detail<<" cell="<<(text?"null-string":std::holds_alternative<Reference>(selected)?"reference":"number")<<')';
        throw std::runtime_error(detail.str());
    }
    void Jump(const CsbInstruction& instruction) {
        const auto target=std::int64_t(instruction.offset)+instruction.bytes+
            std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(instruction.operand));
        for(std::size_t index=0;index<function->instructions.size();++index)
            if(function->instructions[index].offset==target){pc=index;return;}
        throw std::runtime_error("legacy jump target missing");
    }
    bool Call(int id) {
        // 0x7E1000 registers sqrtf (0x7E12E0) as math function 48, before
        // PAL4's game services. Q06 reads the result with BC_RRET4.
        if(id==48) {
            const auto input=std::bit_cast<float>(Number(Pop()));
            return_bits=std::bit_cast<std::uint32_t>(std::sqrt(input));
            return false;
        }
        if(id==19) {
            const auto length=Number(Pop());const auto text=String(Pop());
            if(length!=text->size())throw std::runtime_error("legacy string factory length mismatch");
            object=std::make_shared<std::string>(decoder(*text));return false;
        }
        if(id==17 || id==18) {
            const auto destination=String(Pop()),value=String(Pop());
            if(id==17)*destination=*value;else *destination+=*value;
            object=destination;
            return false;
        }
        if(id==34 || id==35) {
            const auto destination=String(Pop());
            const auto value=std::bit_cast<std::int32_t>(Number(Pop()));
            if(id==34)*destination=std::to_string(value);else *destination+=std::to_string(value);
            object=destination;
            return false;
        }
        if(id==26) {
            // AS2.2 RegisterScriptString registers operator+(a,b) as CDECL:
            // first argument (a) is at SP. M10 func7006 pushes/swaps its
            // operands accordingly before CALLSYS -26.
            const auto left=String(Pop()),right=String(Pop());
            object=std::make_shared<std::string>(*left+*right);return false;
        }
        if(id==36) {
            const auto text=String(Pop());const auto value=std::bit_cast<std::int32_t>(Number(Pop()));
            object=std::make_shared<std::string>(*text+std::to_string(value));return false;
        }
        if(id==37) {
            const auto value=std::bit_cast<std::int32_t>(Number(Pop()));const auto text=String(Pop());
            object=std::make_shared<std::string>(std::to_string(value)+*text);return false;
        }
        const auto declaration=Declaration(id);const auto open=declaration.find('('),close=declaration.rfind(')');
        ScriptCall call{id,globals[0],{}};
        std::istringstream arguments(std::string(declaration.substr(open+1,close-open-1)));std::string parameter;
        while(std::getline(arguments,parameter,',')) {
            std::istringstream words(parameter);std::string type;words>>type;if(type.empty())continue;
            if(parameter.find("out")!=std::string::npos)throw std::runtime_error("legacy writable argument requires typed service");
            if(type=="string" || type=="string&")call.arguments.emplace_back(*String(Pop()));
            else if(type=="int")call.arguments.emplace_back(std::bit_cast<std::int32_t>(Number(Pop())));
            else if(type=="bool")call.arguments.emplace_back((Number(Pop())&255)!=0);
            else if(type=="float")call.arguments.emplace_back(std::bit_cast<float>(Number(Pop())));
            else if(type=="double")call.arguments.emplace_back(std::bit_cast<double>(PopQword()));
            else throw std::runtime_error("unsupported legacy parameter "+type);
        }
        const auto response=services.Invoke(call);const auto result=declaration.substr(0,declaration.find(' '));
        if(result=="void") {if(!std::holds_alternative<std::monostate>(response.value))throw std::runtime_error("legacy void callback returned a value");}
        else if(result=="int")return_bits=static_cast<std::uint32_t>(std::get<std::int32_t>(response.value));
        else if(result=="bool")return_bits=std::get<bool>(response.value)?1:0;
        else if(result=="float")return_bits=std::bit_cast<std::uint32_t>(std::get<float>(response.value));
        else throw std::runtime_error("unsupported legacy callback result");
        return response.suspend;
    }
    void StepBoundary() {
        if(original_steps && !(repeat_steps && services.ImmediateMode()==1)){
            state=ScriptState::suspended;pause=ScriptPause::step;
        }
    }
    void Instruction(const CsbInstruction& i) {
        const auto u=static_cast<std::uint32_t>(i.operand);const auto s=std::bit_cast<std::int32_t>(u);
        const auto local=static_cast<std::int16_t>(u&65535);
        switch(i.opcode) {
        case 0:for(unsigned n=0;n<(u&65535);++n)(void)Pop();break;
        case 1:for(unsigned n=0;n<(u&65535);++n)Push(std::uint32_t{});break;
        case 2:Push(u);break;
        case 3:Top()=Read(Ref(Top()));break;
        case 4:Push(Local(local));break;
        case 5: {const auto ref=Ref(Pop());Write(ref,Top());break;}
        case 6: {const auto ref=Ref(Pop());Write(ref,Pop());break;}
        case 7: {const auto index=std::int64_t(fp)-local;if(index<0 || index>=static_cast<std::int64_t>(stack.size()))throw std::runtime_error("legacy frame reference outside stack");Push(Reference{false,static_cast<std::size_t>(index)});break;}
        case 8:Local(local)=Pop();break;
        case 9:std::swap(Top(),Top(1));break;
        case 10:temporary=Top();break;
        case 11:Push(temporary);break;
        case 12: {
            if(s<0 || (u&0x40000000u))throw std::runtime_error("invalid legacy script function ID");
            const auto& target=module->functions.at(u&65535);
            if(!target.object_type.empty())throw std::runtime_error("legacy object method call requires binding support");
            if(frames.size()>=256)throw std::runtime_error("legacy call depth limit exceeded");
            frames.push_back({function,pc,fp,sp});function=&target;pc=0;fp=sp;
            for(const auto& variable:function->object_variables)Local(variable.position)=std::uint32_t{};
            break;
        }
        case 13: {
            if(frames.empty()){state=ScriptState::finished;break;}
            const auto previous=frames.back();frames.pop_back();
            if((u&65535)>stack.size()-previous.sp)throw std::runtime_error("legacy return argument count exceeds stack");
            while(sp<fp)(void)Pop();function=previous.function;pc=previous.pc;fp=previous.fp;sp=previous.sp;
            for(unsigned n=0;n<(u&65535);++n)(void)Pop();break;
        }
        case 14:Jump(i);break;
        case 85: { // AngelScript 2.2 BC_JMPP indexes following two-dword JMPs.
            const auto index=std::bit_cast<std::int32_t>(Number(Pop()));
            const auto target=std::int64_t(i.offset)+i.bytes+std::int64_t(index)*8;
            bool found=false;
            for(std::size_t j=0;j<function->instructions.size();++j)if(function->instructions[j].offset==target){pc=j;found=true;break;}
            if(!found)throw std::runtime_error("legacy indexed jump target missing");
            break;
        }
        case 15:case 16:case 91:case 92:case 93:case 94: {
            const auto value=std::bit_cast<std::int32_t>(Number(Pop()));
            const bool take=i.opcode==15?value==0:i.opcode==16?value!=0:i.opcode==91?value<0:i.opcode==92?value>=0:i.opcode==93?value>0:value<=0;
            if(take)Jump(i);break;
        }
        case 17:case 18:case 19:case 20:case 21:case 22: {
            const auto value=std::bit_cast<std::int32_t>(Number(Top()));
            const bool result=i.opcode==17?value==0:i.opcode==18?value!=0:i.opcode==19?value<0:
                i.opcode==20?value>=0:i.opcode==21?value>0:value<=0;
            Top()=static_cast<std::uint32_t>(result);break;
        }
        case 23:case 24: { // BC_ADDi/BC_SUBi: modulo-2^32 word arithmetic.
            const auto right=Number(Pop());
            const auto left=Number(Top());
            Top()=i.opcode==23?left+right:left-right;
            break;
        }
        case 26:case 27: { // BC_DIVi/BC_MODi: signed x86 quotient and remainder.
            const auto right=std::bit_cast<std::int32_t>(Number(Pop()));
            const auto left=std::bit_cast<std::int32_t>(Number(Top()));
            if(right==0)throw std::runtime_error("legacy integer divide by zero");
            if(left==INT32_MIN && right==-1)throw std::runtime_error("legacy integer divide overflow");
            Top()=std::bit_cast<std::uint32_t>(i.opcode==26?left/right:left%right);
            break;
        }
        case 29: { // AngelScript 2.2 BC_CMPi signs the wrapped 32-bit subtraction.
            const auto right = Number(Pop());
            const auto difference = std::bit_cast<std::int32_t>(Number(Top()) - right);
            Top() = difference < 0 ? std::uint32_t(-1) : std::uint32_t(difference != 0);
            break;
        }
        case 30:case 31: {
            const auto reference=Ref(Top());
            const auto value=Number(Read(reference));
            Write(reference,value+(i.opcode==30?1u:std::uint32_t(-1)));
            break;
        }
        case 32: { // AS2.2 BC_I2F (as_context.cpp): replace signed int at SP with float.
            const auto value=std::bit_cast<std::int32_t>(Number(Top()));
            Top()=std::bit_cast<std::uint32_t>(static_cast<float>(value));
            break;
        }
        case 33:case 35:case 36: { // BC_ADDf, BC_MULf, BC_DIVf (0x7EEAF4, 0x7EEB1C, 0x7EEB30).
            const auto right_bits=Number(Top());
            // The VM compares the raw word, so -0.0 is not the +0.0 trap.
            if(i.opcode==36 && right_bits==0)throw std::runtime_error("legacy float divide by zero");
            const auto right=std::bit_cast<float>(right_bits);
            (void)Pop();
            const auto left=std::bit_cast<float>(Number(Top()));
            const float result=i.opcode==33?left+right:i.opcode==35?left*right:left/right;
            Top()=std::bit_cast<std::uint32_t>(result);
            break;
        }
        case 42: { // BC_F2I: replace the float at SP with a signed integer.
            const auto value=std::bit_cast<float>(Number(Top()));
            if(!(value>=-0x1p31f && value<0x1p31f))
                throw std::runtime_error("legacy float-to-int value outside int32 range");
            Top()=std::bit_cast<std::uint32_t>(static_cast<std::int32_t>(value));
            break;
        }
        case 53:Top()=static_cast<std::uint32_t>(static_cast<std::int32_t>(std::bit_cast<std::int8_t>(static_cast<std::uint8_t>(Number(Top())))));break;
        case 54:Top()=static_cast<std::uint32_t>(static_cast<std::int32_t>(std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(Number(Top())))));break;
        case 55:Top()=Number(Top())&0xffu;break;
        case 56:Top()=Number(Top())&0xffffu;break;
        case 63:Push(std::uint32_t{});break;
        case 65:
            if(s<0)Push(Reference{true,static_cast<std::size_t>(-std::int64_t(s)-1),false});
            else Push(Reference{false,static_cast<std::size_t>(u&65535),true});
            break;
        // AngelScript 2.2 BC_SET8: reserve two 32-bit slots, low word at SP.
        case 66:PushQword(i.operand);break;
        case 72:case 73:case 74:case 75:case 78: {
            // Two low-word-first doubles at SP; comparison replaces them by
            // one signed word. BC_DIVd checks the raw RHS words for +0.
            const auto right_bits=PopQword();
            const auto right=std::bit_cast<double>(right_bits);
            const auto left=std::bit_cast<double>(PopQword());
            if(i.opcode==78){
                const auto difference=left-right;
                Push(difference==0.0?0u:difference<0.0?std::uint32_t(-1):1u);
                break;
            }
            if(i.opcode==75 && right_bits==0)throw std::runtime_error("legacy double divide by zero");
            const auto result=i.opcode==72?left+right:i.opcode==73?left-right:i.opcode==74?left*right:left/right;
            PushQword(std::bit_cast<std::uint64_t>(result));
            break;
        }
        case 81: { // BC_dTOf: shrink the top double to one word.
            const auto value=std::bit_cast<double>(PopQword());
            Push(std::bit_cast<std::uint32_t>(static_cast<float>(value)));
            break;
        }
        case 82: { // BC_iTOd: signed word becomes a double.
            const auto value=std::bit_cast<std::int32_t>(Number(Pop()));
            PushQword(std::bit_cast<std::uint64_t>(static_cast<double>(value)));
            break;
        }
        case 84: { // BC_fTOd: expand the top float to two words.
            const auto value=std::bit_cast<float>(Number(Pop()));
            PushQword(std::bit_cast<std::uint64_t>(static_cast<double>(value)));
            break;
        }
        case 86:return_bits=Number(Pop());break;
        case 88:Push(static_cast<std::uint32_t>(return_bits));break;
        case 109: {
            const auto type_index=static_cast<std::size_t>(u);
            const auto constructor=std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(i.operand>>32));
            if(module->used_types.at(type_index)!="string" || constructor!=-14)
                throw std::runtime_error("unsupported legacy object allocator or constructor");
            const auto destination=Ref(Top());
            auto allocated=std::make_shared<std::string>();
            Write(destination,Cell(std::move(allocated)));
            (void)Pop();
            break;
        }
        case 111:
            object=String(Local(local));Local(local)=std::uint32_t{};break;
        case 57:case 58: {
            const auto destination=Ref(Pop());
            const auto value=Number(Top());
            const auto mask=i.opcode==57?0xffu:0xffffu;
            Write(destination,(Number(Read(destination))&~mask)|(value&mask));
            break;
        }
        case 116:case 117: {
            const auto& source=Top();
            const auto value=std::holds_alternative<Reference>(source)?Read(Ref(source)):source;
            const auto bits=Number(value);
            Top()=i.opcode==116?bits&0xffu:bits&0xffffu;
            break;
        }
        case 90: {
            const auto& text=module->strings.at(u&65535);Push(std::make_shared<std::string>(text));Push(static_cast<std::uint32_t>(text.size()));break;
        }
        case 95:case 96: {const auto value=Number(Top());const auto left=std::bit_cast<std::int32_t>(value);Top()=static_cast<std::uint32_t>(i.opcode==95?(left<s?-1:left>s?1:0):(value<u?-1:value>u?1:0));break;}
        case 103: { // AngelScript 2.2 BC_CMPIf: compare SP to a float immediate by subtraction.
            const float difference=std::bit_cast<float>(Number(Top()))-std::bit_cast<float>(u);
            Top()=difference==0.f?0u:difference<0.f?std::uint32_t(-1):1u;
            break;
        }
        case 105: { // BC_SUBIf (0x7EF31E): subtract the immediate in place.
            const float difference=std::bit_cast<float>(Number(Top()))-std::bit_cast<float>(u);
            Top()=std::bit_cast<std::uint32_t>(difference);
            break;
        }
        case 102: { // AngelScript 2.2 BC_SUBIi: SP = SP - immediate, modulo 2^32.
            Top()=Number(Top())-u;break;
        }
        case 97:
            if(s>=0 || s==(-2147483647-1))throw std::runtime_error("invalid legacy system function ID");
            if(Call(-s)){state=ScriptState::suspended;pause=ScriptPause::service;}else StepBoundary();
            break;
        case 99:Push(Read(s<0?Reference{true,static_cast<std::size_t>(-std::int64_t(s)-1),false}:Reference{false,static_cast<std::size_t>(u&65535),true}));break;
        case 100:Write(s<0?Reference{true,static_cast<std::size_t>(-std::int64_t(s)-1),false}:Reference{false,static_cast<std::size_t>(u&65535),true},Pop());break;
        case 108:
            // ExecuteStep(0) consumes the cue before yielding. The original
            // executor decides whether to repeat from mode at frame entry.
            StepBoundary();
            break;
        case 110: {if(module->used_types.at(u)!="string")throw std::runtime_error("unsupported legacy object release");Write(Ref(Pop()),std::uint32_t{});break;}
        case 112:Local(local)=object;object.reset();break;
        case 115: {const auto& cell=Top();if((std::holds_alternative<std::uint32_t>(cell) && Number(cell)==0) || (std::holds_alternative<Text>(cell) && !std::get<Text>(cell)))throw std::runtime_error("legacy null reference");break;}
        case 118: {const auto offset=Number(Top(u&65535));Top(u&65535)=Local(static_cast<std::int32_t>(offset));break;}
        default:throw std::runtime_error("legacy opcode not yet supported: "+std::to_string(i.opcode));
        }
    }
};
void CsbExecution::InitializeModule(std::shared_ptr<const CsbModule> module,ScriptGlobals& globals,IScriptServices& services,CsbTextDecoder decoder,std::shared_ptr<CsbModuleState> state) {
    if(!module || !state)throw std::invalid_argument("legacy module initialization requires module and state");
    if(state->initialized)return;
    if(!module->structures.empty() || !module->imports.empty())
        throw std::runtime_error("legacy module structures/imports require binding support");
    for(const auto& global:module->globals)
        if(!global.type.object.empty() || !global.type.element.empty() || global.type.handle || global.type.reference || global.index<0 || static_cast<std::uint32_t>(global.index)>=module->global_slots)
            throw std::runtime_error("legacy object or invalid module global is not supported");
    for(const auto& instruction:module->finalize.instructions)
        if((instruction.opcode!=13 || instruction.operand!=0) && instruction.opcode!=108)
            throw std::runtime_error("legacy module finalization requires execution support");
    auto staged=std::make_shared<CsbModuleState>();staged->globals.resize(module->global_slots);
    Impl self(module,globals,services,std::move(decoder),staged);
    self.function=&module->initialize;
    if(!self.function->instructions.empty()) {
        std::uint32_t budget=1000000;
        while(self.state==ScriptState::prepared && budget--) {
            if(self.pc>=self.function->instructions.size())throw std::runtime_error("legacy module initializer fell outside function");
            self.Instruction(self.function->instructions[self.pc++]);
        }
        if(self.state!=ScriptState::finished)throw std::runtime_error("legacy module initializer did not complete synchronously");
    }
    state->globals=std::move(staged->globals);state->initialized=true;
}
CsbExecution::CsbExecution(std::shared_ptr<const CsbModule> module,std::string_view entry,ScriptGlobals& globals,IScriptServices& services,CsbTextDecoder decoder,std::shared_ptr<CsbModuleState> state) {
    if(!module)throw std::invalid_argument("legacy module is required");
    if(!state)state=std::make_shared<CsbModuleState>();
    InitializeModule(module,globals,services,decoder,state);
    impl_=std::make_unique<Impl>(std::move(module),globals,services,std::move(decoder),std::move(state));auto& self=*impl_;
    self.function=self.module->Find(entry);
    if(!self.function || !self.function->parameters.empty() || self.function->result.token!=69)
        throw std::invalid_argument("legacy void entry without parameters required");
}
CsbExecution::~CsbExecution()=default;
ScriptState CsbExecution::Execute(std::uint32_t budget,ScriptRunMode mode) {
    auto& self=*impl_;if(self.executing || !budget || (self.state!=ScriptState::prepared && self.state!=ScriptState::suspended))throw std::logic_error("legacy execution requires inactive prepared/suspended context and budget");
    struct Guard {bool& running;explicit Guard(bool& flag):running(flag){running=true;}~Guard(){running=false;}} guard(self.executing);
    self.state=ScriptState::prepared;self.pause=ScriptPause::none;
    self.original_steps=mode==ScriptRunMode::original_steps;self.repeat_steps=self.services.ImmediateMode()==1;
    try {
        while(budget-- && self.state==ScriptState::prepared) {
            if(self.pc>=self.function->instructions.size())throw std::runtime_error("legacy execution fell outside function");
            const auto& instruction=self.function->instructions[self.pc++];self.Instruction(instruction);
        }
        if(self.state==ScriptState::prepared){self.state=ScriptState::suspended;self.pause=ScriptPause::budget;}
    }catch(const std::exception& error){self.state=ScriptState::failed;self.error=self.function->name+" at instruction "+std::to_string(self.pc?self.pc-1:0)+": "+error.what();self.failure_frames=self.Snapshot();self.CleanupFailedState();}
    return self.state;
}
ScriptState CsbExecution::State() const{return impl_->state;}
ScriptPause CsbExecution::PauseReason() const{return impl_->pause;}
const std::string& CsbExecution::Error() const{return impl_->error;}
std::vector<ScriptDebugFrame> CsbExecution::DebugFrames() const{return impl_->state==ScriptState::failed?impl_->failure_frames:impl_->Snapshot();}
} // namespace pal4::portable
