#include <sys/stat.h>
#include <switch.h>
#include "../error_recovery.h"
#include <csignal>
#include <exception>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <sys/wait.h>
#include <thread>

bool test_loader_supported=true;
bool test_handoff_failure=false;
bool test_handoff_forbidden=false;
bool test_write_failure=false;
extern "C" void __libnx_exception_handler(ThreadExceptionDump*);
namespace {
void Check(bool value,const char* text){if(!value)throw std::runtime_error(text);}
void Marker(){const auto fd=open("atexit-ran",O_CREAT|O_WRONLY,0600);if(fd>=0)close(fd);}
struct Destruction {~Destruction(){Marker();}};
void Run(pal4::dev::RecoveryKind kind,bool supported=true,const char* message="func2006\n\"instruction 77\"",bool handoff_failure=false,bool worker=false,bool write_failure=false){
    std::filesystem::remove("nextload.txt");
    const auto child=fork();Check(child>=0,"fork failed");
    if(child==0){
        alarm(3);test_loader_supported=supported;test_handoff_failure=handoff_failure;test_write_failure=write_failure;
        pal4::dev::InitializeErrorRecovery("recovery-contract");
        const bool expected_ready=supported && !handoff_failure &&
            std::filesystem::is_regular_file("sdmc:/switch/pal4-dev/pal4_dev_launcher.nro");
        Check(pal4::dev::ErrorRecoveryAvailable()==expected_ready,"recovery readiness ignores actual loader result");
        Check(std::filesystem::exists("nextload.txt")==expected_ready,"loader return was not armed before game initialization");
        // An idempotent main initialization must preserve the pre-armed return.
        test_handoff_forbidden=true;
        pal4::dev::InitializeErrorRecovery("must-not-reinitialize");
        auto argument=std::string("--pal4-dev-build=")+std::string(64,'a');
        char name[]="pal4";char* args[]{name,argument.data()};
        pal4::dev::SetRecoveryArtifact(2,args);
        Destruction guard;std::atexit(Marker);
        if(worker){std::thread thread([]{throw std::runtime_error("uncaught worker failure");});thread.join();}
        if(kind==pal4::dev::RecoveryKind::terminate)std::terminate();
        if(kind==pal4::dev::RecoveryKind::abort_signal)std::raise(SIGABRT);
        if(kind==pal4::dev::RecoveryKind::cpu_exception){
            ThreadExceptionDump dump;dump.error_desc=0x101;dump.pc.x=0x1234;dump.far.x=0x9876;
            __libnx_exception_handler(&dump);
        }
        pal4::dev::ExitAfterError(kind,message);
    }
    int status{};Check(waitpid(child,&status,0)==child,"wait failed");
    Check(WIFEXITED(status) && WEXITSTATUS(status)==0,"recovery signaled, waited, or returned a loader error");
    Check(!std::filesystem::exists("atexit-ran"),"fatal path invoked destructors or atexit");
    const bool launcher_exists=std::filesystem::is_regular_file("sdmc:/switch/pal4-dev/pal4_dev_launcher.nro");
    const bool expected_handoff=supported && launcher_exists && !handoff_failure;
    Check(std::filesystem::exists("nextload.txt")==expected_handoff,"launcher handoff selection differs");
    if(expected_handoff){
        std::ifstream handoff("nextload.txt");std::string destination;
        std::getline(handoff,destination);
        Check(destination=="sdmc:/switch/pal4-dev/pal4_dev_launcher.nro","recovery selected a different program");
    }
    // Losing the SD error record must not block return to the pre-armed loader.
    // No valid previous record exists in this scenario; do not invent evidence.
    if(write_failure){
        Check(pal4::dev::ReadRecoveryJson()=="{\"available\":false}","failed write reported valid evidence");
        return;
    }
    pal4::dev::RecoveryRecord record;
    std::ifstream input(pal4::dev::recovery_path,std::ios::binary);
    Check(bool(input.read(reinterpret_cast<char*>(&record),sizeof(record))) && pal4::dev::ValidRecovery(record),"failure evidence missing");
    Check(record.kind==kind && (record.handoff_result==0)==expected_handoff,"failure identity or loader result lost");
    Check(std::string_view(record.build)=="recovery-contract","duplicate initialization changed recovery identity");
    if(handoff_failure)Check(record.handoff_result==123,"loader rejection result lost");
    Check(std::string_view(record.artifact_sha256)==std::string(64,'a'),"exact NRO build identity lost");
    if(kind==pal4::dev::RecoveryKind::cpu_exception)
        Check(record.pc==0x1234 && record.fault_address==0x9876,"CPU registers lost");
    const auto json=pal4::dev::ReadRecoveryJson();
    Check(json.find("\"available\":true")!=std::string::npos,"launcher cannot read recovery");
    if(kind==pal4::dev::RecoveryKind::application && std::string_view(message).starts_with("func"))
        Check(json.find("\\u000a\\\"instruction 77\\\"")!=std::string::npos,"error message JSON escaping differs");
    if(std::string_view(message).starts_with("界"))
        Check(std::char_traits<char>::length(record.message)%3==0,"message truncation split a UTF-8 codepoint");
}
}
int main()try{
    char directory[]="/tmp/pal4-recovery-XXXXXX";Check(mkdtemp(directory),"temporary directory failed");
    const auto prior=std::filesystem::current_path();std::filesystem::current_path(directory);
    std::filesystem::create_directories("sdmc:/switch/pal4-dev");
    std::ofstream("sdmc:/switch/pal4-dev/pal4_dev_launcher.nro").put('x');
    const auto player=fork();Check(player>=0,"fork failed");
    if(player==0){
        test_handoff_forbidden=true;
        pal4::dev::InitializeErrorRecovery("integrated-player",false);
        pal4::dev::ShutdownErrorRecovery();
        std::_Exit(0);
    }
    int playerStatus{};
    Check(waitpid(player,&playerStatus,0)==player && WIFEXITED(playerStatus) && WEXITSTATUS(playerStatus)==0,
          "normal player exit armed HOME forwarder");
    Check(pal4::dev::ReadRecoveryJson()=="{\"available\":false}","normal exit created a crash");
    Run(pal4::dev::RecoveryKind::application,true,"SD write failure",false,false,true);
    Run(pal4::dev::RecoveryKind::application);Run(pal4::dev::RecoveryKind::terminate);
    Run(pal4::dev::RecoveryKind::abort_signal);Run(pal4::dev::RecoveryKind::cpu_exception);
    Run(pal4::dev::RecoveryKind::startup,false);
    std::string long_message;for(unsigned i=0;i<200;++i)long_message+="界";
    Run(pal4::dev::RecoveryKind::application,true,long_message.c_str());
    Run(pal4::dev::RecoveryKind::application,true,"loader rejected handoff",true);
    Run(pal4::dev::RecoveryKind::terminate,true,"worker",false,true);
    std::filesystem::remove("sdmc:/switch/pal4-dev/pal4_dev_launcher.nro");
    Run(pal4::dev::RecoveryKind::startup);
    auto invalid=pal4::dev::RecoveryRecord{};invalid.kind=pal4::dev::RecoveryKind::application;
    invalid.bytes=0;Check(!pal4::dev::ValidRecovery(invalid),"corrupt record accepted");
    std::filesystem::current_path(prior);std::filesystem::remove_all(directory);
    std::cout<<"11 recovery process contracts passed: normal exit, SD write failure, managed, terminate, abort, CPU hook, no-loader, UTF-8, rejected handoff, worker, missing launcher\n";
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
