#pragma once
#include <cstdint>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <type_traits>

namespace pal4::dev {
inline constexpr const char* recovery_path="sdmc:/switch/pal4-test/logs/last-recovery.bin";
enum class RecoveryKind : std::uint32_t { application=1,terminate=2,cpu_exception=3,abort_signal=4,startup=5 };
// Fixed-size record: the fatal path writes it without allocation or iostreams.
// CPU registers are stored separately from the message so heap corruption does
// not require formatting strings on the exception stack.
struct RecoveryRecord {
    char magic[8]{'P','4','R','E','C','0','1',0};
    std::uint32_t bytes{sizeof(RecoveryRecord)};
    RecoveryKind kind{};
    std::uint32_t handoff_result{};
    std::uint32_t error_descriptor{};
    std::uint64_t tick{},pc{},lr{},sp{},fault_address{};
    char build[80]{};
    char artifact_sha256[65]{};
    char message[384]{};
};
static_assert(std::is_trivially_copyable_v<RecoveryRecord>);
inline bool ValidRecovery(const RecoveryRecord& record) noexcept {
    constexpr char magic[8]{'P','4','R','E','C','0','1',0};
    return std::memcmp(record.magic,magic,8)==0 && record.bytes==sizeof(record) &&
        record.kind>=RecoveryKind::application && record.kind<=RecoveryKind::startup &&
        record.build[sizeof(record.build)-1]==0 && record.artifact_sha256[64]==0 &&
        record.message[sizeof(record.message)-1]==0;
}
inline std::string RecoveryJsonText(const char* text) {
    constexpr char hex[]="0123456789abcdef";
    std::string out="\"";
    for(const unsigned char* p=reinterpret_cast<const unsigned char*>(text);*p;++p){
        if(*p=='"' || *p=='\\'){out+='\\';out+=static_cast<char>(*p);}
        else if(*p<32){out+="\\u00";out+=hex[*p>>4];out+=hex[*p&15];}
        else out+=static_cast<char>(*p);
    }
    return out+'"';
}
inline std::string RecoveryJson(const RecoveryRecord& record) {
    if(!ValidRecovery(record))return "{\"available\":false}";
    std::ostringstream out;
    out<<"{\"available\":true,\"kind\":"<<static_cast<unsigned>(record.kind)
       <<",\"handoff_result\":"<<record.handoff_result<<",\"build\":"<<RecoveryJsonText(record.build)
       <<",\"artifact_sha256\":"<<RecoveryJsonText(record.artifact_sha256)
       <<",\"message\":"<<RecoveryJsonText(record.message)<<",\"tick\":"<<record.tick
       <<",\"error_descriptor\":"<<record.error_descriptor<<",\"pc\":\"0x"<<std::hex<<record.pc
       <<"\",\"lr\":\"0x"<<record.lr<<"\",\"sp\":\"0x"<<record.sp
       <<"\",\"fault_address\":\"0x"<<record.fault_address<<"\"}";
    return out.str();
}
inline std::string ReadRecoveryJson(const char* path=recovery_path) {
    RecoveryRecord record;
    std::ifstream file(path,std::ios::binary);
    if(!file.read(reinterpret_cast<char*>(&record),sizeof(record)))return "{\"available\":false}";
    return RecoveryJson(record);
}
}
