#include "core/scene/arena_source.h"
#include <functional>
#ifdef RW_VULKAN
#include "../../render/vulkan/atomic_submission.h"
#include "../../render/vulkan/librw_vulkan_device.h"
#include "../../render/vulkan/sdl_vulkan_host.h"
#include "../../render/vulkan/vulkan_render_device.h"
#include "../../render/vulkan/vulkan_render_texture.h"
#include "../../render/vulkan/vulkan_scene_renderer.h"
#include "core/effects/world_uv_animation.h"
#include <algorithm>
#endif
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace pal4::portable;
namespace {
void Check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
template<class F> std::uint64_t TimeUs(F&& action){
    const auto start=std::chrono::steady_clock::now();action();
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now()-start).count());
}
std::size_t CountText(std::string_view text,std::string_view needle){
    std::size_t count=0,offset=0;
    while((offset=text.find(needle,offset))!=std::string_view::npos){++count;offset+=needle.size();}
    return count;
}
using WaterProbe=std::function<void(std::string_view,const Scene&,const Scene&)>;
void Audit(const std::filesystem::path& game_data,std::string_view area,const WaterProbe& water={}){
    ArenaSource source(game_data);
    const auto world=source.ReadOriginalWorld("CombatWorld",area);
    const std::string directory="gamedata\\PALWorld\\CombatWorld\\"+std::string(area)+"\\";
    for(const auto* kind:{"trans","clip","clipNA","water","sky"}){
        const auto member=std::string(area)+"_"+kind+".dff";
        std::optional<std::vector<std::uint8_t>> probe;
        const auto presence_us=TimeUs([&]{probe=source.ReadObjectMember(directory,member);});
        if(!probe){
            Check(!water || std::string_view(kind)!="water","requested CombatWorld water DFF missing");
            std::cout<<"area="<<area<<" kind="<<kind<<" present=0 probe_us="<<presence_us<<'\n';continue;
        }
        Scene environment;
        const auto environment_us=TimeUs([&]{environment=source.ReadOriginalEnvironment("CombatWorld",area,kind);});
        std::ostringstream read_token;read_token<<"\"member\":"<<std::quoted(std::string(area)+"\\"+member);
        std::ostringstream report;source.WriteReport(report);
        const auto reads=CountText(report.str(),read_token.str());
        Check(reads==2,"Combat environment DFF did not produce exactly two original CPK reads");
        std::cout<<"area="<<area<<" kind="<<kind<<" present=1 probe_us="<<presence_us
                 <<" environment_us="<<environment_us<<" repeated_member_bytes="<<2*probe->size()
                 <<" source_read_count="<<reads<<" vertices="<<environment.vertices.size()
                 <<" draws="<<environment.draws.size()<<'\n';
        if(std::string_view(kind)=="water"){
            Check(environment.dff_source && !environment.draws.empty() && !environment.textures.empty(),
                  "CombatWorld water DFF did not bind geometry and textures");
            if(water)water(area,world,environment);
        }
    }
}
#ifdef RW_VULKAN
std::vector<std::string> DiscoverCombatWater(const std::filesystem::path& data){
    ArenaSource source(data);
    std::vector<std::string> areas;
    unsigned packages{};
    for(const auto& item:std::filesystem::directory_iterator(data/"PALWorld"/"CombatWorld")){
        auto extension=item.path().extension().string();
        for(auto& c:extension)if(c>='A' && c<='Z')c=char(c-'A'+'a');
        if(!item.is_regular_file() || extension!=".cpk")continue;
        ++packages;
        auto area=item.path().stem().string();
        for(auto& c:area)if(c>='a' && c<='z')c=char(c-'a'+'A');
        const auto path="gamedata\\PALWorld\\CombatWorld\\"+area+"\\";
        if(source.ReadObjectMember(path,area+"_water.dff"))areas.push_back(std::move(area));
    }
    std::sort(areas.begin(),areas.end());
    Check(!areas.empty(),"no CombatWorld water assets discovered");
    std::clog<<"water inventory: "<<packages<<" battle archives, "<<areas.size()<<" with water\n";
    return areas;
}

