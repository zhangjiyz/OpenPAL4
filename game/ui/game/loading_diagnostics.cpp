#include "ui/game/loading_diagnostics.h"
#include "core/base/diagnostic_snapshots.h"
#include <iomanip>
#include <ostream>
#include <sstream>
#include <stdexcept>

namespace pal4::portable {
LoadingDiagnostics::LoadingDiagnostics(std::string_view world,std::string_view scene,
    std::uint64_t generation,std::ostream& trace)
    :world_(world),scene_(scene),generation_(generation),trace_(trace),
     start_(Clock::now()),phase_start_(start_){Publish("loading");}
void LoadingDiagnostics::FinishPhase(Clock::time_point now){
    if(phase_.empty())return;
    const auto ms=std::chrono::duration<double,std::milli>(now-phase_start_).count();
    phases_.push_back({phase_,ms});
    trace_<<"arena load phase="<<phase_<<" elapsed_ms="<<ms<<'\n';
}
void LoadingDiagnostics::Phase(std::string_view name){
    if(finished_||name.empty())throw std::logic_error("invalid loading diagnostic phase");
    const auto now=Clock::now();FinishPhase(now);phase_.assign(name);phase_start_=now;
    Publish("loading");
}
void LoadingDiagnostics::Complete(){
    if(finished_)throw std::logic_error("loading diagnostics already finished");
    FinishPhase(Clock::now());phase_.clear();finished_=true;Publish("complete");
}
void LoadingDiagnostics::Fail(std::string_view message) noexcept{
    if(finished_)return;
    try{FinishPhase(Clock::now());phase_.clear();finished_=true;Publish("failed",message);}catch(...){}
}
void LoadingDiagnostics::Publish(std::string_view state,std::string_view error){
    std::ostringstream out;out<<std::setprecision(9)
        <<"{\"schema\":1,\"world\":"<<JsonText(world_)<<",\"scene\":"<<JsonText(scene_)
        <<",\"generation\":"<<generation_<<",\"state\":"<<JsonText(state)
        <<",\"phase\":"<<JsonText(phase_)<<",\"elapsed_ms\":"
        <<std::chrono::duration<double,std::milli>(Clock::now()-start_).count()
        <<",\"error\":"<<JsonText(error)<<",\"completed_phases\":[";
    for(std::size_t i=0;i<phases_.size();++i){if(i)out<<',';
        out<<"{\"phase\":"<<JsonText(phases_[i].name)<<",\"milliseconds\":"<<phases_[i].milliseconds<<'}';}
    out<<"]}";
#ifdef __APPLE__
    auto json=out.str();
    if(on_snapshot)on_snapshot(json);
    diagnostic_snapshots.Publish("loading",std::move(json));
#else
    diagnostic_snapshots.Publish("loading",out.str());
#endif
}
}
