#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <optional>
#include <ostream>
#include <locale>
#include <sstream>
#include <string_view>

namespace pal4::sdl_game {
// A value-only allowlist: never pass raw status JSON, dialog text, or paths.
#ifdef __APPLE__
enum class FeedbackPlatform { windows, android, switch_console, ios, macos };
#else
enum class FeedbackPlatform { windows, android, switch_console };
#endif
struct FeedbackSnapshot {
    FeedbackPlatform platform{FeedbackPlatform::windows};
    std::string_view version, world, scene, page;
    std::optional<std::int32_t> story;
    std::optional<std::array<float,3>> position;
    bool title{}, menu{}, load{}, save{}, dialogue{}, combat{}, combat_selector{}, target{}, tutorial{}, puzzle{};
};

// Only identifiers are accepted. Rejecting, rather than escaping arbitrary
// strings, keeps user text, paths and log fragments out of feedback metadata.
inline bool FeedbackIdentifier(std::string_view value,std::size_t limit) noexcept {
    if(value.empty() || value.size()>limit)return false;
    for(const unsigned char c:value)
        if(!((c>='a' && c<='z') || (c>='A' && c<='Z') ||
             (c>='0' && c<='9') || c=='_' || c=='-' || c=='.'))return false;
    return true;
}
inline void WriteFeedbackSnapshot(std::ostream& output,const FeedbackSnapshot& s) {
    std::ostringstream out;out.imbue(std::locale::classic());
    const auto platform=
#ifdef __APPLE__
        s.platform==FeedbackPlatform::ios?"ios":s.platform==FeedbackPlatform::macos?"macos":
#endif
        s.platform==FeedbackPlatform::android?"android":
        s.platform==FeedbackPlatform::switch_console?"switch":"windows";
    out<<"{\"platform\":\""<<platform<<'"';
    const auto id=[&](const char* key,std::string_view value,std::size_t limit){
        if(FeedbackIdentifier(value,limit))out<<",\""<<key<<"\":\""<<value<<'"';
    };
    id("version",s.version,40);id("world",s.world,24);id("scene",s.scene,24);id("page",s.page,32);
    if(s.story)out<<",\"story\":"<<*s.story;
    if(s.position && std::isfinite((*s.position)[0]) && std::isfinite((*s.position)[1]) && std::isfinite((*s.position)[2])){
        // Emit bounded-precision decimal coordinates, not raw bit patterns.
        const auto precision=out.precision();out<<std::setprecision(7)
            <<",\"x\":"<<(*s.position)[0]<<",\"y\":"<<(*s.position)[1]<<",\"z\":"<<(*s.position)[2];out.precision(precision);
    }
    out<<",\"ui\":[";bool first=true;
    const auto flag=[&](bool enabled,const char* name){if(!enabled)return;if(!first)out<<',';first=false;out<<'"'<<name<<'"';};
    flag(s.title,"title");flag(s.menu,"menu");flag(s.load,"load");flag(s.save,"save");
    flag(s.dialogue,"dialogue");flag(s.combat,"combat");flag(s.combat_selector,"combat_selector");
    flag(s.target,"target");flag(s.tutorial,"tutorial");flag(s.puzzle,"puzzle");out<<"]}";output<<out.str();
}
}