void AuditVulkan(int argc,char** argv){
    using namespace pal4::vulkan;
    SDL_SetMainReady();Check(SDL_Init(SDL_INIT_VIDEO)==0,SDL_GetError());
    struct Quit{~Quit(){SDL_Quit();}} quit;
    const std::unique_ptr<SDL_Window,decltype(&SDL_DestroyWindow)> window(SDL_CreateWindow(
        "CombatWorld water",SDL_WINDOWPOS_UNDEFINED,SDL_WINDOWPOS_UNDEFINED,256,256,
        SDL_WINDOW_VULKAN|SDL_WINDOW_HIDDEN),SDL_DestroyWindow);
    Check(bool(window),SDL_GetError());
    auto host=CreateSdlHost(window.get());auto device=CreateRenderDevice(*host);
    AtomicRaster raster(*host,*device,argv[3],argv[4]);AtomicSubmission submission(raster,*device);
    struct Engine{~Engine(){
        if(rw::Engine::state==rw::Engine::Started)rw::Engine::stop();
        if(rw::Engine::state==rw::Engine::Opened)rw::Engine::close();
        if(rw::Engine::state==rw::Engine::Initialized)rw::Engine::term();
    }} engine;
    Check(rw::Engine::init(),"engine init");
    rw::registerMeshPlugin();rw::registerHAnimPlugin();rw::registerSkinPlugin();
    rw::registerMatFXPlugin();rw::registerUVAnimPlugin();rw::registerUserDataPlugin();
    auto params=MakeLibrwVulkanOpenParams(submission.Callback());
    Check(rw::Engine::open(&params),"engine open");Check(rw::Engine::start(),"engine start");
    std::string error;
    auto target=CreateVulkanRenderTexture(*host,*device,{256,256,RenderTextureFormat::rgba8},error);
    if(!target)throw std::runtime_error(error);
    const auto probe=[&](std::string_view area,const Scene& world,const Scene& water){
        const WorldUvLayer layer{"water",&water};
        WorldUvAnimations uv(world,std::span(&layer,1),[](std::string_view){return std::nullopt;});
        auto renderer=CreateVulkanSceneRenderer();renderer->Build(water);
        const auto& lo=water.minimum;const auto& hi=water.maximum;
        const float span=std::max({1.f,hi[0]-lo[0],hi[1]-lo[1],hi[2]-lo[2]});
        RenderCamera camera;camera.eye={(lo[0]+hi[0])*.5f,hi[1]+span,(lo[2]+hi[2])*.5f};
        camera.at={0,-1,0};camera.right={1,0,0};camera.up={0,0,1};
        camera.viewWindow={.55f,.55f};camera.nearPlane=.1f*span;camera.farPlane=3*span;
        if(!device->setCamera(camera,error))throw std::runtime_error(error);
        const auto render=[&](const SceneRenderOptions& options){
            if(!device->setRenderTarget(target.get(),error) || !device->beginFrame({253,1,222,255},error))
                throw std::runtime_error(error);
            renderer->Render(uv.Appearance("water"),options);
            if(!device->endFrame(error) || !device->present(error) || !device->setRenderTarget(nullptr,error))
                throw std::runtime_error(error);
            return target->CapturePixels().rgba;
        };
        const auto count=[](const auto& pixels){
            unsigned n=0;
            for(std::size_t i=0;i<pixels.size();i+=4)
                n+=pixels[i]!=253 || pixels[i+1]!=1 || pixels[i+2]!=222;
            return n;
        };
        // CombatSceneRender submits the independent water pass with default
        // options. Compare to the chapter threshold, without altering either.
        const auto first=render({});
        SceneRenderOptions reference;reference.alpha_cutoff=0;
        const auto zero=render(reference);
        const auto before=uv.Appearance("water");
        uv.Advance(.125f);
        const auto after=uv.Appearance("water");
        const auto second=render({});
        Check(before.size()==after.size(),"water UV material count changed");
        bool moved=false;
        for(std::size_t i=0;i<before.size();++i)moved|=before[i].uv!=after[i].uv;
        std::cout<<"area="<<area<<" water_pixels="<<count(first)<<" zero_cutoff_pixels="<<count(zero)
                 <<" uv_materials="<<before.size()<<" moved="<<moved<<" pixels_changed="<<(first!=second)<<std::endl;
        Check(count(first)>0,"CombatWorld water invisible");
        if(area=="M02A")Check(water.uv_dictionary && moved && first!=second,"M02A water UV animation missing");
        if(!water.uv_dictionary)Check(before.empty() && first==second,"static CombatWorld water changed");
    };
    if(argc==5){
        for(const auto& area:DiscoverCombatWater(argv[1]))Audit(argv[1],area,probe);
    }else{
        for(int i=5;i<argc;++i)Audit(argv[1],argv[i],probe);
    }
}
#endif
}
int main(int argc,char** argv){
    try{
        if(argc<3)throw std::invalid_argument(
            "usage: combat_world_environment_read_audit GAME_DATA AREA... | GAME_DATA --vk VERT_SPV FRAG_SPV [AREA...]");
        if(std::string_view(argv[2])=="--vk"){
#ifdef RW_VULKAN
            Check(argc>=5,"expected vertex and fragment shaders");
            AuditVulkan(argc,argv);return 0;
#else
            throw std::invalid_argument("water readback requires the Vulkan test build");
#endif
        }
        const std::filesystem::path game_data(argv[1]);
        for(int i=2;i<argc;++i)Audit(game_data,argv[i]);
        return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
