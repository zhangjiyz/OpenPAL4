#pragma once
#include "../../../launcher/ports/switch/launch_policy.h"
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <fcntl.h>
#include <unistd.h>
#include <atomic>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <functional>

namespace pal4::dev {
inline constexpr unsigned short control_port=36780;
inline constexpr unsigned short transfer_port=36782;
inline constexpr const char* launcher_path=switch_game::homePath;
inline constexpr const char* vulkan_probe_path="sdmc:/switch/pal4-vulkan-probe/pal4_switch_vulkan_probe.nro";
inline constexpr const char* vulkan_game_path=switch_game::playerPath;
inline constexpr const char* game_path="sdmc:/switch/pal4-test/pal4_test.nro";
inline std::string ArtifactArgument(int argc,char** argv){
    constexpr auto prefix=switch_game::buildPrefix;
    for(int i=1;i<argc;++i){const std::string_view arg(argv[i]);if(arg.starts_with(prefix)){
        const auto hash=arg.substr(prefix.size());if(hash.size()!=64)return {};
        for(const auto c:hash)if(!((c>='0' && c<='9') || (c>='a' && c<='f')))return {};
        return std::string(hash);
    }}return {};
}

// Independent of game/render state. Commands request cooperative handoff only.
class Control {
public:
    Control(std::string role,std::string version,bool handoff,std::string artifact={},unsigned short port=control_port,
            std::function<std::string(std::string_view)> diagnostics={})
        :role_(std::move(role)),version_(std::move(version)),artifact_(std::move(artifact)),handoff_(handoff),diagnostics_(std::move(diagnostics)){
        fd_=socket(AF_INET,SOCK_DGRAM,0);if(fd_<0)return;
        sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_port=htons(port);addr.sin_addr.s_addr=htonl(INADDR_ANY);
        if(fd_>=FD_SETSIZE || bind(fd_,reinterpret_cast<sockaddr*>(&addr),sizeof(addr)) || fcntl(fd_,F_SETFL,O_NONBLOCK)<0){close(fd_);fd_=-1;return;}
        try{worker_=std::thread([this]{Run();});}catch(...){close(fd_);fd_=-1;}
    }
    ~Control(){stop_=true;if(worker_.joinable())worker_.join();if(fd_>=0)close(fd_);}
    Control(const Control&)=delete;Control& operator=(const Control&)=delete;
    bool Listening() const{return fd_>=0;}
    void SetReady(bool ready){ready_=ready;}
    bool ReturnRequested() const{return return_;}
    bool LaunchRequested() const{return launch_;}
    bool VulkanLaunchRequested() const{return vulkan_launch_;}
    bool VulkanLoadTestSave() const{return vulkan_test_save_;}
    void CancelVulkanLaunch(){vulkan_launch_=false;}
    void SetVulkanReady(bool ready){vulkan_ready_=ready;}
    void CancelLaunch(){launch_=false;}
    void SetArtifact(std::string artifact){std::lock_guard lock(artifact_mutex_);artifact_=std::move(artifact);}
    std::string Request(std::string_view command){
        while(!command.empty() && (command.back()=='\n' || command.back()=='\r'))command.remove_suffix(1);
        if((command.starts_with("DIAG ") || command=="LAST_ERROR") && diagnostics_)return diagnostics_(command);
        if(command=="STATUS" || command=="PING"){
            std::lock_guard lock(artifact_mutex_);std::ostringstream out;
            out<<"{\"protocol\":\"pal4-dev-v1\",\"role\":"<<std::quoted(role_)<<",\"version\":"<<std::quoted(version_)
               <<",\"artifact_sha256\":"<<std::quoted(artifact_)<<",\"ready\":"<<(ready_?"true":"false")
               <<",\"vulkan_ready\":"<<(vulkan_ready_?"true":"false")
               <<",\"handoff_supported\":"<<(handoff_?"true":"false")<<",\"return_pending\":"<<(return_?"true":"false")<<'}';
            return out.str();
        }
        if(command=="RETURN_TO_LAUNCHER"){
            if(role_!="pal4" || !handoff_)return "{\"ok\":false,\"error\":\"cooperative handoff unavailable\"}";
            return_=true;return "{\"ok\":true,\"pending\":true}";
        }
        if(command=="LAUNCH_VULKAN" || command=="LAUNCH_VULKAN_SAVE90"){
            if(role_!="launcher" || !handoff_ || !vulkan_ready_)return "{\"ok\":false,\"error\":\"Vulkan game is not ready\"}";
            vulkan_test_save_=command=="LAUNCH_VULKAN_SAVE90";vulkan_launch_=true;return "{\"ok\":true,\"pending\":true}";
        }
        return "{\"ok\":false,\"error\":\"unknown command\"}";
    }
private:
    void Run(){
        while(!stop_){
            fd_set set;FD_ZERO(&set);FD_SET(fd_,&set);timeval timeout{0,50000};
            if(select(fd_+1,&set,nullptr,nullptr,&timeout)<=0)continue;
            char buffer[128]{};sockaddr_in peer{};socklen_t size=sizeof(peer);
            const auto n=recvfrom(fd_,buffer,sizeof(buffer)-1,0,reinterpret_cast<sockaddr*>(&peer),&size);
            if(n<=0)continue;
            try{const auto reply=Request(std::string_view(buffer,static_cast<std::size_t>(n)));sendto(fd_,reply.data(),reply.size(),0,reinterpret_cast<sockaddr*>(&peer),size);}catch(const std::exception&){}
        }
    }
    std::string role_,version_,artifact_;bool handoff_{};std::mutex artifact_mutex_;
    std::function<std::string(std::string_view)> diagnostics_;
    int fd_{-1};std::thread worker_;std::atomic<bool> stop_{},ready_{},return_{},launch_{},vulkan_ready_{},vulkan_launch_{},vulkan_test_save_{};
};
}
