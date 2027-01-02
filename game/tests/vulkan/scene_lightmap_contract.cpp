#include "../../render/vulkan/atomic_submission.h"
#include "../../render/vulkan/librw_vulkan_device.h"
#include "../../render/vulkan/sdl_vulkan_host.h"
#include "../../render/vulkan/vulkan_render_device.h"
#include "../../render/vulkan/vulkan_render_texture.h"
#include "../../render/vulkan/vulkan_scene_renderer.h"
#include "../../render/vulkan/environment_culling.h"
#include "core/scene/bsp_world_source.h"
#include "core/base/low_memory.h"
#include "core/scene/scene_dff_source.h"
#include "core/scene/arena_source.h"
#include "core/scene/water_sequence.h"
#include "water_audit_inventory.h"
#include "environment_shell_audit.h"
#include <fstream>
#include "core/effects/scene_render_queue.h"
#include "core/effects/world_uv_animation.h"
#include <iostream>
#include <bit>
#include <cmath>
#include <stdexcept>
#include <algorithm>
#include <sstream>
#include <utility>
using namespace pal4::vulkan;
using namespace pal4::portable;
namespace {void Check(bool ok,const std::string& msg){if(!ok)throw std::runtime_error(msg);}}

namespace {
void CheckInnFloor(Host& host,RenderDevice& device,ArenaSource& source) {
    const auto scene=source.ReadOriginalWorld("Q09","N01");
    auto world=CreateVulkanSceneRenderer();
    world->Build(scene);
    std::vector<DrawAppearance> floor(scene.draws.size());
    unsigned panels=0;
    for(std::size_t i=0;i<scene.draws.size();++i){
        const auto& draw=scene.draws[i];
        if(draw.diffuse<0 || draw.lightmap<0)continue;
        const auto& name=scene.bsp_source->texture_names.at(draw.diffuse);
        if(name!="luo ban 01" && name!="luo ban 02")continue;
        floor[i].visible=true;
        floor[i].color={1,1,1,1};
        ++panels;
    }
    Check(panels>0,"Q09 N01 floor fixtures missing");
    std::string error;
    auto target=CreateVulkanRenderTexture(host,device,{128,128,RenderTextureFormat::rgba8},error);
    Check(bool(target),error);
    RenderCamera camera;
    camera.eye={-170,230,-110};camera.at={0,-1,0};camera.right={1,0,0};camera.up={0,0,1};
    camera.viewWindow={.95f,.5f};camera.nearPlane=1;camera.farPlane=120;
    Check(device.setCamera(camera,error),error);
    Check(device.setRenderTarget(target.get(),error),error);
    Check(device.beginFrame({253,1,222,255},error),error);
    SceneRenderOptions options;options.alpha_cutoff=0;options.culling=SceneCulling::clockwise;
    world->Render(floor,options);
    Check(device.endFrame(error),error);Check(device.present(error),error);
    Check(device.setRenderTarget(nullptr,error),error);
    const auto pixels=target->CapturePixels().rgba;
    unsigned holes=0;
    for(std::size_t i=0;i<pixels.size();i+=4)
        if(pixels[i]==253 && pixels[i+1]==1 && pixels[i+2]==222)++holes;
    std::cout<<"Q09 N01 floor holes="<<holes<<'\n';
    Check(!holes,"Q09 N01 floor sampled an unrelated lightmap");
}

void CheckInnAmbient(Host& host,RenderDevice& device,ArenaSource& source) {
    // Q09 N02: raw prelight is opaque black on every vertex, but these
    // textured, lit panels also receive the world's white ambient light.
    auto clump=CreateVulkanSceneRenderer();
    clump->Build(source.ReadOriginalEnvironment("Q09","N02","clipNA"));
    std::string error;
    auto target=CreateVulkanRenderTexture(host,device,{128,128,RenderTextureFormat::rgba8},error);
    Check(bool(target),error);
    SetAmbientCallback(device,[](const auto&){});
    const auto sample=[&](RenderCamera camera,float ambient){
        Check(device.setAmbientLight({ambient,ambient,ambient,1},error),error);
        Check(device.setCamera(camera,error),error);
        Check(device.setRenderTarget(target.get(),error),error);
        Check(device.beginFrame({253,1,222,255},error),error);
        SceneRenderQueue alpha;
        SceneRenderOptions options;options.culling=EnvironmentLayerCulling("Q09","N02","clipNA");
        options.alpha_queue=&alpha;options.world_alpha_sort_eye=camera.eye;
        clump->Render({},options);
        alpha.Flush();
        Check(device.endFrame(error),error);Check(device.present(error),error);
        Check(device.setRenderTarget(nullptr,error),error);
        const auto pixels=target->CapturePixels().rgba;
        unsigned lit=0,covered=0;
        for(std::size_t i=0;i<pixels.size();i+=4){
            if(pixels[i]==253 && pixels[i+1]==1 && pixels[i+2]==222)continue;
            ++covered;
            // Clear colour leaks through alpha edges, but contributes at
            // most one green level even when the material is completely black.
            if(pixels[i+1]>8)++lit;
        }
        Check(covered>500,"Q09 N02 fixture missed the object");
        std::cout<<"Q09 N02 ambient="<<ambient<<" lit="<<lit<<" covered="<<covered<<'\n';
        return lit;
    };
    RenderCamera camera;
    camera.eye={-40,65,-32};camera.at={0,-1,0};camera.right={1,0,0};camera.up={0,0,1};
    camera.viewWindow={.45f,.45f};camera.nearPlane=1;camera.farPlane=150;
    Check(sample(camera,1)>500,"Q09 N02 rug lost ambient light");
    Check(!sample(camera,0),"Q09 N02 ambient baked into shared geometry");
    camera.eye={-48,72,74};camera.at={-1,0,0};camera.right={0,0,1};camera.up={0,1,0};
    Check(sample(camera,1)>500,"Q09 N02 wall hangings lost ambient light");
    Check(device.clearAmbientLight(error),error);
    SetAmbientCallback(device,{});
}

void CheckQ03RockWinding(Host& host,RenderDevice& device,const char* data,const char* output) {
    ArenaSource source(data);
    auto scene=source.ReadOriginalEnvironment("Q03","Q03X","clip");
    Check(scene.dff_source && !scene.dff_source->original_member.empty(),
          "Q03X native environment source is not bound");
    const auto diffuse=std::ranges::find(scene.dff_source->textures,std::string("st"),&SceneDffTexture::name);
    Check(diffuse!=scene.dff_source->textures.end(),"Q03X stone texture not found");
    const auto diffuseIndex=static_cast<int>(diffuse->texture);
    std::vector<DrawAppearance> appearance(scene.draws.size());
    std::vector<std::size_t> stoneDraws;
    for(std::size_t i=0;i<scene.draws.size();++i){
        const auto& draw=scene.draws[i];
        appearance[i].color={draw.color[0],draw.color[1],draw.color[2],draw.color[3]};
        appearance[i].preserve_native_uv=true;
        if(draw.diffuse==diffuseIndex)stoneDraws.push_back(i);
    }
    Check(stoneDraws.size()==5,"Q03X stone material changed");
    auto mesh=CreateVulkanSceneRenderer();
    mesh->Build(scene);
    // Without the archive identity, the same clump keeps default culling.
    auto unbound=std::make_shared<SceneDffSource>(*scene.dff_source);
    unbound->original_member.clear();
    scene.dff_source=std::move(unbound);
    auto baseline=CreateVulkanSceneRenderer();
    baseline->Build(scene);
    std::string error;
    auto target=CreateVulkanRenderTexture(host,device,{256,256,RenderTextureFormat::rgba8},error);
    Check(bool(target),error);
    RenderCamera camera;
    constexpr float radians=3.14159265358979323846f/180.f;
    const auto aim=[&](const std::array<float,3>& center,float yawDegrees){
        const auto yaw=yawDegrees*radians,pitch=26.f*radians;
        camera.at={std::sin(yaw)*std::cos(pitch),-std::sin(pitch),std::cos(yaw)*std::cos(pitch)};
        camera.right={std::cos(yaw),0,-std::sin(yaw)};
        camera.up={std::sin(yaw)*std::sin(pitch),std::cos(pitch),std::cos(yaw)*std::sin(pitch)};
        for(unsigned k=0;k<3;++k)camera.eye[k]=center[k]-camera.at[k]*538;
        camera.viewWindow={.075f,.075f};camera.nearPlane=2;camera.farPlane=2000;
        Check(device.setCamera(camera,error),error);
    };
    const auto render=[&](SceneRenderer& renderer,SceneCulling mode){
        Check(device.setRenderTarget(target.get(),error),error);
        Check(device.beginFrame({253,1,222,255},error),error);
        SceneRenderOptions options;options.culling=mode;
        renderer.Render(appearance,options);
        Check(device.endFrame(error) && device.present(error) && device.setRenderTarget(nullptr,error),error);
        return target->CapturePixels().rgba;
    };
    const auto differences=[](const auto& a,const auto& b){
        unsigned count{};
        for(std::size_t i=0;i<a.size();i+=4)count+=!std::equal(a.begin()+i,a.begin()+i+3,b.begin()+i);
        return count;
    };
    const auto layerCulling=EnvironmentLayerCulling("Q03","Q03X","clip");
    for(auto index:stoneDraws){
        const auto atomic=scene.dff_source->draws[index].atomic;
        appearance[index].visible=true;
        const auto capture=[&](float angle){
            aim(scene.atomic_centers[index],angle);
            const auto old=render(*baseline,layerCulling);
            const auto fixed=render(*mesh,layerCulling);
            const auto reference=render(*baseline,SceneCulling::none);
            const auto changed=differences(old,reference);
            Check(changed>100 && fixed==reference,
                  "Q03X stone must show the near surface with single-sided culling: "+std::to_string(atomic));
            std::cout<<"Q03X stone Atomic "<<atomic<<", yaw "<<angle<<": "<<changed<<" corrected pixels\n";
            if(output && atomic==3085 && angle==145.f){
                for(const auto& [suffix,pixels]:{std::pair{"-before.rgba",&old},std::pair{"-after.rgba",&fixed}}){
                    std::ofstream file(std::string(output)+suffix,std::ios::binary);
                    file.write(reinterpret_cast<const char*>(pixels->data()),pixels->size());
                    Check(bool(file),"cannot save Q03X rock comparison");
                }
            }
        };
        capture(145.f);
        if(atomic==3085)capture(325.f);
        appearance[index].visible=false;
    }
    for(std::size_t i=0;i<appearance.size();++i)
        appearance[i].visible=scene.draws[i].diffuse!=diffuseIndex;
    aim(scene.atomic_centers[stoneDraws.front()],145.f);
    Check(render(*mesh,layerCulling)==render(*baseline,layerCulling),
          "Q03X rock winding correction affected a different material");
}

void AuditWaterMaterials(Host& host,RenderDevice& device,const char* data) {
    // These textures are verified water art in other passes. Do not infer
    // that all materials with a water-like name are water (e.g. M03 shui2).
    struct Instance {
        const char* world;
        const char* scene;
        const char* layer;
        const char* texture;
        bool animated{};
    };
    const Instance instances[]={
        {"M09","1","clipNA","pb01",true},{"M09","2","clipNA","pb01",true},{"M09","3","clipNA","pb01",true},
        {"M09","1","clipNA","pb02"},{"M09","2","clipNA","pb02"},{"M09","3","clipNA","pb02"},
        {"Q02","Q02","clipNA","pb01"},{"Q10","N01","clipNA","water 01"},{"Q10","Q10","bsp","jbptga23"}
    };
    std::string error;
    auto target=CreateVulkanRenderTexture(host,device,{192,192,RenderTextureFormat::rgba8},error);
    Check(bool(target),error);
    using Vec=std::array<float,3>;
    const auto subtract=[](const float* a,const float* b){return Vec{a[0]-b[0],a[1]-b[1],a[2]-b[2]};};
    const auto cross=[](const Vec& a,const Vec& b){
        return Vec{a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};
    };
    const auto length=[](const Vec& v){return std::hypot(v[0],v[1],v[2]);};
    for(const auto& item:instances){
        ArenaSource source(data);
        const bool bsp=std::string_view(item.layer)=="bsp";
        const auto mesh=bsp?source.ReadOriginalWorld(item.world,item.scene):
                            source.ReadOriginalEnvironment(item.world,item.scene,item.layer);
        const auto wanted=test::UpperAscii(item.texture);
        const auto matches=[&](int index){
            if(index<0)return false;
            if(bsp)return test::UpperAscii(mesh.bsp_source->texture_names.at(index))==wanted;
            return std::ranges::any_of(mesh.dff_source->textures,[&](const auto& texture){
                return texture.texture==std::uint32_t(index) && test::UpperAscii(texture.name)==wanted;
            });
        };
        std::vector<std::uint8_t> selected;
        float largest_area{};
        Vec center{},normal{};
        for(const auto& draw:mesh.draws){
            selected.push_back(matches(draw.diffuse));
            if(!selected.back())continue;
            for(std::size_t i=draw.first;i<draw.first+draw.count;i+=3){
                const auto *a=mesh.vertices[i].position,*b=mesh.vertices[i+1].position,*c=mesh.vertices[i+2].position;
                const auto face=cross(subtract(b,a),subtract(c,a));
                const auto area=length(face);
                if(area<=largest_area)continue;
                largest_area=area;
                for(unsigned k=0;k<3;++k){
                    normal[k]=face[k]/area;
                    center[k]=(a[k]+b[k]+c[k])/3;
                }
            }
        }
        const auto label=std::string(item.world)+"/"+item.scene+" "+item.texture;
        Check(largest_area>0,label+": water material geometry not found");
        if(bsp && normal[1]<0)for(auto& v:normal)v=-v;
        RenderCamera camera;
        const auto span=std::sqrt(largest_area);
        for(unsigned k=0;k<3;++k){
            camera.eye[k]=center[k]+normal[k]*span*2;
            camera.at[k]=-normal[k];
        }
        camera.right=cross(std::abs(normal[1])>.92f?Vec{0,0,1}:Vec{0,1,0},camera.at);
        const auto rightLength=length(camera.right);
        for(auto& v:camera.right)v/=rightLength;
        camera.up=cross(camera.at,camera.right);
        camera.viewWindow={.48f,.48f};camera.nearPlane=.1f*span;camera.farPlane=5*span;
        Check(device.setCamera(camera,error),error);
        auto renderer=CreateVulkanSceneRenderer();
        renderer->Build(mesh);
        std::optional<Scene> terrain;
        if(!bsp)terrain=source.ReadOriginalWorld(item.world,item.scene);
        const WorldUvLayer layer{item.layer,&mesh};
        WorldUvAnimations animation(bsp?mesh:*terrain,bsp?std::span<const WorldUvLayer>{}:std::span{&layer,1},
                                    [](std::string_view){return std::nullopt;});
        const auto render=[&]{
            auto state=animation.Appearance(bsp?"":item.layer);
            if(state.empty()){
                state.resize(mesh.draws.size());
                for(std::size_t i=0;i<state.size();++i){
                    const auto& color=mesh.draws[i].color;
                    state[i].color={color[0],color[1],color[2],color[3]};
                    state[i].preserve_native_uv=true;
                }
            }
            for(std::size_t i=0;i<state.size();++i)state[i].visible=selected[i]!=0;
            Check(device.setRenderTarget(target.get(),error),error);
            Check(device.beginFrame({253,1,222,255},error),error);
            SceneRenderQueue alpha;
            SceneRenderOptions options;
            options.alpha_cutoff=0;
            options.culling=EnvironmentLayerCulling(item.world,item.scene,item.layer);
            options.alpha_queue=&alpha;
            options.world_alpha_sort_eye=camera.eye;
            renderer->Render(state,options);
            alpha.Flush();
            Check(device.endFrame(error) && device.present(error) && device.setRenderTarget(nullptr,error),error);
            return target->CapturePixels().rgba;
        };
        const auto first=render();
        unsigned pixels{};
        for(std::size_t i=0;i<first.size();i+=4)
            pixels+=first[i]!=253 || first[i+1]!=1 || first[i+2]!=222;
        Check(pixels>16,label+": water material did not draw through its normal pass");
        animation.Advance(.125f);
        const bool moved=first!=render();
        if(item.animated)Check(moved,label+": waterfall UV did not move");
        std::clog<<"water material "<<label<<" pixels="<<pixels<<" animated="<<moved<<'\n';
    }
}

// One hidden Vulkan device and one reusable offscreen target for the entire
// inventory. No BSP, sky or thumbnails: measure only the authored clump.
int AuditWater(Host& host,RenderDevice& device,const char* data,const char* inventory){
    std::vector<test::WaterAuditEntry> entries;
    if(inventory){
        std::ifstream input(inventory);
        Check(bool(input),"cannot open water inventory");
        for(std::string line;std::getline(input,line);){
            if(line.empty() || line.front()=='#')continue;
            std::istringstream row(line);
            test::WaterAuditEntry entry;
            Check(bool(row>>entry.world>>entry.scene>>entry.static_layer>>entry.sequence),"invalid inventory row: "+line);
            entries.push_back(std::move(entry));
        }
        Check(input.eof(),"unreadable inventory");
    }else entries=test::DiscoverWaterAuditEntries(data);
    ArenaSource source(data);
    std::string error;
    constexpr unsigned side=256;
    auto target=CreateVulkanRenderTexture(host,device,{side,side,RenderTextureFormat::rgba8},error);
    Check(bool(target),error);
    unsigned rows=0,failures=0;
    std::cout<<"world\tscene\tlayer\tmode\tcw_px\ttwo_sided_px\tcw_lost\toverlap_changed\tpartial_alpha_px\tdepth_leaks\trecommendation\n";
    const auto inspect=[&](const std::string& world,const std::string& scene,const Scene& mesh,
                           std::string_view layer,SceneCulling mode,bool shadowed){
        Check(!mesh.vertices.empty() && !mesh.draws.empty(),"empty water geometry");
        auto water=CreateVulkanSceneRenderer();
        water->Build(mesh);
        if(layer!="static")dynamic_cast<SequenceMaterial&>(*water).SelectFrame(0);
        auto lo=mesh.minimum,hi=mesh.maximum;
        const float span=std::max({1.f,hi[0]-lo[0],hi[2]-lo[2],hi[1]-lo[1]});
        RenderCamera camera;
        camera.eye={(lo[0]+hi[0])*.5f,hi[1]+span,(lo[2]+hi[2])*.5f};
        camera.at={0,-1,0};camera.right={1,0,0};camera.up={0,0,1};
        camera.viewWindow={.55f,.55f};camera.nearPlane=.1f*span;camera.farPlane=3*span;
        Check(device.setCamera(camera,error),error);

        // An opaque sheet between camera and water checks depth testing,
        // not whether any particular original cliff actually covers a river.
        Scene shield;
        shield.saturation={1,1,1};
        const auto point=[&](float x,float z){
            return Vertex{{camera.eye[0]+span*x,hi[1]+span*.5f,camera.eye[2]+span*z},
                          {0,0},{0,0},{1,1,1,1}};
        };
        shield.vertices={point(-1,-1),point(1,-1),point(1,1),point(-1,-1),point(1,1),point(-1,1)};
        shield.draws.push_back({0,6,0,-1,{1,1,1,1}});
        Texture solid;solid.width=solid.height=1;solid.rgba={47,133,211,255};
        shield.textures.push_back(std::move(solid));
        auto cover=CreateVulkanSceneRenderer();cover->Build(shield);
        const auto render=[&](SceneCulling cull,std::uint8_t background,bool covered=false,bool draw=true){
            Check(device.setRenderTarget(target.get(),error),error);
            Check(device.beginFrame({background,background,background,255},error),error);
            if(covered)cover->Render();
            SceneRenderOptions options;options.alpha_cutoff=0;options.culling=cull;
            if(draw)water->Render({},options);
            Check(device.endFrame(error),error);Check(device.present(error),error);
            Check(device.setRenderTarget(nullptr,error),error);
            auto capture=target->CapturePixels();
            Check(capture.rgba.size()==side*side*4,"invalid water readback");
            return std::move(capture.rgba);
        };
        // Two clear colors distinguish transparent fragments from opaque
        // black or white pixels. Compare masks, not just aggregate counts.
        const auto cwBlack=render(SceneCulling::clockwise,0),cwWhite=render(SceneCulling::clockwise,255);
        const auto black=render(SceneCulling::none,0),white=render(SceneCulling::none,255);
        const auto shieldOnly=render(SceneCulling::none,0,true,false);
        const auto shieldWater=render(SceneCulling::none,0,true);
        unsigned cw=0,both=0,lost=0,overlapChanged=0,partial=0,leaks=0;
        for(std::size_t i=0;i<black.size();i+=4){
            bool front=false,visible=false,changed=false,transmitted=false,leak=false,blocked=false;
            for(unsigned j=0;j<3;++j){
                const auto k=i+j;
                front|=cwBlack[k]!=0 || cwWhite[k]!=255;
                visible|=black[k]!=0 || white[k]!=255;
                changed|=std::abs(int(black[k])-cwBlack[k])>2 || std::abs(int(white[k])-cwWhite[k])>2;
                transmitted|=black[k]!=white[k];
                blocked|=shieldOnly[k]!=0;
                leak|=shieldOnly[k]!=shieldWater[k];
            }
            Check(blocked,"opaque depth probe failed to cover target");
            cw+=front;both+=visible;lost+=visible&&!front;overlapChanged+=front&&changed;
            partial+=visible&&transmitted;leaks+=leak;
        }
        // Confirm the three intentionally layered surfaces still have
        // near-complete coverage without the extra alpha compositing.
        const bool layered=layer=="static" && PreservesLayeredWaterWinding(world,scene) &&
                           lost*100<=both && overlapChanged*2>cw;
        const bool needsFix=!shadowed && mode==SceneCulling::clockwise && lost && !layered;
        std::cout<<world<<'\t'<<scene<<'\t'<<layer<<'\t'
                 <<(shadowed?"replaced":mode==SceneCulling::none?"none":"cw")<<'\t'
                 <<cw<<'\t'<<both<<'\t'<<lost<<'\t'<<overlapChanged<<'\t'<<partial<<'\t'<<leaks<<'\t'
                 <<(needsFix?"none":layered?"layered":"-")<<std::endl;
        ++rows;
        if(!both || leaks || needsFix)++failures;
    };
    for(const auto& [world,scene,hasStatic,hasSequence]:entries){
        std::shared_ptr<const WaterSequence> sequence;
        if(hasSequence){
            sequence=ReadWaterSequence(source,world,scene);
            if(!sequence){
                std::cerr<<world<<'/'<<scene<<" Water0001 not bound\n";
                ++failures;
            }
        }
        if(hasStatic)inspect(world,scene,source.ReadOriginalEnvironment(world,scene,"water"),
                            "static",EnvironmentLayerCulling(world,scene,"water"),
                            sequence && sequence->uses_environment_clump);
        if(sequence)inspect(world,scene,sequence->mesh,sequence->uses_environment_clump?"_water":"_shui",
                            SceneCulling::none,false);
    }
    Check(rows>0,"empty water inventory");
    if(!inventory)AuditWaterMaterials(host,device,data);
    std::cerr<<"water audit: "<<rows<<" layers, "<<failures<<" failures\n";
    return failures?1:0;
}
}
int main(int argc,char** argv)try{
    const bool audit=argc>=5 && argc<=6 && std::string_view(argv[4])=="--water-audit";
    const bool rock=argc>=5 && argc<=6 && std::string_view(argv[4])=="--q03-rock-probe";
    const bool shells=argc>=5 && argc<=6 && std::string_view(argv[4])=="--shell-audit";
    const bool context=argc>=6 && argc<=7 && std::string_view(argv[4])=="--shell-context";
    Check(audit || rock || shells || context || (argc>=3&&argc<=5),"usage: scene-lightmap-contract VERT_SPV FRAG_SPV [GAME_DATA [CAPTURE_PREFIX | --water-audit [INDEX.tsv] | --q03-rock-probe [CAPTURE_PREFIX] | --shell-audit [CAPTURE_DIR] | --shell-context AUDIT.tsv [CAPTURE_DIR]]]");SDL_SetMainReady();Check(SDL_Init(SDL_INIT_VIDEO)==0,SDL_GetError());
    struct Quit{~Quit(){SDL_Quit();}} quit;
    const std::unique_ptr<SDL_Window,decltype(&SDL_DestroyWindow)> window(SDL_CreateWindow("Vulkan lightmap",SDL_WINDOWPOS_UNDEFINED,SDL_WINDOWPOS_UNDEFINED,320,240,SDL_WINDOW_VULKAN|SDL_WINDOW_HIDDEN),SDL_DestroyWindow);
    Check(bool(window),SDL_GetError());auto host=CreateSdlHost(window.get());auto device=CreateRenderDevice(*host);AtomicRaster raster(*host,*device,argv[1],argv[2]);AtomicSubmission submission(raster,*device);
    struct Engine{~Engine(){if(rw::Engine::state==rw::Engine::Started)rw::Engine::stop();if(rw::Engine::state==rw::Engine::Opened)rw::Engine::close();if(rw::Engine::state==rw::Engine::Initialized)rw::Engine::term();}} engine;
    Check(rw::Engine::init(),"engine init");rw::registerMeshPlugin();rw::registerHAnimPlugin();rw::registerSkinPlugin();rw::registerMatFXPlugin();rw::registerUVAnimPlugin();rw::registerUserDataPlugin();
    auto params=MakeLibrwVulkanOpenParams(submission.Callback());Check(rw::Engine::open(&params),"engine open");Check(rw::Engine::start(),"engine start");
    if(audit)return AuditWater(*host,*device,argv[3],argc==6?argv[5]:nullptr);
    if(shells)return test::AuditEnvironmentShells(*host,*device,argv[3],argc==6?argv[5]:nullptr);
    if(context)return test::AuditEnvironmentShells(*host,*device,argv[3],argc==7?argv[6]:nullptr,argv[5]);
    if(rock){CheckQ03RockWinding(*host,*device,argv[3],argc==6?argv[5]:nullptr);return 0;}
    static_assert(EnvironmentLayerCulling("M08","1","clipNA")==SceneCulling::none);
    static_assert(EnvironmentLayerCulling("M08","2","clipNA")==SceneCulling::none);
    static_assert(EnvironmentLayerCulling("Q01","Q01","clipNA")==SceneCulling::none);
    static_assert(EnvironmentLayerCulling("Q01","Q01Y","clipNA")==SceneCulling::none);
    static_assert(EnvironmentLayerCulling("Q01","Q01","clip")==SceneCulling::clockwise);
    static_assert(EnvironmentLayerCulling("Q01","Q01","trans")==SceneCulling::clockwise);
    static_assert(EnvironmentLayerCulling("M08","1","clip")==SceneCulling::clockwise);
    static_assert(EnvironmentLayerCulling("M02","1","water")==SceneCulling::none);
    static_assert(EnvironmentLayerCulling("M02","3","water")==SceneCulling::none);
    static_assert(EnvironmentLayerCulling("Q01","Q01","water")==SceneCulling::clockwise);
    static_assert(EnvironmentLayerCulling("M02","1","clip")==SceneCulling::clockwise);
    static_assert(EnvironmentLayerCulling("Q06","Q06Q","clip")==SceneCulling::clockwise);
    static_assert(EnvironmentLayerCulling("Q11","Q11Z","water")==SceneCulling::clockwise);
    static_assert(EnvironmentLayerCulling("Q11","Q11W","water")==SceneCulling::none);
    if(argc>=4){
        ArenaSource source(argv[3]);
        CheckInnFloor(*host,*device,source);
        CheckInnAmbient(*host,*device,source);
        std::string error;
        auto target=CreateVulkanRenderTexture(*host,*device,{320,180,RenderTextureFormat::rgba8},error);
        Check(bool(target),error);
        // Isolate each original clump from terrain, actors, effects and sky.
        struct View {const char* world;const char* scene;float x,y,z,span;std::string_view layer{"water"};};
        for(const View& view:{View{"M08","1",846,34,-71,300,"clipNA"}, // Box12754 altar
                             View{"Q01","Q01",0,0,0,0,"clipNA"},
                             View{"Q01","Q01Y",0,0,0,0,"clipNA"},
                             View{"Q01","N01",20.2f,6.96f,1.95f,100,"clipNA"},
                             View{"Q01","N02",43.23f,6.27f,32.76f,100,"clipNA"},
                             View{"Q01","N02Y",43.23f,6.27f,32.76f,100,"clipNA"},
                             View{"Q03","Q03X",343,-26,-1430,710},
                             View{"Q06","Q06Q",11879,-1721,-10559,1478},
                             View{"Q06","Q06QY",11879,-1721,-10559,1478},
                             View{"Q08","Q08",-872,-252,1117,2617},
                             View{"M16","1",-587,-17,-35,6543}}){
            auto clump=CreateVulkanSceneRenderer();
            clump->Build(source.ReadOriginalEnvironment(view.world,view.scene,view.layer));
            RenderCamera camera;
            camera.eye={view.x,view.y+view.span,view.z};
            camera.at={0,-1,0};camera.right={1,0,0};camera.up={0,0,1};
            camera.viewWindow={.55f,.55f*180/320};camera.nearPlane=5;camera.farPlane=65000;
            const bool treehouse=std::string_view(view.world)=="Q01" && view.scene[0]=='Q';
            const bool hide=std::string_view(view.world)=="Q01" && view.scene[0]=='N';
            if(hide){
                // Aim down at the animal hide, below the roof of the hut.
                camera.right={0,0,-1};camera.up={1,0,0};
                camera.viewWindow={.64f,.36f};camera.nearPlane=1;camera.farPlane=110;
            }
            if(treehouse){
                // Match the original doorway capture. No character or floor to
                // obscure a missing sheet. The sky/leaves must not count.
                camera.eye={498.102f,1095.08f,-720.015f};
                camera.right={-.669131f,0,-.743145f};
                camera.up={.0905666f,.992546f,-.0815465f};
                camera.at={.737606f,-.121869f,-.664143f};
                camera.viewWindow={.5f,.375f};
            }
            std::vector<std::uint8_t> pixels;
            const auto coverage=[&](SceneCulling mode){
                Check(device->setCamera(camera,error),error);
                Check(device->setRenderTarget(target.get(),error),error);
                Check(device->beginFrame({253,1,222,255},error),error);
                SceneRenderOptions options;options.alpha_cutoff=0;options.culling=mode;
                clump->Render({},options);
                Check(device->endFrame(error),error);Check(device->present(error),error);
                Check(device->setRenderTarget(nullptr,error),error);
                pixels=target->CapturePixels().rgba;
                if(argc==5 && (treehouse || hide)){
                    std::ofstream out(std::string(argv[4])+"-"+view.scene+
                        (mode==SceneCulling::none?"-after.rgba":"-before.rgba"),std::ios::binary);
                    out.write(reinterpret_cast<const char*>(pixels.data()),pixels.size());
                }
                unsigned visible=0;
                for(std::size_t i=0;i<pixels.size();i+=4)
                    if(pixels[i]!=253 || pixels[i+1]!=1 || pixels[i+2]!=222)++visible;
                return visible;
            };
            const auto doorway=[&]{
                unsigned covered=0;
                for(int y=91;y<107;++y)for(int x=137;x<149;++x){
                    auto i=(y*320+x)*4;
                    if(pixels[i]!=253 || pixels[i+1]!=1 || pixels[i+2]!=222)++covered;
                }
                return covered;
            };
            const auto old=coverage(SceneCulling::clockwise);
            if(std::string_view(view.scene)=="Q03X"){
                const auto sequence=ReadWaterSequence(source,view.world,view.scene);
                Check(sequence && sequence->uses_environment_clump && sequence->mesh.textures.size()==30,
                      "Q03X _water sequence starting at w0002 was not bound");
                clump->Build(sequence->mesh);
                auto& material=dynamic_cast<SequenceMaterial&>(*clump);
                material.PrepareFrames();
                material.SelectFrame(0);
                const auto current=coverage(SceneCulling::none);
                Check(current>1000,"Q03X canal is dry");
                const auto first=pixels;
                material.SelectFrame(1);
                Check(coverage(SceneCulling::none)==current && pixels!=first,"Q03X canal animation");
                const auto second=pixels;
                material.PrepareFrames();
                Check(coverage(SceneCulling::none)==current && pixels==second,"water preparation changed the current frame");
                material.SelectFrame(0);
                Check(coverage(SceneCulling::none)==current && pixels==first,"Q03X water frame restoration");
                std::cout<<"Q03/Q03X canal pixels "<<old<<" -> "<<current<<"; two distinct frames\n";
                continue;
            }
            const auto oldCurtain=treehouse?doorway():0;
            const auto current=coverage(EnvironmentLayerCulling(view.world,view.scene,view.layer));
            std::cout<<view.world<<"/"<<view.scene<<" "<<view.layer<<" pixels "<<old<<" -> "<<current<<"\n";
            if(hide){
                Check(current>old+20000 && current==coverage(SceneCulling::none),"missing hut floor hide");
                continue;
            }
            if(treehouse){
                std::cout<<"curtain coverage "<<oldCurtain<<" -> "<<doorway()<<" / 192\n";
                Check(doorway()>160 && doorway()>oldCurtain+140,"treehouse curtain missing");
                continue;
            }
            Check(current>old+1000 && current==coverage(SceneCulling::none),"layer surface lost to face culling");
            if(view.layer=="clipNA"){
                // The far skirt alone can still contribute pixels. Require the tabletop.
                constexpr auto center=(90*320+160)*4;
                Check(pixels[center]!=253 || pixels[center+1]!=1 || pixels[center+2]!=222,"missing altar top");
                continue;
            }
            const auto sequence=ReadWaterSequence(source,view.world,view.scene);
            Check(sequence && sequence->mesh.textures.size()==30,"missing scene water sequence");
            WaterClock clock;
            clock.Update(.049f,*sequence);Check(clock.frame==0,"premature sequence frame");
            clock.Update(.25f,*sequence);Check(clock.frame==1,"sequence skipped frames");
            for(int n=1;n<30;++n)clock.Update(.25f+n*.1f,*sequence);
            Check(clock.frame==0,"sequence did not wrap");
            clump->Build(sequence->mesh);
            if(std::string_view(view.world)=="Q06"){
                camera.eye={11330,-1529,-11566};
                auto& material=dynamic_cast<SequenceMaterial&>(*clump);
                material.PrepareFrames();
                material.SelectFrame(0);
                Check(coverage(SceneCulling::none)>1000,"dry canal");
                const auto first=pixels;
                material.SelectFrame(1);coverage(SceneCulling::none);
                Check(pixels!=first,"frozen canal");
                material.SelectFrame(0);coverage(SceneCulling::none);
                Check(pixels==first,"water frame not restored");
            }
        }
    }
    if(argc==5){
        ArenaSource source(argv[3]);
        auto sky=source.ReadOriginalEnvironment("M02","1","sky");
        auto world=source.ReadOriginalWorld("M02","1");
        auto water=source.ReadOriginalEnvironment("M02","1","water");
        std::cout<<"water vertices="<<water.vertices.size()<<" draws="<<water.draws.size()<<" textures="<<water.textures.size()
            <<" min=("<<water.minimum[0]<<","<<water.minimum[1]<<","<<water.minimum[2]<<")"
            <<" max=("<<water.maximum[0]<<","<<water.maximum[1]<<","<<water.maximum[2]<<")\n";
        for(const auto& d:water.draws)std::cout<<"water draw "<<d.first<<" count="<<d.count<<" tex="<<d.diffuse<<"\n";
        auto cl=CreateVulkanSceneRenderer();cl->Build(source.ReadOriginalEnvironment("M02","1","clip"));
        auto na=CreateVulkanSceneRenderer();na->Build(source.ReadOriginalEnvironment("M02","1","clipNA"));
        auto wa=CreateVulkanSceneRenderer();wa->Build(water);
        if(auto fog=source.ReadObjectMember("gamedata\\PALWorld\\M02\\1\\","1_fog")){
            std::cout<<"original fog bytes "<<std::string(fog->begin(),fog->end())<<"\n";
        }
        std::cout<<"M02/1 original sky vertices="<<sky.vertices.size()<<" draws="<<sky.draws.size()<<" textures="<<sky.textures.size()
            <<" min=("<<sky.minimum[0]<<","<<sky.minimum[1]<<","<<sky.minimum[2]<<")"
            <<" max=("<<sky.maximum[0]<<","<<sky.maximum[1]<<","<<sky.maximum[2]<<")\n";
        for(const auto& draw:sky.draws)std::cout<<"sky draw "<<draw.first<<" count="<<draw.count<<" tex="<<draw.diffuse
            <<" color="<<draw.color[0]<<","<<draw.color[1]<<","<<draw.color[2]<<","<<draw.color[3]<<"\n";
        for(const auto& t:sky.textures){std::size_t visible=0,black=0;for(std::size_t i=0;i<t.rgba.size();i+=4){
            if(t.rgba[i+3])++visible;if(t.rgba[i+3] && !t.rgba[i]&&!t.rgba[i+1]&&!t.rgba[i+2])++black;}
            std::cout<<"sky texture "<<t.width<<"x"<<t.height<<" alpha="<<t.alpha<<" visible="<<visible<<" black="<<black<<"\n";}
        auto sk=CreateVulkanSceneRenderer();sk->Build(sky);
        auto wd=CreateVulkanSceneRenderer();wd->Build(world);
        std::string e;
        SceneRenderOptions skOpt;skOpt.sky=true;skOpt.alpha_cutoff=0;
        SceneRenderOptions wdOpt;wdOpt.alpha_cutoff=0;wdOpt.culling=SceneCulling::clockwise;
        const std::array<float,3> player{-1593.6666f,-363.2529f,-306.922f};
        for(const int height:{180,108}){
            auto rt=CreateVulkanRenderTexture(*host,*device,{240,height,RenderTextureFormat::rgba8},e);Check(bool(rt),e);
            const auto readback=[&](const RenderCamera& c,bool corrected){
                Check(device->setCamera(c,e),e);Check(device->setRenderTarget(rt.get(),e),e);
                Check(device->beginFrame({0,0,0,255},e),e);
                sk->Render({},skOpt);wd->Render({},wdOpt);cl->Render({},wdOpt);na->Render({},wdOpt);
                auto waterOpt=wdOpt;
                if(corrected)waterOpt.culling=EnvironmentLayerCulling("M02","1","water");
                wa->Render({},waterOpt);
                Check(device->endFrame(e),e);Check(device->present(e),e);
                Check(device->setRenderTarget(nullptr,e),e);
                return rt->CapturePixels().rgba;};
            unsigned totalsBefore=0,totalsAfter=0;
            for(const int pitch:{0,-14,-25,-34})for(int yaw=0;yaw<360;yaw+=30){
                if(pitch==0 && yaw!=0)continue;
                const float y=yaw*3.14159265358979f/180.f,p=pitch*3.14159265358979f/180.f;
                RenderCamera c;
                c.at={std::sin(y)*std::cos(p),std::sin(p),std::cos(y)*std::cos(p)};
                c.right={std::cos(y),0.f,-std::sin(y)};
                c.up={-std::sin(y)*std::sin(p),std::cos(p),-std::cos(y)*std::sin(p)};
                for(unsigned i=0;i<3;++i)c.eye[i]=player[i]-c.at[i]*450.f;
                c.eye[1]+=85.f;c.viewWindow={.5f,.5f*height/240.f};c.nearPlane=5;c.farPlane=44700;
                const auto old=readback(c,false),fixed=readback(c,true);
                unsigned blackBefore=0,blackAfter=0,filled=0,changed=0;
                for(std::size_t i=0;i<old.size();i+=4){
                    const bool wasBlack=!old[i]&&!old[i+1]&&!old[i+2];
                    const bool remainsBlack=!fixed[i]&&!fixed[i+1]&&!fixed[i+2];
                    blackBefore+=wasBlack;blackAfter+=remainsBlack;filled+=(wasBlack&&!remainsBlack);
                    changed+=(old[i]!=fixed[i]||old[i+1]!=fixed[i+1]||old[i+2]!=fixed[i+2]);
                }
                if(pitch==0)Check(changed==0,"normal M02 view changed");
                if(pitch==-14 && yaw==150)
                    Check(blackBefore>500 && blackAfter==0,"M02 cloud sea did not fill the known cliff gap");
                totalsBefore+=blackBefore;totalsAfter+=blackAfter;
                std::cout<<"height="<<height<<" yaw="<<yaw<<" pitch="<<pitch<<" before="<<blackBefore
                    <<" after="<<blackAfter<<" filled="<<filled<<" changed="<<changed<<"\n";
                if((pitch==-14 && (yaw==150 || yaw==240)) || (pitch==-25 && yaw==150) || pitch==0)for(const bool patched:{false,true}){
                    const auto& px=patched?fixed:old;
                    std::ofstream out(std::string(argv[4])+"-"+std::to_string(height)+"-"+std::to_string(yaw)+"-"+
                        std::to_string(-pitch)+(patched?"-after.rgba":"-before.rgba"),std::ios::binary);
                    out.write(reinterpret_cast<const char*>(px.data()),px.size());}
            }
            Check(totalsBefore>10000 && totalsAfter*1000<totalsBefore,
                "M02 culling rule did not eliminate substantial black valley coverage");
            std::cout<<"height="<<height<<" aggregateBefore="<<totalsBefore<<" aggregateAfter="<<totalsAfter<<"\n";
        }
        return 0;
    }
    Scene scene;scene.saturation={.5f,1.f,1.f};scene.brightness=0.f;
    scene.vertices={{{-.15f,-.15f,.2f},{0,0},{.125f,.25f},{1,1,1,1}},{{.15f,-.15f,.2f},{0,0},{.125f,.25f},{1,1,1,1}},{{0,.15f,.2f},{0,0},{.125f,.25f},{1,1,1,1}}};
    scene.draws.push_back({0,3,0,1,{.2f,.2f,.2f,1}});
    Texture diffuse;diffuse.width=diffuse.height=1;diffuse.rgba={255,0,0,255};diffuse.filter=TextureFilter::nearest;
    Texture light;light.width=4;light.height=2;light.rgba={128,128,128,255,255,255,255,255,255,255,255,20,255,255,255,128,
        64,64,64,255,64,64,64,255,64,64,64,255,64,64,64,255};light.filter=TextureFilter::nearest;light.address=TextureAddress::clamp;
    scene.textures.push_back(diffuse);scene.textures.push_back(light);auto renderer=CreateVulkanSceneRenderer();renderer->Build(scene);Check(renderer->stats().lightmap_draws==1,"lightmap material not recorded");
    RenderCamera camera;camera.nearPlane=.1f;camera.farPlane=1.f;camera.viewWindow={1,1};std::string error;Check(device->setCamera(camera,error),error);
    auto target=CreateVulkanRenderTexture(*host,*device,{64,64,RenderTextureFormat::rgba8},error);Check(bool(target),error);
    const auto render=[&](float uvOffset,float alpha=1.f,bool useAppearance=true,SceneCulling culling=SceneCulling::none,float vOffset=0.f){DrawAppearance appearance;appearance.visible=true;appearance.color={1,1,1,alpha};appearance.uv[1][4]=uvOffset;appearance.uv[1][5]=vOffset;
        Check(device->setRenderTarget(target.get(),error),error);Check(device->beginFrame({0,0,0,255},error),error);
        SceneRenderOptions options;options.culling=culling;
        if(useAppearance)renderer->Render(std::span<const DrawAppearance>(&appearance,1),options);else renderer->Render({},options);Check(device->endFrame(error),error);Check(device->present(error),error);Check(device->setRenderTarget(nullptr,error),error);
        auto pixels=target->CapturePixels();const auto i=(32u*64u+32u)*4u;return pixels.rgba[i];};
    const auto defaultColor=render(0,1.f,false);const auto first=render(0);const auto second=render(.25f);const auto clipped=render(.5f);const auto opaque=render(.75f);const auto blended=render(.25f,.5f);
    const auto bottom=render(0,1.f,true,SceneCulling::none,.5f);
    const auto clockwise=render(.25f,1.f,true,SceneCulling::clockwise);
    const auto counterclockwise=render(.25f,1.f,true,SceneCulling::counter_clockwise);
    Check(defaultColor>=60 && defaultColor<=68 && first>=60 && first<=68 && second>=123 && second<=132 && clipped==0 && opaque>=123 && opaque<=132 && blended>=60 && blended<=68 && bottom>=30 && bottom<=34 &&
        clockwise>=123 && clockwise<=132 && counterclockwise==0,"lightmap RGB/UV/scale mismatch: "+std::to_string(defaultColor)+","+std::to_string(first)+","+std::to_string(second)+","+std::to_string(clipped)+","+std::to_string(opaque)+","+std::to_string(blended)+","+std::to_string(bottom)+","+std::to_string(clockwise)+","+std::to_string(counterclockwise));
    // BSP and DFF keep independent cull conventions. Reverse this triangle to
    // represent a world-facing sector, then verify both one-sided states.
    Scene positive=scene;positive.bsp_source=std::make_shared<BspWorldSource>();
    const auto positiveSentinel=std::bit_cast<float>(0x7fffffffu);
    for(auto& component:positive.vertices[0].uv0)component=positiveSentinel;
    auto positiveRenderer=CreateVulkanSceneRenderer();positiveRenderer->Build(positive);
    Check(positiveRenderer->stats().positive_uv_triangles==1 && positiveRenderer->stats().mixed_positive_uv_triangles==1,
          "Q04C positive UV sentinel triangle counts");
    Check(std::bit_cast<std::uint32_t>(positive.vertices[0].uv0[0])==0x7fffffffu,"source UV modified");
    Scene invalid=positive;invalid.vertices[0].uv0[1]=std::bit_cast<float>(0x7f800000u);
    bool invalidRejected=false;try{auto reject=CreateVulkanSceneRenderer();reject->Build(invalid);}catch(const std::exception&){invalidRejected=true;}
    Check(invalidRejected,"mixed NaN/Inf UV must remain rejected");
    renderer->Build(positive);const auto positivePixel=render(0,1.f,false);
    Check(positivePixel>=60 && positivePixel<=68,"Q04C mixed UV fallback GPU pixel");
    for(auto& vertex:positive.vertices)
        for(auto& component:vertex.uv0)component=positiveSentinel;
    positiveRenderer->Build(positive);Check(positiveRenderer->stats().positive_uv_triangles==1 &&
        positiveRenderer->stats().mixed_positive_uv_triangles==0,"Q04C all-sentinel UV triangle count");

    // Original M07/11 includes both mixed triangles and fully marked triangles.
    Scene tomb=scene;tomb.bsp_source=std::make_shared<BspWorldSource>();
    for(auto& component:tomb.vertices[0].uv0)component=.5f;
    for(std::size_t corner=1;corner<tomb.vertices.size();++corner){
        const float marker=std::bit_cast<float>(corner==1?0xffff4343u:0xffffffe3u);
        for(auto& component:tomb.vertices[corner].uv0)component=marker;
    }
    renderer->Build(tomb);
    Check(render(0,1.f,false)==defaultColor && render(.25f)==second,
          "M07 diffuse marker fallback must preserve independent lightmap sampling");
    Check(std::bit_cast<std::uint32_t>(tomb.vertices[1].uv0[0])==0xffff4343u,
          "M07 original diffuse UV modified");
    tomb.vertices[2].uv0[1]=std::bit_cast<float>(0xffff4040u);
    bool unmatchedRejected=false;
    try {renderer->Build(tomb);} catch(const std::exception&) {unmatchedRejected=true;}
    Check(unmatchedRejected,"M07 mismatched marker pair must remain rejected");

    Scene worldScene=scene;worldScene.bsp_source=std::make_shared<BspWorldSource>();
    std::swap(worldScene.vertices[1],worldScene.vertices[2]);renderer->Build(worldScene);
    const auto cachedIdentity=render(0);
    const auto cachedRepeat=render(0);
    const auto animatedUv=render(.25f);
    const auto restoredIdentity=render(0);
    Check(cachedIdentity==cachedRepeat && cachedIdentity==restoredIdentity && animatedUv!=cachedIdentity,
          "BSP static cache must preserve animated UV and restore identity");
    const auto worldFront=render(.25f,1.f,true,SceneCulling::clockwise);
    const auto worldBack=render(.25f,1.f,true,SceneCulling::counter_clockwise);
    const auto worldNone=render(.25f,1.f,true,SceneCulling::none);
    Check(worldFront>=123 && worldFront<=132 && worldBack==0 && worldNone==worldFront,"BSP one-sided winding");
    // Two synchronous BSP draws with identical state must reuse state, while
    // retaining the same pixels and allowing the next range to start cleanly.
    auto repeatedWorld=worldScene;
    const auto originalVertices=repeatedWorld.vertices;
    repeatedWorld.vertices.insert(repeatedWorld.vertices.end(),originalVertices.begin(),originalVertices.end());
    auto duplicate=repeatedWorld.draws.front();duplicate.first=static_cast<std::uint32_t>(originalVertices.size());repeatedWorld.draws.push_back(duplicate);
    auto sectors=std::make_shared<BspWorldSource>();sectors->sectors.resize(1);sectors->sectors[0].drawCount=2;repeatedWorld.bsp_source=sectors;
    renderer->Build(repeatedWorld);raster.SetProfiling(true);
    Check(device->setRenderTarget(target.get(),error),error);Check(device->beginFrame({0,0,0,255},error),error);
    renderer->Render();const auto stateMetrics=raster.Metrics();
    // Adjacent compatible draws now merge on every VK port except when
    // duplicate geometry is deliberately disabled by the memory policy.
    if(pal4::LowMemoryMode())
        Check(stateMetrics.drawCalls==2 && stateMetrics.stateBindingsAvoided>=4,"synchronous BSP state bindings were not reused");
    else
        Check(stateMetrics.drawCalls==1,"compatible adjacent opaque BSP draws were not merged");
    Check(device->endFrame(error),error);Check(device->present(error),error);Check(device->setRenderTarget(nullptr,error),error);
    const auto stateImage=target->CapturePixels();const auto statePixel=(32u*64u+32u)*4u;
    Check(stateImage.rgba[statePixel]>=60 && stateImage.rgba[statePixel]<=68,"BSP cached state changed pixels");
    std::array<DrawAppearance,2> changed{};for(auto& a:changed){a.visible=true;a.color={1,1,1,1};}changed[1].uv[1][4]=.25f;
    Check(device->setRenderTarget(target.get(),error),error);Check(device->beginFrame({0,0,0,255},error),error);renderer->Render(changed);
    Check(raster.Metrics().drawCalls==2,"animated UV must retain distinct BSP draws");
    Check(device->endFrame(error),error);Check(device->present(error),error);Check(device->setRenderTarget(nullptr,error),error);
    raster.SetProfiling(false);
    renderer->Build(scene);
    // Original sky writes at the far plane without changing depth. Draw an
    // even farther normal triangle after it, then reverse with a near triangle.
    Scene skyScene=scene;skyScene.draws[0].lightmap=-1;for(float& c:skyScene.draws[0].color)c=1.f;skyScene.textures[0].rgba={255,0,0,255};
    Scene objectScene=skyScene;objectScene.textures[0].rgba={0,255,0,255};
    for(auto& v:objectScene.vertices)v.position[2]=.99996f;
    auto skyRenderer=CreateVulkanSceneRenderer();skyRenderer->Build(skyScene);
    auto objectRenderer=CreateVulkanSceneRenderer();objectRenderer->Build(objectScene);
    SceneRenderOptions skyOptions;skyOptions.sky=true;
    const auto skyFrame=[&](bool skyFirst){Check(device->setRenderTarget(target.get(),error),error);
        Check(device->beginFrame({0,0,0,255},error),error);
        if(skyFirst){skyRenderer->Render({},skyOptions);objectRenderer->Render();}
        else{objectRenderer->Render();skyRenderer->Render({},skyOptions);}
        Check(device->endFrame(error),error);Check(device->present(error),error);Check(device->setRenderTarget(nullptr,error),error);
        const auto image=target->CapturePixels();const auto c=(32u*64u+32u)*4u;
        Check(image.rgba[c]<3 && image.rgba[c+1]>250,"sky depth/write ordering differs");};
    skyFrame(true);
    for(auto& v:objectScene.vertices)v.position[2]=.5f;objectRenderer->Build(objectScene);skyFrame(false);
    // Seeing sky through an opaque wall is distinct from the late-sky black
    // fringe. Draw sky, submit a partially covered BSP leaf, then draw the
    // wall. The chapter's depth-safe world options must defer that leaf.
    Scene leafScene=skyScene;
    leafScene.bsp_source=std::make_shared<BspWorldSource>();
    leafScene.textures[0].alpha=true;leafScene.textures[0].rgba={0,255,0,128};
    auto leafRenderer=CreateVulkanSceneRenderer();leafRenderer->Build(leafScene);
    skyScene.textures[0].rgba={0,0,255,255};skyRenderer->Build(skyScene);
    objectScene.textures[0].rgba={255,0,0,255};
    const auto verifyOccluder=[&](bool defer,bool object,float depth,std::array<int,3> expected,bool queuedActor=false){
        for(auto& v:objectScene.vertices)v.position[2]=depth;
        objectRenderer->Build(objectScene);
        SceneRenderQueue queue;SceneRenderOptions leafOptions;
        leafOptions.alpha_cutoff=0;
        if(defer){leafOptions.alpha_queue=&queue;leafOptions.world_alpha_sort_eye=camera.eye;}
        Check(device->setRenderTarget(target.get(),error),error);
        Check(device->beginFrame({0,0,0,255},error),error);
        skyRenderer->Render({},skyOptions);
        leafRenderer->Render({},leafOptions);
        Check(queue.Empty()!=defer,"BSP leaf submission did not follow its requested queue");
        if(queuedActor){
            // Skin submissions carry squared distance. The BSP fallback
            // must use the same units for either side of a translucent edge.
            queue.Enqueue(depth*depth,[&]{objectRenderer->Render();});
        }else if(object)objectRenderer->Render();
        queue.Flush();
        Check(device->endFrame(error),error);Check(device->present(error),error);
        Check(device->setRenderTarget(nullptr,error),error);
        const auto bytes=target->CapturePixels().rgba;
        const auto i=(32u*64u+32u)*4u;
        for(unsigned c=0;c<3;++c)
            Check(std::abs(int(bytes[i+c])-expected[c])<=2,"Vulkan BSP leaf/opaque/sky blend differs");
    };
    verifyOccluder(false,true,.5f,{0,128,127}); // reproduce original faulty path
    verifyOccluder(true,true,.5f,{127,128,0}); // blend with wall, not sky
    verifyOccluder(true,true,.15f,{255,0,0}); // nearer wall fully hides leaf
    verifyOccluder(true,false,.5f,{0,128,127}); // actual sky still visible
    objectScene.textures[0].alpha=true;
    objectScene.textures[0].rgba={255,0,0,128};
    verifyOccluder(true,true,.15f,{128,64,63},true); // fur in front of BSP
    verifyOccluder(true,true,.35f,{64,128,63},true); // BSP in front of fur
    // Sorting, not insertion order, creates two reusable BSP runs. An
    // unrelated red draw between them must drain and invalidate all state.
    const auto deferredRuns=[&](bool observe){
        raster.SetProfiling(true);
        Check(device->setRenderTarget(target.get(),error),error);
        Check(device->beginFrame({0,0,0,255},error),error);
        SceneRenderQueue queue;
        SceneRenderOptions options;
        options.alpha_queue=&queue;
        std::vector<float> order;
        if(observe)options.submission_observer=[&](const SceneSubmission& event){
            if(event.stage==SceneSubmissionStage::drawn)order.push_back(event.squared_distance);
        };
        for(float distance:{1.f,5.f,2.f,4.f}){
            DrawAppearance leaf{true,{1,1,1,1}};
            leaf.sort_distance=distance;
            leafRenderer->Render(std::span<const DrawAppearance>(&leaf,1),options);
        }
        queue.Enqueue(3.f,[&]{order.push_back(3.f);objectRenderer->Render();});
        queue.Flush();
        Check(order==(observe?std::vector<float>{5,4,3,2,1}:std::vector<float>{3}),
              "deferred BSP observer or unrelated callback order changed");
        const auto metrics=raster.Metrics();
        Check(metrics.drawCalls==5,"deferred BSP run skipped or duplicated a draw");
        Check(device->endFrame(error),error);Check(device->present(error),error);
        Check(device->setRenderTarget(nullptr,error),error);
        raster.SetProfiling(false);
        return std::pair{target->CapturePixels().rgba,metrics.stateBindingsAvoided};
    };
    const auto serial=deferredRuns(true);
    const auto grouped=deferredRuns(false);
    Check(serial.first==grouped.first && grouped.second>=serial.second+6,
          "deferred BSP runs must preserve pixels and reuse bindings across adjacent draws");
    // Cutout atlas: a filtered fringe contributes exactly once, but does not
    // punch a hole in a later draw. Solid coverage still blocks that draw.
    objectScene.textures[0].rgba={255,0,0,255};
    leafScene.textures[0].width=2;
    leafScene.textures[0].rgba={0,255,0,64,0,255,0,0};
    leafRenderer->Build(leafScene);
    verifyOccluder(false,false,.5f,{0,64,191});
    verifyOccluder(false,true,.5f,{255,0,0});
    leafScene.textures[0].rgba.Edit()[3]=128;
    leafRenderer->Build(leafScene);
    verifyOccluder(false,true,.5f,{0,128,127});
    // Restore fixtures consumed by the subsequent fog contract.
    skyScene.textures[0].rgba={255,0,0,255};skyRenderer->Build(skyScene);
    // D3D9 table fog uses perspective W, or normalized Z for parallel.
    const auto fogFrame=[&](RenderFogMode mode,bool parallel){
        RenderCamera fogCamera=camera;fogCamera.projection=parallel?RenderProjection::parallel:RenderProjection::perspective;
        Check(device->setCamera(fogCamera,error),error);
        Check(device->setRenderTarget(target.get(),error),error);Check(device->beginFrame({0,0,0,255},error),error);
        RenderFogRuntimeState fog;fog.enabled=true;fog.mode=mode;fog.color={32,64,128,255};
        const auto bits=[](float value){return std::bit_cast<std::uint32_t>(value);};
        fog.parameters={bits(parallel?0.f:.1f),bits(parallel?2.f/9.f:.3f),bits(3.4657359f),bits(.5f)};
        if(mode==RenderFogMode::exponential_squared)fog.parameters[2]=bits(4.162773f);
        Check(device->setSceneFogState(fog,error),error);skyRenderer->Render();
        fog.enabled=false;Check(device->setSceneFogState(fog,error),error);
        Check(device->endFrame(error),error);Check(device->present(error),error);Check(device->setRenderTarget(nullptr,error),error);
        const auto image=target->CapturePixels();const auto c=(32u*64u+32u)*4u;
        Check(image.rgba[c]>=141 && image.rgba[c]<=146 && image.rgba[c+1]>=30 && image.rgba[c+1]<=34 &&
            image.rgba[c+2]>=62 && image.rgba[c+2]<=66 && image.rgba[c+3]==255,"Vulkan fog factor or color differs");
    };
    fogFrame(RenderFogMode::linear,false);fogFrame(RenderFogMode::linear,true);
    fogFrame(RenderFogMode::constant,false);fogFrame(RenderFogMode::exponential,false);fogFrame(RenderFogMode::exponential_squared,false);
    // M05/1 original fog record: ARGB FFC9FFE7, linear start 1461/end 11066.
    Scene m05FogScene=skyScene;for(auto& v:m05FogScene.vertices){v.position[0]*=10000.f;v.position[1]*=10000.f;v.position[2]=6263.5f;}
    auto m05FogRenderer=CreateVulkanSceneRenderer();m05FogRenderer->Build(m05FogScene);
    RenderCamera m05Camera;m05Camera.nearPlane=1.f;m05Camera.farPlane=20000.f;m05Camera.viewWindow={1,1};
    Check(device->setCamera(m05Camera,error),error);Check(device->setRenderTarget(target.get(),error),error);
    Check(device->beginFrame({0,0,0,255},error),error);RenderFogRuntimeState m05Fog;
    m05Fog.enabled=true;m05Fog.mode=RenderFogMode::linear;m05Fog.color={201,255,231,255};
    m05Fog.parameters={std::bit_cast<std::uint32_t>(1461.f),std::bit_cast<std::uint32_t>(11066.f),std::bit_cast<std::uint32_t>(.001f),0};
    Check(device->setSceneFogState(m05Fog,error),error);m05FogRenderer->Render();m05Fog.enabled=false;Check(device->setSceneFogState(m05Fog,error),error);
    Check(device->endFrame(error),error);Check(device->present(error),error);Check(device->setRenderTarget(nullptr,error),error);
    const auto m05Image=target->CapturePixels();const auto m05Center=(32u*64u+32u)*4u;
    Check(m05Image.rgba[m05Center]>=226 && m05Image.rgba[m05Center]<=230 &&
          m05Image.rgba[m05Center+1]>=125 && m05Image.rgba[m05Center+1]<=130 &&
          m05Image.rgba[m05Center+2]>=113 && m05Image.rgba[m05Center+2]<=118,"M05/1 original fog pixel differs");
    Check(device->setCamera(camera,error),error);
    // Parameters recovered from the real CombatWorld/M01 ltMap material.
    scene.saturation={.87f,.95f,1.f};scene.brightness=.04f;
    scene.textures[0].rgba={96,144,192,255};renderer->Build(scene);
    DrawAppearance m01;m01.visible=true;m01.color={150.f/255.f,150.f/255.f,150.f/255.f,1.f};
    Check(device->setRenderTarget(target.get(),error),error);Check(device->beginFrame({0,0,0,255},error),error);
    renderer->Render(std::span<const DrawAppearance>(&m01,1));Check(device->endFrame(error),error);Check(device->present(error),error);Check(device->setRenderTarget(nullptr,error),error);
    const auto reference=target->CapturePixels();const auto center=(32u*64u+32u)*4u;
    Check(reference.rgba[center]>=24 && reference.rgba[center]<=28 && reference.rgba[center+1]>=40 && reference.rgba[center+1]<=44 &&
          reference.rgba[center+2]>=57 && reference.rgba[center+2]<=61 && reference.rgba[center+3]==255,
          "M01 ltMap brightness/saturation/material color differs");
    // The same lightmapped surface may enter and leave linear fog inside
    // one frame. Its view-space depth is .2. Changing fog parameters must
    // not require a different pipeline or turn off the second sampler.
    const auto mappedFog=[&](float end,bool clear){
        Check(device->setRenderTarget(target.get(),error),error);Check(device->beginFrame({0,0,0,255},error),error);
        RenderFogRuntimeState fog;fog.enabled=true;fog.mode=RenderFogMode::linear;fog.color={32,64,128,255};
        fog.parameters={0,std::bit_cast<std::uint32_t>(end),0,0};
        Check(device->setSceneFogState(fog,error),error);
        renderer->Render(std::span<const DrawAppearance>(&m01,1));
        fog.enabled=false;Check(device->setSceneFogState(fog,error),error);
        if(clear)renderer->Render(std::span<const DrawAppearance>(&m01,1));
        Check(device->endFrame(error),error);Check(device->present(error),error);
        Check(device->setRenderTarget(nullptr,error),error);
        const auto image=target->CapturePixels();
        const float factor=clear?1.f:1.f-.2f/end;
        for(unsigned i=0;i<3;++i){
            const auto expected=reference.rgba[center+i]*factor+fog.color[i]*(1.f-factor);
            Check(std::abs(image.rgba[center+i]-expected)<1.5f,"linear fog lost lightmap, range or draw-time enable");
        }
        Check(image.rgba[center+3]==255,"linear fog changed opaque alpha");
    };
    mappedFog(.4f,false);mappedFog(.8f,false);mappedFog(.4f,true);
    m01.uv[1][4]=.75f;
    Check(device->setRenderTarget(target.get(),error),error);Check(device->beginFrame({0,0,0,255},error),error);
    renderer->Render(std::span<const DrawAppearance>(&m01,1));Check(device->endFrame(error),error);Check(device->present(error),error);Check(device->setRenderTarget(nullptr,error),error);
    const auto alphaReference=target->CapturePixels();
    Check(alphaReference.rgba[center]>=49 && alphaReference.rgba[center]<=53 &&
          alphaReference.rgba[center+1]>=82 && alphaReference.rgba[center+1]<=86 &&
          alphaReference.rgba[center+2]>=115 && alphaReference.rgba[center+2]<=120 &&
          alphaReference.rgba[center+3]>=131 && alphaReference.rgba[center+3]<=135,
          "M01 ltMap brightness/lightmap alpha differs");
    std::cout<<"Vulkan scene lightmap GPU UV, saturation, alpha test, blending and culling passed\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
