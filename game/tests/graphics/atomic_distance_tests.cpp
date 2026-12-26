#include "core/effects/atomic_distance.h"
#include "core/scene/clump_distance_source.h"
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <fstream>
#include <filesystem>
#include <bit>
#include <sstream>
#include <chrono>
#include <string_view>
using namespace pal4::portable;
namespace {
constexpr Matrix identity{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
void Check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
Actor Fixture(bool shared=false) {
    Actor actor;actor.frames={{-1,identity},{0,identity}};
    actor.atomic_spheres={{0,{0,0,0,1}},{1,{0,0,0,1}}};
    actor.mesh.draws.resize(2);auto& b=actor.render_bindings.emplace();
    b.materials={{10,20,30,40},{80,70,60,50}};b.geometry_materials={{0},{1}};
    b.geometry_flags={0x1008,0x2000};
    b.atomics={{0,4},{shared?0u:1u,4}};b.draws={{0,0},{1,0}};return actor;
}
}
int main(int argc,char** argv) {
    try {
        if(argc==2 && std::string_view(argv[1])=="--bench"){
            DistanceOptimization engine;auto actor=Fixture();AtomicDistanceInstance instance(actor,engine);
            auto near=identity,far=identity;near[12]=1175;far[12]=2000;
            const std::array<Matrix,2> frames{near,far};
            const auto start=std::chrono::steady_clock::now();
            for(unsigned i=0;i<100000;++i){instance.BeginWorldFrame(frames,{0,0,0});(void)instance.EvaluateAtomic(0);(void)instance.EvaluateAtomic(1);}
            const auto elapsed=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-start).count();
            std::cout<<"elapsed_us="<<elapsed<<'\n';instance.WriteReport(std::cout);std::cout<<'\n';return 0;
        }
        if(argc==3){
            Check(!std::filesystem::exists(argv[2]),"fresh point report required");
            std::ifstream input(argv[1],std::ios::binary);std::ofstream output(argv[2]);std::uint32_t count{};
            input.read(reinterpret_cast<char*>(&count),4);Check(bool(input)&&count&&count<=100000,"invalid point replay header");
            DistanceOptimization engine;
            for(std::uint32_t i=0;i<count;++i){
                std::array<std::uint32_t,23> words{};input.read(reinterpret_cast<char*>(words.data()),sizeof(words));Check(bool(input),"truncated point replay");
                Matrix matrix;for(unsigned j=0;j<16;++j)matrix[j]=std::bit_cast<float>(words[j]);
                auto actor=Fixture();actor.atomic_spheres[0].sphere={std::bit_cast<float>(words[16]),std::bit_cast<float>(words[17]),std::bit_cast<float>(words[18]),1};
                AtomicDistanceInstance instance(actor,engine);instance.BeginWorldFrame(std::array<Matrix,2>{matrix,identity},{0,0,0});(void)instance.EvaluateAtomic(0);
                AtomicDistanceInstance native(actor,engine);native.BeginAtomicFrame();
                const ActorAtomicContext context{0,[&]{return matrix;},[]{return std::array<float,3>{0,0,0};}};
                (void)native.EvaluateAtomic(context);
                std::ostringstream world_report,native_report;instance.WriteReport(world_report);native.WriteReport(native_report);
                Check(world_report.str()==native_report.str(),"original point corpus differs through native callback");
                output<<"{\"case\":"<<i<<",\"expected_bits\":["<<words[20]<<','<<words[21]<<','<<words[22]<<"],\"actual\":";instance.WriteReport(output);
                engine.SetEnabled(false);matrix[12]+=100;
                instance.BeginWorldFrame(std::array<Matrix,2>{matrix,identity},{0,0,0});(void)instance.EvaluateAtomic(0);
                native.BeginAtomicFrame();(void)native.EvaluateAtomic(context);
                std::ostringstream world_disabled,native_disabled;instance.WriteReport(world_disabled);native.WriteReport(native_disabled);
                Check(world_disabled.str()==native_disabled.str(),"native callback changed disabled point history");
                output<<",\"disabled_actual\":";instance.WriteReport(output);output<<"}\n";engine.SetEnabled(true);
            }
            Check(input.peek()==std::char_traits<char>::eof()&&bool(output),"point replay trailing input or output error");return 0;
        }
        Check(argc==1,"expected no arguments or point-input NEW-report");
        DistanceOptimization engine;Check(engine.Enabled() && engine.Threshold()==1200,"original default threshold");
        auto actor=Fixture();AtomicDistanceInstance instance(actor,engine);
        {
            AtomicDistanceInstance native(actor,engine),reference(actor,engine);
            auto first=identity,second=identity;first[12]=1175;second[12]=2000;
            reference.BeginWorldFrame(std::array<Matrix,2>{first,second},{0,0,0});
            const auto view=reference.EvaluateAtomic(0);
            Check(view.data()==reference.Appearance().data(),"world Atomic callback stopped returning its borrowed draw span");
            (void)reference.EvaluateAtomic(1);
            std::vector<unsigned> reads;
            native.BeginAtomicFrame();
            for(unsigned i=0;i<2;++i){
                const ActorAtomicContext context{i,[&,i]{reads.push_back(10+i);return i?second:first;},[&]{reads.push_back(20);return std::array<float,3>{0,0,0};}};
                (void)native.EvaluateAtomic(context);
            }
            std::ostringstream a,b;native.WriteReport(a);reference.WriteReport(b);
            Check(a.str()==b.str()&&reads==std::vector<unsigned>{10,20,11,20},"native Atomic LTM/camera consumption differs");
            reads.clear();engine.SetEnabled(false);native.BeginAtomicFrame();
            const ActorAtomicContext disabled{0,[&]{reads.push_back(1);return first;},[&]{reads.push_back(2);return std::array<float,3>{};}};
            (void)native.EvaluateAtomic(disabled);
            Check(reads.empty()&&native.Appearance()[0].visible,"disabled native optimization synchronized Frames");
            engine.SetEnabled(true);native.BeginAtomicFrame();
            bool reentrant=false;
            const ActorAtomicContext nested{0,[&]{try{native.BeginAtomicFrame();}catch(const std::logic_error&){reentrant=true;}return first;},[]{return std::array<float,3>{};}};
            (void)native.EvaluateAtomic(nested);Check(reentrant,"native distance callback allowed a reentrant frame");
            const ActorAtomicContext failing{0,[]()->Matrix{throw std::logic_error("controlled native Frame failure");},[]{return std::array<float,3>{};}};
            bool failed=false;try{(void)native.EvaluateAtomic(failing);}catch(const std::logic_error&){failed=true;}
            Check(failed,"native getter failure was swallowed");native.BeginAtomicFrame();(void)native.EvaluateAtomic(nested);
            auto initially_hidden=Fixture();initially_hidden.render_bindings->atomics[0].flags=0;
            AtomicDistanceInstance selected(initially_hidden,engine);selected.BeginAtomicFrame();
            const ActorAtomicContext now_enabled{0,[]{return identity;},[]{return std::array<float,3>{};}};
            Check(selected.EvaluateAtomic(now_enabled)[0].visible,"load-time flag overrode the actual renderer's native selection");
        }
        std::vector<Matrix> frames{identity,identity};frames[1][12]=2000;
        auto result=instance.Evaluate(frames,identity,{0,0,0});
        Check(result[0].visible && result[0].color==std::array<float,4>{1,1,1,1} && !result[1].visible,"per Atomic visibility");
        Check(instance.CollisionAllowed(0) && !instance.CollisionAllowed(1),"collision reads the same original 8450 state");
        frames[0][12]=1175;result=instance.Evaluate(frames,identity,{0,0,0});
        Check(result[0].visible && result[0].color[3]>.48f && result[0].color[3]<.52f,"50 unit fade band");
        const auto faded=result[0].color;Check(faded[0]==faded[3],"fade must modify RGB and alpha");
        engine.SetEnabled(false);frames[0][12]=2500;result=instance.Evaluate(frames,identity,{0,0,0});
        Check(result[0].visible && result[1].visible && result[0].color==faded,"disabled preserves previous material");
        engine.SetEnabled(true);result=instance.Evaluate(frames,identity,{0,0,0});Check(!result[0].visible,"reenable clips");
        frames[0][12]=0;frames[1][12]=0;result=instance.Evaluate(frames,identity,{0,0,0});
        Check(result[0].visible && result[0].color[3]==1,"return inside restores white");
        auto model=identity;model[12]=3000;result=instance.Evaluate(frames,model,{0,0,0});Check(!result[0].visible,"instance transform used");
        result=instance.Evaluate(frames,model,{3000,0,0});Check(result[0].visible,"actual camera position used");
        engine.SetScaleOption(0);Check(engine.Threshold()==1800,"original long distance option");
        frames[0][12]=1500;Check(instance.Evaluate(frames,identity,{0,0,0})[0].visible,"long distance rendered");
        engine.SetScaleOption(1);Check(!instance.Evaluate(frames,identity,{0,0,0})[0].visible,"short distance culled");
        engine.SetRenderMultiplier(2);
        Check(engine.Threshold()==2400 && instance.Evaluate(frames,identity,{0,0,0})[0].visible &&
              !instance.CollisionAllowed(0),"2x must extend drawing, not interaction");
        frames[0][12]=1175;
        Check(instance.Evaluate(frames,identity,{0,0,0})[0].color[3]==1 && !instance.CollisionAllowed(0),
              "old fade band should render opaque without becoming interactive");
        frames[0][12]=2375;
        result=instance.Evaluate(frames,identity,{0,0,0});
        Check(result[0].visible && result[0].color[3]>.48f && result[0].color[3]<.52f,"2x fade band");
        frames[0][12]=2400;
        Check(!instance.Evaluate(frames,identity,{0,0,0})[0].visible,"2x cutoff");
        engine.SetScaleOption(0);
        Check(engine.Threshold()==3600 && instance.Evaluate(frames,identity,{0,0,0})[0].visible,
              "changing base distance lost multiplier");
        engine.SetRenderMultiplier(8);
        frames[0][12]=14000;
        Check(engine.Threshold()==14400 && instance.Evaluate(frames,identity,{0,0,0})[0].visible,"8x long distance");
        frames[0][12]=14500;
        Check(!instance.Evaluate(frames,identity,{0,0,0})[0].visible,"8x long cutoff");
        engine.SetEnabled(false);engine.SetRenderMultiplier(1);
        Check(!engine.Enabled() && engine.Threshold()==1800,"settings overwrote script toggle or compounded distance");
        engine.SetEnabled(true);engine.SetScaleOption(1);
        frames[0][12]=1000;
        Check(instance.Evaluate(frames,identity,{0,0,0})[0].visible && instance.CollisionAllowed(0),"restore 1x gameplay");
        auto shared=Fixture(true);AtomicDistanceInstance shared_instance(shared,engine);
        frames[0][12]=1175;frames[1][12]=0;result=shared_instance.Evaluate(frames,identity,{0,0,0});
        Check(result[0].visible && result[1].visible && result[0].color==result[1].color && result[1].color[3]<1,"shared geometry retains actual material writes");
        frames[0][12]=0;result=shared_instance.Evaluate(frames,identity,{0,0,0});Check(result[1].color[3]==1,"shared geometry restoration");
        // Same shared material through a distinct geometry must also observe mutations.
        auto alias=Fixture();alias.render_bindings->geometry_materials[1][0]=0;AtomicDistanceInstance alias_instance(alias,engine);
        frames[0][12]=1175;result=alias_instance.Evaluate(frames,identity,{0,0,0});Check(result[0].color==result[1].color,"shared material alias");
        auto source=Fixture(true);source.render_bindings->materials.push_back({7,8,9,10});
        source.render_bindings->geometry_materials.push_back({2});source.render_bindings->geometry_flags.push_back(8);
        AtomicDistanceInstance first(source,engine),second(source,engine);
        Check(first.GeometryFlags(0)==0x1048 && first.GeometryFlags(2)==8,"original geometry flags and plugin initialization");
        const auto unused=first.MaterialRgba(2);const auto unreferenced=first.MaterialRgba(1);const auto other=second.MaterialRgba(0);
        first.SetMaterialRgba(0x40404040u);
        Check(first.GeometryFlags(0)==0x1048 && first.GeometryFlags(2)==8,"fade changed unreferenced geometry flags");
        Check(first.MaterialRgba(0)==0x40404040u && first.MaterialRgba(1)==unreferenced && first.MaterialRgba(2)==unused && second.MaterialRgba(0)==other,"fade clump traversal or instance ownership");
        auto missing_flags=Fixture();missing_flags.render_bindings->geometry_flags.clear();AtomicDistanceInstance old_flags(missing_flags,engine);
        bool missing_rejected=false;try{old_flags.SetMaterialRgba(0);}catch(const std::logic_error&){missing_rejected=true;}Check(missing_rejected,"legacy fade must reject missing geometry flags");
        auto legacy=Fixture();legacy.render_bindings.reset();bool rejected=false;try{AtomicDistanceInstance old(legacy,engine);}catch(const std::logic_error&){rejected=true;}Check(rejected,"legacy caches must fail explicitly");
        auto reset_source=Fixture();AtomicDistanceInstance reset_instance(reset_source,engine);
        frames[0][12]=2500;frames[1][12]=2500;
        Check(!reset_instance.Evaluate(frames,identity,{0,0,0})[0].visible && !reset_instance.CollisionAllowed(0),"distance plugin did not clip before reset");
        reset_instance.ResetClump();
        result=reset_instance.Evaluate(frames,identity,{0,0,0});
        Check(result[0].visible && result[1].visible && result[0].color==std::array<float,4>{1,1,1,1} && reset_instance.CollisionAllowed(0),"reset did not restore actual render callback");
        reset_instance.ResetClump();Check(reset_instance.Evaluate(frames,identity,{0,0,0})[0].visible,"repeated reset changed restored callback");
        reset_instance.RegisterClump();
        Check(!reset_instance.Evaluate(frames,identity,{0,0,0})[0].visible && !reset_instance.CollisionAllowed(0),"re-entry did not restore the 8450 render and collision callbacks");
        reset_instance.RegisterClump();
        Check(!reset_instance.Evaluate(frames,identity,{0,0,0})[0].visible && !reset_instance.CollisionAllowed(0),"repeated re-entry changed the registered 8450 callback");
        rejected=false;try{(void)instance.Evaluate({},identity,{0,0,0});}catch(const std::logic_error&){rejected=true;}Check(rejected,"missing pose matrices must fail");
        auto static_source=std::make_shared<ClumpDistanceSource>();
        static_source->bindings=*actor.render_bindings;static_source->atomic_spheres=actor.atomic_spheres;
        static_source->world_frames={identity,identity};static_source->world_frames[0][12]=1175;
        EnvironmentDistanceState arena(engine);auto binding=arena.Bind("clip",static_source);
        binding->instance.BeginWorldFrame(static_source->world_frames,{0,0,0});
        const auto first_frame=binding->instance.EvaluateAtomic(0);const auto static_fade=first_frame[0].color;
        Check(first_frame[0].visible && !first_frame[1].visible && static_fade[3]>.48f && static_fade[3]<.52f,"incremental static fade");
        const auto rgba=binding->instance.MaterialRgba(0);
        binding->instance.BeginWorldFrame(static_source->world_frames,{0,0,0});
        (void)binding->instance.EvaluateAtomic(1);
        Check(binding->instance.MaterialRgba(0)==rgba && !binding->instance.CollisionAllowed(0),"offscreen Atomic state reset");
        auto rebuilt=std::make_shared<ClumpDistanceSource>(*static_source);
        Check(arena.Bind("clip",rebuilt)==binding && binding->instance.MaterialRgba(0)==rgba,"GPU rebind lost CPU state");
        rebuilt->world_frames[0][12]=0;rejected=false;
        try{(void)arena.Bind("clip",rebuilt);}catch(const std::logic_error&){rejected=true;}
        Check(rejected && binding->instance.MaterialRgba(0)==rgba,"changed rebind must preserve old state and reject");
        EnvironmentDistanceState new_arena(engine);auto fresh=new_arena.Bind("clip",static_source);
        Check(fresh!=binding && fresh->instance.MaterialRgba(0)==0xffffffffu,"new arena inherited stale materials");
        std::cout<<"original Atomic clipping, fade, shared materials, camera/model pose and disable persistence passed\n";
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
