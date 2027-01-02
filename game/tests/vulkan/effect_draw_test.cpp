#include "gpu_test_readback.h"
#include "../../render/vulkan/sdl_vulkan_host.h"
#include "../../render/vulkan/vulkan_backend.h"
#include "../../render/vulkan/particle_instance_policy.h"

#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace pal4::portable;
using namespace pal4::vulkan;

namespace {
void Check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

std::array<Vertex, 3> Triangle(float x, float y, float z) {
    return {{{{x-.32f,y-.20f,z},{.5f,.5f},{0,0},{1,1,1,1}},
             {{x+.32f,y-.20f,z},{.5f,.5f},{0,0},{1,1,1,1}},
             {{x,y+.35f,z},{.5f,.5f},{0,0},{1,1,1,1}}}};
}
}

int main(int argc, char** argv) try {
    Check(!AllowParticleInstances(true,"HBP-AL00","Maleoon 910") &&
          !AllowParticleInstances(true,"HUAWEI HBP-AL00","Maleoon 910") &&
          !AllowParticleInstances(true,"ALN-AL00","Maleoon 910") &&
          !AllowParticleInstances(true,"HUAWEI ALN-AL00","Maleoon 910") &&
          AllowParticleInstances(true,"ALN-AL00","Maleoon 920") &&
          AllowParticleInstances(true,"ALN-AL00A","Maleoon 910") &&
          AllowParticleInstances(false,"ALN-AL00","Maleoon 910") &&
          AllowParticleInstances(true,"HBP-AL00","maleoon 910") &&
          AllowParticleInstances(true,"HBP-AL00","Maleoon 910 Plus") &&
          AllowParticleInstances(true,"other","Maleoon 910") &&
          AllowParticleInstances(true,"HBP-AL00","other") &&
          AllowParticleInstances(false,"HBP-AL00","Maleoon 910") &&
          AllowParticleInstances(true,"", "Maleoon 910"),
          "particle instance device policy is too broad");
    Check(argc == 3, "usage: pal4-vulkan-effect-draw-test VERT_SPV FRAG_SPV");
    SDL_SetMainReady();
    Check(SDL_Init(SDL_INIT_VIDEO) == 0, SDL_GetError());
    struct SdlScope { ~SdlScope() { SDL_Quit(); } } sdl;
    const std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
        SDL_CreateWindow("PAL4 effect Vulkan readback", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
                         320, 240, SDL_WINDOW_VULKAN | SDL_WINDOW_HIDDEN), SDL_DestroyWindow);
    Check(bool(window), SDL_GetError());
    auto host = CreateSdlHost(window.get());
    auto backend = CreateVulkanBackend(*host, argv[1], argv[2]);
    auto& device = backend->device();
    auto effect = backend->createEffect();
    Texture red{1,1,{255,0,0,128},true,TextureFilter::nearest,TextureAddress::clamp};
    RenderCamera camera;
    camera.projection = RenderProjection::parallel;
    camera.viewWindow = {1,1};
    camera.nearPlane = 1.f;
    camera.farPlane = 10.f;
    std::string error;
    Check(device.setCamera(camera, error), error);

    const Draw textured{0,3,0,-1,{1,1,1,1}};
    const Draw opaque{0,3,-1,-1,{0,1,0,1}};
    constexpr std::array<float,16> identity{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    EffectRenderState depthWrite;
    depthWrite.depth_write = true;
    depthWrite.blend = false;
    EffectRenderState alpha;
    GpuTestReadback readback(*host);
    readback.Allocate();
    const auto render = [&](bool moved) {
        if (!device.beginFrame({0,0,255,255}, error)) throw std::runtime_error(error);
        if (!moved) {
            effect->Build(std::span<const Texture>(&red, 1));
            bool rejected = false;
            try { effect->Build(std::span<const Texture>(&red, 1)); }
            catch (const std::logic_error&) { rejected = true; }
            Check(rejected, "effect rebuild during an active frame was not rejected");
        }
        const auto draw = [&](const auto& vertices, const Draw& command, const EffectRenderState& state) {
            Check(effect->Render(vertices, std::span<const Draw>(&command,1), identity, state) == 1,
                  "one Vulkan effect triangle was not submitted");
        };
        draw(Triangle(.5f,0,2), opaque, depthWrite);
        draw(Triangle(-.5f,moved?.6f:0.f,4), textured, alpha);
        auto overlay = alpha;
        overlay.depth_test = !moved;
        draw(Triangle(.5f,0,4), textured, overlay);
        // The default camera mirrors X, so Triangle is clockwise on screen.
        // A non-black backdrop distinguishes additive from ordinary alpha.
        auto glow = alpha;
        glow.destination = EffectBlendFactor::one;
        glow.cull = moved ? EffectCullMode::clockwise : EffectCullMode::counter_clockwise;
        auto face = Triangle(0,-.6f,4);
        if (moved) std::swap(face[0], face[1]);
        draw(face, textured, glow);
        std::swap(face[0], face[1]);
        draw(face, opaque, glow);
        if (!device.endFrame(error)) throw std::runtime_error(error);
        readback.Record();
        if (!device.present(error)) throw std::runtime_error(error);
        host->WaitIdle();
        return readback.ReadRgb();
    };
    const auto first = render(false);
    const auto second = render(true);
    const auto extent = host->extent();
    const auto rgb = [&](const auto& pixels, unsigned x, unsigned y) {
        const auto* p = pixels.data() + (std::size_t(y) * extent.width + x) * 3;
        return std::array<int,3>{p[0],p[1],p[2]};
    };
    const auto negativeX = extent.width * 3 / 4, positiveX = extent.width / 4;
    const auto yCenter = extent.height / 2, yMoved = extent.height / 5;
    const bool srgb = host->format() == VK_FORMAT_B8G8R8A8_SRGB || host->format() == VK_FORMAT_R8G8B8A8_SRGB;
    const int half = srgb ? 188 : 128;
    const auto mix = [&](std::array<int,3> pixel, unsigned backdrop) {
        return std::abs(pixel[0]-half)<7 && std::abs(pixel[backdrop]-half)<7 && pixel[3-backdrop]<5;
    };
    Check(mix(rgb(first,negativeX,yCenter),2), "textured half-alpha effect did not blend over blue");
    Check(rgb(first,positiveX,yCenter) == std::array<int,3>{0,255,0}, "occluded effect did not respect written depth");
    Check(rgb(second,negativeX,yCenter) == std::array<int,3>{0,0,255} &&
          mix(rgb(second,negativeX,yMoved),2), "updated effect vertices did not move the triangle");
    Check(mix(rgb(second,positiveX,yCenter),1), "effect with depth test disabled did not blend over green");
    for (const auto* frame : {&first, &second}) {
        const auto glow = rgb(*frame, extent.width/2, extent.height*4/5);
        Check(std::abs(glow[0]-half)<7 && glow[1]<5 && glow[2]>250,
              "wrong effect winding or additive glow over blue");
    }
    Check(effect->SupportsParticleInstances(),"VK PTank instancing unavailable");
    Texture atlas{2,2,{255,100,0,255, 0,200,100,255, 40,0,255,255, 255,255,255,255},
                  true,TextureFilter::nearest,TextureAddress::clamp};
    effect->Build(std::span<const Texture>(&atlas,1));
    std::array<ParticleInstance,4> sprites{{
        // Invisible in the usual alpha modes, but still occludes in the
        // depth-writing control and contributes with a ONE source factor.
        {{-.20f,.06f,2},{.19f,0,0},{0,.19f,0},{0,0,1,1},{255,255,255,0}},
        {{-.28f,.07f,3},{.42f,0,0},{0,.35f,0},{0,0,1,1},{255,255,255,255}},
        {{.11f,.20f,3},{.3f,.07f,0},{-.07f,.3f,0},{1,0,0,1},{255,100,50,128}},
        {{.27f,-.22f,3},{.36f,0,0},{0,.36f,0},{0,1,1,0},{70,255,190,181}}
    }};
    const auto particles=[&](bool instanced,EffectRenderState state){
        Check(device.beginFrame({0,0,0,255},error),error);
        if(instanced){
            Check(effect->RenderParticles({},state)==0,"empty PTank emitted geometry");
            Check(effect->RenderParticles(sprites,state)==2*sprites.size(),"PTank triangle count");
        }else{
            std::vector<Vertex> vertices;
            for(const auto& q:sprites)for(unsigned k:{0u,1u,2u,2u,1u,3u}){
                Vertex v{};
                for(unsigned i=0;i<3;++i)v.position[i]=q.center[i]+((k&1)?q.halfRight[i]:-q.halfRight[i])
                    +((k&2)?q.halfUp[i]:-q.halfUp[i]);
                v.uv0[0]=q.uv[(k&1)?2:0];v.uv0[1]=q.uv[(k&2)?1:3];
                for(unsigned i=0;i<4;++i)v.color[i]=q.color[i]/255.f;
                vertices.push_back(v);
            }
            const Draw batch{0,6*sprites.size(),0,-1,{1,1,1,1}};
            Check(effect->Render(vertices,std::span(&batch,1),identity,state)==2*sprites.size(),"reference triangle count");
        }
        Check(device.endFrame(error),error);
        readback.Record();
        Check(device.present(error),error);host->WaitIdle();
        return readback.ReadRgb();
    };
    auto additive=alpha;additive.destination=EffectBlendFactor::one;
    auto occluding=alpha;occluding.depth_write=true;
    auto unweighted=additive;unweighted.source=EffectBlendFactor::one;
    for(auto state:{alpha,additive,occluding,unweighted}){
        const auto reference=particles(false,state),gpu=particles(true,state);
        Check(!reference.empty() && reference.size()==gpu.size(),"invalid PTank capture");
        std::size_t visible{},mismatch{};
        for(std::size_t i=0;i<gpu.size();++i){
            visible+=reference[i]>0;
            mismatch+=std::abs(int(reference[i])-int(gpu[i]))>1;
        }
        std::cout<<"PTank visible channels="<<visible<<" mismatches (>1)="<<mismatch<<'\n';
        Check(visible>1000 && mismatch==0,"instanced sprites diverged from CPU quads");
    }
    std::cout << "Vulkan effect readback passed for dynamic geometry, texture, blend, and depth\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
