#include "core/objects/game_camera.h"
#include "core/scene/camera_follow.h"
#include "core/session/game_services.h"
#include "core/scene/bsp_world_source.h"
#include "core/compat/rw_world_line.h"
#include <bit>
#include <sstream>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <source_location>
#include <string>
using namespace pal4::portable;
namespace {
void Check(bool value,std::source_location where=std::source_location::current()){if(!value)throw std::runtime_error("game camera contract failed at line "+std::to_string(where.line()));}
bool Near(float a,float b){return std::abs(a-b)<0.002f;}
template<class F> void Reject(F f){bool failed=false;try{f();}catch(const std::exception&){failed=true;}Check(failed);}
std::array<float,3> Project(const std::array<float,16>& m,std::array<float,3> p){std::array<float,4> out{};for(unsigned row=0;row<4;++row)out[row]=m[row]*p[0]+m[4+row]*p[1]+m[8+row]*p[2]+m[12+row];return {out[0]/out[3],out[1]/out[3],out[2]/out[3]};}
Scene Wall(){Scene s;auto source=std::make_shared<BspWorldSource>();source->root={true,0};source->sectors.resize(1);auto& sector=source->sectors[0];
    sector.vertices={{-100,-100,-50},{100,-100,-50},{100,100,-50},{-100,100,-50}};sector.triangles={{{0,1,2},0},{{0,2,3},0}};
    rw_collision::Tree tree;tree.minimum={-100,-100,-50};tree.maximum={100,100,-50};tree.entry_count=2;sector.collision=tree;s.bsp_source=source;return s;}

void BoundaryInterval(){
    // The second split touches the rounded endpoint of the left child. Its
    // inverse calculation previously put the next leaf's start one ULP
    // beyond its end, crashing the camera collision query.
    const auto f=[](std::uint32_t word){return std::bit_cast<float>(word);};
    for(float sign:{1.f,-1.f}){
        const float first=sign*f(0xc51db740),second=sign*f(0xc51db72a);
        BspWorldSource world;
        world.root={false,0};
        world.planes={{0,first,first,first,{{{false,1},{true,2}}}},
                      {0,second,second,second,{{{true,0},{true,1}}}}};
        if(sign<0)for(auto& plane:world.planes)std::swap(plane.children[0],plane.children[1]);
        world.sectors.resize(3);
        for(auto& sector:world.sectors)sector.collision.emplace();
        const rw_collision::Vector3 start{sign*f(0xc52ad4a6),0,0};
        const rw_collision::Vector3 end{sign*f(0xc50f433a),0,0};
        // Exercise the real sector collision query first, so a regression
        // reports the same failure as the in-game camera.
        Check(rw_collision::ForAllWorldLineIntersections(world,start,end,[](const auto&){return false;}));
        rw_collision::WorldLineIterator iterator(world,start,end);
        unsigned sectors{};
        while(auto leaf=iterator.NextSector()){
            Check(leaf->begin>=0 && leaf->begin<=leaf->end && leaf->end<=1);
            ++sectors;
        }
        Check(sectors==3);
    }
}
}
int main(){try {
    BoundaryInterval();
    const GameCameraConfig config;
    GameCameraSystem cameras(config);Scene empty;
    {GameCameraSystem shaken;shaken.SetCollision(false);shaken.SetParameters(0,{0,20,0},{0,0,0},100);
        Reject([&]{shaken.SetQuakeActive(true);});unsigned draws{};shaken.BindQuakeRandom([&]{++draws;return 50;});
        shaken.InitializeQuake(1.f,10.f,2.f);shaken.SetQuakeActive(true);shaken.Update(.25f,empty);
        Check(draws==1 && shaken.Pose().target[1]>20.f);shaken.SetQuakeActive(false);const auto fixed=shaken.Pose().target[1];
        shaken.Update(.25f,empty);Check(draws==1 && shaken.Pose().target[1]==fixed);}
    cameras.SetParameters(0,{0,0,0},{0,0,0},100);
    auto pose=cameras.Pose();Check(Near(pose.eye[2],-100) && Near(pose.forward[2],1) && Near(pose.right[0],1));
    auto m=cameras.Matrix(1);auto center=Project(m,{0,0,0});Check(Near(center[0],0) && Near(center[1],0));
    // 原RwCamera公开viewMatrix测量：世界+X在屏幕左侧，+Y在上方。
    Check(Project(m,{10,0,0})[0]<0 && Project(m,{-10,0,0})[0]>0 && Project(m,{0,10,0})[1]>0);
    Check(Near(Project(m,{0,0,pose.eye[2]+config.near_clip})[2],-1) &&
          Near(Project(m,{0,0,pose.eye[2]+config.far_clip})[2],1));
    // Head near the top edge of the authored shot: legacy 16:9 crops it.
    constexpr auto wideFit=GameCameraFit::preserve_vertical_widescreen;
    constexpr float originalAspect=4.f/3.f;
    const std::array<float,3> head{0,35,0};
    const auto authored=cameras.Matrix(originalAspect);
    const float authoredHead=Project(authored,head)[1];
    Check(authoredHead<1 && Project(cameras.Matrix(16.f/9.f),head)[1]>1);
    Check(cameras.Matrix(originalAspect,0,wideFit)==authored &&
          cameras.Matrix(1,0,wideFit)==cameras.Matrix(1));
    for(float aspect:{16.f/9.f,21.f/9.f,20.f/9.f}){
        const auto window=cameras.RenderPose(aspect,0,wideFit).viewWindow;
        Check(Near(window[1],.375f) && Near(window[0]/window[1],aspect));
        const auto projected=Project(cameras.Matrix(aspect,0,wideFit),head);
        Check(Near(projected[1],authoredHead));
        Check(std::abs(Project(cameras.Matrix(aspect,0,wideFit),{45,0,0})[0])<
              std::abs(Project(authored,{45,0,0})[0]));
    }
    cameras.SetParameters(0,{0,0,0},{90,0,0},100);pose=cameras.Pose();Check(Near(pose.eye[0],-100) && Near(pose.forward[0],1));
    cameras.SetParameters(0,{0,0,0},{0,90,0},100);pose=cameras.Pose();Check(Near(pose.eye[1],100) && Near(pose.forward[1],-1));
    {GameCameraSystem orbit;orbit.SetParameters(0,{0,0,0},{40,1,0},100);
        orbit.Orbit(0,-2);const auto below=orbit.Pose();Check(Near(below.angles[1],359) && below.eye[1]<0);
        orbit.Orbit(0,-2);const auto lower=orbit.Pose();Check(Near(lower.angles[1],357) && lower.eye[1]<below.eye[1]);
        orbit.Orbit(0,-200);orbit.Orbit(0,-2);
        Check(Near(orbit.Pose().angles[1],271) && orbit.Pose().eye[1]<-99);
        orbit.Orbit(0,2);Check(Near(orbit.Pose().angles[1],273));
        orbit.Orbit(0,100);Check(Near(orbit.Pose().angles[1],13) && Near(orbit.Pose().angles[0],40));
        orbit.SetParameters(0,{0,0,0},{0,0,0},100);orbit.Update(0,Wall());
        const auto clipped=orbit.Pose();
        orbit.Orbit(0,-2);
        Check(Near(orbit.Pose().distance,clipped.distance) && Near(orbit.Pose().requested_distance,100));}
    {GameCameraSystem orbit;Check(orbit.SetMode(0));
        const auto base=orbit.Pose().requested_distance;
        orbit.Orbit(23,-40);
        const auto angles=orbit.Pose().angles;
        orbit.Orbit(0,0,-1);Check(Near(orbit.Pose().requested_distance,base*.5f));
        orbit.Orbit(0,0,-1);Check(Near(orbit.Pose().requested_distance,base*.2f));
        orbit.Orbit(0,0,-3);Check(Near(orbit.Pose().requested_distance,base*.2f));
        orbit.Orbit(0,0,2);Check(Near(orbit.Pose().requested_distance,base));
        orbit.Orbit(0,0,1);Check(Near(orbit.Pose().requested_distance,base*1.5f));
        orbit.Orbit(0,0,4);Check(Near(orbit.Pose().requested_distance,base*1.5f));
        Check(orbit.Pose().angles==angles);}
    cameras.SetParameters(0,{0,0,0},{0,0,0},100);cameras.Update(0,Wall());
    const auto segment_words=cameras.EnvironmentSegmentWords();std::ostringstream report,encoded;
    WriteGameCameraReport(report,cameras);encoded<<"\"environment_segment_bits\":[";
    for(std::size_t i=0;i<segment_words.size();++i){if(i)encoded<<',';encoded<<segment_words[i];}encoded<<']';
    Check(report.str().find(encoded.str())!=std::string::npos);Reject([&]{(void)cameras.EnvironmentSegmentWords(4);});
    pose=cameras.Pose();const auto probeDistance=std::sqrt(50.f*50+14.96f*14.96f);
    Check(Near(pose.distance,probeDistance) && Near(pose.eye[2],-probeDistance));
    {
        GameCameraSystem main;
        unsigned probes=0;
        float depth=30.f;
        main.BindObstacleProbe([&](const auto& segment,float& limit,auto& point){
            ++probes;
            const float fraction=(-depth-segment[2])/(segment[5]-segment[2]);
            if(!(fraction>=0 && fraction<=1 && fraction<limit))return false;
            limit=fraction;
            point={segment[0],segment[1],-depth};
            return true;
        });
        const auto reset=[&]{main.SetParameters(0,{0,0,0},{0,0,0},100);};
        reset();main.Update(0,Wall());
        Check(probes==4 && Near(main.Pose().distance,std::hypot(depth,14.96f)));
        depth=80;
        reset();main.Update(0,Wall());
        Check(probes==8 && Near(main.Pose().distance,probeDistance));
        main.SetCollision(false);reset();main.Update(0,empty);
        Check(probes==8 && Near(main.Pose().distance,100));
        main.SetCollision(true);main.UpdateCamera(1,0,empty);
        Check(probes==8);
        main.BindObstacleProbe({});reset();main.Update(0,empty);
        Check(!main.HasObstacleProbe() && probes==8 && Near(main.Pose().distance,100));
    }
    cameras.SetCollision(false);Check(!cameras.Pose(0).collision && !cameras.Pose(1).collision && cameras.Pose(2).collision);
    cameras.SetParameters(0,{0,0,0},{0,0,0},100);cameras.Update(1,Wall());Check(Near(cameras.Pose().distance,100));
    cameras.SetCollision(true);cameras.Update(0,Wall());Check(cameras.Pose().distance<100);
    cameras.SetTarget(0,{300,0,0});cameras.Update(1,empty);Check(Near(cameras.Pose().distance,100));
    const auto before=cameras.Matrix(16.f/9);cameras.Update(0,empty);Check(cameras.Matrix(16.f/9)==before);
    Reject([&]{cameras.Update(-1,empty);});Reject([&]{cameras.Matrix(0);});
    Reject([&]{cameras.SetTarget(0,{std::numeric_limits<float>::infinity(),0,0});});
    for(float yaw:{0.f,90.f,174.f})for(float aspect:{1.f,16.f/9,.75f}){
        cameras.SetParameters(0,{10,20,30},{yaw,26,0},100);const auto p=cameras.Pose();const auto matrix=cameras.Matrix(aspect);
        auto right=p.target,left=p.target,up=p.target;for(unsigned axis=0;axis<3;++axis){right[axis]+=10*p.right[axis];left[axis]-=10*p.right[axis];up[axis]+=10*p.up[axis];}
        Check(Project(matrix,right)[0]<0 && Project(matrix,left)[0]>0 && Project(matrix,up)[1]>0);
    }
    std::optional<CameraFollowTarget> actor=CameraFollowTarget{{10,20,30},{0,174,0},10,false};
    CameraFollow follow(cameras,[&]{return actor;},[&](bool enabled){actor->auto_seek=enabled;});
    follow.SetMode(0,true);Check(cameras.Mode()==0 && actor->auto_seek && Near(cameras.Pose().angles[0],174));
    Check(Near(cameras.Pose().target[0],10) && Near(cameras.Pose().target[1],38) && Near(cameras.Pose().target[2],30));
    follow.SeekToPlayer();const auto listener=follow.Listener();
    Check(listener.updates==1 && Near(listener.position[0],10) && Near(listener.position[1],38) && Near(listener.position[2],-30));
    Check(Near(listener.forward[0],cameras.Pose().forward[0]) && Near(listener.forward[2],-cameras.Pose().forward[2]) && listener.up[1]==1 && std::signbit(listener.up[2]));
    actor->position={50,60,70};follow.Advance();Check(Near(cameras.Pose().target[0],50) && Near(cameras.Pose().target[1],78));
    follow.SetMode(1,false);Check(cameras.Mode()==1 && !actor->auto_seek && cameras.Pose().target==std::array<float,3>{});
    const auto fixed=cameras.Pose().target;actor->position={90,100,110};follow.Advance();Check(cameras.Pose().target==fixed);
    follow.SetMode(2,true);Check(cameras.Mode()==2 && actor->auto_seek && Near(cameras.Pose().target[1],118));
    for(float yaw:{0.f,90.f,174.f,180.f,225.f,359.f}){actor->rotation[1]=yaw;follow.SetMode(0,false);Check(Near(std::remainder(cameras.Pose().angles[0]-yaw,360.f),0));}
    for(unsigned mode=0;mode<6;++mode){follow.SetMode(mode,false);Check(cameras.Mode()==mode);}
    Check(cameras.SetMode(6)==false && cameras.Mode()==5);follow.SetMode(7,false);Check(cameras.Mode()==5);
    // 服务91独立调用：不重新应用模式，不移动目标或改玩家自动跟随。
    std::ostringstream trace;GameServices services(trace);unsigned flush_calls{};
    Reject([&]{services.Invoke({{1,1},ScriptCall{125,0,{std::string("N08a")}}});});
    services.bgm_is_in_area=[](std::string_view name){return BgmAreaMatches(name,"N08");};
    Check(std::get<bool>(services.Invoke({{1,1},ScriptCall{125,0,{std::string("n08")}}}).value));
    Check(!std::get<bool>(services.Invoke({{1,1},ScriptCall{125,0,{std::string("N08a")}}}).value));
    Check(BgmAreaMatches(std::string_view("N08\0ignored",11),"n08"));

    Reject([&]{services.Invoke({{1,1},ScriptCall{91,0,{}}});});
    services.flush_camera_tail_yaw=[&]{follow.FlushTailYaw();++flush_calls;};
    Reject([&]{services.Invoke({{1,1},ScriptCall{91,0,{std::int32_t(1)}}});});
    for(float yaw:{0.f,90.f,174.f,225.f,359.f}) {
        actor->rotation[1]=yaw;actor->auto_seek=false;
        cameras.SetParameters(0,{100,200,300},{45,26,7},123);
        const auto before_flush=cameras.Pose();const auto mode_before=cameras.Mode();
        ScriptGlobals globals{};ScriptStack script(globals);
        script.Compile("flush","void Probe(){giFlushTailYAngle();global_mvar=10300;}");
        Check(script.Push("flush","void Probe()",services).has_value());
        Check(script.Tick(0)==ScriptState::finished && globals[0]==10300);
        const auto after_flush=cameras.Pose();
        Check(Near(std::remainder(after_flush.angles[0]-yaw,360.f),0));
        Check(after_flush.target==before_flush.target && after_flush.angles[1]==26 && after_flush.angles[2]==7);
        Check(after_flush.requested_distance==123 && cameras.Mode()==mode_before && !actor->auto_seek);
        const auto stable=cameras.Matrix(1);const auto stable_yaw=cameras.Pose().angles[0];follow.FlushTailYaw();const auto again=cameras.Matrix(1);float max_error{};for(unsigned n=0;n<16;++n)max_error=std::max(max_error,std::abs(again[n]-stable[n]));Check(Near(cameras.Pose().angles[0],stable_yaw) && max_error<0.0002f);
    }
    Check(flush_calls==5);
    actor.reset();const auto without_actor=cameras.Matrix(1);follow.FlushTailYaw();Check(cameras.Matrix(1)==without_actor);
    const auto previous=cameras.Pose().target;follow.SeekToPlayer();Check(cameras.Pose().target==previous);
    std::cout<<"original camera matrix, projection, static and dynamic collision, recovery and collision flags passed\n";
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
