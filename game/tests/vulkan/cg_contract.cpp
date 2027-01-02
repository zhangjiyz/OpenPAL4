#include "../../render/vulkan/vulkan_cg.h"
#include "../../render/vulkan/oldtv_profile.h"
#include "../../render/vulkan/sdl_vulkan_host.h"
#include "../../render/vulkan/vulkan_backend.h"
#include "../../render/vulkan/vulkan_render_device.h"
#include "gpu_test_readback.h"
#include "core/effects/render_backend.h"
#include "core/resources/game_path.h"
#include "core/resources/package.h"
#include <SDL.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace pal4::vulkan;
namespace {void Check(bool value,const char* message){if(!value)throw std::runtime_error(message);}}
int main(int argc,char** argv)try{
    Check(argc==5,"usage: chapter-cg-contract VERT_SPV FRAG_SPV OLDTV_SPV GAME_DATA");
    // A same-size edit and a CRLF -> LF conversion both need the bundled
    // profile. A missing/empty file is still a resource error.
    std::ifstream stream(pal4::portable::ResolveOriginalPath(std::filesystem::path(argv[4])/"2d.cpk"),std::ios::binary);
    auto variant=pal4::portable::PackageReader(stream).Read("ScreenEffect\\OldTVScreen\\OldTV.fx");
    Check(!variant.empty(),"missing OldTV test data");
    variant.back()^=1;
    CheckOldTvSource(variant,OldTvSource::installedArchive);
    variant.back()^=1;
    std::erase(variant,'\r');
    CheckOldTvSource(variant,OldTvSource::installedArchive);
    bool emptyRejected=false;
    try{CheckOldTvSource({},OldTvSource::installedArchive);}
    catch(const std::invalid_argument&){emptyRejected=true;}
    Check(emptyRejected,"empty OldTV resource accepted");
    SDL_SetMainReady();Check(SDL_Init(SDL_INIT_VIDEO)==0,SDL_GetError());struct Quit{~Quit(){SDL_Quit();}}quit;
    const std::unique_ptr<SDL_Window,decltype(&SDL_DestroyWindow)> window(SDL_CreateWindow("Scene CG contract",SDL_WINDOWPOS_UNDEFINED,SDL_WINDOWPOS_UNDEFINED,320,240,SDL_WINDOW_VULKAN|SDL_WINDOW_HIDDEN),SDL_DestroyWindow);
    Check(bool(window),SDL_GetError());auto host=CreateSdlHost(window.get());auto backend=CreateVulkanBackend(*host,argv[1],argv[2]);auto& device=backend->device();
    auto cg=CreateVulkanChapterCg(*host,*backend,[root=std::filesystem::path(argv[4])]{return root;},argv[1],argv[3]);
    cg->Play(11);Check(cg->Active(),"Scene CG not active");GpuTestReadback capture(*host);capture.Allocate();std::string error;
    if(!device.beginFrame({255,0,0,255},error))throw std::runtime_error(error);cg->Render();
    unsigned secondDone=0;SplitFrameForSceneCapture(device,[]{},[&]{++secondDone;});
    if(!device.endFrame(error))throw std::runtime_error(error);capture.Record();if(!device.present(error))throw std::runtime_error(error);host->WaitIdle();
    const auto pixels=capture.ReadRgb();const auto extent=host->extent();const auto pixel=(std::size_t(extent.height/2)*extent.width+extent.width/2)*3;
    Check(secondDone==1,"post-CG scene capture completion missing");
    Check(pixels[pixel]>=113 && pixels[pixel]<=117 && pixels[pixel+1]>=84 && pixels[pixel+1]<=89 && pixels[pixel+2]>=41 && pixels[pixel+2]<=45,"Scene CG OldTV pixel differs");
    cg->Stop();Check(!cg->Active(),"Scene CG stop failed");
    // Original CN22 invokes Invert and stops it three times, reacquiring
    // fresh capture resources each time rather than replaying OldTV.
    for(unsigned channel=0;channel<3;++channel){
        cg->Play(1);Check(cg->Active(),"Scene Invert not active");
        std::array<std::uint8_t,4> clear{0,0,0,255};clear[channel]=255;
        if(!device.beginFrame({clear[0],clear[1],clear[2],clear[3]},error))throw std::runtime_error(error);
        cg->Render();
        if(!device.endFrame(error))throw std::runtime_error(error);
        capture.Record();
        if(!device.present(error))throw std::runtime_error(error);
        host->WaitIdle();
        const auto inverted=capture.ReadRgb();
        for(unsigned rgb=0;rgb<3;++rgb)
            Check(rgb==channel?inverted[pixel+rgb]<=1:inverted[pixel+rgb]>=254,"Scene Invert pixel differs");
        cg->Stop();Check(!cg->Active(),"Scene Invert stop failed");
    }
    // A hard black/white edge must spread over the original normalized-UV
    // Poisson radius; uniform-color testing alone cannot detect a no-op shader.
    cg->Play(9); Check(cg->Active(),"Scene Blur not active");
    if(!device.beginFrame({0,0,0,255},error))throw std::runtime_error(error);
    VkClearAttachment white{}; white.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;
    white.colorAttachment=0; white.clearValue.color={{1.f,1.f,1.f,1.f}};
    VkClearRect right{}; right.rect.offset={static_cast<int32_t>(extent.width/2),0};
    right.rect.extent={extent.width-extent.width/2,extent.height}; right.layerCount=1;
    vkCmdClearAttachments(host->commandBuffer(),1,&white,1,&right);
    cg->Render();
    if(!device.endFrame(error))throw std::runtime_error(error);
    capture.Record(); if(!device.present(error))throw std::runtime_error(error); host->WaitIdle();
    const auto blurred=capture.ReadRgb();
    Check(blurred[pixel]>20 && blurred[pixel]<235,"Scene Blur did not soften edge");
    const auto left=(std::size_t(extent.height/2)*extent.width+extent.width/4)*3;
    const auto farRight=(std::size_t(extent.height/2)*extent.width+3*extent.width/4)*3;
    Check(blurred[left]<2 && blurred[farRight]>253,"Scene Blur changed uniform regions");
    cg->Stop();
    cg->Reset();cg.reset();
    std::cout<<"original Scene OldTV, Invert, and Blur GPU passes passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
