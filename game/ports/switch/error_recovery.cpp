#include "error_recovery.h"
#include "dev_control.h"
#include <switch.h>
#include <atomic>
#include <csignal>
#include <cstdlib>
#include <exception>
#include <sys/stat.h>

namespace {
FsFileSystem recovery_fs{};
FsFile recovery_file{};
bool initialized{},file_ready{},filesystem_ready{},launcher_ready{};
Result handoff_result=MAKERESULT(Module_Libnx,LibnxError_NotInitialized);
char build_version[80]{};
char artifact[65]{};
std::atomic_flag recovering=ATOMIC_FLAG_INIT;
template<std::size_t N> void Copy(char (&out)[N],const char* text) noexcept {
    std::size_t n{};
    if(text)while(n+1<N && text[n]){out[n]=text[n];++n;}
    if(text && text[n] && n){
        auto begin=n-1;
        while(begin && (static_cast<unsigned char>(out[begin])&0xc0u)==0x80u)--begin;
        const auto lead=static_cast<unsigned char>(out[begin]);
        const auto width=lead>=0xf0u?4u:lead>=0xe0u?3u:lead>=0xc0u?2u:1u;
        if(begin+width>n)n=begin;
    }
    out[n]=0;
}
[[noreturn]] void Recover(pal4::dev::RecoveryKind kind,const char* text,const ThreadExceptionDump* dump) noexcept {
    if(recovering.test_and_set(std::memory_order_relaxed))std::_Exit(0);
    pal4::dev::RecoveryRecord record;
    record.kind=kind;record.tick=armGetSystemTick();Copy(record.build,build_version);
    Copy(record.artifact_sha256,artifact);Copy(record.message,text);
    if(dump){record.error_descriptor=dump->error_desc;record.pc=dump->pc.x;
        record.lr=dump->lr.x;record.sp=dump->sp.x;record.fault_address=dump->far.x;}
    // Never call loader APIs in a damaged process. Only a development probe
    // has a preconfigured next load; a player exits normally to its loader.
    record.handoff_result=handoff_result;
    // Dedicated raw FS handles avoid newlib FILE/iostream locks that might be
    // held by the failed thread. A failed write does not cancel loader return.
    if(file_ready)(void)fsFileWrite(&recovery_file,0,&record,sizeof(record),FsWriteOption_Flush);
    pal4::dev::ShutdownErrorRecovery();
    // No unwinding, atexit handlers, console wait, fatalThrow or svcBreak.
    // libnx's normal service shutdown and loader-return trampoline remain used.
    std::_Exit(0);
}
void Terminate() noexcept {Recover(pal4::dev::RecoveryKind::terminate,"std::terminate (including destructor or worker-thread failure)",nullptr);}
void AbortSignal(int) {Recover(pal4::dev::RecoveryKind::abort_signal,"SIGABRT",nullptr);}
}
namespace pal4::dev {
void InitializeErrorRecovery(const char* version,bool armDevLauncher) noexcept {
    if(initialized)return;
    initialized=true;
    Copy(build_version,version);
    std::set_terminate(Terminate);std::signal(SIGABRT,AbortSignal);
    struct stat info{};
    if(armDevLauncher && envHasNextLoad() && stat(launcher_path,&info)==0 && S_ISREG(info.st_mode))
        handoff_result=envSetNextLoad(launcher_path,launcher_path);
    launcher_ready=R_SUCCEEDED(handoff_result);
    if(R_SUCCEEDED(fsOpenSdCardFileSystem(&recovery_fs))){
        filesystem_ready=true;
        (void)fsFsCreateDirectory(&recovery_fs,"/switch");
        (void)fsFsCreateDirectory(&recovery_fs,"/switch/pal4-test");
        (void)fsFsCreateDirectory(&recovery_fs,"/switch/pal4-test/logs");
        (void)fsFsCreateFile(&recovery_fs,"/switch/pal4-test/logs/last-recovery.bin",sizeof(RecoveryRecord),0);
        // Check before opening for write: SD volumes may deny concurrent
        // opens. A normal run must preserve the file's crash timestamp.
        const bool sized=stat(recovery_path,&info)==0 && info.st_size==sizeof(RecoveryRecord);
        if(R_SUCCEEDED(fsFsOpenFile(&recovery_fs,"/switch/pal4-test/logs/last-recovery.bin",FsOpenMode_Write,&recovery_file))){
            file_ready=sized || R_SUCCEEDED(fsFileSetSize(&recovery_file,sizeof(RecoveryRecord)));
            if(!file_ready)fsFileClose(&recovery_file);
        }
    }
}
void ShutdownErrorRecovery() noexcept {
    if(file_ready){file_ready=false;fsFileClose(&recovery_file);}
    if(filesystem_ready){filesystem_ready=false;fsFsClose(&recovery_fs);}
}
bool ErrorRecoveryAvailable() noexcept {return launcher_ready;}
void SetRecoveryArtifact(int argc,char** argv) noexcept {
    constexpr std::string_view prefix="--pal4-dev-build=";
    for(int i=1;i<argc;++i){
        const std::string_view arg(argv[i]);
        if(!arg.starts_with(prefix))continue;
        const auto hash=arg.substr(prefix.size());if(hash.size()!=64)return;
        for(const auto c:hash)if(!((c>='0'&&c<='9') || (c>='a'&&c<='f')))return;
        for(std::size_t j=0;j<hash.size();++j)artifact[j]=hash[j];
        artifact[64]=0;return;
    }
}
[[noreturn]] void ExitAfterError(RecoveryKind kind,const char* message) noexcept {Recover(kind,message,nullptr);}
}
// libnx detects this hook before returning the CPU exception on this private
// stack. It must never return, which would invoke libnx's fatal exception path.
extern "C" {
alignas(16) unsigned char __nx_exception_stack[64*1024];
std::uint64_t __nx_exception_stack_size=sizeof(__nx_exception_stack);
void __libnx_exception_handler(ThreadExceptionDump* dump){Recover(pal4::dev::RecoveryKind::cpu_exception,"CPU exception",dump);}
#if defined(__SWITCH__) && !defined(PAL4_SWITCH_VERSION)
// libnx calls this after default services, before game static constructors.
void userAppInit(){pal4::dev::InitializeErrorRecovery(PAL4_TEST_VERSION);}
#endif
}
