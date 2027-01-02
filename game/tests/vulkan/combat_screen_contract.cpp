#include "../../render/vulkan/sdl_vulkan_host.h"
#include "../../render/vulkan/atomic_raster.h"
#include "gpu_test_readback.h"
#include "core/resources/package.h"
#include <filesystem>
#include <fstream>
#include "../../render/vulkan/vulkan_backend.h"
#include "../../render/vulkan/vulkan_combat_screen_catalog.h"
#include "../../render/vulkan/vulkan_combat_graphics.h"
#include "core/combat/combat_camera_provider.h"
#include "core/combat/system_owner.h"
#include "core/combat/combat_actor_manager_identity.h"
#include "core/effects/effect_playback.h"
#include <array>
#include <iostream>
#include <stdexcept>
using namespace pal4::portable;
using namespace pal4::vulkan;
namespace {
void Check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
struct Random final:ParticleRandom{unsigned Time()override{return 1;}void Seed(unsigned)override{}int Next15()override{return 0;}};
}
int main(int argc,char** argv)try{
    Check(argc==5,"usage: combat-screen-contract VERT_SPV FRAG_SPV OLDTV_SPV GAME_DATA");
    SDL_SetMainReady();Check(SDL_Init(SDL_INIT_VIDEO)==0,SDL_GetError());
    struct Scope{~Scope(){SDL_Quit();}} scope;
    const std::unique_ptr<SDL_Window,decltype(&SDL_DestroyWindow)> window(SDL_CreateWindow("Vulkan combat screen",SDL_WINDOWPOS_UNDEFINED,SDL_WINDOWPOS_UNDEFINED,320,240,SDL_WINDOW_VULKAN|SDL_WINDOW_HIDDEN),SDL_DestroyWindow);
    Check(bool(window),SDL_GetError());auto host=CreateSdlHost(window.get());auto backend=CreateVulkanBackend(*host,argv[1],argv[2]);
    std::string error;
    {
        auto& device=backend->device();const auto mainExtent=host->extent();
        auto target=backend->createRenderTexture({73,41,RenderTextureFormat::rgba8},error);
        Check(bool(target),"create aspect test target");
        Check(device.setRenderTarget(target.get(),error),"select aspect test target");
        Check(device.info().width==73 && device.info().height==41,"offscreen target dimensions before frame");
        Check(device.beginFrame({0,0,0,255},error) && device.endFrame(error) && device.present(error),"aspect test offscreen frame");
        Check(device.setRenderTarget(nullptr,error),"restore main target");
        Check(device.info().width==int(mainExtent.width) && device.info().height==int(mainExtent.height),
              "main target dimensions after offscreen frame");
    }
    Check(backend->device().setCamera(RenderCamera{},error),error.c_str());
    ChapterCombatSystemOwner system;EffectTextures textures([](auto)->std::optional<std::vector<std::uint8_t>>{return {};});
    Random random;ParticleCounts particles;EffectObjectCounts objects;
    EffectPlayback effects([](auto)->EffectPlan{throw std::logic_error("unexpected effect load");},textures,random,particles,objects);
    CombatActorManagerIdentity manager(system,effects);const auto baseline=system.Memory().AllocationCount();
    Check(std::filesystem::equivalent(std::filesystem::path(argv[1]).parent_path()/"combat_oldtv.frag.spv",argv[3]),"OldTV shader must accompany vertex shader");
    auto graphics=CreateVulkanCombatGraphicsServices(*host,*backend,argv[4]);
    GameCameraSystem cameras;CombatCameraProvider camera(cameras);
    auto missingRootGraphics=CreateVulkanCombatGraphicsServices(*host,*backend);
    auto missingRootMatfx=missingRootGraphics->CreateMatFx(camera,system.Memory(),system.Token());
    CombatMatFxSession missingRootSession(*missingRootMatfx);
    for(int attempt=0;attempt<2;++attempt){bool rejected{};try{(void)missingRootSession.Initialize(system.Token());}catch(const std::logic_error&){rejected=true;}
        Check(rejected && !missingRootSession.Ready(),"MatFX without game data did not reject and clean up");}
    {
        auto first=AcquireVulkanMatFxShaders(*backend);auto second=AcquireVulkanMatFxShaders(*backend);
        Check(first && first.get()==second.get() && first.use_count()>=3,"MatFX did not lease the actual shared scene raster");
        second.reset();Check(first.use_count()>=2,"MatFX shader lease retired while borrowed");
    }
    auto matfx=graphics->CreateMatFx(camera,system.Memory(),system.Token());
    const auto beforeMatfx=system.Memory().ReadDword(system.Token()+68u);
    bool cameraRejected{},writeRejected{};
    try{(void)matfx->SetupCombatCamera(system.Token());}catch(const std::logic_error&){cameraRejected=true;}
    try{matfx->WriteWord(system.Token()+68u,0u);}catch(const std::logic_error&){writeRejected=true;}
    Check(cameraRejected && writeRejected && system.Memory().ReadDword(system.Token()+68u)==beforeMatfx,
        "unready MatFX modified the real camera or owner");
    CombatMatFxSession matfxSession(*matfx);
    for(int attempt=0;attempt<2;++attempt){
        system.Memory().WriteDword(system.Token()+68u,0x12345678u);
        (void)matfxSession.Initialize(system.Token());
        Check(matfxSession.Ready() && matfx->EffectReady() && matfxSession.Owner()==system.Token() &&
              system.Memory().ReadDword(system.Token()+68u)==0 && camera.Current()==CombatCameraProvider::kCameraToken,
              "original ltMap cold session did not initialize camera and owner");
        matfxSession.Reset();Check(!matfxSession.Ready() && !matfx->EffectReady(),"ltMap lease did not retire");
    }
    auto catalogOwner=graphics->CreateScreenCatalog(system,manager);
    auto* actual=dynamic_cast<VulkanCombatScreenCatalog*>(catalogOwner.get());Check(actual!=nullptr,"Vulkan provider returned foreign catalog");
    // Installed FX fallback must not relax explicit configuration or leave
    // the catalog partially configured when a profile is rejected.
    const std::array<std::uint8_t,519> unknown{};
    bool profileRejected=false;
    try{actual->ConfigureOldTv(unknown,argv[1],argv[3]);}
    catch(const std::invalid_argument&){profileRejected=true;}
    Check(profileRejected,"unexpected explicit OldTV profile accepted");
    auto& catalog=*catalogOwner;catalog.Initialize();
    Check(catalog.Initialized() && catalog.HandlerCount()==15,"catalog initialization");
    constexpr std::array<std::uint32_t,15> vtables{0x842540u,0x842500u,0x8424c0u,0x842480u,0x842440u,0x8423c0u,0x842380u,0x842340u,0x842300u,0x8422c0u,0x842280u,0x842240u,0x842200u,0x8421c0u,0x842180u};
    for(std::uint32_t key=1;key<=15;++key)Check(system.Memory().ReadDword(catalog.HandlerToken(key))==vtables[key-1],"handler image");
    const auto pixels=actual->CapturePixels();Check(!pixels.rgba.empty(),"empty capture");
    for(std::size_t i=0;i<pixels.rgba.size();i+=4)Check(pixels.rgba[i]==0 && pixels.rgba[i+1]==0 && pixels.rgba[i+2]==0 && pixels.rgba[i+3]==255,"GPU capture clear differs");
    Check(backend->device().beginFrame({22,44,66,255},error),error.c_str());
    AtomicRaster triangleRaster(*host,backend->device(),argv[1],argv[2]);triangleRaster.Begin();
    AtomicMesh triangle;triangle.vertices={{{-.7f,-.7f,.2f},{0,0},{1,0,0,1}},
        {{.7f,-.7f,.2f},{0,0},{1,0,0,1}},{{0,.7f,.2f},{0,0},{1,0,0,1}}};
    triangle.indices={0,1,2};triangle.batches.push_back({0,3,{1,1,1,1},nullptr});
    const std::array<float,16> identity{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};triangleRaster.Draw(triangle,identity);
    actual->CaptureCurrentFrame();
    bool duplicateRejected{};try{actual->CaptureCurrentFrame();}catch(const std::logic_error&){duplicateRejected=true;}
    Check(duplicateRejected,"duplicate capture during one frame must fail");
    Check(backend->device().endFrame(error),error.c_str());Check(backend->device().present(error),error.c_str());
    const auto captured=actual->CapturePixels();const auto center=(std::size_t(captured.options.height/2)*captured.options.width+captured.options.width/2)*4;
    Check(captured.rgba[center]>250 && captured.rgba[center+1]<3 && captured.rgba[center+2]<3 && captured.rgba[center+3]==255 &&
          captured.rgba[0]>=21 && captured.rgba[0]<=23 && captured.rgba[1]>=43 && captured.rgba[1]<=45 &&
          captured.rgba[2]>=65 && captured.rgba[2]<=67,"scene capture GPU color mismatch");
    bool rejected{};try{catalog.HandleScript(2);}catch(const std::logic_error&){rejected=true;}Check(rejected,"unbound shader activation must fail");
    catalog.HandleScript(12);
    const auto handler=catalog.HandlerToken(12);Check(system.Memory().ReadByte(handler+4)==1 && system.Memory().ReadByte(handler+5)==1,"OldTV handler activation");
    GpuTestReadback effectReadback(*host);effectReadback.Allocate();
    Check(backend->device().beginFrame({22,44,66,255},error),error.c_str());triangleRaster.Begin();triangleRaster.Draw(triangle,identity);
    Check(catalog.HasActiveEffect(),"OldTV active state not published");catalog.CompositeActiveEffect();
    Check(backend->device().endFrame(error),error.c_str());effectReadback.Record();Check(backend->device().present(error),error.c_str());host->WaitIdle();
    const auto effect=effectReadback.ReadRgb();const auto extent=host->extent();const auto pixel=(std::size_t(extent.height/2)*extent.width+extent.width/2)*3;
    Check(effect[pixel]>=113 && effect[pixel]<=117 && effect[pixel+1]>=84 && effect[pixel+1]<=89 && effect[pixel+2]>=41 && effect[pixel+2]<=45,"OldTV original red pixel conversion differs");
    catalog.Close();Check(!catalog.Initialized() && catalog.HandlerCount()==0 && system.Memory().AllocationCount()==baseline,"catalog cleanup");
    rejected=false;try{(void)actual->CapturePixels();}catch(const std::logic_error&){rejected=true;}Check(rejected,"capture retained after close");
    manager.Close();std::cout<<"Vulkan combat catalog GPU scene capture and teardown passed\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
