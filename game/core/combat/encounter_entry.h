#pragma once
#include <cstdint>
#include <string>
#include <string_view>

namespace pal4::portable {
// CombatEventCallbacks::HandleEvent (57A770): StartType identifies the
// disadvantaged side. The number of field groups is NOT the actor count.
template<class Stage,class Begin,class Notice>
void PrepareEncounter(Stage& stage,std::int32_t type,std::int32_t groups,Begin begin,Notice notice){
    if(type==1)stage.VisitMonsters(begin);
    else if(type==2)stage.VisitPlayers(begin);
    if(groups>1)notice(groups);
}

// GameString 256 has one integer placeholder. Do not pass mod text as printf format.
inline std::string EncounterNotice(std::string_view pattern,std::int32_t groups){
    const auto pos=pattern.find("%d");
    if(pos==pattern.npos)return std::string(pattern);
    return std::string(pattern.substr(0,pos))+std::to_string(groups)+std::string(pattern.substr(pos+2));
}
}
