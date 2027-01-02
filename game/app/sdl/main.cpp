#include "ui/game/dialog.h"
#include "ui/game/save_warning.h"
#include "core/effects/frame_deferred.h"
#include "launch_options.h"
#include "async_player_log.h"
#include "background_session.h"
#include "manual_save_request.h"
#include "pointer_viewport.h"
#ifdef PAL4_VULKAN_MATERIAL_STUDY
#include "material_review.h"
#endif
#ifdef _WIN32
#include "landscape_review.h"
#endif
#include "vulkan_backend.h"
#if defined(__SWITCH__) || defined(__ANDROID__)
#include "vulkan_scene_renderer.h"
#endif
#if defined(__SWITCH__)
#include "../../ports/switch/tap_events.h"
#include "../../ports/switch/shadow_queue.h"
#include "buffered_player_diagnostics.h"
#ifdef PAL4_SWITCH_BENCHMARK
#include "../../ports/switch/dev_launcher/bench/camera_sweep.h"
#include "../../ports/switch/dev_launcher/bench/scene_view_trace.h"
#include "../../ports/switch/dev_launcher/bench/survey_runtime.h"
#include <switch/arm/counter.h>
#endif
#include "vulkan_dff_merge_stats.h"
#include "atomic_submission.h"
#endif
#include "core/resources/game_path.h"
#include "core/session/monster_gameplay.h"
#include "vulkan_player_api.h"
#include "sdl_player_platform.h"
#include "vulkan_host.h"
#include "../../ui/rmlui/rmlui_system.h"
#include "../../ui/rmlui/rmlui_property_browser.h"
#include "ui/rmlui/rmlui_store_presentation.h"
#include "ui/rmlui/rmlui_forge.h"
#include "core/session/foundry_state.h"
#include "../../ui/rmlui/rmlui_chapter_poetry.h"
#include "../../ui/rmlui/rmlui_save_point.h"
#include "test_gob_pickup.h"
#include "core/scene/scene_interaction.h"
#include "core/scene/minimap_scene_ui_input.h"
#include "jump_audio.h"
#include "media/audio/openal_sound_3d.h"
#include "rmlui_combat_factory.h"
#include "vulkan_game_over.h"
#include "vulkan_logo_presentation.h"
#include "core/combat/bootstrap.h"
#include "core/base/frame_profile.h"
#include "frame_step_plan.h"
#include "core/effects/screen_effect.h"
#include "ui/game/story_choice_presentation.h"
#include "vulkan_huarong_modal.h"
#include "vulkan_jigsaw_modal.h"
#include "core/base/game_text_format.h"
#include "ui/rmlui/rmlui_inn_selector.h"
#include "test_inn_input.h"
#include "ui/game/world_map_presentation.h"
#include "ui/rmlui/views/prompt_view.h"
#include "ui/rmlui/views/control_page_view.h"
#include "ui/rmlui/views/viewport.h"
#include "ui/rmlui/views/player_settings_view.h"
#include "vulkan_player_options.h"
#include "render_preference_store.h"
#include "vulkan_title_settings_platform.h"
#include "../../ui/rmlui/rmlui_title_cast.h"
#include "../../ui/rmlui/rmlui_title_quiz.h"
#include "../../ui/rmlui/rmlui_movie_gallery.h"
#include "../../ui/rmlui/rmlui_picture_gallery.h"
#include "ui/rmlui/views/text_window_view.h"
#include "ui/game/introduction_page.h"
#include "ui/rmlui/views/introduction_view.h"
#include "vulkan_system_background.h"
#include "../../ui/rmlui/rmlui_scene_help.h"
#include "../../ui/rmlui/rmlui_scene_help_state.h"
#include "title_load_exit_input_driver.h"
#if defined(_WIN32)
#include "about_input_driver.h"
#include "quiz_success_input_driver.h"
#include "movie_title_input_driver.h"
#include "picture_title_input_driver.h"
#include "settings_title_input_driver.h"
#include "scene_help_input_driver.h"
#include "scene_marker_input_driver.h"
#include "scene_trap_input_driver.h"
#include "scene_trap_contact_input_driver.h"
#endif
#include "vulkan_cg.h"
#include "core/session/cg.h"
#include "core/saves/save_thumbnail_png.h"
#include "sdl_global_state.h"
#include "core/session/story_synchronizer.h"
#include "media/audio/audio.h"
#include "media/audio/mixer_levels.h"
#include "media/audio/music_asset.h"
#include "audio_bindings.h"
#include "title_audio.h"
#include "frame_platform.h"
#include "graphics_context.h"
#include "ui_frame_service.h"
#ifndef PAL4_R36S
#include "game_feedback.h"
#ifdef PAL4_DESKTOP_PANEL
#include "desktop_panel.h"
#endif
#ifdef __APPLE__
#include "../../ports/apple/apple_player.h"
#include "../../ports/apple/apple_render_settings.h"
#ifdef PAL4_DESKTOP_MACOS
#include "../../ports/macos/controller_tilt.h"
#endif
#endif
#include "vulkan_frame_capture.h"
#endif
#include "vulkan_render_device.h"
#include <RmlUi/Core.h>
#include "../combat/combat_pointer_dispatch.h"
#include "sdl_gamepad.h"
#include "status_input.h"
#ifdef __ANDROID__
#include "android_gamepads.h"
#endif
#ifdef _WIN32
#include "test_equipment_gamepad.h"
#endif
#if defined(__ANDROID__) || defined(PAL4_IOS)
#include "mobile_virtual_pad.h"
#include "touch_controls.h"
#include "ui/rmlui/rmlui_touch_controls.h"
#include "ui/rmlui/mobile_touch.h"
#include "ui/rmlui/mobile_ui.h"
#endif
#ifdef PAL4_IOS
#include "../../ports/ios/ios_window.h"
#endif
#include "core/session/modern_gamepad.h"
#include "core/resources/gameplay_database.h"
#include "core/characters/original_player_data.h"
#include "core/session/save_load.h"
#include "core/session/save.h"
#include "core/scene/scene_movement.h"
#include "core/scene/collision_route_probe.h"
#include "core/scene/floor_connectivity_probe.h"
#include "core/saves/game_save_snapshot.h"
#include "core/saves/save_catalog.h"
#include "core/scripting/tutorial.h"
#include "core/scene/application_states.h"
#include "core/combat/composition.h"
#include "core/combat/runtime.h"
#include "core/combat/combat_runtime_owner.h"
#include "sdl_normal_route_input.h"
#include "test_combat_inputs.h"
#include "test_post_combat_route.h"
#include "test_story_inputs.h"
#include "test_q01_climb.h"
#include "test_q01_rest.h"
#include "test_store_input.h"
#include "flee_reentry_input_driver.h"
#include "test_departure_waypoints.h"
#include "test_taiping_driver.h"
#include "test_departure_movie_observation.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <bit>
#include <iostream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include "player_host.h"
#if defined(__SWITCH__) && !defined(PAL4_SWITCH_BENCHMARK)
#define PAL4_SWITCH_LAUNCHER_OVERLAY 1
#include "../../../launcher/ports/switch/debug_overlay.h"
#include "core/session/android_party_debug.h"
#endif
#if defined(__ANDROID__) || defined(__APPLE__) || defined(PAL4_DESKTOP_PANEL)
#define PAL4_GAME_PANEL 1
#include "core/session/android_party_debug.h"
#endif
#if defined(PAL4_GAME_PANEL) || defined(PAL4_OHOS)
#include "story_auto_advance.h"
#ifdef PAL4_ANDROID_DUAL_SCREEN
#include "ports/android-ds/cpp/secondary_screen.h"
#endif
namespace pal4::sdl_game {
bool StoryAutoAdvanceEnabled() noexcept;
bool StoryAutoSpeedEnabled() noexcept;
#ifdef PAL4_OHOS
unsigned HarmonyGameSpeed() noexcept;
bool HarmonyStoryFastForward() noexcept;
#endif
}
#endif
#ifdef PAL4_GAME_PANEL
namespace pal4::sdl_game {
pal4::portable::PartyDebugActions TakePartyDebugActions() noexcept;
bool TakeReturnToTitleRequest() noexcept;
}
#endif
#if defined(__SWITCH__)
#include "../../render/vulkan/atomic_mesh.h"
#include "core/base/actor_submission_profile.h"
#endif

namespace {
using namespace pal4::portable;
using namespace pal4::sdl_game;
namespace fs=std::filesystem;
void Capture(const FramePlatform& frame,const fs::path& path){
    const auto width=frame.RenderWidth(),height=frame.RenderHeight();auto pixels=frame.CaptureRgba();
    // The presentation image is normally composited as opaque (the Vulkan
    // host prefers VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR). Framebuffer alpha can
    // contain intermediate blend results, so save the displayed RGB as opaque.
    // This applies only to the exported screenshot, not texture/scene readback.
    for(std::size_t i=3;i<pixels.size();i+=4)pixels[i]=255u;
    auto* surface=SDL_CreateRGBSurfaceWithFormatFrom(pixels.data(),width,height,32,width*4,SDL_PIXELFORMAT_RGBA32);
    if(!surface)throw std::runtime_error(SDL_GetError());
    const auto utf8=path.u8string();const std::string filename(utf8.begin(),utf8.end());
    const auto error=SDL_SaveBMP(surface,filename.c_str());SDL_FreeSurface(surface);
    if(error)throw std::runtime_error(SDL_GetError());
}
std::uint32_t OriginalUiKey(SDL_Keycode key){
    switch(key){
    case SDLK_RETURN:case SDLK_SPACE:return 28;case SDLK_ESCAPE:return 1;
    case SDLK_UP:return 200;case SDLK_DOWN:return 208;case SDLK_LEFT:return 203;case SDLK_RIGHT:return 205;
    case SDLK_PAGEUP:return 201;case SDLK_PAGEDOWN:return 209;
    case SDLK_1:return 2;case SDLK_2:return 3;case SDLK_3:return 4;case SDLK_4:return 5;case SDLK_5:return 6;case SDLK_6:return 7;
    case SDLK_F1:return 59;case SDLK_F2:return 60;case SDLK_F3:return 61;case SDLK_F4:return 62;
    case SDLK_F5:return 63;case SDLK_F6:return 64;case SDLK_F7:return 65;
    case SDLK_r:return 19;case SDLK_F8:return 66;case SDLK_F9:return 67;default:return 0;
    }
}
void WriteApplicationState(std::ostream& out,ChapterHost& h){
    out<<",\"application_state_id\":";
    const auto state=h.application_states?h.application_states->CurrentStateId():std::nullopt;
    if(state)out<<*state;else out<<"null";
    out<<",\"combat_request_assigned\":";
    if(!h.application_states){out<<"null,\"combat_lifecycle_phase\":null";return;}
    auto& composition=h.application_states->CombatComposition();
    out<<(composition.Requests().AssignedRequest()?"true":"false")<<",\"combat_lifecycle_phase\":";
    if(!composition.IsRuntimeBound()){out<<"null";return;}
    using Phase=CombatStateLifecycleBridge::Phase;
    switch(composition.Combat().StatePhase()){
        case Phase::Ready:out<<"\"ready\"";break;
        case Phase::Active:out<<"\"active\"";break;
        case Phase::Faulted:out<<"\"faulted\"";break;
        case Phase::Retired:out<<"\"retired\"";break;
    }
}
void Report(AsyncPlayerLog& logs,ChapterHost& h,bool started,float fps,unsigned gl_error,int render_width,int render_height,
            unsigned sceneSamples,bool movie_playing,std::string_view profile_json,std::string_view resource_json){
    std::ostringstream out;
    out<<"{\"version\":\"" PAL4_TEST_VERSION "\",\"started\":"<<(started?"true":"false")
       <<",\"fps\":"<<fps<<",\"gl_error\":"<<gl_error<<",\"canvas_width\":"<<h.width<<",\"canvas_height\":"<<h.height
       <<",\"render_width\":"<<render_width<<",\"render_height\":"<<render_height
       <<",\"render_backend\":\""<<(h.scene_renderer?"librw":"legacy-gles")<<'"'
       <<",\"native_pose_monsters\":"<<ChapterNativeMonsterConsumerCount(h)
       <<",\"modern_render\":false,\"modern_lighting\":false,\"modern_lighting_frames\":0,\"scene_samples\":"<<sceneSamples;
    if(h.game)out<<",\"game_calls\":"<<h.game_services->calls<<",\"last_service\":"<<h.game_services->last_service
       <<",\"story\":"<<h.game_globals[0]<<",\"game_state\":\""<<StateName(h.game->State())
       <<"\",\"script_state\":\""<<StateName(h.game->State())<<'"';
    WriteApplicationState(out,h);
    if(h.arena)out<<",\"world\":\""<<h.arena->description.world<<"\",\"scene\":\""<<h.arena->description.scene<<'"';
    if(h.game_camera){
        const auto camera=h.game_camera->RenderPose(float(h.width)/h.height,0,GameCameraFit::preserve_vertical_widescreen);
        out<<",\"render_camera\":{";
        const auto vector=[&](const char* name,const auto& values,bool comma){
            if(comma)out<<',';
            out<<std::quoted(name)<<":[";
            for(std::size_t i=0;i<values.size();++i){if(i)out<<',';out<<values[i];}out<<']';
        };
        vector("eye",camera.eye,false);vector("right",camera.right,true);vector("up",camera.up,true);vector("at",camera.at,true);vector("view_window",camera.viewWindow,true);
        out<<",\"near\":"<<camera.nearPlane<<",\"far\":"<<camera.farPlane<<'}';
    }
    if(h.controller.State().actor){const auto& slot=h.players.Slots()[*h.controller.State().actor];out<<",\"render_player_position\":["<<slot.position[0]<<','<<slot.position[1]<<','<<slot.position[2]<<']';}
    if(h.dialog){out<<",\"dialog\":";h.dialog->WriteReport(out);}
    out<<",\"free_control_active\":"<<(h.free_control_active?"true":"false")
       <<",\"particle_instances\":"<<h.particle_counts.instances
       <<",\"movie_playing\":"<<(movie_playing?"true":"false");
    if(!profile_json.empty())out<<",\"profile\":"<<profile_json;
    if(!resource_json.empty())out<<",\"resources\":"<<resource_json;
    out<<'}';
    logs.PublishStatus(std::move(out).str());
}
int SelfTest(const LaunchOptions& o){
    const auto db=ReadOriginalDatabasePackage(o.data);const auto players=ReadOriginalPlayerData(db);
    if(players.roles.size()!=4)throw std::runtime_error("four original roles missing");
    ArenaSource source(o.data);const auto world=source.ReadOriginalWorld("Q01","N01");
    const auto object=source.ReadOriginalActorResource("gamedata\\PALObject\\OJ29\\","OJ29",{},true);
    if(world.vertices.empty() || object.mesh.vertices.size()!=1188)throw std::runtime_error("original N01 resources mismatch");
    fs::create_directories(o.logs);std::ofstream report(o.logs/"self-test.json");
    report<<"{\"ok\":true,\"pointer_bits\":"<<sizeof(void*)*8<<",\"roles\":"<<players.roles.size()
          <<",\"world_triangles\":"<<world.vertices.size()/3<<",\"object_triangles\":"<<object.mesh.vertices.size()/3<<'}';
    std::cout<<"original CPK database, N01 world and OJ29 passed\n";return 0;
}
int Run(const LaunchOptions& o,PlayerHost& host){
#if defined(__SWITCH__)
    if((o.test_skin_worker || o.test_skin_worker_all) &&
       setenv("PAL4_VULKAN_SKIN_WORKER",o.test_skin_worker_all?"all":"1",1)!=0)
        throw std::runtime_error("failed to enable test skin worker");
    if(o.test_dff_worker && setenv("PAL4_VULKAN_DFF_CULL_WORKER","1",1)!=0)
        throw std::runtime_error("failed to enable test DFF worker");
    if(o.test_dff_worker_verify && setenv("PAL4_VULKAN_DFF_CULL_VERIFY","1",1)!=0)
        throw std::runtime_error("failed to enable test DFF worker verification");
#endif
    if(o.self_test)return SelfTest(o);
#if PAL4_SDL_DESKTOP_INPUT || defined(__SWITCH__)
    SDL_SetMainReady();
#endif
    if(o.modern_lighting)throw std::invalid_argument("modern lighting requires the librw scene backend");
#if defined(__ANDROID__) || defined(PAL4_IOS)
    SDL_SetHint(SDL_HINT_ACCELEROMETER_AS_JOYSTICK, "0");
#endif
#if defined(__ANDROID__) || defined(__SWITCH__) || defined(PAL4_IOS)
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
#endif
#ifdef PAL4_IOS
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    SDL_SetHint(SDL_HINT_IOS_HIDE_HOME_INDICATOR, "2");
#endif
    const auto sdlFlags=(host.NeedsSdlVideo()?SDL_INIT_VIDEO:SDL_INIT_EVENTS)|SDL_INIT_GAMECONTROLLER|SDL_INIT_JOYSTICK;
    if(SDL_Init(sdlFlags)!=0)throw std::runtime_error(SDL_GetError());
    std::unique_ptr<GraphicsContext> graphicsContext;
    std::optional<PlayerTestDisplay> testDisplay;
    constexpr auto windowTitle="PAL4Vulkan";
    try{
        testDisplay=host.SelectTestDisplay();
        graphicsContext=CreateVulkanGraphicsContext(windowTitle,o.width,o.height,
#ifdef PAL4_IOS
            // UIKit already fills the scene. SDL2's desktop fullscreen restore can
            // overwrite the landscape view size with the cached portrait mode.
            SDL_WINDOW_HIDDEN|SDL_WINDOW_ALLOW_HIGHDPI|SDL_WINDOW_BORDERLESS,
#else
            (o.hidden?SDL_WINDOW_HIDDEN:SDL_WINDOW_SHOWN)|(o.fullscreen?SDL_WINDOW_FULLSCREEN_DESKTOP:0),
#endif
            testDisplay?std::optional{testDisplay->index}:std::nullopt);
#ifdef PAL4_IOS
        AttachIosWindow(graphicsContext->Window());
#endif
    }catch(...){SDL_Quit();throw;}
    auto* window=graphicsContext->Window();
    if(window)host.SetWindowIcon(window);
    SdlCombatPointerCommandDispatchHook combat_pointer_dispatch(window, true);
#if PAL4_SDL_DESKTOP_INPUT
    bool keyboardMouse=true;
    int cursorVisibility=o.hidden?SDL_DISABLE:SDL_ENABLE;
    SDL_ShowCursor(cursorVisibility);
#else
    SDL_ShowCursor(SDL_DISABLE);
#endif
    int result=0;
    {
        unsigned sceneSamples=0;
        // Shutdown order: chapter and RmlUi producers, worker drain, file close.
        fs::create_directories(o.logs);
        std::ofstream runtimeLog(o.logs/"runtime.log"),uiLog(o.logs/"rmlui-game.log");
        if(!uiLog)throw std::runtime_error("cannot open RmlUi log");
        AsyncPlayerLog playerLog(runtimeLog,uiLog,o.logs/"status.json");
        std::unique_ptr<pal4::vulkan::SdlPlayerPlatform> vulkanPlatform;
        ChapterHost h;h.width=800;h.height=600;h.context_generation=1;h.scene_samples_requested=o.samples;
        std::unique_ptr<ChapterSdlGlobalState> global;
        h.directory=o.logs.string();h.game_data=o.data.string();
        static_cast<std::ostream&>(h.trace).rdbuf(playerLog.Runtime().rdbuf());
        // [PAL4_OHOS 路线] 把 VkPipelineCache 落盘路径注入鸿蒙宿主，
        // 首次编译出的 GPU 管线机器码跨启动复用，避免每次冷启动重编着色器。
#ifdef PAL4_OHOS
        setenv("PAL4_PIPELINE_CACHE",(o.logs/"pipeline_cache.bin").string().c_str(),1);
#endif
        // [PAL4_OHOS 路线] 结算页进度条诊断日志（仅用于鸿蒙端真机排查）。
#ifdef PAL4_OHOS
        pal4::rmlui::SetControlPageTracePath((o.logs/"ending_bar_trace.log").string());
#endif
        h.sound_archive=OpenOriginalSoundArchive(o.data);
        if(h.sound_archive)h.trace<<"sound_source=PALSound.cpk"<<std::endl;
        const auto vertexShader=host.ShaderPath("atomic_basic.vert.spv");
        auto fragmentShader=host.ShaderPath("atomic_basic.frag.spv");
#ifdef PAL4_VULKAN_MATERIAL_STUDY
        if(!o.material_study.empty() && !o.material_export)fragmentShader=host.ShaderPath("material_study.frag.spv");
#endif
        const auto uiAssets=o.rmlui_data.string();auto uiReader=MakeRmlPlayerUiReader(h,o.save_root);
#ifdef PAL4_SWITCH_LAUNCHER_OVERLAY
        auto renderPreferences=pal4::switch_game::LoadLauncherRendering(o.save_root);
#elif defined(__APPLE__)
        auto renderPreferences=pal4::apple::LoadRendering(o.save_root);
#else
        auto renderPreferences=pal4::vulkan::LoadRenderPreferences(o.save_root);
#endif
#ifdef __SWITCH__
        pal4::switch_game::ConfigureShadowQueue(!o.no_shadows);
#endif
#ifdef PAL4_OHOS
        // The HarmonyOS host always caps presentation at 30 FPS for thermal
        // stability. Normalize the unset preference so settings UI and the
        // actual cap agree instead of showing "unlimited" while running at 30.
        if(renderPreferences.frameRateLimit==0){
            renderPreferences.frameRateLimit=30;
            pal4::vulkan::SaveRenderPreferences(o.save_root,renderPreferences);
        }
#endif
        vulkanPlatform=std::make_unique<pal4::vulkan::SdlPlayerPlatform>(window,vertexShader,
            fragmentShader,uiAssets,playerLog.Ui(),uiReader,renderPreferences);
        const auto renderScale=o.renderScalePercent.value_or(renderPreferences.renderScalePercent);
        pal4::vulkan::ConfigureRenderScale(vulkanPlatform->Backend().device(),renderScale,
            [&](unsigned active,VkExtent2D scene,VkExtent2D output){
                h.trace<<"render_scale_percent="<<active<<" scene="<<scene.width<<"x"<<scene.height
                       <<" output="<<output.width<<"x"<<output.height<<std::endl;
            });
        h.trace<<"display fps_limit="<<renderPreferences.frameRateLimit
               <<" anisotropy="<<renderPreferences.anisotropy
               <<" render_distance="<<renderPreferences.renderDistance
               <<" render_scale_percent="<<renderScale
               <<" active="<<vulkanPlatform->NativeHost().sceneAnisotropy()<<std::endl;
#if defined(__ANDROID__) || defined(__APPLE__)
        pal4::vulkan::ConfigureMainSamples(vulkanPlatform->Backend().device(),o.samples,
            [&](unsigned supported,unsigned samples){
                sceneSamples=samples==1?0:samples;
                h.trace<<"main MSAA requested="<<o.samples<<" supported_mask="<<supported
                       <<" active="<<sceneSamples<<std::endl;
                host.ReportSceneSampleMask(supported);
            });
#endif
        vulkanPlatform->NativeHost().SetUncappedPresentation(o.uncapped);
        auto settingsPlatform=CreateVulkanTitleSettingsPlatform(window,o.save_root,
            {o.hidden,o.fullscreen,o.uncapped,
             o.explicit_width?std::optional<int>{o.width}:std::nullopt,
             o.explicit_height?std::optional<int>{o.height}:std::nullopt,testDisplay.has_value()},
            {[&](bool uncapped){vulkanPlatform->NativeHost().SetUncappedPresentation(uncapped);},
             [&]{vulkanPlatform->NativeHost().Resize();}});
        try{
            if(const auto error=settingsPlatform->Restore();!error.empty())
                h.trace<<"restore display settings: "<<error<<std::endl;
#if PAL4_SDL_DESKTOP_INPUT
            if(testDisplay)h.trace<<"test_display required_mode=3840x2160"
                <<" selected_sdl_index="<<testDisplay->index
                <<" actual_sdl_index="<<SDL_GetWindowDisplayIndex(window)
                <<" name="<<std::quoted(testDisplay->name)
                <<" desktop="<<testDisplay->desktop_width<<'x'<<testDisplay->desktop_height
                <<" monitor="<<std::quoted(settingsPlatform->Current().monitor)
                <<" saved_display_restore=skipped"<<std::endl;
#endif
        }catch(const std::exception& error){h.trace<<"restore display settings: "<<error.what()<<std::endl;}
#ifdef _WIN32
#ifdef PAL4_VULKAN_MATERIAL_STUDY
        if(!o.material_study.empty()){
            result=RunMaterialReview(window,*vulkanPlatform,o);
        }else
#endif
        if(!o.landscape.empty()){
            result=RunLandscapeReview(window,*vulkanPlatform,o.landscape,o.logs,o.landscape_frames);
        }else
#endif
        {
        auto* backend=&vulkanPlatform->Backend();vulkanPlatform->BindChapter(h,o.no_shadows);
        h.scene_cg=pal4::vulkan::CreateVulkanChapterCg(vulkanPlatform->NativeHost(),*backend,
            [&h]{return fs::path(h.game_data);},vertexShader,host.ShaderPath("combat_oldtv.frag.spv"));
        h.trace<<"PAL4 " PAL4_TEST_VERSION " renderer="<<backend->device().info().renderer<<std::endl;
        h.trace<<"vulkan_submission_slots="<<vulkanPlatform->NativeHost().frameSlotCount()<<std::endl;
        h.trace<<"shadow_mode="<<(o.no_shadows?"disabled":"original")<<std::endl;
#ifdef __SWITCH__
        pal4::vulkan::Host::ResourceLimitsWriter resourceLimits;
        if(o.profile_frames || o.load_slot==90){
            resourceLimits=vulkanPlatform->NativeHost().CreateResourceLimitsWriter();
            if(resourceLimits){
                std::ofstream resources(o.logs/"switch-resources.json",std::ios::trunc);
                if(resources){resourceLimits(resources);resources<<'\n';}
            }
        }
#endif
#ifdef __SWITCH__
        BufferedPlayerDiagnostics diagnostics(h.snapshots,h.directory,h.trace,
            !host.LiveStatus() && !o.profile_frames && o.load_slot!=90);
#endif
        bool failureReported=false;
        const auto reportFailure=[&](const char* message){
            if(!failureReported)host.ReportRuntimeFailure(message);
            failureReported=true;
        };
        struct SettingsUnavailable {};
        const auto warnPlayer=[&](const char* message){
            if(!o.hidden)SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING,"PAL4",message,window);
        };
        try{
            host.PrepareSaveRoot(o.save_root,o.data.parent_path());
            try {
                global=std::make_unique<ChapterSdlGlobalState>(o.save_root,h.trace);
            } catch(const fs::filesystem_error& error) {
                h.trace<<"settings read or backup failed code="<<error.code().value()<<std::endl;
                throw SettingsUnavailable{};
            }
            if(const auto& backup=global->SettingsRecoveryBackup()){
                const auto message="设置文件 pal4.set 已损坏，已备份为 "+backup->filename().string()+
                    "，本次使用默认设置。游戏存档未改动。";
                warnPlayer(message.c_str());
            }
            global->BindHost(h);
            ChapterStorySynchronizer story_sync(global->Snapshot(),[&h]()->std::span<const std::int32_t>{
                return h.game?std::span<const std::int32_t>(h.game_globals):std::span<const std::int32_t>{};
            });
            auto& presenter=vulkanPlatform->Frames();
            presenter.Bind();InitializeChapterHost(h);h.tutorial_ui_available=true;h.capture_frame_traces=false;
            h.settings_store=std::make_unique<FileSettingsStore>(o.save_root/"pal4-port.set");
            h.settings=h.settings_store->Load();
            h.settings.movie_flags=h.global_settings->Word(24u);
            VulkanHuarongModal puzzleModal(vulkanPlatform->UiContext(),uiAssets,uiReader,h.sliding_puzzle,
                [&h](unsigned id){return h.interaction_text.at(id);});
            VulkanJigsawModal jigsawModal(vulkanPlatform->UiContext(),uiAssets,uiReader,h.jigsaw_puzzle,
                [&h](int count){return pal4::FormatGameTextInteger(h.interaction_text.at(0xf5u),count);});
            RmlPlayerViews rmlViews(vulkanPlatform->UiContext(),uiAssets,h,o.save_root,uiReader);
            rmlViews.EnableMenuSettings();
            bool settingsMenuOpen{};
            const auto displayOwner=settingsPlatform->SystemOwnsDisplay()
                ?pal4::rmlui::DisplaySettingsOwnership::system:pal4::rmlui::DisplaySettingsOwnership::app;
            std::unique_ptr<TitleAudio> menu_audio;
            const auto titleClick=[&]{if(menu_audio)menu_audio->Click(o.data,h.trace);};
            auto playerSettings=pal4::rmlui::CreatePlayerSettingsView(vulkanPlatform->UiContext(),uiAssets,displayOwner,titleClick);
            rmlViews.SetPictureUnlocked(std::bit_cast<std::int32_t>(h.global_settings->Word(0x28u))>0);
            RmlChapterUi ui(h,rmlViews);
            bool shopFoundryRequested{};
            std::unique_ptr<RmlForgePresentation> shopForge;
            std::unique_ptr<ChapterFoundryStateOwner> shopFoundry;
            const auto closeShopFoundry=[&]{
                if(shopFoundry)shopFoundry->Close();
                shopFoundry.reset();
                shopForge.reset();
                shopFoundryRequested=false;
            };
            RmlStorePresentation rmlStore(vulkanPlatform->UiContext(),uiAssets,uiReader,
                                           MakeStorePresentationCallbacks(h,[&]{shopFoundryRequested=true;}));
            RmlQuestDialog rmlQuest(vulkanPlatform->UiContext(),uiAssets,uiReader,h.quest_dialog);
            RmlInnSelector rmlInn(vulkanPlatform->UiContext(),uiAssets,uiReader,[&](unsigned choice){(void)h.story_choice.Choose(h.story_choice.View().id,static_cast<std::int32_t>(choice));});
            RmlCommonSelection rmlCommon(vulkanPlatform->UiContext(),uiAssets,uiReader,[&](unsigned choice){(void)h.story_choice.Choose(h.story_choice.View().id,static_cast<std::int32_t>(choice));});
            h.draw_trade=[&]{
                const auto request=h.application_states->ActiveRenderRequest();
                DrawChapterSceneModelsBody(h,request.width,request.height,request.view_projection,request.readback);
            };
            h.draw_quest_dialog=[&](float elapsed){
                vulkanPlatform->DrawSceneBackground(presenter.LatestSceneRgba());
                rmlQuest.Draw(elapsed);
                rmlInn.Draw(elapsed);
            };
            std::optional<TestStoreInput> testStore;
            if(!o.test_store.empty())testStore.emplace(o.test_store,o.test_store_npc,o.test_store_trade_only);
            UiFrameService& uiFrames=vulkanPlatform->UiFrames();
            auto storyChoicePage=pal4::rmlui::CreateControlPageView(vulkanPlatform->UiContext(),uiAssets,uiReader,"SelectDialog");
            StoryChoicePresentation storyChoice(storyChoicePage,uiReader,
                [&](std::uint64_t id,std::int32_t choice){return h.story_choice.Choose(id,choice);},
                [&](std::uint64_t id){return h.story_choice.CancelSelection(id);});
            auto worldMapPage=pal4::rmlui::CreateControlPageView(vulkanPlatform->UiContext(),uiAssets,uiReader,"WorldMap");
            std::uint64_t worldMapOrder{};
            WorldMapPresentation worldMap(worldMapPage,
                [&](const auto& layout){h.world_map.SetLayout(layout);},
                [&](std::size_t index){(void)h.world_map.Select(index);},
                [&](PromptKind kind){return pal4::rmlui::CreatePromptView(vulkanPlatform->UiContext(),uiAssets,uiReader,kind,[&]{return ++worldMapOrder;});},
                [&](std::uint32_t id){return h.interaction_text.at(id);},
                [&](bool yes){(void)h.world_map.Confirm(yes);});
            bool testStoryChoiceSent{},testStoryChoiceAccepted{};
            bool testWorldMapClicked{},testWorldMapConfirmed{},testWorldMapFrame{},testWorldMapFlightFrame{};
            bool testJumpSeen{},testJumpLeft{};
            unsigned testJumpPhase{},testJumpHoldFrames{};std::ofstream testJumpTrace;
            bool jumpSpaceHeld{};
            bool gamepadJumpHeld{};
#ifdef PAL4_SWITCH_BENCHMARK
            bool previousFastStory{},previousFastMovie{};
#endif
#ifdef PAL4_GAME_PANEL
            pal4::sdl_game::StoryAutoAdvance storyAutoAdvance;
            bool previousStoryPanelSpeed=false;
            std::uint64_t nextStorySpeedConfirm=0;
#endif
#if defined(_WIN32)
            unsigned cameraSweepStep{},cameraSweepAlternations{},cameraSweepMaxAlternations{};
            std::uint64_t cameraSweepNext{},cameraSweepStart{};
            float cameraSweepPreviousDistance{},cameraSweepPreviousYaw{};
            float cameraSweepStepYaw{};
            int cameraSweepPreviousDirection{};
            bool cameraSweepDone{};
            std::ofstream cameraSweepLog;
            if(o.test_scene_camera_sweep){
                cameraSweepLog.open(o.logs/"test-scene-camera-sweep.jsonl");
                if(!cameraSweepLog)throw std::runtime_error("camera sweep output unavailable");
            }
#endif
#if PAL4_SDL_DESKTOP_INPUT
            bool cameraMouseHeld{};
            unsigned titleShiftKeys{};
            bool tenfoldSpeed{o.test_story_speed_10x};
            if(tenfoldSpeed)h.trace<<"test story speed=10"<<std::endl;
#endif
            std::unique_ptr<pal4::vulkan::VulkanSystemBackground> systemBackground;
            std::unique_ptr<RmlSceneHelp> rmlHelp;
            std::unique_ptr<RmlSceneHelpState> rmlHelpState;
#ifdef _WIN32
            std::unique_ptr<SceneHelpInputDriver> testHelp;
            std::unique_ptr<SceneMarkerInputDriver> testMarker;
            std::unique_ptr<SceneTrapInputDriver> testSceneTrap;
            std::unique_ptr<SceneTrapContactInputDriver> testTrapContact;
            if(!o.test_scene_trap_contact_approach.empty()){
                std::ifstream approach(o.test_scene_trap_contact_approach),retreat(o.test_scene_trap_contact_retreat);
                if(!approach || !retreat)throw std::runtime_error("trap contact input route unavailable");
                testTrapContact=std::make_unique<SceneTrapContactInputDriver>(window,approach,retreat,h.directory);
            }
#endif
            std::unique_ptr<ChapterSystemStateOwner> rmlSystem;
            std::unique_ptr<RmlChapterPoetry> rmlPoetry;
            std::unique_ptr<ChapterJumpAudioOwner> jumpAudio;
            RmlChapterSystemPresentation* rmlSystemViews{};
            std::unique_ptr<RmlSavePoint> rmlSavePoint;
            std::unique_ptr<ChapterSavePointStateOwner> savePointOwner;
            std::optional<std::int32_t> savePointRequest;
            float savePointFrameElapsed{};
            unsigned testSavePointPhase{},testSavePointWait{};bool testSavePointDone{};
            bool testRoomEntered{},testRoomReturned{};
            bool testStoryTargetSeen{},testLocalFloatRunning{},testLocalFloatDone{},testLocalFloatBattleReturned{};
            bool testTitleNewGameSent{},testTitleNewGameEntered{};
#if defined(_WIN32)
            unsigned testFastDialoguePhase{};
            std::uint64_t testFastFirstGeneration{},testFastFirstId{},testFastStopGeneration{},testFastStopId{};
            std::uint32_t testFastFirstPage{},testFastStopPage{};
            std::uint64_t testFastStableSince{},testFastTutorialLast{};
#endif
            bool retainedSceneFrame{},testSystemOpened{},testSystemEntered{};
            unsigned testSystemSceneFrames{};
            unsigned testSystemPhase{},testSystemWait{};
#ifdef _WIN32
            unsigned testSystemBackPhase{};
            unsigned testEquipmentPadPhase{};
            unsigned testEquipmentLastLoggedPhase{~0u};
            unsigned testEquipmentOriginalRole{};
            int testEquipmentOriginalHover{-1};
            bool testEquipmentPadDone{};
#endif
            bool testSystemLoadDone{};
            bool testSystemSaveDone{};
            RenderBackend* menu_backend{};
            menu_backend=backend;
            std::unique_ptr<pal4::vulkan::VulkanLogoPresentation> logoPresentation;
            const auto createMenu=[&]{
                logoPresentation=std::make_unique<pal4::vulkan::VulkanLogoPresentation>(h.game_data,*backend,uiReader);
                return std::make_unique<RmlChapterMenu>(rmlViews,[&](float elapsed){logoPresentation->Draw(elapsed);});
            };
            // The menu owner closes the title document when a direct load or
            // NewGame starts; construct it even when no Logo background is needed.
            auto menu=(!o.start && o.load_slot<0 && !o.continue_background)?createMenu():std::make_unique<RmlChapterMenu>(rmlViews);
            if(menu)menu->MoveSelection(0);
            const auto openTitleLoadList=[&](std::int32_t slot){
                menu->OpenLoadWindow([root=o.save_root](unsigned page){return SaveCatalog(root).ReadPage(page);},
                    [root=o.save_root](std::int32_t id){return root/"save"/(std::to_string(id)+".dat");},slot);
            };
            std::unique_ptr<IntroductionPage> about;
            std::unique_ptr<RmlTitleCast> cast;
            std::unique_ptr<pal4::sdl_game::RmlTitleQuiz> quiz;
            std::unique_ptr<pal4::sdl_game::RmlMovieGallery> movieGallery;
            std::optional<TitleLoadInputDriver> titleLoadInputDriver;
            std::optional<std::int32_t> observedTitleLoadSlot;
            bool testTitleLoadListCaptured{},testTitleLoadConfirmationCaptured{};
#ifdef _WIN32
            MovieTitleInputDriver movieTitleInputDriver;
            PictureTitleInputDriver pictureTitleInputDriver;
            SettingsTitleInputDriver settingsTitleInputDriver;bool settingsColdDone{};
            TitleExitInputDriver titleExitInputDriver;
            bool observedTitleExit{};
#endif
            if(!o.test_title_load.empty()){
                const auto separator=o.test_title_load.find('/');
                titleLoadInputDriver.emplace(o.save_root,o.test_title_load.substr(0,separator),o.test_title_load.substr(separator+1));
            }
            std::unique_ptr<pal4::sdl_game::RmlPictureGallery> pictureGallery;
            bool titleMovieAudioPaused{};
            std::unique_ptr<TutorialServices> quizTutorial;
            std::unique_ptr<TextWindowView> quizTutorialView;
            std::unique_ptr<DialogAssets> quizTutorialAssets;
            std::shared_ptr<PromptView> quizResult;
            std::uint64_t quizPromptOrder{};
            struct QuizTutorialNext final:IScriptContextServices {ScriptResponse Invoke(const ScriptRequest&) override{return {};}} quizTutorialNext;
            std::unique_ptr<OriginalDatabaseCatalogs> quizDatabase;
#ifdef _WIN32
            std::optional<QuizSuccessInputDriver> quizInputDriver;
            std::string testQuizResultText;
            unsigned testTitleAfterQuizMoves{};
#endif
            std::unique_ptr<Media> media;
            VulkanPlayerOptions playerOptions(h,ApplyActiveMixerLevels,settingsPlatform->ControllerDescription());
            playerOptions.ConfigureRendering(renderPreferences,[&](pal4::vulkan::RenderPreferences requested){
#ifdef __APPLE__
                pal4::apple::SaveRendering(o.save_root,requested);
#else
                pal4::vulkan::SaveRenderPreferences(o.save_root,requested);
#endif
                if(!o.renderScalePercent)
                    pal4::vulkan::ConfigureRenderScale(vulkanPlatform->Backend().device(),requested.renderScalePercent);
            });
#if defined(__ANDROID__) || defined(PAL4_IOS)
            playerOptions.ConfigureVirtualPad(host.ForceVirtualPad(),[&host](bool value){host.SaveForceVirtualPad(value);});
#endif
#ifdef __SWITCH__
            playerOptions.PreferSmoothDetail(o.no_shadows);
#endif
            if(host.OpenTitleSettingsAtStartup() && menu && !o.start && o.load_slot<0 && !o.continue_background){
                const auto current=settingsPlatform->Current();
                playerSettings->Configure(settingsPlatform->Monitors(),playerOptions.Read());
                menu->SuspendUi();playerSettings->Show(current,settingsPlatform->Modes(current.monitor));
                settingsMenuOpen=true;
            }
            const auto createMedia=[&]{auto result=std::make_unique<Media>(h,o.audio_backend);
                result->SetMovieFrameSink([&](std::span<const std::uint8_t> pixels,int width,int height){vulkanPlatform->DrawVideoFrame(pixels,width,height);});
                return result;};
            std::unique_ptr<pal4::vulkan::RmlCombatFactory> rmlCombatFactory;
            std::unique_ptr<pal4::portable::ChapterCombatBootstrap> rmlCombatBootstrap;
            std::unique_ptr<pal4::vulkan::VulkanGameOver> vulkanGameOver;
            bool vulkanLogoRequested{};
            bool rmlCombatAudioPaused{};
#ifdef PAL4_IOS
            std::optional<SDL_TouchFingerEvent> movieTap;
#endif
#if defined(__APPLE__) || defined(PAL4_DESKTOP_PANEL)
            pal4::portable::PartyDebugActions previousDebug{};
#endif
            bool stopStoryAfterGameOver{};
            const auto playMenuMusic=[&]{
                try{menu_audio=std::make_unique<TitleAudio>(MakeAudioBindings(h));}
                catch(const std::exception& e){h.trace<<"menu audio: "<<e.what()<<std::endl;menu_audio.reset();return;}
                try{
                    MusicPlayback m;m.member="p01-1.mp3";m.loop=true;m.fade_in_seconds=3;
                    auto bytes=MusicLibrary{}.Read(o.data,m.member);
                    menu_audio->mixer.PlayMusic(std::move(bytes),m);
                }
                catch(const std::exception& e){h.trace<<"menu music: "<<e.what()<<std::endl;}
            };
            if(!o.continue_background)playMenuMusic();
            const auto leaveVulkanGameOver=[&]{
                if(vulkanGameOver && vulkanGameOver->Active())
                    h.application_states->CombatComposition().States().LeaveForShutdown(0u);
            };
            std::unique_ptr<LoadingView> loading;
            auto loading_time=Ticks();
            h.present_loading=[&](std::optional<float> progress){
                if(!progress){loading.reset();return;}if(!loading){ui.SuspendDialogGraphics();
                    loading=rmlViews.CreateLoadingView();
                    loading_time=Ticks();}
#if defined(__SWITCH__)
                if(*progress>=1.f && h.arena){
                    const auto prep=pal4::vulkan::LastVulkanStaticPreparationStats();
                    h.trace<<"static scene preparation scene="<<h.arena->description.world<<'/'<<h.arena->description.scene
                           <<" converted="<<prep.converted<<" admitted="<<prep.admitted<<" rejected="<<prep.rejected
                           <<" wait_ms="<<prep.waitMs<<" bsp_ms="<<prep.bspMs<<" dff_ms="<<prep.dffMs
                           <<" cpu_ms="<<prep.cpuMs<<" gpu_buffer_ms="<<prep.gpuMs
                           <<" dff_vertices="<<prep.dffVertices<<" dff_unique="<<prep.dffUniqueVertices<<'\n';
                }
#endif
                presenter.Bind();presenter.BeginFrame();const auto now=Ticks();uiFrames.Draw([&]{loading->Draw(*progress,float(now-loading_time)/1000);});loading_time=now;
                presenter.Present();presenter.Bind();
            };
            struct ClearLoading{ChapterHost& host;~ClearLoading(){host.present_loading={};}} clear_loading{h};
#ifdef _WIN32
            std::unique_ptr<TestEquipmentGamepad> testEquipmentPad;
            if(o.test_equipment_gamepad)testEquipmentPad=std::make_unique<TestEquipmentGamepad>();
#endif
#ifdef __ANDROID__
            AndroidGamepads controller;
#else
            Controller controller;
#endif
            bool gamepadFocused=true;
#ifdef _WIN32
            if(testEquipmentPad){
                if(!controller.OpenTestInstance(testEquipmentPad->Instance()))throw std::runtime_error("test virtual controller selection failed");
                h.trace<<"test equipment virtual controller instance="<<controller.Instance()<<" mapped="<<controller.Mapped()<<std::endl;
            }else
#endif
                controller.Open();
#ifdef PAL4_DESKTOP_MACOS
            ControllerTilt controllerTilt(appleSettings.tiltDegrees,appleSettings.reverseTilt);
            const auto pollCombatTilt=[&](bool active){
                const bool enabled=active && appleSettings.combatTilt &&
                    (SDL_GetWindowFlags(window)&SDL_WINDOW_INPUT_FOCUS) && controller.Attached();
                return controllerTilt.Poll(enabled?controller.Instance():-1);
            };
#endif
#if defined(__ANDROID__) || defined(PAL4_IOS)
            TouchControls touchControls{pal4::rmlui::MobileUiEnabled()};
            InteractionHint nearbyHint{};
            std::uint64_t nextHintPoll{};
            // configureTouch runs for input and rendering. Only preview while the
            // field pad is visible, at most 10 Hz. Actual presses always reselect.
            const auto updateInteractionHint=[&](bool field){
                if(!field || !h.scene_interaction || h.confirm_suppressed ||
                   !h.players.Prepared() || !h.controller.State().actor){
                    nearbyHint=InteractionHint::generic;
                    nextHintPoll=0;
                }else if(const auto now=Ticks();now>=nextHintPoll){
                    nextHintPoll=now+100;
                    const auto index=*h.controller.State().actor;
                    const auto& player=h.players.Slots().at(index);
                    const auto sphere=player.actor?ActorBindSphere(*player.actor):std::nullopt;
                    nearbyHint=sphere?h.scene_interaction->Preview(player.position,(*sphere)[3],index):InteractionHint::generic;
                }
                touchControls.SetInteractionHint(nearbyHint);
            };
            MobileVirtualPad customPad(CreateVirtualPadOverlay(window));
            std::optional<TouchControlsView> touchView;
            if(!o.hidden)touchView.emplace(vulkanPlatform->UiContext());
            bool androidPadAttached=false;
            const auto refreshAndroidGamepad=[&]{
#ifdef __ANDROID__
                controller.Open();
#else
                if(!controller.Attached())controller.Open();
#endif
                const bool attached=controller.Attached();
                if(attached!=androidPadAttached){
                    androidPadAttached=attached;
#ifdef __APPLE__
                    h.trace<<"external gamepad "<<(attached?"attached":"detached")
#else
                    h.trace<<"android external gamepad "<<(attached?"attached":"detached")
#endif
                           <<" mapped="<<controller.Mapped()<<std::endl;
                }
            };
            if(controller.Attached())refreshAndroidGamepad();
#endif
            std::unique_ptr<pal4::graphics::test::SdlNormalRouteInput> route;
            std::ofstream route_trace;
            bool route_previous_confirm=false;
            bool testObjectInteractionSent=false,testObjectRouteArrived=false;
            bool testObjectLeaderSwitchSent=false;
            bool testSceneInteractionSent=false,testSceneInteractionDialogue=false,testSceneInteractionDone=false,testSceneInteractionRouteArrived=false;
            unsigned testNpcActionCalls{};
            const auto testFieldDeclaration=o.test_field_event.empty()?std::string{}:"void "+o.test_field_event+"()";
            bool testFieldEventSeen{},testFieldEventReturned{};
            std::string testFieldEventName;
            std::optional<TestInnInput> testInn;if(o.test_inn_charge>=0)testInn.emplace(o.test_inn_charge);
            unsigned testSceneInteractionReady=0;
            std::uint64_t testSceneInteractionLastConfirm=0;
            std::optional<TestQ01Climb> testClimb;
            const bool testObjectRouteCombat=o.test_combat_inputs && !o.test_object_interact.empty() && !o.test_position;
            std::optional<TestQ01Rest> testRest;
            if(o.test_q01_rest>=0 || o.test_scene_rest>=0){
                testRest.emplace();testRest->choice=o.test_scene_rest>=0?o.test_scene_rest:o.test_q01_rest;
                testRest->fresh_full_roster=o.test_q01_rest_from_new_game;
                if(o.test_scene_rest>=0){testRest->world="Q03";testRest->scene="XN03";testRest->event="ev_Q03_XN03_2";}
                if(o.test_q01_rest_scene=="N02"){
                    testRest->scene="N02";testRest->event="ev_Q01_N02_7";
                }
            }
            bool testClimbRouteArrived{},testClimbPassed{};
            std::unique_ptr<pal4::graphics::test::MainlineWaypointInput> testClimbReverse;
            std::optional<pal4::graphics::test::MainlineSceneWaypointInput> testClimbLowerRoute;
            unsigned testClimbLowerFrames{};
            if(!o.test_q01_lower_pickup_waypoints.empty()){
                std::ifstream waypoints(o.test_q01_lower_pickup_waypoints);
                if(!waypoints)throw std::runtime_error("Q01 lower pickup route unavailable");
                testClimbLowerRoute.emplace(waypoints);
                if(!testClimbLowerRoute->Contains("Q01"))
                    throw std::invalid_argument("Q01 lower pickup route requires scene Q01");
            }
            if(o.test_q01_climb)testClimb.emplace(o.test_q01_climb,testClimbLowerRoute.has_value());
            unsigned testObjectReadyFrames{};
            TestGobPickup testObjectPickup;
            std::optional<TestGobPickup> testMachine;
            bool testMachineScriptStarted=false;
            std::uint64_t testObjectInputAt{};
            std::string_view testObjectBoundary="not_reached";
            unsigned route_trace_frames{};
            std::ofstream combat_test_log;
            std::unique_ptr<TestCombatInputs> combat_test;
            bool testCombatPointerSent{};
            bool testPreludeRandomActive{};
            std::unique_ptr<FleeReentryInputDriver> testFleeReentry;
            bool testCombatHealthApplied{};
            bool testCombatPrebattleLogged{},testCombatWritebackLogged{},testCombatBaselineSaved{};
            unsigned testCombatPostFrames{};
            bool testSceneObserverBound{};
            std::array<std::size_t,8> testSceneSubmissions{};
            std::vector<CombatActorObservation> testCombatFinalActors;
            std::unique_ptr<TestPostCombatRoute> post_combat_route;
            std::ofstream post_combat_log;
            std::ofstream story_log;
            std::string last_story_observation;
            std::string last_departure_observation;
            std::uint64_t lastNavigationFlush{};
            std::unique_ptr<TestChapterStoryInputs> story_test;
            std::unique_ptr<TestChapterDepartureInputs> departure_test;
            TestChapterDepartureWaypoints departure_waypoints(o.departure_waypoints);
            StoryRoute departure_route=StoryRoute::none;
            TestDepartureMovieObservation departure_movie;
            bool story_finished=false;
            std::unique_ptr<TaipingDriver> testTaiping;
            std::ofstream taipingLog;
            bool testTaipingDone=false,taipingPreviousConfirm=false;
            unsigned taipingNearStage=0,taipingNearReadyFrames=0;
            std::string lastTaipingBoundary;
            if(!o.test_taiping_waypoints.empty()){
                std::ifstream first(o.test_taiping_waypoints/"taiping_m02_1.txt"),second(o.test_taiping_waypoints/"taiping_m02_3.txt");
                if(!first || !second)throw std::runtime_error("Taiping waypoint fixtures unavailable");
                if(o.test_taiping_near_transitions){
                    std::istringstream nearFirst("-1638.1595 -1793.9482\n"),nearSecond("-360 -1340\n");
                    testTaiping=std::make_unique<TaipingDriver>(nearFirst,nearSecond);
                }else testTaiping=std::make_unique<TaipingDriver>(first,second);
                taipingLog.open(o.logs/"taiping-inputs.jsonl",std::ios::trunc);
                if(!taipingLog)throw std::runtime_error("Taiping input trace unavailable");
            }
            std::uint64_t departureDwellUntil{};
            bool departureDwellDone{};
            StoryCombat story_combat=StoryCombat::none;
            std::uint32_t story_combat_generation{};
            bool story_random_end_zero{};
            bool service_161_true=false;
            GameServices* observed_services=nullptr;
            std::function<bool()> original_magic_query;
            const auto partyMagic5000=[&]{
                std::pair<unsigned,unsigned> masks{};
                if(!h.players.Prepared())return masks;
                const auto& players=h.players.Slots();
                for(std::size_t index=0;index<players.size();++index){
                    const auto& player=players[index];
                    if(!player.inventory_enabled)continue;
                    const auto bit=1u<<index;
                    masks.first|=bit;
                    const auto& group=player.combat_source.Collections().indexed[0];
                    if(std::find(group.begin(),group.end(),5000u)!=group.end())masks.second|=bit;
                }
                return masks;
            };
            struct RestoreMagicQuery {
                ChapterHost& host;GameServices*& services;std::function<bool()>& original;
                ~RestoreMagicQuery(){if(services && host.game_services.get()==services)services->check_magic_mastered=std::move(original);}
            } restore_magic_query{h,observed_services,original_magic_query};
            unsigned combat_capture_index{};
            if(o.test_combat_inputs || o.test_departure_from_save){
                combat_test_log.open(o.logs/"combat-inputs.jsonl",std::ios::trunc);
                if(!combat_test_log)throw std::runtime_error("Combat diagnostic trace unavailable");
                if(o.test_combat_inputs){
                    combat_test=std::make_unique<TestCombatInputs>(combat_test_log,window,
                        o.test_combat_policy,o.test_combat_input_interval,o.test_combat_normal,
                        o.test_combat_pointer,o.test_combat_first_command,o.test_flee_reentry,
                        o.test_combat_stunt_actor,o.test_combat_stunt_record,o.test_combat_stunt_min_turn,
                        o.test_combat_ending_hold_frames);
                    combat_test->SetExternalActions(o.test_combat_external_actions);
                }
                if(o.test_flee_reentry)testFleeReentry=std::make_unique<FleeReentryInputDriver>(window,combat_test_log);
            }
            if(!o.route_plan.empty()){
                std::ifstream plan(o.route_plan),waypoints(o.route_waypoints);
                if(!plan || !waypoints)throw std::runtime_error("route input file unavailable");
                route=std::make_unique<pal4::graphics::test::SdlNormalRouteInput>(plan,waypoints,
                    o.load_slot>=0?pal4::graphics::test::SdlRouteOrigin::original_save:pal4::graphics::test::SdlRouteOrigin::new_game,
                    o.test_stop_story>=0 || o.test_chapter_story?30000u:6000u);
                route_trace.open(o.logs/"route-inputs.jsonl",std::ios::trunc);
                if(!route_trace)throw std::runtime_error("route trace unavailable");
            }
            const bool liveWaypointInput=o.hidden && o.load_slot>=0 && !o.save_root.empty() &&
                !o.route_plan.empty() && std::getenv("PAL4_PC_LIVE_WAYPOINTS");
            const bool continuousCombatRoute=o.test_combat_normal &&
                (o.test_live_teleport || (liveWaypointInput && o.test_stop_story>=0));
            if(combat_test)combat_test->SetContinuousRoute(continuousCombatRoute);
            std::filesystem::file_time_type lastWaypointInput{};
            std::uint64_t nextWaypointPoll{};
            bool running=true,started=false,previous_a=false,previous_b=false,previous_select=false,previous_start=false;
            if(o.background_save)h.recovery=std::make_unique<ChapterRecovery>();
            BackgroundSession background;
            const auto saveBackground=[&]{
                return started && h.recovery && h.recovery->Save(h,o.save_root);
            };
            // [PAL4_OHOS 路线] 标题界面着色器/管线预热状态与播片跳过排队。
#ifdef PAL4_OHOS
            bool shaderWarmupDone=false;
            unsigned shaderWarmupSteps=0;
            // [PAL4_OHOS 路线] 全量预热版本标记：即使沙盒已有资源、未重新导入，
            // 覆盖安装到新版本后旧标记不匹配，启动也会自动补做一次全量管线预编译，
            // 完成后写入新标记并落盘持久化 VkPipelineCache；后续启动才直接复用缓存。
            constexpr const char* kFullWarmupTag="pal4-full-warmup-v2";
            const auto fullWarmupDone=[&]{
                std::ifstream flag(o.logs/"full_warmup.done");
                std::string tag;
                if(!std::getline(flag,tag))return false;
                while(!tag.empty() && (tag.back()=='\r' || tag.back()=='\n'))tag.pop_back();
                return tag==kFullWarmupTag;
            };
            bool fullWarmupActive=fs::exists(o.logs/"full_warmup.request") ||
                                  !fullWarmupDone();
            unsigned fullWarmupTotal=0;
            bool movieSkipQueued=false;
#endif
            bool previous_up=false,previous_down=false,previous_left=false,previous_right=false;
            std::array<bool,4> previousSystemDirections{};
            int previous_direction{},menuHeldVertical{},menuHeldHorizontal{};
            std::uint64_t menuVerticalRepeat{},menuHorizontalRepeat{};
#if defined(_WIN32)
            AboutInputDriver aboutInputDriver;unsigned testAboutPhase{};bool testAboutDone{};
            unsigned testCastPhase{};bool testCastDone{};float testCastScroll{};
#endif
            auto previous=Ticks(),report=previous,begin=previous;unsigned frames{};float fps{};
            decltype(previous) longestFrameInterval{};
            const bool logRoutePerformance=o.profile_frames || o.test_departure_from_save || o.test_chapter_story;
            const auto closeStorageOwners=[&]{
                if(savePointOwner)savePointOwner->Close();
                savePointOwner.reset();rmlSavePoint.reset();
                if(rmlSystem)rmlSystem->Close();
                rmlSystemViews=nullptr;rmlSystem.reset();
            };
            const auto close_combat_after_failure=[&]{
                // SavePoint and System must leave before the shared state registry shuts down.
                try{closeStorageOwners();if(rmlCombatBootstrap)rmlCombatBootstrap->Close();}
                catch(const std::exception& cleanup){h.trace<<"secondary_combat_cleanup_failure="<<cleanup.what()<<std::endl;}
                catch(...){h.trace<<"secondary_combat_cleanup_failure=non-standard exception"<<std::endl;}
            };
            const auto runCollisionRouteProbe=[&]{
                    if(!h.arena || !h.scene_collision || !h.players.Prepared())throw std::logic_error("collision route probe requires live scene owners");
                    const auto& player=h.players.Slots()[h.players.Leader()];
                    if(!player.actor)throw std::logic_error("collision route probe requires the real player actor");
                    const auto sphere=ActorBindSphere(*player.actor);
                    if(!sphere || (*sphere)[3]<=0)throw std::logic_error("collision route probe player bounds unavailable");
                    const auto start=player.position,goal=*o.test_collision_route_goal;
                    const auto topology=FindFloorConnectivity(h.arena->collision.floor,start,goal,100.f,100.f,20000u);
                    std::ofstream graph(o.logs/"floor-connectivity-probe.json");
                    if(!graph)throw std::runtime_error("floor connectivity output unavailable");
                    graph<<"{\"scope\":\"exact 3D shared-edge candidates; not a player collision path\",\"floor_faces\":"<<h.arena->collision.floor.size()
                         <<",\"found\":"<<(topology.found?"true":"false")<<",\"visited\":"<<topology.visited
                         <<",\"shared_edges\":"<<topology.shared_edges<<",\"ambiguous_edges\":"<<topology.ambiguous_edges
                         <<",\"start_face\":";
                    if(topology.start)graph<<topology.start->triangle;else graph<<"null";
                    graph<<",\"goal_face\":";if(topology.goal)graph<<topology.goal->triangle;else graph<<"null";
                    graph<<",\"portals\":[";bool firstPortal=true;
                    for(const auto& portal:topology.portals){
                        if(!firstPortal)graph<<',';
                        firstPortal=false;graph<<"{\"from\":"<<portal.from_face<<",\"to\":"<<portal.to_face
                            <<",\"midpoint\":["<<portal.midpoint[0]<<','<<portal.midpoint[1]<<','<<portal.midpoint[2]<<"]}";
                    }
                    graph<<"]}\n";if(!graph)throw std::runtime_error("floor connectivity write failed");
                    std::vector<CollisionTriangle> localFloor;
                    for(const auto& triangle:h.arena->collision.floor){
                        float minX=triangle.points[0][0],maxX=minX,minZ=triangle.points[0][2],maxZ=minZ;
                        for(const auto& point:triangle.points){minX=std::min(minX,point[0]);maxX=std::max(maxX,point[0]);minZ=std::min(minZ,point[2]);maxZ=std::max(maxZ,point[2]);}
                        if(maxX<std::min(start[0],goal[0])-100.f || minX>std::max(start[0],goal[0])+100.f ||
                           maxZ<std::min(start[2],goal[2])-100.f || minZ>std::max(start[2],goal[2])+100.f)continue;
                        localFloor.push_back(triangle);
                    }
                    if(localFloor.empty() || localFloor.size()>2000u)throw std::logic_error("collision route probe bounded floor limit exceeded");
                    SceneMovement floor(localFloor);auto collision=h.scene_collision->SnapshotForDiagnostic();
                    auto walls=h.scene_collision->SnapshotForDiagnostic(2u),objects=h.scene_collision->SnapshotForDiagnostic(4u);
                    CollisionRouteProbeOptions options;options.start=start;options.goal=goal;options.height=2.f*(*sphere)[3];
                    options.radius=h.controller.State().collision_radius;options.max_nodes=512u;options.wall_only=walls.get();options.object_only=objects.get();
                    options.excluded_owner=h.players.ActorIdentity(h.players.Leader());
                    if(topology.found){
                        SceneMovement fullFloor(h.arena->collision.floor);
                        auto portalCollision=h.scene_collision->SnapshotForDiagnostic();
                        auto portalWalls=h.scene_collision->SnapshotForDiagnostic(2u),portalObjects=h.scene_collision->SnapshotForDiagnostic(4u);
                        auto portalOptions=options;portalOptions.wall_only=portalWalls.get();portalOptions.object_only=portalObjects.get();
                        std::ofstream validation(o.logs/"floor-portal-validation.json");
                        if(!validation)throw std::runtime_error("floor portal validation output unavailable");
                        validation<<"{\"scope\":\"isolated original player short steps; candidate requires live input replay\",\"segments\":[";
                        auto from=start;bool firstSegment=true,complete=true;
                        const auto validate=[&](Point3 target,std::size_t index){
                            const auto segment=ValidateCollisionSegment(fullFloor,*portalCollision,from,target,portalOptions);
                            const bool heightMatch=std::abs(segment.reached[1]-target[1])<=10.f;
                            const char* failure="other";
                            switch(segment.failure){
                                case CollisionSegmentFailure::none:failure="none";break;
                                case CollisionSegmentFailure::missing_ground:failure="missing_ground";break;
                                case CollisionSegmentFailure::wall:failure="wall";break;
                                case CollisionSegmentFailure::object:failure="object";break;
                                case CollisionSegmentFailure::wall_and_object:failure="wall_and_object";break;
                                case CollisionSegmentFailure::other:break;
                            }
                            if(!firstSegment)validation<<',';
                            firstSegment=false;validation<<"{\"index\":"<<index<<",\"target\":["<<target[0]<<','<<target[1]<<','<<target[2]
                                <<"],\"reached\":["<<segment.reached[0]<<','<<segment.reached[1]<<','<<segment.reached[2]
                                <<"],\"steps\":"<<segment.completed_steps<<",\"failure\":\""<<failure<<'"'
                                <<",\"height_match\":"<<(heightMatch?"true":"false")<<'}';
                            from=segment.reached;
                            return segment.failure==CollisionSegmentFailure::none && heightMatch;
                        };
                        std::size_t index{};
                        for(const auto& portal:topology.portals){if(!validate(portal.midpoint,index++)){complete=false;break;}}
                        if(complete)complete=validate(topology.goal->position,index);
                        validation<<"],\"complete\":"<<(complete?"true":"false")<<"}\n";
                        if(!validation)throw std::runtime_error("floor portal validation write failed");
                    }
                    const auto result=ProbeCollisionRoute(floor,*collision,options);
                    std::ofstream out(o.logs/"collision-route-probe.json");if(!out)throw std::runtime_error("collision route probe output unavailable");
                    out<<"{\"scope\":\"bounded isolated collision snapshot; candidate requires real input replay\",\"floor_faces\":"<<localFloor.size()
                       <<",\"tested_edges\":"<<result.tested_edges<<",\"visited_nodes\":"<<result.visited_nodes
                       <<",\"nearest_distance\":"<<result.nearest_distance<<",\"nearest_point\":["<<result.nearest_point[0]<<','<<result.nearest_point[1]<<','<<result.nearest_point[2]<<']'
                       <<",\"missing_ground\":"<<result.missing_ground<<",\"blocked_wall\":"<<result.blocked_wall
                       <<",\"blocked_object\":"<<result.blocked_object<<",\"blocked_other\":"<<result.blocked_other
                       <<",\"found\":"<<(result.found?"true":"false")<<",\"points\":[";
                    bool first=true;for(const auto& point:result.points){
                        if(!first)out<<',';
                        first=false;out<<'['<<point[0]<<','<<point[1]<<','<<point[2]<<']';
                    }
                    out<<"]}\n";if(!out)throw std::runtime_error("collision route probe write failed");
                    running=false;
            };
            const auto groundTestPosition=[&](const std::array<float,3>& requested,const std::string& scene){
                    if(!h.arena || h.arena->description.world+"/"+h.arena->description.scene!=scene)
                        throw std::logic_error("test positioning fixture does not match the loaded scene");
                    if(!h.game_movement || !h.players.Prepared())throw std::logic_error("test positioning requires a live collision and player owner");
                    auto position=requested;
                    if(!h.game_movement->CheckPrimaryAndAdjust(position,100.f,100.f) || std::abs(position[1]-requested[1])>25.f)
                        throw std::logic_error("test positioning did not find nearby original ground");
                    return position;
            };
            const auto placeTestPlayer=[&](const std::array<float,3>& requested,const std::string& scene,
                                           std::string_view evidence){
                    const auto position=groundTestPosition(requested,scene);
                    const auto leader=h.players.Leader();const auto before=h.players.Slots()[leader].position;
                    h.players.SetPosition(leader,position);
                    std::ofstream receipt(o.logs/evidence);
                    if(!receipt)throw std::runtime_error("test positioning receipt unavailable");
                    receipt<<"{\"scope\":\"explicit private test positioning, followed by normal movement\",\"slot\":"<<o.load_slot
                        <<",\"scene\":"<<std::quoted(scene)<<",\"story\":"<<h.game_globals[0]
                        <<",\"before\":["<<before[0]<<','<<before[1]<<','<<before[2]<<"],\"requested\":["
                        <<requested[0]<<','<<requested[1]<<','<<requested[2]<<"],\"grounded\":["
                        <<position[0]<<','<<position[1]<<','<<position[2]<<"]}\n";
                    if(!receipt)throw std::runtime_error("test positioning receipt write failed");
            };
            const auto liveTeleportInbox=o.save_root/"commands";
            if(o.test_live_teleport)fs::create_directories(liveTeleportInbox);
            std::ofstream obstacleTrace;
            std::uint64_t lastObstacleSample{};
            if(!o.test_obstacle_trace.empty()){
                obstacleTrace.open(o.logs/"obstacle-live.jsonl",std::ios::trunc);
                if(!obstacleTrace)throw std::runtime_error("obstacle trace unavailable");
            }
            const auto applyTestPosition=[&]{placeTestPlayer(*o.test_position,o.test_position_scene,"test-position.json");};
            bool testStagePositionDone=false;
            const auto seedTestSession=[&]{
                if(o.test_game_seed){
                    h.crt_random.Seed(*o.test_game_seed,CrtRandomSite::game);
                    h.trace<<"test game seed after session initialization="<<*o.test_game_seed<<std::endl;
                }
            };
            const auto reportDatabaseError=[&](const DatabaseRecordError& error){
                h.trace<<"database request rejected: "<<error.what()<<std::endl;
                warnPlayer("无法读取游戏数据库 database.cpk。请检查游戏数据是否完整，或停用相关模组后重试。");
                if(!menu){
                    StopGame(h);
                    menu=createMenu();playMenuMusic();
                }
            };
            // Once the old scene has retired, a late failure restoring an actor
            // or scene must return to a usable slot picker, not exit the player.
            const auto reopenLoadList=[&](std::int32_t slot,const char* message){
                started=false;retainedSceneFrame=false;loading.reset();
                menu=createMenu();menu->MoveSelection(0);playMenuMusic();
                try{
                    openTitleLoadList(slot);
                    rmlViews.ShowLoadFailure(message);
                }catch(const std::exception&){
                    h.trace<<"title load warning unavailable slot="<<slot<<std::endl;
                    if(!o.hidden)SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING,"PAL4",message,window);
                }
            };
            const auto loadSelectedSlot=[&](std::int32_t slot,bool startup=false){
                bool restored=false;
                const auto rejectLoad=[&](const std::exception& error,const char* message){
                    h.trace<<"save load failed slot="<<slot<<" stage="<<(restored?"media":"load")
                           <<" error="<<error.what()<<std::endl;
                    // LoadChapterSave retires a partial session itself.
                    if(restored)StopGame(h);
                    reopenLoadList(slot,message);
                };
                try{
                    LoadChapterSave(h,o.save_root,slot);
                    restored=true;
                    if(startup)seedTestSession();
                    media=createMedia();
                    started=true;
                    return true;
                }catch(const SaveValidationError& error){
                    rejectLoad(error,SaveIssueWarning(error.issue));
                }catch(const DatabaseRecordError& error){
                    rejectLoad(error,kDatabaseUnavailable);
                }catch(const std::exception& error){
                    rejectLoad(error,restored?"游戏媒体初始化失败，请重试。":kSaveInvalidData);
                }
                return false;
            };
            try{
                if(o.continue_background){
                    menu.reset();
                    const auto rejectResume=[&](const std::exception& error,const char* message){
                        h.trace<<"background resume failed: "<<error.what()<<std::endl;
                        StopGame(h);
                        reopenLoadList(0,message);
                        if(o.hidden)result=5;
                    };
                    try {
                        h.recovery->Load(h,o.save_root);
                        media=createMedia();started=true;
                    } catch(const DatabaseRecordError& error) {
                        rejectResume(error,kDatabaseUnavailable);
                    } catch(const SaveValidationError& error) {
                        rejectResume(error,SaveIssueWarning(error.issue));
                    } catch(const std::exception& error) {
                        rejectResume(error,"后台进度恢复失败。请尝试读取手动存档或恢复备份。");
                    }
                }
                else if(o.start){menu_audio.reset();menu.reset();BeginNewGame(h);seedTestSession();media=createMedia();started=true;}
                else if(o.load_slot>=0){
                    menu_audio.reset();menu.reset();
                    // Unattended fixture failures must still fail the test,
                    // not wait indefinitely at an interactive warning.
                    if(o.hidden){
                        LoadChapterSave(h,o.save_root,o.load_slot);seedTestSession();media=createMedia();started=true;
                    }else (void)loadSelectedSlot(o.load_slot,true);
                }
                if(started && o.load_slot>=0 && !o.start && !o.continue_background){
                    if(o.test_loaded_story>=0 && h.game_globals[0]!=o.test_loaded_story)
                        throw std::logic_error("test checkpoint does not match the required story node");
                    if(o.test_m01_dragon_grass){
                        if(!h.inventory || h.inventory->CategoryCount(0u))
                            throw std::runtime_error("Dragon Grass replay needs a fixture with an empty healing category");
                        h.inventory->Add(3004u,12);
                        h.trace<<"test M01 healing stock 3004="<<h.inventory->Count(3004u)<<std::endl;
                    }
                    if(o.test_position && !o.test_position_after_savepoint && o.test_object_interact.empty())applyTestPosition();
                    if(o.test_collision_route_goal && o.test_collision_route_scene.empty())runCollisionRouteProbe();}
            }catch(const DatabaseRecordError& error){
                reportDatabaseError(error);
                if(o.hidden)result=5;
            }
            // Synchronous resource loading is not part of the requested
            // observation interval for a started/loaded game.
            if(started)previous=report=begin=Ticks();
            if(o.test_departure_from_save){
                departure_test=std::make_unique<TestChapterDepartureInputs>(o.test_departure_tail);
                story_log.open(o.logs/"chapter-story-inputs.jsonl",std::ios::trunc);
                if(!story_log)throw std::runtime_error("departure trace unavailable");
                story_log<<(o.test_departure_tail
                    ? "{\"scope\":\"Q01/N02 11500 original-save tail only; preceding M01 and Q01 segments not observed\"}\n"
                    : "{\"scope\":\"original-save departure segment only; not full NewGame chapter acceptance\"}\n");
            }
#ifdef __SWITCH__
            profile::recorder.enabled=o.profile_frames || o.load_slot==90;
            if(profile::recorder.enabled.load(std::memory_order_relaxed))
                pal4::vulkan::SetVulkanAtomicProfiling(vulkanPlatform->Backend(),true);
#else
#ifdef PAL4_OHOS
            // [PAL4_OHOS 路线] 按需诊断开关：logs/profile.enable 存在时开启逐帧 CPU 剖析，
            // 结果写入 runtime.log 的 "frame profile ms=" 行；默认关闭，不影响正式性能。
            const bool ohosProfile=fs::exists(o.logs/"profile.enable");
            profile::recorder.enabled=ohosProfile;
            if(ohosProfile)pal4::vulkan::SetVulkanAtomicProfiling(vulkanPlatform->Backend(),true);
#else
            profile::recorder.enabled=o.profile_frames;
#endif
#ifdef __ANDROID__
            if(o.profile_frames)pal4::vulkan::SetVulkanAtomicProfiling(vulkanPlatform->Backend(),true);
#endif
#endif
#ifndef PAL4_R36S
            std::unique_ptr<GameFeedback> feedback;
#ifdef PAL4_SWITCH_LAUNCHER_OVERLAY
            std::unique_ptr<pal4::switch_game::DebugOverlay> switchOverlay;
            if(host.UseLauncherOverlay() && !o.hidden && !o.self_test){
                try{
                    auto settings=pal4::switch_game::LauncherSettings::Load(o.save_root);
                    if(settings.fps || settings.graph || settings.debug)
                        switchOverlay=std::make_unique<pal4::switch_game::DebugOverlay>(settings);
                }catch(const std::exception& error){h.trace<<"Switch overlay unavailable: "<<error.what()<<std::endl;}
            }
#endif
#ifdef PAL4_DESKTOP_PANEL
            DesktopPanel panelControls;
#elif defined(PAL4_GAME_PANEL)
            auto& panelControls=host;
#ifdef PAL4_IOS
            std::unique_ptr<ApplePanel> applePanel;
            if(appleSettings.active)applePanel=std::make_unique<ApplePanel>();
#endif
#endif
            if(!o.hidden && !o.self_test){
                try{
                    feedback=std::make_unique<GameFeedback>(vulkanPlatform->UiContext(),o.save_root/".openpal4-tester");
#ifdef PAL4_DESKTOP_PANEL
                    panelControls.Enable(o.save_root);
#endif
                }catch(const std::exception& error){h.trace<<"feedback unavailable: "<<error.what()<<std::endl;}
            }
            struct FeedbackOverlayBinding {
                RenderDevice& device;
                ~FeedbackOverlayBinding(){pal4::vulkan::SetMainFrameOverlay(device,{});}
            } feedbackBinding{backend->device()};
            if(feedback
#ifdef PAL4_SWITCH_LAUNCHER_OVERLAY
               || switchOverlay
#endif
            )pal4::vulkan::SetMainFrameOverlay(backend->device(),[&]{
                try{
                    if(feedback && feedback->TakeCaptureRequest()){
                        FeedbackSnapshot state;
#if defined(__ANDROID__)
                        state.platform=FeedbackPlatform::android;
#elif defined(PAL4_IOS)
                        state.platform=FeedbackPlatform::ios;
#elif defined(PAL4_DESKTOP_MACOS)
                        state.platform=FeedbackPlatform::macos;
#elif defined(PAL4_DESKTOP_LINUX)
                        state.platform=FeedbackPlatform::linux_desktop;
#elif defined(__SWITCH__)
                        state.platform=FeedbackPlatform::switch_console;
                        // [PAL4_OHOS 路线] 问题反馈快照的 platform 字段取 harmonyos。
#elif defined(PAL4_OHOS)
                        state.platform=FeedbackPlatform::harmonyos;
#endif
#ifdef PAL4_FEEDBACK_VERSION
                        state.version=PAL4_FEEDBACK_VERSION;
#elif defined(PAL4_LAUNCHER_VERSION)
                        state.version=PAL4_LAUNCHER_VERSION;
#elif defined(PAL4_TEST_VERSION)
                        state.version=PAL4_TEST_VERSION;
#endif
                        if(FeedbackIdentifier(o.feedback_version,40))state.version=o.feedback_version;
                        state.title=!started;
                        state.load=menu && menu->LoadWindowVisible();
                        if(state.title){
                            if(state.load){
                                const auto load=menu->ObserveLoadWindow();
                                state.page=load.failure_visible?"title_load_failed":
                                    load.confirmation_visible?"title_load_confirm":"title_load";
                            }
                            else if(settingsMenuOpen)state.page="title_settings";
                            else if(pictureGallery)state.page="picture_gallery";
                            else if(movieGallery)state.page="movie_gallery";
                            else if(quiz)state.page="quiz";
                            else if(cast)state.page="cast";
                            else if(about)state.page="about";
                        }
                        if(started && h.arena){
                            state.world=h.arena->description.world;
                            state.scene=h.arena->description.scene;
                            state.story=h.game_globals[0];
                            if(const auto actor=h.controller.State().actor;actor && *actor<h.players.Slots().size())
                                state.position=h.players.Slots()[*actor].position;
                        }
                        state.menu=rmlSystem && rmlSystem->Active();
                        state.save=savePointOwner && savePointOwner->Active();
                        state.dialogue=h.dialog && h.dialog->Visible();
                        state.tutorial=ui.TutorialVisible();
                        state.combat=h.application_states && h.application_states->CurrentStateId()==3u;
                        if(state.menu && rmlSystemViews){
                            const auto panel=rmlSystemViews->Observe();
                            state.load=state.load || panel.settingsStorage==2u;
                            state.save=state.save || panel.settingsStorage==1u;
                            constexpr std::array<std::string_view,8> pages{
                                "system","party","inventory","equipment","magic","forging","quests","settings"};
                            if(panel.selected<pages.size())state.page=pages[panel.selected];
                            if(panel.loadConfirmVisible)state.page="load_confirm";
                        }
                        if(state.combat && rmlCombatFactory){
                            const auto combat=rmlCombatFactory->ObserveInput();
                            state.combat_selector=combat.selector.visible;
                            state.target=combat.target_active;
                            if(combat.result_step)state.page="combat_result";
                            else if(state.target)state.page="combat_target";
                            else if(state.combat_selector)state.page=combat.selector.item?"combat_items":"combat_abilities";
                        }
                        if(h.story_choice.View().visible)state.page="story_choice";
                        else if(rmlHelpState && rmlHelpState->Active())state.page="help";
                        else if(h.world_map.View().visible)state.page="world_map";
                        else if(rmlStore.Page()==StorePage::trade)state.page="shop";
                        else if(media && media->PlayingMovie())state.page="movie";
                        const auto area=pal4::vulkan::ActiveViewport(backend->device()).extent;
                        const double scale=std::min(1.0,1280.0/std::max(area.width,area.height));
                        const int w=std::max(1,int(std::lround(area.width*scale)));
                        const int ht=std::max(1,int(std::lround(area.height*scale)));
                        auto frame=std::make_shared<pal4::vulkan::PendingFrameCapture>(
                            vulkanPlatform->NativeHost(),backend->device(),w,ht);
                        pal4::vulkan::SetFrameCaptureHooks(backend->device(),[frame]{frame->Record();},
                            [&,frame,state,w,ht]{
                                try{feedback->Open(state,frame->Complete(),w,ht);}
                                catch(const std::exception& error){h.trace<<"feedback capture unavailable: "<<error.what()<<std::endl;}
                            });
                        return; // Capture only the game; exclude the feedback control.
                    }
                    uiFrames.Draw([&]{
                        const auto size=vulkanPlatform->UiContext().GetDimensions();
                        if(feedback)feedback->Draw(size.x,size.y);
#ifdef PAL4_SWITCH_LAUNCHER_OVERLAY
                        if(switchOverlay)switchOverlay->Draw(vulkanPlatform->NativeHost(),size.x,size.y,
                            started && !h.loading_visible && h.players.Prepared() && !(media && media->PlayingMovie()),
                            feedback && feedback->IsOpen());
#endif
#ifdef PAL4_DESKTOP_PANEL
                        panelControls.Draw(size.x,size.y,window,feedback->IsOpen(),started);
#elif defined(PAL4_IOS)
                        if(applePanel)applePanel->Draw(size.x,size.y,window,feedback->IsOpen(),started);
#endif
                    });
                    // [PAL4_OHOS 路线] 把反馈面板开关状态同步给 ArkTS 输入桥。
#ifdef PAL4_OHOS
                    pal4::sdl_game::NotifyHarmonyFeedbackState(feedback->IsOpen());
#endif
                }catch(const std::exception& error){h.trace<<"feedback frame unavailable: "<<error.what()<<std::endl;}
            });
#endif
#ifdef __SWITCH__
            pal4::switch_game::TapEvents taps;
#endif
            while(running && host.Poll(h.trace)){
                if(h.recovery && host.ConsumeBackgroundSaveRequest())background.Request(saveBackground);
                profile::FrameScope frameProfile;
#ifdef PAL4_SWITCH_BENCHMARK
                if(auto* trial=pal4::switch_game::bench::activeSurvey)trial->Step(h);
#endif
                pal4::vulkan::SetVulkanReducedDetail(vulkanPlatform->Backend(),playerOptions.ReducedDetail());
                // Camera projections track the output aspect while preserving
                // the 600-unit reference height used by gameplay overlays.
                const auto outputExtent=vulkanPlatform->NativeHost().extent();
                if(outputExtent.width && outputExtent.height){
                    h.width=std::max(1,int(std::lround(600.0*outputExtent.width/outputExtent.height)));
                    h.height=600;
                }
                const bool testObjectStoryMatches=o.test_object_story<0 || h.game_globals[0]==o.test_object_story;
                const bool testSceneInteraction=!o.test_npc_dialogue.empty() || !o.test_activate_object.empty();
                const bool testInteractionScriptIdle=h.game &&
                    ((h.game->State()==ScriptState::finished && h.game->Depth()==1) ||
                     (h.game->State()==ScriptState::idle && h.game->Depth()==0));
                if(o.test_live_teleport){
                    const auto request=liveTeleportInbox/"teleport.request";
                    const auto claimed=liveTeleportInbox/"teleport.processing";
                    std::error_code claimError;
                    const bool mayClaim=!fs::exists(claimed);
                    if(mayClaim)fs::rename(request,claimed,claimError);
                    if(mayClaim && !claimError){
                        std::string scene, extra;
                        std::int32_t story{};
                        std::array<float,3> requested{};
                        std::array<float,3> grounded{};
                        const char* status="rejected";
                        const char* reason="malformed_request";
                        std::uint32_t id{};
                        const auto acknowledge=[&]{
                            return liveTeleportInbox/("teleport."+std::to_string(id)+".ack.json");
                        };
                        {
                            std::ifstream input(claimed);
                            if(fs::file_size(claimed)<=256 && input>>id>>scene>>story>>
                               requested[0]>>requested[1]>>requested[2] && !(input>>extra) &&
                               id && std::isfinite(requested[0]) && std::isfinite(requested[1]) &&
                               std::isfinite(requested[2])){
                                const bool ready=started && h.arena && h.application_states &&
                                    h.application_states->CurrentStateId()==1u && !media->PlayingMovie() &&
                                    h.controller.State().enabled && testInteractionScriptIdle &&
                                    !(h.dialog && h.dialog->Visible()) && !ui.TutorialVisible() &&
                                    !h.story_choice.View().visible && !h.world_map.View().visible &&
                                    !h.save_point_active && h.error.empty();
                                if(fs::exists(acknowledge())){
                                    input.close();
                                    fs::remove(claimed);
                                    continue;
                                }
                                if(!ready || !ChapterWorldReady(h))reason="scene_not_ready";
                                else if(h.jump_key_held || h.jump_key_released ||
                                        (h.chapter_jump && h.chapter_jump->InFlight()))reason="jump_in_progress";
                                else if(h.game_globals[0]!=story ||
                                        h.arena->description.world+"/"+h.arena->description.scene!=scene)
                                    reason="scene_or_story_mismatch";
                                else{
                                    try{
                                        grounded=groundTestPosition(requested,scene);
                                        h.players.SetPosition(h.players.Leader(),grounded);
                                        status="applied";
                                        reason="grounded";
                                    }catch(const std::logic_error&){reason="ground_or_player_unavailable";}
                                }
                            }
                        }
                        const auto ack=acknowledge();
                        const auto temporary=liveTeleportInbox/"teleport.ack.tmp";
                        {
                            std::ofstream receipt(temporary);
                            receipt<<"{\"id\":"<<id<<",\"status\":"<<std::quoted(status)
                                   <<",\"reason\":"<<std::quoted(reason)<<",\"grounded\":["
                                   <<grounded[0]<<','<<grounded[1]<<','<<grounded[2]<<"]}\n";
                            if(!receipt)throw std::runtime_error("live teleport receipt write failed");
                        }
                        if(!fs::exists(ack))fs::rename(temporary,ack);
                        else fs::remove(temporary);
                        fs::remove(claimed);
                    }
                }
                if(testSceneInteraction && !testSceneInteractionSent && started && h.arena && h.scene_npcs && h.scene_objects &&
                   h.arena->description.world+"/"+h.arena->description.scene==o.test_position_scene &&
                   h.controller.State().enabled && testInteractionScriptIdle &&
                   !(h.dialog && h.dialog->Visible()) && !h.story_choice.View().visible &&
                   (o.route_plan.empty() || testSceneInteractionRouteArrived) && ++testSceneInteractionReady>=30){
                    const auto& player=h.players.Slots()[h.players.Leader()];
                    const auto sphere=player.actor?ActorBindSphere(*player.actor):std::nullopt;
                    if(!sphere)throw std::runtime_error("test interaction actor sphere missing");
                    const auto npc=h.scene_npcs->FindInteraction(player.position,[&](std::size_t n,std::size_t a){
                        const auto& distance=h.npc_distance.at(n);if(!distance)throw std::runtime_error("test NPC distance owner missing");return distance->CollisionAllowed(a);
                    });
                    const auto object=h.scene_objects->FindInteraction(player.position,(*sphere)[3]*2.f);
                    const bool matches=!o.test_npc_dialogue.empty()
                        ? npc && h.scene_npcs->States()[*npc].name==o.test_npc_dialogue
                        : !npc && object && h.scene_objects->States()[*object].name==o.test_activate_object;
                    if(!matches){
                        h.trace<<"test scene interaction selection npc="<<(npc?h.scene_npcs->States()[*npc].name:"(none)")
                               <<" object="<<(object?h.scene_objects->States()[*object].name:"(none)")
                               <<" position="<<player.position[0]<<','<<player.position[1]<<','<<player.position[2]<<std::endl;
                        throw std::runtime_error("test interaction selected a different target");
                    }
                    if(!o.test_activate_object.empty() && object && h.scene_objects->States()[*object].type==5){
                        testMachine.emplace().Start(h,h.scene_objects->States()[*object]);
                        if(!testMachine->RequiresItems())testMachine.reset();
                        else h.trace<<"test machine hint visible="<<(h.interaction_hints && h.interaction_hints->View().visible)<<std::endl;
                    }
                    SDL_Event e{};e.type=SDL_KEYDOWN;e.key.windowID=SDL_GetWindowID(window);e.key.state=SDL_PRESSED;e.key.keysym.sym=SDLK_SPACE;e.key.keysym.scancode=SDL_SCANCODE_SPACE;
                    if(SDL_PushEvent(&e)!=1)throw std::runtime_error("test interaction SDL key rejected");
                    e.type=SDL_KEYUP;e.key.state=SDL_RELEASED;if(SDL_PushEvent(&e)!=1)throw std::runtime_error("test interaction SDL release rejected");
                    if(o.test_npc_without_dialogue && h.game_services)testNpcActionCalls=h.game_services->calls;
                    testSceneInteractionSent=true;h.trace<<"test scene interaction SDL Space target="<<(!o.test_npc_dialogue.empty()?o.test_npc_dialogue:o.test_activate_object)<<std::endl;
                }
                if(testSceneInteractionSent){
                    if(h.dialog && h.dialog->Visible()){
                        testSceneInteractionDialogue=true;
                        if(Ticks()-testSceneInteractionLastConfirm>=150){
                            SDL_Event e{};e.type=SDL_KEYDOWN;e.key.windowID=SDL_GetWindowID(window);e.key.state=SDL_PRESSED;e.key.keysym.sym=SDLK_RETURN;e.key.keysym.scancode=SDL_SCANCODE_RETURN;
                            if(SDL_PushEvent(&e)!=1)throw std::runtime_error("test dialogue SDL key rejected");
                            e.type=SDL_KEYUP;e.key.state=SDL_RELEASED;if(SDL_PushEvent(&e)!=1)throw std::runtime_error("test dialogue SDL release rejected");
                            testSceneInteractionLastConfirm=Ticks();
                        }
                    }
                    if(testMachine && h.scene_objects && h.arena && h.arena->description.world+"/"+h.arena->description.scene==o.test_position_scene){
                        if(!testInteractionScriptIdle)testMachineScriptStarted=true;
                        for(const auto& target:h.scene_objects->States())
                            if(target.name==o.test_activate_object){testMachine->Observe(h,target);break;}
                    }
                    const bool invoked=testMachine ? (testMachineScriptStarted && testMachine->Applied()) : testSceneInteractionDialogue ||
                        (o.test_npc_without_dialogue && h.game_services && h.game_services->calls>testNpcActionCalls);
                    if(invoked && h.arena && h.arena->description.world+"/"+h.arena->description.scene==o.test_position_scene &&
                       h.controller.State().enabled && testInteractionScriptIdle && !(h.dialog && h.dialog->Visible()))
                        testSceneInteractionDone=true;
                    if(testSceneInteractionDone && o.test_stop_story<0 && !testInn)running=false;
                }
                const bool testObjectModal=ui.TutorialVisible() || (h.dialog && h.dialog->Visible()) || h.story_choice.View().visible;
                if(o.test_position && !o.test_object_interact.empty() && !testObjectInteractionSent && started && h.arena && h.scene_objects &&
                   testObjectStoryMatches && !testObjectModal &&
                   h.arena->description.world+"/"+h.arena->description.scene==o.test_position_scene &&
                   h.controller.State().enabled && testInteractionScriptIdle &&
                   ++testObjectReadyFrames==10){
                    // Chapter initialization may place the leader. Position
                    // only after its startup script has released control and
                    // let the normal interaction scan acquire the target.
                    applyTestPosition();
                }
                const bool testObjectLeaderReady=o.test_object_leader<0 ||
                    h.players.Leader()==static_cast<unsigned>(o.test_object_leader);
                if(!testObjectLeaderReady && !testObjectLeaderSwitchSent && testObjectReadyFrames>=30 &&
                   h.controller.State().enabled && testInteractionScriptIdle && !testObjectModal){
                    SDL_Event event{};event.type=SDL_KEYDOWN;event.key.windowID=SDL_GetWindowID(window);
                    event.key.state=SDL_PRESSED;event.key.keysym.sym=SDLK_TAB;event.key.keysym.scancode=SDL_SCANCODE_TAB;
                    if(SDL_PushEvent(&event)!=1)throw std::runtime_error("test object leader SDL key rejected");
                    event.type=SDL_KEYUP;event.key.state=SDL_RELEASED;
                    if(SDL_PushEvent(&event)!=1)throw std::runtime_error("test object leader SDL release rejected");
                    testObjectLeaderSwitchSent=true;
                }
                // Explicit fixture placement moves the player before the camera and
                // the distance-dependent Atomic selection flags have caught up.
                if(!o.test_object_interact.empty() && !testObjectInteractionSent &&
                   testObjectStoryMatches && !testObjectModal && testObjectLeaderReady &&
                   (testObjectReadyFrames>=120 || testObjectRouteArrived) && h.arena && h.scene_objects &&
                   (!testClimbLowerRoute || (testClimbPassed && testObjectRouteArrived)) &&
                   (!h.interaction_hints || !h.interaction_hints->View().visible) &&
                   h.controller.State().enabled && testInteractionScriptIdle &&
                   h.arena->description.world+"/"+h.arena->description.scene==o.test_position_scene){
                    const auto& objects=h.scene_objects->States();
                    const auto found=std::find_if(objects.begin(),objects.end(),[&](const auto& object){return object.name==o.test_object_interact;});
                    if(found==objects.end()){
                        testObjectBoundary="object_missing";
                        break;
                    }
                    testObjectPickup.Start(h,*found);
                    if(!found->visible || !found->active || !found->uses){
                        testObjectBoundary="object_unavailable";
                        break;
                    }
                    const auto& player=h.players.Slots()[h.players.Leader()];
                    const float dx=player.position[0]-found->position[0],dz=player.position[2]-found->position[2];
                    if(std::hypot(dx,dz)>100.f){
                        testObjectBoundary="outside_approach_bound";
                        break;
                    }
                    const auto sphere=player.actor?ActorBindSphere(*player.actor):std::nullopt;
                    const auto selected=sphere?h.scene_objects->FindInteraction(player.position,(*sphere)[3]*2.f):std::nullopt;
                    h.trace<<"test object approach selected="<<(selected?objects[*selected].name:"(none)")
                           <<" requested="<<found->name<<std::endl;
                    if(o.test_object_story>=0 && (!selected || objects[*selected].name!=found->name)){
                        testObjectBoundary="different_interaction_target";
                        break;
                    }
                    if(h.scene_interaction){
                        h.trace<<"test object interaction before=";
                        h.scene_interaction->WriteReport(h.trace);h.trace<<std::endl;
                    }
                    SDL_Event e{};e.type=SDL_KEYDOWN;e.key.windowID=SDL_GetWindowID(window);e.key.state=SDL_PRESSED;
                    e.key.keysym.sym=SDLK_SPACE;e.key.keysym.scancode=SDL_SCANCODE_SPACE;
                    if(SDL_PushEvent(&e)!=1)throw std::runtime_error("test interaction SDL key rejected");
                    e.type=SDL_KEYUP;e.key.state=SDL_RELEASED;
                    if(SDL_PushEvent(&e)!=1)throw std::runtime_error("test interaction SDL release rejected");
                    h.trace<<"test object SDL Space name="<<o.test_object_interact<<" player="<<player.position[0]<<','<<player.position[1]<<','<<player.position[2]
                           <<" story="<<h.game_globals[0]<<std::endl;
                    testObjectInteractionSent=true;
                    testObjectInputAt=Ticks();
                    testObjectBoundary="no_verified_change";
                    testObjectPickup.Write(o.logs/"test-object-interact.json",o.test_object_interact,o.test_position_scene,true,"input_sent");
                }
                if(testObjectInteractionSent){
                    if(!h.arena || !h.scene_objects || h.arena->description.world+"/"+h.arena->description.scene!=o.test_position_scene){
                        testObjectBoundary="scene_changed";
                        break;
                    }
                    const auto objects=h.scene_objects->States();
                    const auto found=std::find_if(objects.begin(),objects.end(),[&](const auto& object){return object.name==o.test_object_interact;});
                    if(found==objects.end()){
                        testObjectBoundary="object_disappeared_from_roster";
                        break;
                    }
                    testObjectPickup.Observe(h,*found);
                    if(testObjectPickup.Applied()){
                        testObjectBoundary="reward_and_use_verified";
                        break;
                    }
                    if(Ticks()-testObjectInputAt>=10000u)break;
                }
                if(o.test_collision_route_goal && !o.test_collision_route_scene.empty() && h.arena &&
                   h.arena->description.world+"/"+h.arena->description.scene==o.test_collision_route_scene &&
                   h.controller.State().enabled && testInteractionScriptIdle){
                    runCollisionRouteProbe();
                    break;
                }
                {auto view=h.story_choice.View();const bool inn=view.visible && view.mode==pal4::portable::StoryChoiceMode::inn;
                 const bool common=view.visible && (view.mode==pal4::portable::StoryChoiceMode::common_select || view.mode==pal4::portable::StoryChoiceMode::common_message);
                 if(inn || common)view.visible=false;storyChoice.Synchronize(view);
                 std::array<std::string,3> labels{};if(inn)labels={h.interaction_text.at(278),h.interaction_text.at(189),h.interaction_text.at(30)};
                 rmlInn.Sync(inn,h.story_choice.View().inn_delegate_enabled,labels);
                 const auto& actual=h.story_choice.View();rmlCommon.Sync(common,actual.question,actual.common_x,actual.common_y,actual.mode==pal4::portable::StoryChoiceMode::common_message,actual.id);}
                if(testInn && h.inventory){
                    const bool ready=started && h.arena && h.controller.State().enabled && testInteractionScriptIdle && !(h.dialog && h.dialog->Visible());
                    testInn->Tick(testSceneInteractionSent,h.story_choice.View(),h.inventory->Money(),h.players,ready,[&](SDL_Keycode key){
                        SDL_Event e{};e.type=SDL_KEYDOWN;e.key.windowID=SDL_GetWindowID(window);e.key.state=SDL_PRESSED;e.key.keysym.sym=key;e.key.keysym.scancode=SDL_GetScancodeFromKey(key);
                        if(SDL_PushEvent(&e)!=1)throw std::runtime_error("test inn SDL key rejected");
                        e.type=SDL_KEYUP;e.key.state=SDL_RELEASED;if(SDL_PushEvent(&e)!=1)throw std::runtime_error("test inn SDL release rejected");
                    });
                    if(testInn->Complete()){testSceneInteractionDone=true;h.trace<<"test inn completed charge="<<o.test_inn_charge<<" before="<<testInn->BeforeMoney()<<" after="<<h.inventory->Money()<<std::endl;running=false;}
                }
                if(o.test_jump_hint && started){if(h.scene_ui.jump_hint_visible && !testJumpSeen){testJumpSeen=true;h.trace<<"test JumpHint entered"<<std::endl;}else if(testJumpSeen && !h.scene_ui.jump_hint_visible && !testJumpLeft){testJumpLeft=true;h.trace<<"test JumpHint left"<<std::endl;}}
                if(o.test_jump_action && started && testJumpSeen){
                    if(!testJumpTrace.is_open()){testJumpTrace.open(o.logs/"jump-action.jsonl",std::ios::trunc);if(!testJumpTrace)throw std::runtime_error("test jump trace unavailable");}
                    const auto& p=h.players.Slots()[h.players.Leader()].position;const bool flight=h.chapter_jump && h.chapter_jump->InFlight();
                    testJumpTrace<<"{\"phase\":"<<testJumpPhase<<",\"position\":["<<p[0]<<','<<p[1]<<','<<p[2]<<"],\"flight\":"<<(flight?"true":"false")<<",\"progress\":"<<h.scene_ui.jump_progress<<"}\n"<<std::flush;
                    SDL_Event e{};e.key.windowID=SDL_GetWindowID(window);e.key.keysym.sym=SDLK_SPACE;e.key.keysym.scancode=SDL_SCANCODE_SPACE;
                    if(testJumpPhase==0){e.type=SDL_KEYDOWN;e.key.state=SDL_PRESSED;if(SDL_PushEvent(&e)!=1)throw std::runtime_error("test jump press rejected");testJumpPhase=1;h.trace<<"test Jump SDL Space down"<<std::endl;}
                    else if(testJumpPhase==1 && ++testJumpHoldFrames>=40){e.type=SDL_KEYUP;e.key.state=SDL_RELEASED;if(SDL_PushEvent(&e)!=1)throw std::runtime_error("test jump release rejected");testJumpPhase=2;h.trace<<"test Jump SDL Space up"<<std::endl;}
                    else if(testJumpPhase==2 && flight){testJumpPhase=3;h.trace<<"test Jump flight observed"<<std::endl;}
                    else if(testJumpPhase==3 && !flight){testJumpPhase=4;h.trace<<"test Jump landing observed"<<std::endl;}
                }
                worldMap.Synchronize(h.world_map.View());
                if(o.test_world_map_destination>=0 && h.world_map.View().visible){
                    const auto& map=h.world_map.View();
                    if(testWorldMapFrame && !testWorldMapClicked && map.locations[static_cast<std::size_t>(o.test_world_map_destination)].enabled){
                        const auto box=worldMapPage->Rectangle("Btn"+std::to_string(o.test_world_map_destination+1));
                        if(box[2]<=0 || box[3]<=0)throw std::runtime_error("test WorldMap destination has no bounds");
                        int width{},height{};SDL_GetWindowSize(window,&width,&height);
                        const int x=static_cast<int>((box[0]+box[2]*.5f)*width/800.f),y=static_cast<int>((box[1]+box[3]*.5f)*height/600.f);
                        SDL_Event event{};event.type=SDL_MOUSEMOTION;event.motion.windowID=SDL_GetWindowID(window);event.motion.x=x;event.motion.y=y;
                        if(SDL_PushEvent(&event)!=1)throw std::runtime_error("test WorldMap motion rejected");
                        event={};event.type=SDL_MOUSEBUTTONDOWN;event.button.windowID=SDL_GetWindowID(window);event.button.button=SDL_BUTTON_LEFT;event.button.x=x;event.button.y=y;
                        if(SDL_PushEvent(&event)!=1)throw std::runtime_error("test WorldMap press rejected");
                        event.type=SDL_MOUSEBUTTONUP;if(SDL_PushEvent(&event)!=1)throw std::runtime_error("test WorldMap release rejected");
                        testWorldMapClicked=true;h.trace<<"test WorldMap SDL click destination="<<o.test_world_map_destination<<std::endl;
                    }else if(testWorldMapClicked && !testWorldMapConfirmed && map.prompt && map.pending && *map.pending==static_cast<std::size_t>(o.test_world_map_destination)){
                        SDL_Event event{};event.type=SDL_KEYDOWN;event.key.windowID=SDL_GetWindowID(window);event.key.state=SDL_PRESSED;event.key.keysym.sym=SDLK_RETURN;event.key.keysym.scancode=SDL_SCANCODE_RETURN;
                        if(SDL_PushEvent(&event)!=1)throw std::runtime_error("test WorldMap confirmation rejected");
                        testWorldMapConfirmed=true;h.trace<<"test WorldMap SDL confirmation queued"<<std::endl;
                    }
                }
                if(testRest && started && h.arena && h.game){
                    const auto& arena=h.arena->description;
                    const bool selectedHouse=arena.world==testRest->world && arena.scene==testRest->scene;
                    const bool freshExterior=arena.world=="Q01" && arena.scene=="Q01" && h.game_globals[0]==10300;
                    if(testRest->fresh_full_roster){
                        if(freshExterior && h.controller.State().enabled)testRest->fresh_outdoor_observed=true;
                        if(testRest->fresh_outdoor_observed && selectedHouse && h.game_globals[0]==10300)
                            testRest->fresh_house_reentered=true;
                        if((testRest->fresh_house_reentered && !selectedHouse) ||
                           (testRest->fresh_outdoor_observed && !selectedHouse && !freshExterior)){
                            testRest->boundary="wrong_rest_scene";break;
                        }
                    }else if(!selectedHouse){
                        testRest->boundary="wrong_rest_scene";break;
                    }
                }
                const bool restActive=testRest && h.game && (o.test_scene_rest>=0
                    ? h.game->ContainsCall(testRest->world,"void func2099()")
                    : h.game->ContainsActive(testRest->world,"void func2099()"));
                if(testRest && testRest->route_arrived){
                    if(testRest->fresh_full_roster && !testRest->fresh_house_reentered){
                        testRest->boundary="fresh_n01_reentry_not_observed";break;
                    }
                    if(o.test_scene_rest>=0 && h.game && h.game->ContainsCall("Q03","void func2013()"))testRest->outer_seen=true;
                    const bool idle=h.game && ((h.game->State()==ScriptState::finished && h.game->Depth()==1) ||
                        (h.game->State()==ScriptState::idle && h.game->Depth()==0));
                    const bool enabled=h.controller.State().enabled;
                    const auto& choice=h.story_choice.View();
                    if(!testRest->space_sent && enabled && idle && !choice.visible &&
                       (!h.interaction_hints || !h.interaction_hints->View().visible)){
                        const auto& leader=h.players.Slots()[h.players.Leader()];
                        testRest->position=leader.position;
                        const auto sphere=leader.actor?ActorBindSphere(*leader.actor):std::nullopt;
                        const auto selected=h.scene_events && sphere
                            ?h.scene_events->FindInteraction(leader.position,(*sphere)[3]*2.f,(*sphere)[3]*2.f):std::nullopt;
                        if(!selected || h.scene_events->States()[*selected].name!=testRest->event){
                            testRest->boundary="rest_event_not_selectable";
                            break;
                        }
                        if(o.test_scene_rest>=0){if(!h.player_equipment)throw std::runtime_error("scene rest diagnostic owner unavailable");
                            h.player_equipment->SetPlayerAttributes(-1,-1,50);testRest->diagnostic_half_vitals=true;
                            h.trace<<"test scene rest private diagnostic attributes=50 percent"<<std::endl;}
                        testRest->before=TestQ01Rest::Read(h.players);
                        SDL_Event event{};event.type=SDL_KEYDOWN;event.key.windowID=SDL_GetWindowID(window);
                        event.key.state=SDL_PRESSED;event.key.keysym.sym=SDLK_SPACE;event.key.keysym.scancode=SDL_SCANCODE_SPACE;
                        if(SDL_PushEvent(&event)!=1)throw std::runtime_error("test Q01 rest Space rejected");
                        event.type=SDL_KEYUP;event.key.state=SDL_RELEASED;
                        if(SDL_PushEvent(&event)!=1)throw std::runtime_error("test Q01 rest Space release rejected");
                        testRest->space_sent=true;
                    }
                    testRest->script_seen|=restActive;
                    testRest->locked_seen|=restActive && !enabled;
                    if(testRest->choice_sent && h.interaction_hints){
                        const auto& hint=h.interaction_hints->View();
                        testRest->hint_seen|=hint.visible && hint.duration==2.5f;
                    }
                    if(testRest->choice_sent && testRest->script_seen && !restActive && !choice.visible && idle && enabled){
                        testRest->restored=true;
                        testRest->observed_choice=choice.last_selection;
                        testRest->after=TestQ01Rest::Read(h.players);
                        testRest->passed=testRest->locked_seen && testRest->observed_choice==testRest->choice &&
                            (o.test_scene_rest<0 || (testRest->outer_seen && testRest->default_no_verified && testRest->diagnostic_half_vitals)) &&
                            testRest->RecoveredAsExpected();
                        testRest->boundary=testRest->passed?"rest_verified":"rest_receipt_mismatch";
                        break;
                    }
                }
                const bool restChoiceReady=testRest && testRest->space_sent && testRest->script_seen && restActive;
                if((o.test_story_choice_first || restChoiceReady) && !testStoryChoiceSent && h.story_choice.View().visible){
                    const int choiceIndex=restChoiceReady?testRest->choice:o.test_story_choice_index;
                    if(static_cast<std::size_t>(choiceIndex)>=h.story_choice.View().options.size())throw std::runtime_error("test story choice index unavailable");
                    if(restChoiceReady && o.test_scene_rest>=0){if(h.story_choice.View().default_selection!=1)throw std::runtime_error("scene rest default is not No");testRest->default_no_verified=true;}
                    SDL_Event event{};event.type=SDL_KEYDOWN;event.key.windowID=SDL_GetWindowID(window);
                    event.key.state=SDL_PRESSED;event.key.keysym.sym=SDLK_DOWN;event.key.keysym.scancode=SDL_SCANCODE_DOWN;
                    if(o.test_scene_rest<0)for(int i=0;i<choiceIndex;++i)if(SDL_PushEvent(&event)!=1)throw std::runtime_error("test story choice SDL key rejected");
                    const auto key=o.test_scene_rest>=0 && choiceIndex==1?SDLK_ESCAPE:SDLK_RETURN;
                    event.key.state=SDL_PRESSED;event.key.keysym.sym=key;event.key.keysym.scancode=SDL_GetScancodeFromKey(key);
                    if(SDL_PushEvent(&event)!=1)throw std::runtime_error("test story choice SDL key rejected");
                    h.trace<<"test story choice SDL_RETURN queued id="<<h.story_choice.View().id<<std::endl;
                    testStoryChoiceSent=true;
                    if(restChoiceReady)testRest->choice_sent=true;
                }
                // Preserve the first runtime failure before stack unwinding can
                // encounter a secondary active-Combat teardown failure.
                try {
                if(started && !rmlSystem && h.application_states && h.game_services){
#ifdef PAL4_ANDROID_DUAL_SCREEN
                    // Build the shared menu world during chapter startup, before the first tab tap.
                    if(SecondaryActive() && !systemBackground)
                        systemBackground=std::make_unique<pal4::vulkan::VulkanSystemBackground>(h,*backend);
#endif
                    auto views=CreateRmlChapterSystemPresentation(h,vulkanPlatform->UiContext(),uiAssets,uiReader,rmlViews,
                        [&](std::span<const std::uint8_t> pixels){vulkanPlatform->DrawSceneBackground(pixels);},
                        SceneRecoveryActions{
                            [&](std::int32_t skill){return rmlCombatFactory && rmlCombatFactory->SupportsSceneRecovery(skill);},
                            [&](std::int32_t skill,unsigned selected,bool whole_party){
                                return rmlCombatFactory && rmlCombatFactory->ApplySceneRecovery(skill,selected,whole_party);
                            },
                            [&](std::int32_t magic){return rmlCombatFactory && rmlCombatFactory->SupportsSceneMagic(magic);},
                            [&](std::int32_t magic,unsigned caster,unsigned selected){
                                return rmlCombatFactory && rmlCombatFactory->ApplySceneMagic(magic,caster,selected);
                            },
                            [&](std::uint32_t key,unsigned caster,std::optional<unsigned> target){
                                return rmlCombatFactory?rmlCombatFactory->SceneStunt(key,caster,target):
                                    pal4::portable::SceneStuntResult::unavailable;
                            }});
                    rmlSystemViews=views.get();
                    rmlSystemViews->SetWorldBackground([&](float elapsed) {
                        systemBackground->Draw(elapsed);
                    });
                    rmlSystemViews->EnableStorageLoad();
                    rmlSystemViews->EnableStorageSave();
                    rmlSystemViews->SetOptionsAudio(ApplyActiveMixerLevels);
                    rmlSystem=std::make_unique<ChapterSystemStateOwner>(h,std::move(views),[&]{return presenter.LatestSceneRgba();});
                }
                if(started && !rmlHelpState && h.application_states && h.game_services && h.settings_store){
                    ui.SetHudHelpAvailable(true);
#ifdef _WIN32
                    if(o.test_help_flow && !testHelp)testHelp=std::make_unique<SceneHelpInputDriver>(window,h.trace,o.save_root/"pal4-port.set");
#endif
                }
                if(started && !rmlPoetry && h.game && h.application_states && h.game_services)
                    rmlPoetry=std::make_unique<RmlChapterPoetry>(h,vulkanPlatform->UiContext(),uiAssets);
                if(started && !savePointOwner && h.application_states && h.game_services){
                    rmlSavePoint=std::make_unique<RmlSavePoint>(h,vulkanPlatform->UiContext(),uiAssets,uiReader,o.save_root,
                        [&](std::int32_t slot){savePointRequest=slot;},[&]{rmlSavePoint->Close();});
                    savePointOwner=std::make_unique<ChapterSavePointStateOwner>(h,ChapterSavePointPresentation{
                        [&]{const auto slot=o.test_save_point_slot>=0?static_cast<unsigned>(o.test_save_point_slot):h.global_settings?std::min(h.global_settings->Word(44),99u):0u;rmlSavePoint->Open(static_cast<std::int32_t>(slot));},
                        [&]{return rmlSavePoint->Presented();},[&]{rmlSavePoint->Draw(savePointFrameElapsed);},[&]{rmlSavePoint->Close();}});
                }
                if(started && !shopFoundry && h.application_states && h.game_services){
                    shopFoundry=std::make_unique<ChapterFoundryStateOwner>(h,ChapterFoundryPresentation{
                        [&]{
                            if(!shopForge)shopForge=CreateRmlChapterForgePresentation(h,vulkanPlatform->UiContext(),uiAssets,uiReader,
                                [&](ForgeOrigin){shopFoundry->RequestClose();});
                            shopForge->Open(ForgeOrigin::shop);
                        },
                        [&](float elapsed){shopForge->Update(elapsed);},
                        [&](float elapsed){shopForge->Draw(elapsed);},
                        [&]{if(shopForge)shopForge->Close();}});
                }
#ifdef __SWITCH__
                if(o.test_no_scene_retain && h.application_states && h.application_states->CurrentStateId()==9u)
                    throw std::logic_error("scene retention benchmark cannot enter SavePoint");
#endif
                if(const auto& stage=o.test_stage_position;stage && !testStagePositionDone &&
                   started && h.arena && h.game && h.application_states &&
                   h.application_states->CurrentStateId()==1u && ChapterWorldReady(h) &&
                   h.game_globals[0]==stage->story && h.arena->description.world+"/"+h.arena->description.scene==stage->scene &&
                   h.controller.State().enabled && h.game->State()==ScriptState::finished && h.game->Depth()==1 &&
                   !(h.dialog && h.dialog->Visible()) && !ui.TutorialVisible()){
                    placeTestPlayer(stage->position,stage->scene,"test-stage-position.json");
                    h.trace<<"test stage positioned scene="<<stage->scene<<" story="<<stage->story<<std::endl;
                    testStagePositionDone=true;
                }
                if(savePointOwner && !savePointOwner->Active())(void)savePointOwner->OpenFromPoint();
                const auto savePointScene=o.test_position_after_savepoint ? std::string_view(o.test_position_scene) :
                    o.test_save_point_scene.empty()?std::string_view("M14/1"):std::string_view(o.test_save_point_scene);
                if(o.test_save_point_slot>=0 && started && h.arena && savePointOwner &&
                   (o.test_stop_story<0 || o.test_stop_story==h.game_globals[0]) &&
                   h.arena->description.world+"/"+h.arena->description.scene==savePointScene &&
                   // Closing the menu can expose only one free-control frame
                   // before an encounter. Observe it without input throttling.
                   ((testSavePointPhase==5 && !savePointOwner->Active()) || ++testSavePointWait>=10)){
                    testSavePointWait=0;SDL_Keycode key=SDLK_UNKNOWN;
                    if(testSavePointPhase==0 && !savePointOwner->Active() && h.controller.State().enabled && h.game && h.game->State()==ScriptState::finished && h.scene_objects){
                        const auto& player=h.players.Slots()[h.players.Leader()];for(const auto& object:h.scene_objects->States())if(object.name==o.test_save_point_object && object.visible && object.active){const float x=player.position[0]-object.position[0],z=player.position[2]-object.position[2];if(x*x+z*z<45.f*45.f){
                            if(o.test_position_after_savepoint){std::ofstream health(o.logs/"savepoint-health.jsonl",std::ios::app);health<<"{\"phase\":\"before\",\"players\":[";bool first=true;for(const auto& slot:h.players.Slots()){if(!first)health<<',';first=false;health<<"{\"hp\":"<<slot.progress.hp<<",\"mp\":"<<slot.progress.mp<<'}';}health<<"]}\n";}
                            key=SDLK_SPACE;testSavePointPhase=1;}break;}
                    }else if(testSavePointPhase==1 && savePointOwner->Active()){if(o.test_position_after_savepoint){key=SDLK_ESCAPE;testSavePointPhase=5;}else{key=SDLK_RETURN;testSavePointPhase=2;}}
                    else if(testSavePointPhase==2 && savePointOwner->Active() && rmlSavePoint->PromptId()){key=SDLK_RETURN;testSavePointPhase=3;}
                    else if(testSavePointPhase==4 && savePointOwner->Active()){key=SDLK_ESCAPE;testSavePointPhase=5;}
                    else if(testSavePointPhase==5 && !savePointOwner->Active()){
                        testSavePointDone=true;testSavePointPhase=6;h.trace<<"test SavePoint returned Scene"<<std::endl;
                        if(o.test_position_after_savepoint){std::ofstream health(o.logs/"savepoint-health.jsonl",std::ios::app);health<<"{\"phase\":\"after\",\"players\":[";bool first=true;for(const auto& slot:h.players.Slots()){if(!first)health<<',';first=false;health<<"{\"hp\":"<<slot.progress.hp<<",\"mp\":"<<slot.progress.mp<<'}';}health<<"]}\n";applyTestPosition();}
                    }
                    if(key!=SDLK_UNKNOWN){SDL_Event e{};e.type=SDL_KEYDOWN;e.key.windowID=SDL_GetWindowID(window);e.key.state=SDL_PRESSED;e.key.keysym.sym=key;e.key.keysym.scancode=SDL_GetScancodeFromKey(key);if(SDL_PushEvent(&e)!=1)throw std::runtime_error("test SavePoint SDL key rejected");}
                }
                if(o.test_open_system && !testSystemOpened && retainedSceneFrame && rmlSystem && h.scene_ui.hud_visible && ui.HudSystemButtonInteractive() &&
                   (o.test_system_save_scene.empty() || (testSystemSceneFrames>=2 && h.arena &&
                    h.arena->description.world+"/"+h.arena->description.scene==o.test_system_save_scene &&
                    h.game && h.game->State()==ScriptState::finished && h.game->Depth()==1)) &&
                   !(h.dialog && h.dialog->View().visible) && !ui.TutorialVisible()){
                    const auto point=ui.HudSystemButtonCenter();int width{},height{};SDL_GetWindowSize(window,&width,&height);
                    const float scale=std::min(width/800.f,height/600.f);
                    const int x=static_cast<int>((width-800.f*scale)*.5f+point[0]*scale);
                    const int y=static_cast<int>((height-600.f*scale)*.5f+point[1]*scale);
                    SDL_Event move{};move.type=SDL_MOUSEMOTION;move.motion.windowID=SDL_GetWindowID(window);move.motion.x=x;move.motion.y=y;
                    SDL_Event down{};down.type=SDL_MOUSEBUTTONDOWN;down.button.windowID=SDL_GetWindowID(window);down.button.button=SDL_BUTTON_LEFT;down.button.x=x;down.button.y=y;
                    SDL_Event up=down;up.type=SDL_MOUSEBUTTONUP;up.button.type=SDL_MOUSEBUTTONUP;
                    if(SDL_PushEvent(&move)!=1 || SDL_PushEvent(&down)!=1 || SDL_PushEvent(&up)!=1)throw std::runtime_error("test System SDL event was rejected");
                    h.trace<<"test System HUD click logical="<<point[0]<<','<<point[1]<<" window="<<x<<','<<y<<std::endl;
                    testSystemOpened=true;
                }
#ifdef _WIN32
                if(o.test_system_back_input){
                    const bool active=rmlSystem && rmlSystem->Active();
                    if(testSystemBackPhase>0 && testSystemBackPhase<11 && !active)
                        throw std::runtime_error("test System back exited before reaching the toolbar");
                    if(testSystemBackPhase==11 && !active && started && h.application_states &&
                       h.application_states->CurrentStateId()==1u && h.controller.State().enabled && h.scene_ui.hud_visible && ++testSystemWait>=3){
                        h.trace<<"test System right-click returned toolbar to live Scene"<<std::endl;
                        // The retained frame still belongs to the first Scene visit.
                        // Require an actual new Scene draw (which also synchronizes
                        // the HUD) before querying its interactive button again.
                        retainedSceneFrame=false;
                        testSystemBackPhase=12;testSystemOpened=false;
                    }else if(testSystemBackPhase==15 && !started && menu){
                        h.trace<<"test System quit confirmation returned to title"<<std::endl;
                        testSystemBackPhase=16;running=false;break;
                    }else if(active && ++testSystemWait>=5){
                        testSystemWait=0;const auto observed=rmlSystemViews->Observe();
                        const auto key=[&](SDL_Keycode code){
                            SDL_Event e{};e.type=SDL_KEYDOWN;e.key.windowID=SDL_GetWindowID(window);
                            e.key.state=SDL_PRESSED;e.key.keysym.sym=code;e.key.keysym.scancode=SDL_GetScancodeFromKey(code);
                            if(SDL_PushEvent(&e)!=1)throw std::runtime_error("test System back key press rejected");
                            e.type=SDL_KEYUP;e.key.state=SDL_RELEASED;
                            if(SDL_PushEvent(&e)!=1)throw std::runtime_error("test System back key release rejected");
                        };
                        const auto mouse=[&](std::uint8_t button,std::array<float,2> point){
                            int width{},height{};SDL_GetWindowSize(window,&width,&height);
                            const auto pixels=pal4::rmlui::UiViewport(width,height).ToPixels(point[0],point[1]);
                            SDL_Event e{};e.type=SDL_MOUSEBUTTONDOWN;e.button.windowID=SDL_GetWindowID(window);
                            e.button.state=SDL_PRESSED;e.button.button=button;e.button.x=int(std::lround(pixels[0]));e.button.y=int(std::lround(pixels[1]));
                            if(SDL_PushEvent(&e)!=1)throw std::runtime_error("test System back mouse press rejected");
                            e.type=SDL_MOUSEBUTTONUP;e.button.state=SDL_RELEASED;
                            if(SDL_PushEvent(&e)!=1)throw std::runtime_error("test System back mouse release rejected");
                        };
                        const auto right=[&]{mouse(SDL_BUTTON_RIGHT,{400.f,300.f});};
                        const auto clickSetting=[&](unsigned button){mouse(SDL_BUTTON_LEFT,rmlSystemViews->SettingsButtonCenter(button));};
                        if(ui.TutorialVisible())key(SDLK_RETURN);
                        else switch(testSystemBackPhase){
                        case 0:if(observed.selected==1){key(SDLK_F2);++testSystemBackPhase;}break;
                        case 1:if(observed.propertyVisible){key(SDLK_ESCAPE);++testSystemBackPhase;}break;
                        case 2:if(observed.selected==0 && !observed.propertyVisible){
                            h.trace<<"test System Property Escape returned toolbar"<<std::endl;key(SDLK_F2);++testSystemBackPhase;
                        }break;
                        case 3:if(observed.propertyVisible){right();++testSystemBackPhase;}break;
                        case 4:if(observed.selected==0 && !observed.propertyVisible){
                            h.trace<<"test System Property right-click returned toolbar"<<std::endl;key(SDLK_F7);++testSystemBackPhase;
                        }break;
                        case 5:if(observed.selected==7){
                            if(observed.settingsStorage)key(SDLK_ESCAPE);else{clickSetting(2);++testSystemBackPhase;}
                        }break;
                        case 6:if(observed.settingsOptionsVisible){right();++testSystemBackPhase;}break;
                        case 7:if(observed.selected==7 && !observed.settingsOptionsVisible){
                            h.trace<<"test System Options mouse open and right-click return passed"<<std::endl;clickSetting(3);++testSystemBackPhase;
                        }break;
                        case 8:if(observed.settingsQuitConfirmVisible){right();++testSystemBackPhase;}break;
                        case 9:if(observed.selected==7 && !observed.settingsQuitConfirmVisible){
                            h.trace<<"test System quit prompt right-click cancelled"<<std::endl;key(SDLK_ESCAPE);++testSystemBackPhase;
                        }break;
                        case 10:if(observed.selected==0){right();++testSystemBackPhase;}break;
                        case 12:if(observed.selected==1){key(SDLK_F7);++testSystemBackPhase;}break;
                        case 13:if(observed.selected==7){
                            if(observed.settingsStorage)key(SDLK_ESCAPE);else{clickSetting(3);++testSystemBackPhase;}
                        }break;
                        case 14:if(observed.settingsQuitConfirmVisible){key(SDLK_RETURN);++testSystemBackPhase;}break;
                        }
                    }
                }
#endif
                if(o.test_system_flow && testSystemOpened && rmlSystem && rmlSystem->Active()){
                    const auto sendKey=[&](SDL_Keycode key){SDL_Event e{};e.type=SDL_KEYDOWN;e.key.windowID=SDL_GetWindowID(window);
                        e.key.state=SDL_PRESSED;e.key.keysym.sym=key;e.key.keysym.scancode=SDL_GetScancodeFromKey(key);
                        if(SDL_PushEvent(&e)!=1)throw std::runtime_error("test System SDL key rejected");};
                    const auto clickTab=[&](unsigned selector){
                        const auto point=rmlSystemViews->ToolbarButtonCenter(selector);int width{},height{};SDL_GetWindowSize(window,&width,&height);
                        const float scale=std::min(width/800.f,height/600.f);
                        const int x=static_cast<int>((width-800.f*scale)*.5f+point[0]*scale),y=static_cast<int>((height-600.f*scale)*.5f+point[1]*scale);
                        SDL_Event e{};e.type=SDL_MOUSEMOTION;e.motion.windowID=SDL_GetWindowID(window);e.motion.x=x;e.motion.y=y;
                        if(SDL_PushEvent(&e)!=1)throw std::runtime_error("test System toolbar mouse move rejected");
                        e={};e.type=SDL_MOUSEBUTTONDOWN;e.button.windowID=SDL_GetWindowID(window);e.button.button=SDL_BUTTON_LEFT;e.button.state=SDL_PRESSED;e.button.x=x;e.button.y=y;
                        if(SDL_PushEvent(&e)!=1)throw std::runtime_error("test System toolbar mouse down rejected");
                        e.type=SDL_MOUSEBUTTONUP;e.button.state=SDL_RELEASED;if(SDL_PushEvent(&e)!=1)throw std::runtime_error("test System toolbar mouse up rejected");
                    };
                    if(++testSystemWait>=5){testSystemWait=0;const auto observed=rmlSystemViews->Observe();
                        if(ui.TutorialVisible())sendKey(SDLK_RETURN);
                        else if(testSystemPhase==0 && observed.selected==1 && observed.visibleRoleCards){
                            h.trace<<"test System role cards="<<observed.visibleRoleCards<<std::endl;
                            for(const auto& card:observed.roleCards)if(card.visible){
                                if(card.player>=h.players.Slots().size() || !card.level || *card.level!=h.players.Slots()[card.player].progress.level || card.name!=h.players.Slots()[card.player].role.Text("RA_NAME"))
                                    throw std::runtime_error("test System role card does not match player data");
                                h.trace<<"test System role player="<<card.player<<" name="<<card.name<<" level="<<*card.level
                                    <<" hp="<<card.hp<<" mp="<<card.mp<<" rage="<<card.rage<<" experience="<<card.experience<<std::endl;
                            }
                            clickTab(2u);testSystemPhase=1;
                        }else if(testSystemPhase==1 && observed.selected==2 && observed.propertyVisible && observed.propertyRows && !observed.propertyDescription.empty()){
                            h.trace<<"test System property rows="<<observed.propertyRows<<" description="<<observed.propertyDescription<<std::endl;
                            clickTab(1u);testSystemPhase=2;
                        }else if(testSystemPhase==2 && observed.selected==1 && observed.visibleRoleCards){
                            if(rmlSystemViews->ToolbarButtonEnabled(4u)){clickTab(4u);testSystemPhase=3;}
                            else{sendKey(SDLK_F6);testSystemPhase=5;}
                        }else if(testSystemPhase==3 && observed.selected==4 && observed.magicVisible){
                            const auto& slots=h.players.Slots();const auto player=std::find_if(slots.begin(),slots.end(),[](const auto& slot){return slot.inventory_enabled;});
                            if(player==slots.end() || observed.magicRoleName!=player->role.Text("RA_NAME"))throw std::runtime_error("test System Stunt role name differs from the original role database");
                            if(h.game_entries.Get(20u).value_or(0)){sendKey(SDLK_2);testSystemPhase=4;}else{sendKey(SDLK_F6);testSystemPhase=5;}
                        }else if(testSystemPhase==4 && observed.selected==4 && observed.magicWaterSelected){
                            const auto& slots=h.players.Slots();const auto player=std::find_if(slots.begin(),slots.end(),[](const auto& slot){return slot.inventory_enabled;});
                            if(player==slots.end() || observed.magicRoleName!=player->role.Text("RA_NAME"))throw std::runtime_error("test System Magic role name differs from the original role database");
                            sendKey(SDLK_F6);testSystemPhase=5;
                        }else if(testSystemPhase==5 && observed.selected==6 && observed.missionVisible){
                            h.trace<<"test System mission rows="<<observed.missionRows<<" story_rows="<<observed.storyRows<<std::endl;
                            sendKey(SDLK_ESCAPE);testSystemPhase=6;
                        }else if(testSystemPhase==6){
                            sendKey(SDLK_ESCAPE);
                            if(observed.selected==0)testSystemPhase=7;
                        }
                    }
                }
                if((o.test_system_load || o.test_system_save_slot>=0) && testSystemOpened && !testSystemLoadDone && !testSystemSaveDone && rmlSystem && rmlSystem->Active() && ++testSystemWait>=5){
                    testSystemWait=0;const auto observed=rmlSystemViews->Observe();SDL_Keycode key=SDLK_UNKNOWN;
                    const bool saving=o.test_system_save_slot>=0;const int target=saving?o.test_system_save_slot:o.load_slot;
                    if(ui.TutorialVisible())key=SDLK_RETURN;
                    else if(testSystemPhase==0 && observed.selected==1){key=SDLK_F7;testSystemPhase=1;}
                    else if(testSystemPhase==1 && observed.selected==7){
                        if(observed.settingsStorage!=(saving?1u:2u))key=saving?SDLK_1:SDLK_2;else testSystemPhase=2;
                    }else if(testSystemPhase==2 && observed.settingsStorage==(saving?1u:2u)){
                        const int page=target/10,row=target%10;
                        if(observed.settingsPage<page)key=SDLK_RIGHT;else if(observed.settingsPage>page)key=SDLK_LEFT;
                        else if(observed.settingsHover<row)key=SDLK_DOWN;else if(observed.settingsHover>row)key=SDLK_UP;
                        else {key=SDLK_RETURN;testSystemPhase=3;}
                    }else if(testSystemPhase==3 && observed.loadConfirmVisible){key=SDLK_RETURN;testSystemPhase=4;}
                    if(key!=SDLK_UNKNOWN){SDL_Event e{};e.type=SDL_KEYDOWN;e.key.windowID=SDL_GetWindowID(window);
                        e.key.state=SDL_PRESSED;e.key.keysym.sym=key;e.key.keysym.scancode=SDL_GetScancodeFromKey(key);
                        if(SDL_PushEvent(&e)!=1)throw std::runtime_error("test System load SDL key rejected");}
                }
                if(o.test_chapter_story && h.game_services && !observed_services){
                    observed_services=h.game_services.get();original_magic_query=observed_services->check_magic_mastered;
                    if(!original_magic_query)throw std::runtime_error("magic query binding unavailable");
                    observed_services->check_magic_mastered=[&]{const bool result=original_magic_query();
                        const bool learned=partyMagic5000().second!=0u;
                        h.trace<<"observed script service161 result="<<result<<" magic5000="<<learned<<std::endl;
                        if(result && learned)service_161_true=true;
                        return result;};
                }
                if(started && !rmlCombatBootstrap){
                    vulkanGameOver=std::make_unique<pal4::vulkan::VulkanGameOver>(
                        h,*backend,[&]{vulkanLogoRequested=true;});
                    rmlCombatFactory=std::make_unique<pal4::vulkan::RmlCombatFactory>(
                        h,ui,*media,*vulkanPlatform,window,uiAssets,uiReader,o.test_combat_seed);
                    rmlCombatBootstrap=std::make_unique<pal4::portable::ChapterCombatBootstrap>(h,
                        [&]{jumpAudio.reset();
#ifdef __SWITCH__
                            if(!media)throw std::logic_error("Switch combat audio requires the media owner");
                            media->EnsureAudioOutput();
#endif
                            return rmlCombatFactory->Create();},
                        [&](pal4::portable::IChapterCombatApplication& app){rmlCombatFactory->Retire(app);});
                    rmlCombatBootstrap->PauseAudio(rmlCombatAudioPaused);
                }
                if(started && h.application_states){const auto state=h.application_states->CurrentStateId();
                    if(state && *state==2u && (!rmlSystem || !rmlSystem->Active()))
                        throw std::logic_error("active System state has no Rml presentation owner");
                    if(state && *state==3u)ui.RequireCombatUi();}
                bool key_a=false,key_b=false,key_x=false,capture=false,test_capture=false;
                bool field_leader_key=false;
#ifdef PAL4_ANDROID_DUAL_SCREEN
                const bool usePhysicalPad = controller.Active() && !playerOptions.ForceVirtualPad();
                auto secondary = BeginSecondaryFrame(h,usePhysicalPad,started ? rmlCombatFactory.get() : nullptr);
#endif
                int key_direction{},key_menu_horizontal{};
#if defined(_WIN32)
                unsigned trapCaptureFrame{};
#endif
#if PAL4_SDL_DESKTOP_INPUT
                float cameraMouseX{},cameraMouseY{};
                int cameraWheelSteps{};
#endif
                // [PAL4_OHOS 路线] 自由视角圆盘连续模拟量，替代右摇杆。
#ifdef PAL4_OHOS
                float ohosCameraStickX{},ohosCameraStickY{};
#endif
                bool testStoryTargetReady{},testLocalFloatReady{};
                bool testCombatBaselineCapture=false;
                if(o.test_stop_on_combat && started && rmlCombatFactory && h.application_states &&
                   h.application_states->CurrentStateId()==3u){
                    const auto observed=rmlCombatFactory->ObserveInput();
                    if(observed.available){
                        std::ofstream stopped(o.logs/"test-combat-stop.json");
                        stopped<<"{\"scope\":\"deliberate incomplete diagnostic for real early Combat shutdown\",\"phase\":"
                            <<observed.system_phase<<",\"actors\":"<<observed.actors.size()<<"}\n";
                        running=false;result=5;break;
                    }
                }
                if(combat_test && started){
                    const auto state=h.application_states?h.application_states->CurrentStateId():std::nullopt;
                    const auto observed=rmlCombatFactory?rmlCombatFactory->ObserveInput():CombatInputObservation{};
                    const bool diagnosticStorySurvival=TestM01ScriptedStory(o) &&
                        observed.configured_monster==2602u && observed.configured_turn==7u;
                    if(o.test_combat_party_hp100 && state==3u && observed.available &&
                       observed.system_phase>=2u && observed.system_phase<=5u &&
                       rmlCombatFactory && std::any_of(observed.actors.begin(),observed.actors.end(),
                           [](const auto& actor){return actor.player;}))
                        rmlCombatFactory->TestLockPartyHealth(100);
                    if(o.test_combat_restore_health && (testCombatHealthApplied || diagnosticStorySurvival) &&
                       observed.available && observed.system_phase>=2u && observed.system_phase<=5u){
                        bool needed=false;for(const auto& actor:observed.actors)if(actor.player && actor.hp>0 && actor.hp<actor.stats[0])needed=true;
                        if(needed){
                            rmlCombatFactory->TestRestoreLivingPlayerHealth();
                            const auto after=rmlCombatFactory->ObserveInput();
                            for(const auto& before:observed.actors)if(before.player && before.hp>0)
                                for(const auto& value:after.actors)if(value.actor==before.actor && value.hp!=before.hp)
                                    combat_test_log<<"{\"event\":\"test_player_health_restored\",\"actor\":"<<value.actor<<",\"before\":"<<before.hp<<",\"after\":"<<value.hp<<"}\n";
                            combat_test_log.flush();
                        }
                    }
                    if(o.test_combat_low_monster_hp && !testCombatHealthApplied && observed.available && observed.system_phase>=2u && !observed.actors.empty()){
                        combat_test_log<<"{\"event\":\"test_monster_health_before\",\"actors\":[";
                        bool first=true;for(const auto& actor:observed.actors)if(!actor.player){if(!first)combat_test_log<<',';first=false;combat_test_log<<"["<<actor.actor<<','<<actor.hp<<"]";}
                        combat_test_log<<"]}\n";combat_test_log.flush();
                        rmlCombatFactory->TestSetMonsterHealth(1);
                        const auto after=rmlCombatFactory->ObserveInput();
                        combat_test_log<<"{\"event\":\"test_monster_health_after\",\"actors\":[";
                        first=true;for(const auto& actor:after.actors)if(!actor.player){if(!first)combat_test_log<<',';first=false;combat_test_log<<"["<<actor.actor<<','<<actor.hp<<"]";}
                        combat_test_log<<"]}\n";combat_test_log.flush();testCombatHealthApplied=true;
                    }
                    if(o.test_combat_post_frames && h.scene_renderer && !testSceneObserverBound){
                        if(o.test_world_no_cull)h.scene_renderer->SetDiagnosticWorldCulling(SceneCulling::none);
                        else if(o.test_world_reverse_cull)h.scene_renderer->SetDiagnosticWorldCulling(SceneCulling::counter_clockwise);
                        h.scene_renderer->SetSubmissionObserver([&](ChapterSubmissionKind kind,std::size_t,const SceneSubmission& submission){
                            const auto index=static_cast<std::size_t>(kind)*2u+
                                (submission.stage==SceneSubmissionStage::drawn?1u:0u);
                            if(index>=testSceneSubmissions.size())throw std::logic_error("invalid chapter submission kind");
                            ++testSceneSubmissions[index];
                        });
                        testSceneObserverBound=true;
                    }
                    testSceneSubmissions.fill(0u);
                    const auto logScenePlayers=[&](const char* event){
                        combat_test_log<<"{\"event\":\""<<event<<"\",\"players\":[";
                        bool first=true;for(const auto& slot:h.players.Slots()){
                            if(!slot.inventory_enabled)continue;
                            if(!first)combat_test_log<<',';
                            first=false;
                            combat_test_log<<"{\"role\":"<<slot.role.Number("ROLE_ID")<<",\"hp\":"<<slot.progress.hp
                                <<",\"mp\":"<<slot.progress.mp<<",\"rage\":"<<slot.progress.rage
                                <<",\"experience\":"<<slot.progress.experience<<'}';
                        }
                        combat_test_log<<"],\"money\":"<<(h.inventory?h.inventory->Money():0)<<",\"items\":[";
                        first=true;if(h.inventory)for(const auto& item:h.inventory->Records()){
                            if(!first)combat_test_log<<',';
                            first=false;
                            combat_test_log<<"["<<item.id<<','<<item.count<<']';
                        }
                        combat_test_log<<"]}\n";combat_test_log.flush();
                    };
                    if(!testCombatPrebattleLogged && state && *state==1u){
                        logScenePlayers("scene_before_combat");testCombatPrebattleLogged=true;
                    }
                    if(o.test_combat_post_frames && !testCombatBaselineSaved && state && *state==1u && ChapterWorldReady(h)){
                        test_capture=true;testCombatBaselineCapture=true;testCombatBaselineSaved=true;
                    }
                    if(observed.available && observed.system_phase==6u)testCombatFinalActors=observed.actors;
                    if(o.test_combat_pointer){
                        if(!observed.available || observed.system_phase!=4u || !observed.control_started || observed.target_active)
                            testCombatPointerSent=false;
                        else if(!testCombatPointerSent)if(const auto point=rmlCombatFactory->AttackButtonCenter()){
                            int width{},height{};SDL_GetWindowSize(window,&width,&height);
                            const float scale=std::min(width/800.f,height/600.f);
                            if(scale<=0)throw std::logic_error("Combat test pointer viewport unavailable");
                            const int x=int(std::lround((width-800.f*scale)*.5f+(*point)[0]*scale));
                            const int y=int(std::lround((height-600.f*scale)*.5f+(*point)[1]*scale));
                            SDL_Event event{};event.type=SDL_MOUSEMOTION;event.motion.windowID=SDL_GetWindowID(window);event.motion.x=x;event.motion.y=y;
                            if(SDL_PushEvent(&event)!=1)throw std::runtime_error("Combat test pointer move rejected");
                            event={};event.type=SDL_MOUSEBUTTONDOWN;event.button.windowID=SDL_GetWindowID(window);event.button.button=SDL_BUTTON_LEFT;event.button.state=SDL_PRESSED;event.button.x=x;event.button.y=y;
                            if(SDL_PushEvent(&event)!=1)throw std::runtime_error("Combat test pointer down rejected");
                            event.type=SDL_MOUSEBUTTONUP;event.button.state=SDL_RELEASED;
                            if(SDL_PushEvent(&event)!=1)throw std::runtime_error("Combat test pointer up rejected");
                            combat_test_log<<"{\"event\":\"attack_pointer\",\"logical\":["<<(*point)[0]<<','<<(*point)[1]<<"],\"window\":["<<x<<','<<y<<"]}\n";combat_test_log.flush();
                            if(h.game_camera && width>0 && height>0){
                                const auto camera=h.game_camera->RenderPose(static_cast<float>(width)/height,2,GameCameraFit::preserve_vertical_widescreen);
                                combat_test_log<<"{\"event\":\"combat_camera_before_attack_pointer\",\"phase\":"
                                    <<observed.system_phase<<",\"control_actor\":"<<observed.control_actor
                                    <<",\"viewport\":["<<width<<','<<height<<"],\"combat_view_window\":["
                                    <<camera.viewWindow[0]<<','<<camera.viewWindow[1]<<"],\"cameras\":";
                                WriteGameCameraReport(combat_test_log,*h.game_camera);
                                combat_test_log<<"}\n";combat_test_log.flush();
                            }
                            testCombatPointerSent=true;
                        }
                    }
                    const bool assigned=h.application_states && h.application_states->CombatComposition().Requests().AssignedRequest();
                    const bool failed=!h.error.empty() || (h.game && h.game->State()==ScriptState::failed);
                    std::optional<TestScriptedCombatEvidence> scripted;
                    if(observed.available)scripted=TestScriptedCombatEvidence{observed.configured_monster,observed.configured_turn,observed.configured_result};
                    if(TestM01ScriptedStory(o) && !story_test && !testPreludeRandomActive && state==3u && assigned && scripted &&
                       scripted->monster_id==0u && scripted->turn_count==0u && scripted->configured_result==1u){
                        testPreludeRandomActive=true;
                        combat_test=std::make_unique<TestCombatInputs>(combat_test_log,window,TestCombatPolicy::random_victory,o.test_combat_input_interval);
                        combat_test_log<<"{\"event\":\"pre_memory_random_encounter\"}\n";
                    }
                    if(TestM01ScriptedStory(o) && !story_test && state==3u && assigned && scripted &&
                       scripted->monster_id==2579u && scripted->turn_count==4u && scripted->configured_result==2u){
                        route.reset();
                        story_test=std::make_unique<TestChapterStoryInputs>(o.departure_waypoints.empty());
                        story_combat=StoryCombat::first;
                        story_log.open(o.logs/"chapter-story-inputs.jsonl",std::ios::trunc);
                        if(!story_log)throw std::runtime_error("story trace unavailable");
                        story_log<<"{\"scope\":\""<<(o.load_slot>=0?"imported pre-memory save":"NewGame normal input")
                                 <<", two scripted fights and Magic lesson\"}\n";
                    }
                    const bool randomContinuation=observed.configured_monster==0u &&
                        observed.configured_turn==0u && observed.configured_result==1u;
                    if((continuousCombatRoute || ((post_combat_route || testObjectRouteCombat) && randomContinuation)) &&
                       !story_test && combat_test->Done() && combat_test->Success() &&
                       state==3u && assigned && observed.available){
                        combat_test_log<<(randomContinuation?"{\"event\":\"additional_random_encounter\"}\n":
                            "{\"event\":\"additional_scripted_encounter\"}\n");
                        combat_test_log.flush();
                        combat_test=std::make_unique<TestCombatInputs>(combat_test_log,window,TestCombatPolicy::random_victory,
                            o.test_combat_input_interval,continuousCombatRoute);
                        combat_test->SetExternalActions(o.test_combat_external_actions);
                        combat_test->SetContinuousRoute(continuousCombatRoute);
                        testCombatWritebackLogged=false;
                        testCombatFinalActors.clear();
                    }
                    std::optional<TestTutorialObservation> tutorial;
                    if(ui.TutorialVisible()){const auto view=h.tutorial->View();tutorial=TestTutorialObservation{view.generation,view.id};}
                    if(testFleeReentry){
                        const auto* control=h.controller.Initialized()?&h.controller.OriginalState().words:nullptr;
                        const bool invincible=control && (*control)[184]!=0u;
                        testFleeReentry->Tick({state?static_cast<int>(*state):-1,assigned,observed.available,failed,
                            tutorial.has_value(),observed.control_started,observed.target_active,observed.target_valid,
                            observed.system_phase,observed.control_actor,rmlCombatFactory?rmlCombatFactory->AttackButtonCenter():std::nullopt,
                            invincible,invincible?std::bit_cast<float>((*control)[185]):0.f});
                        if(testFleeReentry->Done())running=false;
                    }
                    const auto normalHealingItem=o.test_combat_heal_item && h.inventory &&
                        h.inventory->Count(o.test_combat_heal_item)?o.test_combat_heal_item:3000u;
                    const bool combatChanged=combat_test->Tick(state?static_cast<int>(*state):-1,
                        h.arena?h.arena->description.world:std::string{},assigned,failed,
                        rmlCombatFactory && rmlCombatFactory->ChoiceVisible(),observed,scripted,tutorial,
                        h.inventory?h.inventory->Count(3004u):0u,h.inventory?h.inventory->Count(normalHealingItem):0u,
                        o.test_combat_normal && !o.test_combat_party_hp100 && !o.test_combat_first_command &&
                            (o.test_stop_story>=0 || (o.test_loaded_story>=0 && !o.route_plan.empty())),normalHealingItem);
                    // Long CLI runs can keep the state trace without a GPU readback
                    // on every combat transition. Visual tests still capture by default.
                    test_capture=test_capture || (combatChanged && !o.test_combat_trace_only && !o.test_chapter_story &&
                        (!departure_test || o.test_combat_inputs));
                    if(combat_test->Done()){
                        if(combat_test->Success() && !testCombatWritebackLogged){
                            combat_test_log<<"{\"event\":\"battle_final_players\",\"players\":[";
                            bool first=true;for(const auto& actor:testCombatFinalActors)if(actor.player){
                                if(!first)combat_test_log<<',';
                                first=false;
                                combat_test_log<<"{\"role\":"<<actor.record_id<<",\"hp\":"<<actor.hp
                                    <<",\"mp\":"<<actor.mp<<",\"rage\":"<<actor.rage<<'}';
                            }
                            combat_test_log<<"]}\n";logScenePlayers("scene_after_combat");testCombatWritebackLogged=true;
                        }
                        if(!combat_test->Success()){
                            if(!story_test || state!=7u)running=false;
                            result=5;
                        }
                        else if(testPreludeRandomActive){
                            testPreludeRandomActive=false;
                            combat_test=std::make_unique<TestCombatInputs>(combat_test_log,window,o.test_combat_policy,o.test_combat_input_interval);
                            testCombatWritebackLogged=false;
                            testCombatFinalActors.clear();
                        }
                        else if(story_test || departure_test || testFleeReentry || testObjectRouteCombat || continuousCombatRoute ||
                                (o.test_combat_normal && o.test_stop_story>=0)){}
                        else if(!o.test_local_float.empty()){
                            if(!testLocalFloatBattleReturned){
                                std::ifstream plan(o.route_plan),waypoints(o.route_waypoints);
                                if(!plan || !waypoints)throw std::runtime_error("LocalFloat post-Combat route unavailable");
                                route=std::make_unique<pal4::graphics::test::SdlNormalRouteInput>(plan,waypoints,pal4::graphics::test::SdlRouteOrigin::original_save);
                                testLocalFloatBattleReturned=true;
                                combat_test_log<<"{\"event\":\"local_float_route_resumed\"}\n";combat_test_log.flush();
                            }
                        }
                        else if(o.post_combat_waypoints.empty()){
                            if(testCombatPostFrames<o.test_combat_post_frames){
                                ++testCombatPostFrames;test_capture=true;
                                combat_test_log<<"{\"event\":\"post_combat_frame\",\"index\":"<<testCombatPostFrames
                                    <<",\"capture\":"<<(combat_capture_index+1u)<<"}\n";combat_test_log.flush();
                                // The route's final report is taken at encounter handoff, before settlement.
                                if(testCombatPostFrames==o.test_combat_post_frames && h.monster_gameplay){
                                    std::ofstream report(o.logs/"monster-scene-after-combat.json");
                                    h.monster_gameplay->WriteReport(report);
                                    if(!report)throw std::runtime_error("post-combat monster report write failed");
                                }
                            }
                            else running=false;
                        }
                        else if(!post_combat_route){
                            std::ifstream points(o.post_combat_waypoints);
                            if(!points)throw std::runtime_error("post-Combat input file unavailable");
                            post_combat_route=std::make_unique<TestPostCombatRoute>(points);
                            post_combat_log.open(o.logs/"post-combat-inputs.jsonl",std::ios::trunc);
                            if(!post_combat_log)throw std::runtime_error("post-Combat trace unavailable");
                        }
                    }
                }
                if((story_test || departure_test) && started && !story_finished){
                    ChapterStoryObservation observation;
                    const auto state=h.application_states?h.application_states->CurrentStateId():std::nullopt;
                    observation.application_state=state?static_cast<int>(*state):-1;
                    observation.world=h.arena?h.arena->description.world:std::string{};
                    observation.area=h.arena?h.arena->description.scene:std::string{};
                    observation.controller_enabled=h.controller.State().enabled;
                    observation.script_idle=h.game &&
                        ((h.game->State()==ScriptState::finished && h.game->Depth()==1) ||
                         (h.game->State()==ScriptState::idle && h.game->Depth()==0));
                    observation.runtime_failed=!h.error.empty() || (h.game && h.game->State()==ScriptState::failed);
                    observation.dialog_visible=h.dialog && h.dialog->View().visible;
                    observation.tutorial_visible=ui.TutorialVisible();
                    observation.combat_request_assigned=h.application_states && h.application_states->CombatComposition().Requests().AssignedRequest();
                    const auto combat=rmlCombatFactory?rmlCombatFactory->ObserveInput():CombatInputObservation{};
                    if(combat.available){observation.configured_monster=combat.configured_monster;observation.configured_turn=combat.configured_turn;observation.configured_result=combat.configured_result;}
                    observation.combat_driver_kind=story_combat;
                    observation.combat_driver_generation=story_combat_generation;
                    observation.random_end_sequence_zero=story_random_end_zero;
                    if(story_combat!=StoryCombat::none && combat_test){observation.combat_driver_done=combat_test->Done();observation.combat_driver_success=combat_test->Success();}
                    if(rmlSystemViews && rmlSystem && rmlSystem->Active()){
                        const auto magic=rmlSystemViews->Observe();
                        observation.magic_visible=magic.magicVisible;
                        observation.magic_water_selected=magic.magicWaterSelected;
                        observation.magic_first_row_visible=magic.magicFirstRowVisible;
                        observation.magic_first_row_id=magic.magicFirstRowId;
                    }
                    const auto [partyMask,learnedMask]=partyMagic5000();
                    observation.player_has_magic_5000=learnedMask!=0u;observation.service_161_observed_true=service_161_true;
                    observation.magic_party_mask=partyMask;
                    observation.magic_5000_mask=learnedMask;
                    observation.global_mvar=h.game_globals[0];
                    const auto poetry=rmlPoetry?rmlPoetry->Observe():RmlChapterPoetry::Snapshot{};
                    observation.departure_poetry_1=poetry.sequence>0 && poetry.index==1;
                    observation.departure_poetry_1_completed=observation.departure_poetry_1 && poetry.completed;
                    if(media)departure_movie.Observe(media->MovieEvents());
                    observation.pal4b_started=departure_movie.Started();observation.pal4b_outcome=departure_movie.Outcome();
                    const auto sample=story_test?story_test->Sample(observation):departure_test->Sample(observation);
                    departure_route=sample.route;
                    std::ostringstream observed_story;
                    observed_story<<"\"phase\":"<<static_cast<unsigned>(sample.phase)<<",\"state\":"<<observation.application_state
                        <<",\"world\":"<<std::quoted(observation.world)<<",\"area\":"<<std::quoted(observation.area)<<",\"story\":"<<observation.global_mvar
                        <<",\"route\":"<<static_cast<unsigned>(sample.route)
                        <<",\"request_assigned\":"<<(observation.combat_request_assigned?"true":"false")
                        <<",\"monster\":"<<observation.configured_monster<<",\"turn\":"<<observation.configured_turn
                        <<",\"configured_result\":"<<observation.configured_result
                        <<",\"combat_driver\":"<<static_cast<unsigned>(story_combat)
                        <<",\"combat_generation\":"<<story_combat_generation
                        <<",\"combat_done\":"<<(observation.combat_driver_done?"true":"false")
                        <<",\"combat_success\":"<<(observation.combat_driver_success?"true":"false")
                        <<",\"dialog\":"<<(observation.dialog_visible?"true":"false")
                        <<",\"tutorial\":"<<(observation.tutorial_visible?"true":"false")
                        <<",\"magic_visible\":"<<(observation.magic_visible?"true":"false")
                        <<",\"water_selected\":"<<(observation.magic_water_selected?"true":"false")
                        <<",\"first_row_visible\":"<<(observation.magic_first_row_visible?"true":"false")
                        <<",\"first_row_id\":"<<observation.magic_first_row_id
                        <<",\"learned5000\":"<<(observation.player_has_magic_5000?"true":"false")
                        <<",\"magic_party_mask\":"<<observation.magic_party_mask<<",\"magic_5000_mask\":"<<observation.magic_5000_mask
                        <<",\"service161_true\":"<<(observation.service_161_observed_true?"true":"false");
                    observed_story<<",\"poetry_sequence\":"<<poetry.sequence<<",\"poetry_index\":"<<poetry.index
                        <<",\"poetry_visible\":"<<(poetry.visible?"true":"false")<<",\"poetry_completed\":"<<(poetry.completed?"true":"false")
                        <<",\"pal4b_started\":"<<(observation.pal4b_started?"true":"false")<<",\"pal4b_outcome\":"<<static_cast<unsigned>(observation.pal4b_outcome);
                    if(observed_story.str()!=last_story_observation || sample.key!=StoryKey::none){
                        last_story_observation=observed_story.str();
                        story_log<<"{\"elapsed_ms\":"<<(Ticks()-begin)<<','<<last_story_observation
                            <<",\"key\":"<<static_cast<unsigned>(sample.key)<<"}\n";story_log.flush();
                    }
                    if(sample.combat!=StoryCombat::none && (sample.combat!=story_combat || sample.combat_generation!=story_combat_generation)){
                        story_combat=sample.combat;story_combat_generation=sample.combat_generation;story_random_end_zero=false;
                        const auto policy=story_combat==StoryCombat::first?TestCombatPolicy::m01_first_scripted:
                            story_combat==StoryCombat::second?TestCombatPolicy::m01_second_scripted:TestCombatPolicy::random_victory;
                        combat_test=std::make_unique<TestCombatInputs>(combat_test_log,window,policy,o.test_combat_input_interval);
                        testCombatWritebackLogged=false;
                        testCombatFinalActors.clear();
                    }
                    if(sample.key!=StoryKey::none){SDL_Event e{};e.type=SDL_KEYDOWN;e.key.windowID=SDL_GetWindowID(window);e.key.state=SDL_PRESSED;
                        switch(sample.key){
                            case StoryKey::water:e.key.keysym.sym=SDLK_2;break;
                            case StoryKey::escape:e.key.keysym.sym=SDLK_ESCAPE;break;
                            case StoryKey::next_magic_player:e.key.keysym.sym=SDLK_RIGHT;break;
                            default:e.key.keysym.sym=SDLK_RETURN;break;
                        }
                        e.key.keysym.scancode=SDL_GetScancodeFromKey(e.key.keysym.sym);
                        if(SDL_PushEvent(&e)!=1)throw std::runtime_error("story keydown injection failed");
                        e.type=SDL_KEYUP;e.key.state=SDL_RELEASED;if(SDL_PushEvent(&e)!=1)throw std::runtime_error("story keyup injection failed");}
                    if(sample.finished){
                        story_finished=true;
                        story_log<<"{\"boundary\":"<<std::quoted(sample.boundary)<<",\"success\":"<<(sample.success?"true":"false")<<"}\n";story_log.flush();
                        if(!sample.success)result=5;
                        if(sample.success && o.test_departure_dwell_seconds)
                            departureDwellUntil=Ticks()+1000u*o.test_departure_dwell_seconds;
                        else {
                            stopStoryAfterGameOver=!sample.success && observation.application_state==7u;
                            if(!stopStoryAfterGameOver && (!sample.success || (o.test_stop_story<0 && !testTaiping)))running=false;
                        }
                    }
                }
#if defined(_WIN32)
                if(o.test_fast_dialogue && started && testFastDialoguePhase<4){
                    const auto queueFastKey=[&](SDL_Keycode key,Uint16 modifiers){
                        SDL_Event e{};e.type=SDL_KEYDOWN;e.key.windowID=SDL_GetWindowID(window);
                        e.key.state=SDL_PRESSED;e.key.keysym.sym=key;e.key.keysym.scancode=SDL_GetScancodeFromKey(key);e.key.keysym.mod=modifiers;
                        if(SDL_PushEvent(&e)!=1)throw std::runtime_error("fast dialogue test keydown failed");
                        e.type=SDL_KEYUP;e.key.state=SDL_RELEASED;
                        if(SDL_PushEvent(&e)!=1)throw std::runtime_error("fast dialogue test keyup failed");
                    };
                    const auto nowFast=Ticks();
                    if(testFastDialoguePhase==0 && ui.TutorialVisible() && nowFast-testFastTutorialLast>=500u){
                        queueFastKey(SDLK_RETURN,KMOD_NONE);testFastTutorialLast=nowFast;
                    }
                    if(h.dialog && h.dialog->View().visible && !ui.TutorialVisible() && !media->PlayingMovie()){
                        const auto view=h.dialog->View();
                        if(testFastDialoguePhase==0 && view.configured){
                            testFastFirstGeneration=view.generation;testFastFirstId=view.id;testFastFirstPage=view.page;
                            queueFastKey(SDLK_F10,KMOD_CTRL);testFastDialoguePhase=1;
                            h.trace<<"fast dialogue test enabled first="<<view.id<<" page="<<view.page<<std::endl;
                        }else if(testFastDialoguePhase==1 && tenfoldSpeed &&
                            (view.generation!=testFastFirstGeneration || view.id!=testFastFirstId || view.page!=testFastFirstPage)){
                            queueFastKey(SDLK_F10,KMOD_CTRL);testFastDialoguePhase=2;
                            h.trace<<"fast dialogue test advanced id="<<view.id<<" page="<<view.page<<std::endl;
                        }else if(testFastDialoguePhase==2 && !tenfoldSpeed){
                            testFastStopGeneration=view.generation;testFastStopId=view.id;testFastStopPage=view.page;
                            testFastStableSince=0;testFastDialoguePhase=3;
                        }else if(testFastDialoguePhase==3 && !tenfoldSpeed){
                            if(view.generation!=testFastStopGeneration || view.id!=testFastStopId || view.page!=testFastStopPage)
                                throw std::runtime_error("fast dialogue advanced after disabling speed");
                            if(view.configured && view.shown>=view.page_end){
                                if(!testFastStableSince)testFastStableSince=nowFast;
                                if(nowFast-testFastStableSince>=1500u){testFastDialoguePhase=4;
                                    h.trace<<"fast dialogue test passed paused id="<<view.id<<" page="<<view.page<<std::endl;running=false;}
                            }else testFastStableSince=0;
                        }
                    }else if(testFastDialoguePhase==3 && !tenfoldSpeed)
                        throw std::runtime_error("fast dialogue disappeared after disabling speed");
                }
#endif
                bool titleReadyForTestInput=true;
                auto titleTestKey=SDLK_RETURN;
#if defined(_WIN32)
                if(o.test_quiz_input){
                    titleReadyForTestInput=quizInputDriver && quizInputDriver->Complete();
                    if(testTitleAfterQuizMoves<6u)titleTestKey=SDLK_UP;
                }
#endif
                if(o.test_title_new_game && !testTitleNewGameSent && !started && menu && titleReadyForTestInput){
                    SDL_Event key{};key.type=SDL_KEYDOWN;key.key.windowID=SDL_GetWindowID(window);
                    key.key.state=SDL_PRESSED;key.key.keysym.sym=titleTestKey;key.key.keysym.scancode=SDL_GetScancodeFromKey(titleTestKey);
                    if(SDL_PushEvent(&key)!=1)throw std::runtime_error("title New Game press rejected");
                    key.type=SDL_KEYUP;key.key.state=SDL_RELEASED;
                    if(SDL_PushEvent(&key)!=1)throw std::runtime_error("title New Game release rejected");
                    testTitleNewGameSent=titleTestKey==SDLK_RETURN;
#if defined(_WIN32)
                    if(!testTitleNewGameSent)++testTitleAfterQuizMoves;
#endif
                }
#if defined(_WIN32)
                if(o.test_scene_camera_sweep && !cameraSweepDone && started && h.game_camera &&
                   h.application_states && h.application_states->CurrentStateId()==1u &&
                   h.controller.Initialized() && h.controller.State().enabled &&
                   !(h.dialog && h.dialog->View().visible) && !ui.TutorialVisible() &&
                   !h.story_choice.View().visible && !h.world_map.View().visible &&
                   !(savePointOwner && savePointOwner->Active()) && !(media && media->PlayingMovie())){
                    const auto now=Ticks();
                    const auto pose=h.game_camera->Pose();
                    if(!cameraSweepStart){
                        cameraSweepStart=now;
                        cameraSweepNext=now+400;
                        cameraSweepPreviousYaw=pose.angles[0];
                        cameraSweepPreviousDistance=pose.distance;
                    }
                    const auto delta=pose.distance-cameraSweepPreviousDistance;
                    const int direction=delta>0.05f?1:delta<-.05f?-1:0;
                    if(std::abs(pose.angles[0]-cameraSweepPreviousYaw)>0.01f)
                        cameraSweepPreviousDirection=0;
                    else if(direction){
                        if(cameraSweepPreviousDirection && direction!=cameraSweepPreviousDirection)
                            ++cameraSweepAlternations;
                        cameraSweepPreviousDirection=direction;
                    }
                    cameraSweepPreviousYaw=pose.angles[0];
                    cameraSweepPreviousDistance=pose.distance;
                    cameraSweepLog<<"{\"ms\":"<<now-cameraSweepStart<<",\"step\":"<<cameraSweepStep
                                  <<",\"yaw\":"<<pose.angles[0]<<",\"pitch\":"<<pose.angles[1]
                                  <<",\"target\":["<<pose.target[0]<<','<<pose.target[1]<<','<<pose.target[2]<<']'
                                  <<",\"distance\":"<<pose.distance<<",\"requested\":"<<pose.requested_distance
                                  <<",\"alternations\":"<<cameraSweepAlternations<<"}\n";
                    if(now>=cameraSweepNext){
                        if(cameraSweepStep &&
                           std::abs(std::remainder(pose.angles[0]-cameraSweepStepYaw,360.f)-5.f)>0.1f)
                            throw std::runtime_error("camera sweep drag did not rotate scene camera by five degrees");
                        cameraSweepMaxAlternations=std::max(cameraSweepMaxAlternations,cameraSweepAlternations);
                        if(cameraSweepStep==72){
                            cameraSweepDone=true;
                            h.trace<<"test scene camera sweep complete max_held_distance_reversals="
                                   <<cameraSweepMaxAlternations<<std::endl;
                            running=false;
                        }else{
                            SDL_Event drag{};
                            drag.type=SDL_MOUSEBUTTONDOWN;drag.button.windowID=SDL_GetWindowID(window);
                            drag.button.button=SDL_BUTTON_RIGHT;drag.button.state=SDL_PRESSED;
                            if(SDL_PushEvent(&drag)!=1)throw std::runtime_error("camera sweep right down rejected");
                            drag={};drag.type=SDL_MOUSEMOTION;drag.motion.windowID=SDL_GetWindowID(window);
                            drag.motion.state=SDL_BUTTON_RMASK;drag.motion.xrel=-20;
                            if(SDL_PushEvent(&drag)!=1)throw std::runtime_error("camera sweep motion rejected");
                            drag={};drag.type=SDL_MOUSEBUTTONUP;drag.button.windowID=SDL_GetWindowID(window);
                            drag.button.button=SDL_BUTTON_RIGHT;drag.button.state=SDL_RELEASED;
                            if(SDL_PushEvent(&drag)!=1)throw std::runtime_error("camera sweep right up rejected");
                            ++cameraSweepStep;
                            cameraSweepStepYaw=pose.angles[0];
                            cameraSweepNext=now+500;
                            cameraSweepAlternations=0;
                            cameraSweepPreviousDirection=0;
                        }
                    }
                }
#endif
                rmlStore.SetGamepadHints(controller.Active());
                rmlStore.Sync();
                rmlQuest.Sync();
                const auto statusVisible=[&]{return h.status_windows &&
                    (h.status_windows->Visible(1) || h.status_windows->Visible(2) || h.status_windows->Visible(3));};
                bool statusModalInput=statusVisible();
#if defined(__ANDROID__) || defined(__APPLE__)
                bool manualCombatInput=false;
#endif
#if defined(__ANDROID__) || defined(PAL4_IOS)
                const auto cancelTouchJump=[&]{
                    if(touchControls.Mode()==TouchControlMode::field && touchControls.Held(TouchButton::y) && h.chapter_jump)
                        h.chapter_jump->CancelCharge();
                };
                const auto configureTouch=[&]{
                    int width{},height{};
                    pal4::sdl_game::PointerSize(window,&width,&height);
                    const bool virtualPad=GamepadPolicy::ShowVirtualPad(touchView.has_value(),controller.Active(),playerOptions.ForceVirtualPad());
                    const auto corner=ui.SyncHudLayout(virtualPad ? HudLayoutMode::VirtualPad : HudLayoutMode::Classic);
                    host.ReserveHudCorner(corner.width,corner.height);
                    const bool field=virtualPad && started && !puzzleModal.Visible() && !jigsawModal.Visible() && h.arena && h.scene_ui.hud_visible &&
                        !statusModalInput && !statusVisible() &&
                        h.application_states && h.application_states->CurrentStateId()==1u &&
                        h.controller.Initialized() && h.controller.State().enabled &&
                        !(rmlSystem && rmlSystem->Active()) && !(rmlHelpState && rmlHelpState->Active()) &&
                        !(savePointOwner && savePointOwner->Active()) && !(vulkanGameOver && vulkanGameOver->Active()) &&
                        !(h.dialog && h.dialog->Visible()) && !h.story_choice.View().visible && !h.world_map.View().visible &&
                        !(rmlPoetry && rmlPoetry->Visible()) && !ui.TutorialVisible() && !ChapterTextWindowView(h).visible &&
                        !rmlStore.Active() && !rmlQuest.Active() && !rmlInn.Active() && !rmlCommon.Active() &&
                        !(rmlCombatFactory && rmlCombatFactory->ChoiceVisible()) && media && !media->PlayingMovie();
                    // The timed joint attack stays on the primary display even
                    // when the secondary screen owns command and menu input.
#ifdef PAL4_ANDROID_DUAL_SCREEN
                    const bool primaryCommands=!secondary.active;
#else
                    constexpr bool primaryCommands=true;
#endif
                    const bool battlePad=virtualPad && started && h.application_states &&
                        h.application_states->CurrentStateId()==3u && ui.CombatInputActive() &&
                        !ui.TutorialVisible() && rmlCombatFactory;
                    const bool combat=primaryCommands && battlePad && rmlCombatFactory->CanUseTouchCommands();
                    const auto mode=combat?TouchControlMode::combat:field?TouchControlMode::field:TouchControlMode::pointer;
#ifdef PAL4_IOS
                    const auto insets=IosTouchInsets(window);
                    if(mode!=touchControls.Mode() || width!=touchControls.Layout().width ||
                       height!=touchControls.Layout().height || insets!=touchControls.Insets())
                        cancelTouchJump();
                    touchControls.Configure(width,height,mode,field &&
                        (h.scene_ui.jump_hint_visible || h.scene_ui.progress_visible || h.controller.AlwaysJump()),insets);
#else
                    if(mode!=touchControls.Mode() || width!=touchControls.Layout().width || height!=touchControls.Layout().height)
                        cancelTouchJump();
                    touchControls.Configure(width,height,mode,field &&
                        (h.scene_ui.jump_hint_visible || h.scene_ui.progress_visible || h.controller.AlwaysJump()));
#endif
                    updateInteractionHint(field);
                    using PadPage=MobileVirtualPad::Page;
                    auto menuPad=PadPage::hidden;
                    if(virtualPad && started && !statusModalInput && !statusVisible() && !ui.TutorialVisible()){
                        if(shopFoundry && shopFoundry->Active())menuPad=PadPage::forge;
                        else if(rmlStore.Page()==StorePage::selector)menuPad=PadPage::shop;
                        else if(rmlStore.Page()==StorePage::trade)menuPad=PadPage::trade;
                        else if(primaryCommands && rmlSystem && rmlSystem->Active())menuPad=PadPage::menu;
                    }
                    const bool comboPad=customPad.Enabled() && battlePad && rmlCombatFactory->JointAttackPromptVisible();
                    const bool selectorPad=primaryCommands && customPad.Enabled() && battlePad && rmlCombatFactory->TouchSelectorVisible();
                    customPad.Sync(touchControls,background.Inactive() || (feedback && feedback->IsOpen()) ? PadPage::hidden :
                        comboPad?PadPage::combo:selectorPad?PadPage::selector:
                        combat?PadPage::combat:field?PadPage::field:menuPad);
                };
                configureTouch();
#endif
#ifdef PAL4_GAME_PANEL
                if(media && panelControls.ConsumeMovieSkip(media->MoviePlaybackId())){
#ifndef __ANDROID__
                    if(!media->SkipMovie("hold_button"))
#else
                    if(!media->SkipMovie("android_hold_button"))
#endif
                        throw std::logic_error("active movie could not be skipped");
                    panelControls.PresentMovieSkip(0);
                }
#endif
                const auto openSceneHelp=[&]{
                    if(!rmlHelpState){
                        rmlHelp=std::make_unique<RmlSceneHelp>(h,vulkanPlatform->UiContext(),uiAssets,uiReader,[&](std::uint32_t seed){h.game_random.Seed(seed);});
                        rmlHelpState=std::make_unique<RmlSceneHelpState>(h,*rmlHelp,[&](float dt){vulkanPlatform->DrawSceneBackground(presenter.LatestSceneRgba());rmlHelp->Draw(dt);});
                    }
                    if(!rmlHelpState->OpenFromHud())throw std::logic_error("Help state could not open from scene HUD");
                };
#ifdef PAL4_OHOS
                // [PAL4_OHOS 路线] 优先消费 ArkTS 播片跳过按钮的原生原子请求，
                // 不依赖 SDL 事件队列与 sdl2-compat 转换；冷启动主线程阻塞恢复后
                // 首帧即可完成跳过。
                if(pal4::sdl_game::ConsumeHarmonyMovieSkip()){
                    if(media && media->PlayingMovie()){
                        if(!media->SkipMovie("ohos_skip_button"))movieSkipQueued=true;
                    }
                }
#endif
                SDL_Event event;
#ifdef __SWITCH__
                taps.poll();
#endif
                while(
#if defined(__ANDROID__) || defined(PAL4_IOS)
                    touchControls.PopPointer(event) ||
#elif defined(__SWITCH__)
                    taps.pop(event) ||
#endif
                    SDL_PollEvent(&event)){
                    if(event.type==SDL_APP_WILLENTERBACKGROUND ||
                       (event.type==SDL_WINDOWEVENT && event.window.event==SDL_WINDOWEVENT_FOCUS_LOST)){
                        gamepadFocused=false;
                        if(statusModalInput)ui.StatusGamepad(false,false,false);
                    }else if(event.type==SDL_APP_DIDENTERFOREGROUND ||
                             (event.type==SDL_WINDOWEVENT && event.window.event==SDL_WINDOWEVENT_FOCUS_GAINED))
                        gamepadFocused=true;
                    if(h.recovery){
                        if(event.type==SDL_APP_WILLENTERBACKGROUND || event.type==SDL_APP_DIDENTERBACKGROUND){
                            // onPause normally precedes SDL's pause. Do not save twice or
                            // wait for a drawable surface to reappear to handle the request.
                            if(background.Suspend(saveBackground,host.ConsumeBackgroundSaveRequest())){
                                if(media)media->Pause(true);
                                if(menu_audio)menu_audio->Pause(true);
                                if(jumpAudio)jumpAudio->Pause(true);
#ifdef PAL4_IOS
                                movieTap.reset();
                                vulkanPlatform->NativeHost().WaitIdle();
#endif
                            }
                        }else if(event.type==SDL_APP_DIDENTERFOREGROUND && background.Resume()){
#ifdef PAL4_IOS
                            movieTap.reset();
                            vulkanPlatform->NativeHost().Resize();
#endif
                            if(media)media->Pause(false);
                            if(menu_audio)menu_audio->Pause(false);
                            if(jumpAudio)jumpAudio->Pause(false);
                            previous=report=Ticks();
                        }
#ifdef PAL4_DESKTOP_MACOS
                        if(event.type==SDL_WINDOWEVENT && event.window.windowID==SDL_GetWindowID(window)){
                            if(event.window.event==SDL_WINDOWEVENT_FOCUS_LOST || event.window.event==SDL_WINDOWEVENT_MINIMIZED)
                                background.LoseFocus(saveBackground);
                            else if(event.window.event==SDL_WINDOWEVENT_FOCUS_GAINED)
                                background.GainFocus();
                        }
                        // Play can progress while unfocused. Refresh on Cmd-Q/window close.
                        if(event.type==SDL_QUIT)background.Request(saveBackground);
#endif
                    }
#if defined(__ANDROID__) || defined(PAL4_IOS)
                    const bool virtualMenuInput=customPad.IsMenuInput(event);
                    if(customPad.Consume(event,touchControls))continue;
#endif
#ifdef __ANDROID__
                    if(event.type==SDL_CONTROLLERBUTTONDOWN || event.type==SDL_JOYBUTTONDOWN || event.type==SDL_JOYHATMOTION)
                        controller.ObserveButton(event);
#endif
#ifdef PAL4_DESKTOP_MACOS
                    controllerTilt.Handle(event);
                    if(event.type==SDL_APP_WILLENTERBACKGROUND || event.type==SDL_APP_DIDENTERFOREGROUND ||
                       (event.type==SDL_WINDOWEVENT && event.window.event==SDL_WINDOWEVENT_FOCUS_LOST)){
                        (void)pollCombatTilt(false);
                        manualCombatInput=true;
                    }
#endif
#ifndef PAL4_R36S
#ifdef PAL4_DESKTOP_PANEL
                    if(feedback && !feedback->IsOpen() && panelControls.HandleEvent(event,window))continue;
#elif defined(PAL4_IOS)
                    if(applePanel && feedback && !feedback->IsOpen() && applePanel->HandleEvent(event,window))continue;
#endif
#ifdef PAL4_SWITCH_LAUNCHER_OVERLAY
                    if(switchOverlay && switchOverlay->Handle(event))continue;
#endif
                    if(feedback && feedback->HandleEvent(event,window)){
#ifdef __SWITCH__
                        // Feedback consumes SDL events but the game also polls
                        // the pad. Don't pass the close press on to the title
                        // menu (B exits the game) or the scene underneath.
                        if(!feedback->IsOpen() && event.type==SDL_CONTROLLERBUTTONDOWN)
                            (void)controller.Sample();
#endif
                        continue;
                    }
#endif
#if defined(__ANDROID__) || defined(__APPLE__)
                    if(event.type==SDL_KEYDOWN || event.type==SDL_MOUSEBUTTONDOWN ||
                       event.type==SDL_MOUSEBUTTONUP || event.type==SDL_FINGERDOWN ||
                       event.type==SDL_FINGERUP || event.type==SDL_CONTROLLERBUTTONDOWN)
                        manualCombatInput=true;
#endif
#if !defined(__ANDROID__) && !defined(PAL4_IOS)
                    // Reconnect before a modal consumes the device notification.
                    if(event.type==SDL_CONTROLLERDEVICEADDED || event.type==SDL_CONTROLLERDEVICEREMOVED ||
                       event.type==SDL_JOYDEVICEADDED || event.type==SDL_JOYDEVICEREMOVED){
#ifdef _WIN32
                        if(testEquipmentPad){if(!controller.OpenTestInstance(testEquipmentPad->Instance()))throw std::runtime_error("test virtual controller disconnected");}
                        else
#endif
                            controller.Open();
                    }
#else
                    if(event.type==SDL_CONTROLLERDEVICEADDED || event.type==SDL_CONTROLLERDEVICEREMOVED ||
                       event.type==SDL_JOYDEVICEADDED || event.type==SDL_JOYDEVICEREMOVED ||
                       event.type==SDL_APP_DIDENTERFOREGROUND)
                        refreshAndroidGamepad();
                    if(event.type==SDL_APP_WILLENTERBACKGROUND || event.type==SDL_APP_DIDENTERFOREGROUND ||
                       (event.type==SDL_WINDOWEVENT && event.window.event==SDL_WINDOWEVENT_FOCUS_LOST))
                    {
                        (void)host.PollCombatTilt(false);
                        manualCombatInput=true;
                        cancelTouchJump();
                        touchControls.Cancel();
                    }
#ifdef PAL4_ANDROID_DUAL_SCREEN
                    if(!RouteSecondaryTouch(event)) continue;
#endif
#ifdef PAL4_IOS
                    if(event.type==SDL_APP_TERMINATING){running=false;continue;}
                    // Keep movie gestures out of the scene and menu underneath.
                    if(media && media->PlayingMovie() && (event.type==SDL_FINGERDOWN ||
                        event.type==SDL_FINGERMOTION || event.type==SDL_FINGERUP)){
                        if(event.type==SDL_FINGERDOWN){
                            const auto& finger=event.tfinger;
                            if(movieTap && finger.timestamp-movieTap->timestamp<=350 &&
                               std::hypot(finger.x-movieTap->x,finger.y-movieTap->y)<.08f){
                                movieTap.reset();
                                media->SkipMovie("ios_double_tap");
                            }else movieTap=finger;
                        }
                        continue;
                    }
#endif
                    bool preferHudPointer=false;
                    std::optional<TouchControlPoint> assistedButton;
                    if(event.type==SDL_FINGERDOWN){
                        configureTouch();
                        if(started && statusVisible() && HandleStatusConfirm(*h.status_windows,event)){
                            statusModalInput=true;
                            h.confirm_pending=false;
                            h.confirm_suppressed=true;
                            continue;
                        }
                        const auto& layout=touchControls.Layout();
                        if(touchControls.Mode()==TouchControlMode::field && std::isfinite(event.tfinger.x) && std::isfinite(event.tfinger.y)){
                            const auto point=SdlCombatPointerCommandDispatchHook::MapPointerToResponsiveCanvas(
                                static_cast<int>(std::clamp(event.tfinger.x*layout.width,0.f,float(layout.width-1))),
                                static_cast<int>(std::clamp(event.tfinger.y*layout.height,0.f,float(layout.height-1))),layout.width,layout.height);
#ifdef PAL4_ANDROID_DUAL_SCREEN
                            if(!SecondaryFieldHudHidden())
#endif
                            preferHudPointer=point && ui.HudPrefersTouchPointer((*point)[0]*800.f,(*point)[1]*600.f);
                        }
                        if(!preferHudPointer)
                            assistedButton=pal4::rmlui::MobileButtonTarget(vulkanPlatform->UiContext(),layout,
                                {event.tfinger.x*layout.width,event.tfinger.y*layout.height});
                    }
                    if(touchControls.Handle(event,preferHudPointer,assistedButton))continue;
#endif
                    // Movie input takes precedence over scene and modal UI.  Complete
                    // the movie's own script wait and consume this Escape edge.
                    if(media && media->PlayingMovie() && event.type==SDL_KEYDOWN &&
                       !event.key.repeat && event.key.keysym.sym==SDLK_ESCAPE){
#ifdef PAL4_OHOS
                        // [PAL4_OHOS 路线] 首启冷编译/冷 I/O 期间，播片脚本等待可能尚未就绪；
                        // 此时先排队而不抛异常中断游戏，待命令就绪后立即补跳。
                        if(!media->SkipMovie("escape"))movieSkipQueued=true;
#else
                        if(!media->SkipMovie("escape"))throw std::logic_error("active movie could not be skipped");
#endif
                        continue;
                    }

                    presenter.HandleEvent(event);
                    if(started && statusVisible()){
                        statusModalInput=true;
                        auto& status=*h.status_windows;
                        if(event.type==SDL_KEYDOWN || event.type==SDL_KEYUP){
                            if(HandleStatusConfirm(status,event)){
                                h.confirm_pending=false;
                                h.confirm_suppressed=true;
                            }
                            continue;
                        }
                        if(event.type==SDL_MOUSEMOTION || event.type==SDL_MOUSEBUTTONDOWN || event.type==SDL_MOUSEBUTTONUP){
                            const int x=event.type==SDL_MOUSEMOTION?event.motion.x:event.button.x;
                            const int y=event.type==SDL_MOUSEMOTION?event.motion.y:event.button.y;
                            int width{},height{};pal4::sdl_game::PointerSize(window,&width,&height);
                            const auto point=SdlCombatPointerCommandDispatchHook::MapPointerToResponsiveCanvas(x,y,width,height);
                            if(!point)status.PointerCancel();
                            else {
                                status.PointerMove((*point)[0]*800.f,(*point)[1]*600.f);
                                if(event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT)status.PointerDown();
                                if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_LEFT)status.PointerUp();
                            }
                            continue;
                        }
                        if(event.type==SDL_MOUSEWHEEL || event.type==SDL_TEXTINPUT)continue;
                        if(event.type==SDL_WINDOWEVENT && (event.window.event==SDL_WINDOWEVENT_FOCUS_LOST ||
                            event.window.event==SDL_WINDOWEVENT_LEAVE))status.PointerCancel();
                    }
                    if(started && jigsawModal.Input(event,window)){
                        if(event.type==SDL_QUIT)running=false;
                        continue;
                    }
                    if(started && puzzleModal.Input(event,window,h.trace)){
                        if(event.type==SDL_QUIT)running=false;
                        if(o.hidden && event.type==SDL_KEYDOWN && !event.key.repeat && event.key.keysym.sym==SDLK_F12)
                            capture=true;
                        continue;
                    }
#if PAL4_SDL_DESKTOP_INPUT
                    const bool rightMouseReleased=event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_RIGHT;
                    if(!started && menu){
                        const auto previousShiftKeys=titleShiftKeys;
                        if(event.type==SDL_WINDOWEVENT && event.window.event==SDL_WINDOWEVENT_FOCUS_LOST)
                            titleShiftKeys=0;
                        else if(event.type==SDL_KEYDOWN || event.type==SDL_KEYUP){
                            const unsigned bit=event.key.keysym.sym==SDLK_LSHIFT?1u:event.key.keysym.sym==SDLK_RSHIFT?2u:0u;
                            if(event.type==SDL_KEYDOWN)titleShiftKeys|=bit;
                            else titleShiftKeys&=~bit;
                        }
                        if((previousShiftKeys!=0)!=(titleShiftKeys!=0))menu->SetMenuAlternate(titleShiftKeys!=0);
                    }
                    if((event.type==SDL_MOUSEMOTION && (event.motion.xrel || event.motion.yrel)) ||
                       event.type==SDL_MOUSEBUTTONDOWN || event.type==SDL_MOUSEWHEEL ||
                       (event.type==SDL_KEYDOWN && !event.key.repeat)){
                        keyboardMouse=true;
                    }else if(event.type==SDL_CONTROLLERBUTTONDOWN || event.type==SDL_JOYBUTTONDOWN ||
                        (event.type==SDL_CONTROLLERAXISMOTION &&
                         event.caxis.axis<=SDL_CONTROLLER_AXIS_RIGHTY && std::abs(int(event.caxis.value))>10000) ||
                        (event.type==SDL_JOYAXISMOTION && !controller.Mapped() && event.jaxis.axis<4 &&
                         std::abs(int(event.jaxis.value))>10000) ||
                        (event.type==SDL_JOYHATMOTION && event.jhat.value!=SDL_HAT_CENTERED)){
                        keyboardMouse=false;
                    }
                    if(event.type==SDL_WINDOWEVENT && (event.window.event==SDL_WINDOWEVENT_FOCUS_LOST ||
                                                       event.window.event==SDL_WINDOWEVENT_LEAVE)){
                        cameraMouseHeld=false;
                        cameraMouseX=cameraMouseY=0.f;
                        cameraWheelSteps=0;
                        // [PAL4_OHOS 路线] 进入对话/菜单时归零视角圆盘，避免残留输入。
#ifdef PAL4_OHOS
                        ohosCameraStickX=ohosCameraStickY=0.f;
#endif
                    }else if(rightMouseReleased){
                        cameraMouseHeld=false;
                    }else if(event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_RIGHT){
                        cameraMouseHeld=started && h.application_states && h.application_states->CurrentStateId()==1u &&
                            h.controller.Initialized() && h.controller.State().enabled &&
                            !(h.dialog && h.dialog->View().visible) && !ui.TutorialVisible() &&
                            !h.story_choice.View().visible && !h.world_map.View().visible &&
                            !(savePointOwner && savePointOwner->Active()) && !(media && media->PlayingMovie());
                    }else if(event.type==SDL_MOUSEMOTION && cameraMouseHeld && (event.motion.state&SDL_BUTTON_RMASK)){
                        cameraMouseX+=float(event.motion.xrel);
                        cameraMouseY+=float(event.motion.yrel);
                    }else if(event.type==SDL_MOUSEWHEEL){
                        const auto detents=std::clamp(event.wheel.y,-4,4);
                        const auto steps=event.wheel.direction==SDL_MOUSEWHEEL_FLIPPED?detents:-detents;
                        cameraWheelSteps=std::clamp(cameraWheelSteps+steps,-4,4);
#ifdef PAL4_OHOS
                    }else if(event.type==SDL_USEREVENT && event.user.code==1){
                        // Continuous free-look stick injected by libpal4input.so.
                        ohosCameraStickX=static_cast<float>(reinterpret_cast<std::intptr_t>(event.user.data1))/1000.f;
                        ohosCameraStickY=static_cast<float>(reinterpret_cast<std::intptr_t>(event.user.data2))/1000.f;
                    }else if(event.type==SDL_USEREVENT && event.user.code==2){
                        // Right-button drag deltas injected by libpal4input.so. sdl2-compat
                        // drops SDL_BUTTON_RMASK from SDL_MOUSEMOTION.state, so the delta is
                        // forwarded directly through the same user-event channel as the stick.
                        cameraMouseX+=float(reinterpret_cast<std::intptr_t>(event.user.data1));
                        cameraMouseY+=float(reinterpret_cast<std::intptr_t>(event.user.data2));
#endif
                    }
#ifndef PAL4_OHOS
                    // [PAL4_OHOS 路线] 鸿蒙端 F10 由 ArkTS 吞键并切换「对话加速」，
                    // 游戏加速档位则在齿轮页设置，不再通过 SDL 事件翻转全局 10×。
                    if(event.type==SDL_KEYDOWN && event.key.keysym.sym==SDLK_F10 &&
                       (event.key.keysym.mod&KMOD_CTRL) &&
                       !(event.key.keysym.mod&(KMOD_SHIFT|KMOD_ALT|KMOD_GUI))){
                        if(!event.key.repeat){
                            tenfoldSpeed=!tenfoldSpeed;
                            h.trace<<"game speed="<<(tenfoldSpeed?10:1)<<std::endl;
                        }
                        continue;
                    }
#endif
#endif
                    if(event.type==SDL_KEYDOWN && event.key.keysym.sym==SDLK_SPACE && !event.key.repeat)jumpSpaceHeld=true;
                    if(event.type==SDL_KEYUP && event.key.keysym.sym==SDLK_SPACE)jumpSpaceHeld=false;
                    if(event.type==SDL_WINDOWEVENT && event.window.event==SDL_WINDOWEVENT_FOCUS_LOST)jumpSpaceHeld=false;
                    if(event.type==SDL_APP_WILLENTERBACKGROUND || event.type==SDL_APP_DIDENTERFOREGROUND){
                        rmlCombatAudioPaused=event.type==SDL_APP_WILLENTERBACKGROUND;
                        if(rmlCombatBootstrap)rmlCombatBootstrap->PauseAudio(rmlCombatAudioPaused);
                    }
                    if(settingsMenuOpen && event.type!=SDL_QUIT){
                        if(event.type==SDL_WINDOWEVENT && (event.window.event==SDL_WINDOWEVENT_FOCUS_LOST ||
                                                           event.window.event==SDL_WINDOWEVENT_LEAVE)){
                            playerSettings->PointerCancel();
                        }else if(event.type==SDL_KEYDOWN && !event.key.repeat){
                            using Key=PlayerSettingsKey;
                            switch(event.key.keysym.sym){
                            case SDLK_UP:playerSettings->Key(Key::previous);break;
                            case SDLK_DOWN:playerSettings->Key(Key::next);break;
                            case SDLK_LEFT:playerSettings->Key(Key::decrease);break;
                            case SDLK_RIGHT:playerSettings->Key(Key::increase);break;
                            case SDLK_PAGEUP:playerSettings->Key(Key::tab_previous);break;
                            case SDLK_TAB:case SDLK_PAGEDOWN:playerSettings->Key(Key::tab_next);break;
                            case SDLK_RETURN:case SDLK_SPACE:playerSettings->Key(Key::activate);break;
                            case SDLK_ESCAPE:playerSettings->Key(Key::close);break;
                            default:break;
                            }
                        }else if(event.type==SDL_MOUSEMOTION || event.type==SDL_MOUSEBUTTONDOWN || event.type==SDL_MOUSEBUTTONUP){
                            const int x=event.type==SDL_MOUSEMOTION?event.motion.x:event.button.x;
                            const int y=event.type==SDL_MOUSEMOTION?event.motion.y:event.button.y;
                            int width{},height{};pal4::sdl_game::PointerSize(window,&width,&height);
                            const auto point=SdlCombatPointerCommandDispatchHook::MapPointerToResponsiveCanvas(x,y,width,height);
                            if(point){
                                playerSettings->PointerMove((*point)[0]*800.f,(*point)[1]*600.f);
                                if(event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT)playerSettings->PointerDown();
                                if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_LEFT)playerSettings->PointerUp();
                            }else playerSettings->PointerCancel();
                        }
                        continue;
                    }
                    if(!started && menu && (event.type==SDL_MOUSEMOTION || event.type==SDL_MOUSEBUTTONDOWN || event.type==SDL_MOUSEBUTTONUP)){
                        const int x=event.type==SDL_MOUSEMOTION?event.motion.x:event.button.x;
                        const int y=event.type==SDL_MOUSEMOTION?event.motion.y:event.button.y;int width{},height{};pal4::sdl_game::PointerSize(window,&width,&height);
                        const auto point=SdlCombatPointerCommandDispatchHook::MapPointerToResponsiveCanvas(x,y,width,height);
                        if(media && media->PlayingMovie()){continue;}
                        if(pictureGallery){
                            if(point && pictureGallery->Visible()){pictureGallery->PointerMove((*point)[0]*800.f,(*point)[1]*600.f);
                                if(event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT)pictureGallery->PointerDown();
                                if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_LEFT)pictureGallery->PointerUp();}
                            else pictureGallery->PointerCancel();
                        }else if(movieGallery){
                            if(point && movieGallery->Visible()){movieGallery->PointerMove((*point)[0]*800.f,(*point)[1]*600.f);
                                if(event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT)movieGallery->PointerDown();
                                if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_LEFT)movieGallery->PointerUp();}
                            else movieGallery->PointerCancel();
                        }else if(quiz){
                            if(point){const float px=(*point)[0]*800.f,py=(*point)[1]*600.f;
                                if(quizTutorial && quizTutorial->Visible()){
                                    quizTutorialView->PointerMove(px,py);
                                    if(event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT)quizTutorialView->PointerDown();
                                    if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_LEFT)quizTutorialView->PointerUp();
                                }else if(quizResult && quizResult->Presented()){
                                    quizResult->PointerMove(px,py);
                                    if(event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT)quizResult->PointerDown();
                                    if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_LEFT)quizResult->PointerUp();
                                }else{quiz->PointerMove(px,py);
                                    if(event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT)quiz->PointerDown();
                                    if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_LEFT)quiz->PointerUp();}
                            }else {quiz->PointerCancel();if(quizTutorialView)quizTutorialView->PointerCancel();if(quizResult)quizResult->PointerCancel();}
                        }else if(cast){
                            if(point){cast->PointerMove((*point)[0]*800.f,(*point)[1]*600.f);
                                if(event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT)cast->PointerDown();
                                if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_LEFT)cast->PointerUp();}
                            else cast->PointerCancel();
                        }else
                        if(about){
                            if(point){about->PointerMove((*point)[0]*800.f,(*point)[1]*600.f);
                                if(event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT)about->PointerDown();
                                if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_LEFT)about->PointerUp();}
                            else about->PointerCancel();
                        }else
                        if(point){menu->PointerMove((*point)[0]*800.f,(*point)[1]*600.f);
                            if(event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT)menu->PointerDown();
                            if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_LEFT)menu->PointerUp();}
                        else menu->PointerCancel();
                    }
#if PAL4_SDL_DESKTOP_INPUT
                    if(!started && pictureGallery && event.type==SDL_WINDOWEVENT &&
                       (event.window.event==SDL_WINDOWEVENT_FOCUS_LOST || event.window.event==SDL_WINDOWEVENT_LEAVE))pictureGallery->PointerCancel();
                    if(!started && quiz && quizTutorial && quizTutorial->Visible() && event.type==SDL_MOUSEWHEEL){
                        const auto direction=event.wheel.direction==SDL_MOUSEWHEEL_FLIPPED?-event.wheel.y:event.wheel.y;
                        quizTutorialView->Scroll(float(-direction)*40.f);
                    }
                    if(!started && quiz && event.type==SDL_WINDOWEVENT && (event.window.event==SDL_WINDOWEVENT_FOCUS_LOST || event.window.event==SDL_WINDOWEVENT_LEAVE)){
                        quiz->PointerCancel();if(quizTutorialView)quizTutorialView->PointerCancel();if(quizResult)quizResult->PointerCancel();
                    }
                    if(!started && cast && event.type==SDL_MOUSEWHEEL){
                        const auto direction=event.wheel.direction==SDL_MOUSEWHEEL_FLIPPED?-event.wheel.y:event.wheel.y;
                        cast->Scroll(float(-direction)*std::max(1.f,cast->TextSnapshot().viewport_height/10.f));
                    }
                    if(!started && cast && event.type==SDL_WINDOWEVENT &&
                       (event.window.event==SDL_WINDOWEVENT_FOCUS_LOST || event.window.event==SDL_WINDOWEVENT_LEAVE))cast->PointerCancel();
                    if(!started && about && event.type==SDL_MOUSEWHEEL){
                        const auto direction=event.wheel.direction==SDL_MOUSEWHEEL_FLIPPED?-event.wheel.y:event.wheel.y;
                        about->Scroll(float(-direction)*std::max(1.f,about->TextSnapshot().viewport_height/10.f));
                    }
                    if(!started && about && event.type==SDL_WINDOWEVENT &&
                       (event.window.event==SDL_WINDOWEVENT_FOCUS_LOST || event.window.event==SDL_WINDOWEVENT_LEAVE))about->PointerCancel();
#endif
#if PAL4_SDL_DESKTOP_INPUT || defined(__SWITCH__) || defined(__ANDROID__) || defined(PAL4_IOS)
                    if(rmlHelpState && rmlHelpState->Active()){
                        if(event.type==SDL_QUIT){running=false;continue;}
                        if(o.hidden && event.type==SDL_KEYDOWN && !event.key.repeat && event.key.keysym.sym==SDLK_F12){
                            capture=true;
                            continue;
                        }
                        if(event.type==SDL_WINDOWEVENT && (event.window.event==SDL_WINDOWEVENT_FOCUS_LOST || event.window.event==SDL_WINDOWEVENT_LEAVE))rmlHelp->PointerCancel();
                        if(event.type==SDL_KEYDOWN && !event.key.repeat){const auto key=OriginalUiKey(event.key.keysym.sym);if(key)rmlHelp->Key(key);continue;}
                        if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_RIGHT){rmlHelp->PointerCancel();rmlHelp->Key(1u);continue;}
                        if(event.type==SDL_MOUSEWHEEL){rmlHelp->Scroll(static_cast<float>(event.wheel.y));continue;}
                        if(event.type==SDL_MOUSEMOTION || event.type==SDL_MOUSEBUTTONDOWN || event.type==SDL_MOUSEBUTTONUP){
                            const int x=event.type==SDL_MOUSEMOTION?event.motion.x:event.button.x,y=event.type==SDL_MOUSEMOTION?event.motion.y:event.button.y;
                            int width{},height{};pal4::sdl_game::PointerSize(window,&width,&height);const auto point=SdlCombatPointerCommandDispatchHook::MapPointerToResponsiveCanvas(x,y,width,height);
                            if(!point)rmlHelp->PointerCancel();else{rmlHelp->PointerMove((*point)[0]*800.f,(*point)[1]*600.f);
                                if(event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT)rmlHelp->PointerDown();
                                if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_LEFT)rmlHelp->PointerUp();}continue;
                        }
                    }
#endif
                    if(rmlStore.Active() || (shopFoundry && shopFoundry->Active()) || rmlQuest.Active() || rmlInn.Active() || rmlCommon.Active()){
                        if(event.type==SDL_QUIT){running=false;continue;}
                        if(o.hidden && event.type==SDL_KEYDOWN && !event.key.repeat && event.key.keysym.sym==SDLK_F12){
                            capture=true;
                            continue;
                        }
                        const auto dispatch=[&](auto& view){
                            if(event.type==SDL_WINDOWEVENT && (event.window.event==SDL_WINDOWEVENT_FOCUS_LOST ||
                                event.window.event==SDL_WINDOWEVENT_LEAVE))view.PointerCancel();
                            if(event.type==SDL_KEYDOWN && !event.key.repeat){
                                if(const auto key=OriginalUiKey(event.key.keysym.sym))view.Key(key);
                            }else if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_RIGHT){
                                view.PointerCancel();
                                view.Key(1u);
                            }else if(event.type==SDL_MOUSEMOTION || event.type==SDL_MOUSEBUTTONDOWN ||
                                     event.type==SDL_MOUSEBUTTONUP){
                                const int x=event.type==SDL_MOUSEMOTION?event.motion.x:event.button.x;
                                const int y=event.type==SDL_MOUSEMOTION?event.motion.y:event.button.y;
                                int width{},height{};
                                pal4::sdl_game::PointerSize(window,&width,&height);
                                const auto point=SdlCombatPointerCommandDispatchHook::MapPointerToResponsiveCanvas(x,y,width,height);
                                if(!point)view.PointerCancel();
                                else{
                                    view.PointerMove((*point)[0]*800.f,(*point)[1]*600.f);
                                    if(event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT)view.PointerDown();
                                    if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_LEFT)view.PointerUp();
                                }
                            }
                        };
                        if(rmlCommon.Active())dispatch(rmlCommon);
                        else if(rmlInn.Active())dispatch(rmlInn);
                        else if(rmlQuest.Active())dispatch(rmlQuest);
                        else if(shopFoundry && shopFoundry->Active()){
                            if(event.type==SDL_MOUSEWHEEL)shopForge->Scroll(static_cast<float>(event.wheel.y));
#if defined(__ANDROID__) || defined(PAL4_IOS)
                            else if(virtualMenuInput && event.type==SDL_KEYDOWN && event.key.keysym.sym==SDLK_TAB)
                                shopForge->Key(15u);
#endif
                            else dispatch(*shopForge);
                        }
                        else if(event.type==SDL_MOUSEWHEEL)
                            rmlStore.Scroll(static_cast<float>(event.wheel.y));
                        else dispatch(rmlStore);
                        continue;
                    }
                    if(rmlSystem && rmlSystem->Active()){
                        if(event.type==SDL_QUIT){running=false;continue;}
                        if(event.type==SDL_WINDOWEVENT && (event.window.event==SDL_WINDOWEVENT_FOCUS_LOST || event.window.event==SDL_WINDOWEVENT_LEAVE))rmlSystemViews->PointerCancel();
                        if(event.type==SDL_KEYDOWN && !event.key.repeat){
                            if(o.hidden && event.key.keysym.sym==SDLK_F12)capture=true;
                            else if(event.key.keysym.sym==SDLK_TAB)(void)rmlSystemViews->Key(15u);
                            else if(const auto key=OriginalUiKey(event.key.keysym.sym)){
#if defined(__ANDROID__) || defined(PAL4_IOS)
                                // Controller navigation also handles the unfocused system toolbar.
                                if(virtualMenuInput && (key==28 || key==200 || key==203 || key==205 || key==208))
                                    (void)rmlSystemViews->Gamepad(SystemGamepadAction::key,key);
                                else
#endif
                                    (void)rmlSystemViews->Key(key);
                            }
                            continue;
                        }
#if PAL4_SDL_DESKTOP_INPUT
                        // Original frame manager maps right-button release to Escape in System.
                        if(rightMouseReleased){rmlSystemViews->PointerCancel();(void)rmlSystemViews->Key(1u);continue;}
#endif
                        if(event.type==SDL_MOUSEWHEEL){rmlSystemViews->Scroll(static_cast<float>(event.wheel.y));continue;}
                        if(event.type==SDL_MOUSEMOTION || event.type==SDL_MOUSEBUTTONDOWN || event.type==SDL_MOUSEBUTTONUP){
                            const int x=event.type==SDL_MOUSEMOTION?event.motion.x:event.button.x;
                            const int y=event.type==SDL_MOUSEMOTION?event.motion.y:event.button.y;
                            int width{},height{};pal4::sdl_game::PointerSize(window,&width,&height);
                            const auto point=SdlCombatPointerCommandDispatchHook::MapPointerToResponsiveCanvas(x,y,width,height);
                            if(!point)rmlSystemViews->PointerCancel();
                            else {rmlSystemViews->PointerMove((*point)[0]*800.f,(*point)[1]*600.f);
                                if(event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT)rmlSystemViews->PointerDown();
                                if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_LEFT)rmlSystemViews->PointerUp();}
                            continue;
                        }
                    }
                    if(savePointOwner && savePointOwner->Active()){
                        if(event.type==SDL_WINDOWEVENT && (event.window.event==SDL_WINDOWEVENT_FOCUS_LOST || event.window.event==SDL_WINDOWEVENT_LEAVE))rmlSavePoint->PointerCancel();
                        if(event.type==SDL_KEYDOWN && !event.key.repeat){const auto key=OriginalUiKey(event.key.keysym.sym);if(key)(void)rmlSavePoint->Key(key);continue;}
#if PAL4_SDL_DESKTOP_INPUT
                        if(rightMouseReleased){rmlSavePoint->PointerCancel();(void)rmlSavePoint->Key(1u);continue;}
#endif
                        if(event.type==SDL_MOUSEWHEEL){rmlSavePoint->Scroll(static_cast<float>(event.wheel.y));continue;}
                        if(event.type==SDL_MOUSEMOTION || event.type==SDL_MOUSEBUTTONDOWN || event.type==SDL_MOUSEBUTTONUP){const int x=event.type==SDL_MOUSEMOTION?event.motion.x:event.button.x;const int y=event.type==SDL_MOUSEMOTION?event.motion.y:event.button.y;int width{},height{};pal4::sdl_game::PointerSize(window,&width,&height);const auto point=SdlCombatPointerCommandDispatchHook::MapPointerToResponsiveCanvas(x,y,width,height);if(!point)rmlSavePoint->PointerCancel();else{rmlSavePoint->PointerMove((*point)[0]*800.f,(*point)[1]*600.f);if(event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT)rmlSavePoint->PointerDown();if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_LEFT)rmlSavePoint->PointerUp();}continue;}
                    }
                    if(started && h.world_map.View().visible){
                        if(event.type==SDL_WINDOWEVENT && (event.window.event==SDL_WINDOWEVENT_FOCUS_LOST || event.window.event==SDL_WINDOWEVENT_LEAVE))worldMap.PointerCancel();
                        if(event.type==SDL_KEYDOWN && !event.key.repeat){
                            if(o.hidden && event.key.keysym.sym==SDLK_F12)capture=true;
                            else if(const auto key=OriginalUiKey(event.key.keysym.sym))worldMap.Key(key);
                            continue;
                        }
                        if(event.type==SDL_MOUSEMOTION || event.type==SDL_MOUSEBUTTONDOWN || event.type==SDL_MOUSEBUTTONUP){
                            const int x=event.type==SDL_MOUSEMOTION?event.motion.x:event.button.x;
                            const int y=event.type==SDL_MOUSEMOTION?event.motion.y:event.button.y;int width{},height{};pal4::sdl_game::PointerSize(window,&width,&height);
                            const auto point=SdlCombatPointerCommandDispatchHook::MapPointerToResponsiveCanvas(x,y,width,height);
                            if(!point)worldMap.PointerCancel();else{worldMap.PointerMove((*point)[0]*800.f,(*point)[1]*600.f);
                                if(event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT)worldMap.PointerDown();
                                if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_LEFT)worldMap.PointerUp();}continue;
                        }
                    }
                    if(started && h.story_choice.View().visible){
                        if(o.hidden && event.type==SDL_KEYDOWN && !event.key.repeat && event.key.keysym.sym==SDLK_F12){
                            capture=true;
                            continue;
                        }
                        if(event.type==SDL_WINDOWEVENT && (event.window.event==SDL_WINDOWEVENT_FOCUS_LOST || event.window.event==SDL_WINDOWEVENT_LEAVE))storyChoicePage->PointerCancel();
                        if(event.type==SDL_KEYDOWN && !event.key.repeat){const auto key=OriginalUiKey(event.key.keysym.sym);if(key)storyChoicePage->Key(key);
                            if(testStoryChoiceSent && !h.story_choice.View().visible && h.story_choice.View().last_selection==o.test_story_choice_index){
                                testStoryChoiceAccepted=true;h.trace<<"test story choice SDL selection="<<o.test_story_choice_index<<std::endl;}
                            continue;}
                        if(event.type==SDL_MOUSEMOTION || event.type==SDL_MOUSEBUTTONDOWN || event.type==SDL_MOUSEBUTTONUP){
                            const int x=event.type==SDL_MOUSEMOTION?event.motion.x:event.button.x;
                            const int y=event.type==SDL_MOUSEMOTION?event.motion.y:event.button.y;int width{},height{};pal4::sdl_game::PointerSize(window,&width,&height);
                            const auto point=SdlCombatPointerCommandDispatchHook::MapPointerToResponsiveCanvas(x,y,width,height);
                            if(!point)storyChoicePage->PointerCancel();else{storyChoicePage->PointerMove((*point)[0]*800.f,(*point)[1]*600.f);
                                if(event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT)storyChoicePage->PointerDown();
                                if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_LEFT)storyChoicePage->PointerUp();}continue;
                        }
                    }
                    if(started && rmlCombatFactory && event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT)
                        rmlCombatFactory->ResetTargetPointer();
                    if(started && rmlCombatFactory && rmlCombatFactory->ChoiceVisible() && !ui.TutorialVisible()){
                        if(event.type==SDL_WINDOWEVENT && (event.window.event==SDL_WINDOWEVENT_FOCUS_LOST || event.window.event==SDL_WINDOWEVENT_LEAVE))rmlCombatFactory->ChoicePointerCancel();
                        if(event.type==SDL_KEYDOWN && !event.key.repeat){const auto key=OriginalUiKey(event.key.keysym.sym);if(key)(void)rmlCombatFactory->ChoiceKey(key);continue;}
                        if(event.type==SDL_MOUSEMOTION || event.type==SDL_MOUSEBUTTONDOWN || event.type==SDL_MOUSEBUTTONUP){
                            const int x=event.type==SDL_MOUSEMOTION?event.motion.x:event.button.x;
                            const int y=event.type==SDL_MOUSEMOTION?event.motion.y:event.button.y;
                            int width{},height{};pal4::sdl_game::PointerSize(window,&width,&height);
                            const auto point=SdlCombatPointerCommandDispatchHook::MapPointerToResponsiveCanvas(x,y,width,height);
                            if(!point)rmlCombatFactory->ChoicePointerCancel();
                            else{rmlCombatFactory->ChoicePointerMove((*point)[0]*800.f,(*point)[1]*600.f);
                                if(event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT)rmlCombatFactory->ChoicePointerDown();
                                if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_LEFT)rmlCombatFactory->ChoicePointerUp();}
                            continue;
                        }
                    }
#if defined(__ANDROID__) || defined(__SWITCH__) || defined(PAL4_IOS)
                    // Touch contacts give an active 3D target
                    // first refusal before the full-screen Combat document.
                    const bool touchTargetEvent=event.type==SDL_MOUSEMOTION?
                        event.motion.which==SDL_TOUCH_MOUSEID:
                        (event.type==SDL_MOUSEBUTTONDOWN || event.type==SDL_MOUSEBUTTONUP) &&
                        event.button.which==SDL_TOUCH_MOUSEID;
                    if(touchTargetEvent && started && rmlCombatFactory && !ui.TutorialVisible() &&
                       rmlCombatFactory->DispatchTargetPointer(event)){
                        if(ui.CombatInputActive())ui.CombatPointerCancel();
                        continue;
                    }
#endif
                    if(started && ui.CombatInputActive() && !ui.TutorialVisible()){
                        if(event.type==SDL_WINDOWEVENT && (event.window.event==SDL_WINDOWEVENT_FOCUS_LOST || event.window.event==SDL_WINDOWEVENT_LEAVE))ui.CombatPointerCancel();
                        if(event.type==SDL_MOUSEWHEEL && ui.CombatPointerScroll(event.wheel.y))continue;
                        if(event.type==SDL_MOUSEMOTION || event.type==SDL_MOUSEBUTTONDOWN || event.type==SDL_MOUSEBUTTONUP){
                            const int x=event.type==SDL_MOUSEMOTION?event.motion.x:event.button.x;
                            const int y=event.type==SDL_MOUSEMOTION?event.motion.y:event.button.y;
                            int width{},height{};pal4::sdl_game::PointerSize(window,&width,&height);
                            const auto point=SdlCombatPointerCommandDispatchHook::MapPointerToResponsiveCanvas(x,y,width,height);
                            if(!point)ui.CombatPointerCancel();
                            else {ui.CombatPointerMove((*point)[0]*800.f,(*point)[1]*600.f);
                                if(event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT && ui.CombatPointerDown())continue;
                                if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_RIGHT && ui.CombatPointerContext())continue;
                                if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_LEFT && ui.CombatPointerUp())continue;}
                        }
                    }
                    if(event.type==SDL_WINDOWEVENT && (event.window.event==SDL_WINDOWEVENT_FOCUS_LOST || event.window.event==SDL_WINDOWEVENT_LEAVE))ui.TutorialPointerCancel();
                    if(ui.TutorialVisible())ui.HudPointerCancel();
                    if(ui.TutorialVisible() && (event.type==SDL_MOUSEMOTION || event.type==SDL_MOUSEBUTTONDOWN || event.type==SDL_MOUSEBUTTONUP)){
                        const int x=event.type==SDL_MOUSEMOTION?event.motion.x:event.button.x;
                        const int y=event.type==SDL_MOUSEMOTION?event.motion.y:event.button.y;
                        int width{},height{};pal4::sdl_game::PointerSize(window,&width,&height);
                        const auto point=SdlCombatPointerCommandDispatchHook::MapPointerToResponsiveCanvas(x,y,width,height);
                        if(!point){ui.TutorialPointerCancel();continue;}
                        ui.TutorialPointerMove((*point)[0]*800.f,(*point)[1]*600.f);
                        if(event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT)ui.TutorialPointerDown();
                        if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_LEFT)ui.TutorialPointerUp();
                        continue;
                    }
                    if(started && rmlCombatFactory &&
#if defined(__ANDROID__) || defined(__SWITCH__) || defined(PAL4_IOS)
                       !touchTargetEvent &&
#endif
                       rmlCombatFactory->DispatchTargetPointer(event))continue;
                    if(started && event.type==SDL_WINDOWEVENT &&
                       (event.window.event==SDL_WINDOWEVENT_FOCUS_LOST || event.window.event==SDL_WINDOWEVENT_LEAVE))
                        ui.HudPointerCancel();
                    if(started && (event.type==SDL_MOUSEMOTION || event.type==SDL_MOUSEBUTTONDOWN || event.type==SDL_MOUSEBUTTONUP)){
                        const int x=event.type==SDL_MOUSEMOTION?event.motion.x:event.button.x;
                        const int y=event.type==SDL_MOUSEMOTION?event.motion.y:event.button.y;
                        int width{},height{};pal4::sdl_game::PointerSize(window,&width,&height);
                        const auto point=SdlCombatPointerCommandDispatchHook::MapPointerToResponsiveCanvas(x,y,width,height);
                        if(point && event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT &&
                           ((h.dialog && h.dialog->View().visible) ||
                            (h.game && h.controller.Initialized() && !h.controller.State().enabled &&
                             (h.game->State()==ScriptState::prepared || h.game->State()==ScriptState::suspended))) &&
                           !(h.interaction_hints && h.interaction_hints->View().visible) &&
                           media && !media->PlayingMovie()){
                            key_a=true;
                            continue;
                        }
#ifdef PAL4_ANDROID_DUAL_SCREEN
                        if(SecondaryFieldHudHidden()) ui.HudPointerCancel();
                        else
#endif
                        if(!point){
                            ui.HudPointerCancel();
                            if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_LEFT && ui.HudPointerUp())continue;
                        }
                        else{
                            ui.HudPointerMove((*point)[0]*800.f,(*point)[1]*600.f
#if defined(__ANDROID__) || defined(PAL4_IOS)
                                ,touchControls.Mode()==TouchControlMode::field &&
                                    (event.type==SDL_MOUSEMOTION?event.motion.which:event.button.which)==SDL_TOUCH_MOUSEID
#endif
                            );
                            if(event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT && ui.HudPointerDown())continue;
                            if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_LEFT && ui.HudPointerUp()){
                                if(ui.TakeHudHelpRequest())openSceneHelp();
                                if(ui.TakeHudSystemRequest() &&
#ifdef __SWITCH__
                                   !o.test_no_scene_retain &&
#endif
                                   (!rmlSystem || !rmlSystem->OpenFromHud()))
                                    throw std::logic_error("System state could not open from scene HUD");
                                continue;
                            }
                        }
                    }
                    combat_pointer_dispatch.ObserveEvent(event);
                    if(rmlCombatFactory)rmlCombatFactory->ObserveEvent(event);
                    if(event.type==SDL_QUIT)running=false;
                    if(event.type==SDL_KEYDOWN && !event.key.repeat){
                        if(event.key.keysym.sym==SDLK_F6 || event.key.keysym.sym==SDLK_F7){
                            continue;
                        }
                        const auto combat_key=OriginalUiKey(event.key.keysym.sym);
                        if(started && combat_key && ui.CombatInputActive() && !ui.TutorialVisible()){
                            const bool handled=ui.DispatchCombatKey(combat_key);
                            if(combat_test && combat_key==28u)combat_test->ObserveKey(handled);
                            if(combat_test){combat_test_log<<"{\"event\":\"SDL_KEYDOWN\",\"key\":"<<combat_key<<",\"handled\":"<<(handled?"true":"false")<<"}\n";combat_test_log.flush();}
                        }
                        else if(started && event.key.keysym.sym==SDLK_v){(void)ui.PlaceHudMarker();}
                        else if(started && event.key.keysym.sym==SDLK_c){(void)ui.UseHudSkill();}
                        else if(started && event.key.keysym.sym==SDLK_TAB){field_leader_key=true;}
                        else switch(event.key.keysym.sym){case SDLK_q:running=false;break;case SDLK_RETURN:case SDLK_SPACE:key_a=true;break;case SDLK_ESCAPE:key_b=true;break;case SDLK_x:key_x=true;break;case SDLK_F12:capture=true;break;case SDLK_UP:key_direction=-1;break;case SDLK_DOWN:key_direction=1;break;case SDLK_LEFT:key_menu_horizontal=-1;break;case SDLK_RIGHT:key_menu_horizontal=1;break;default:break;}
                    }
                }
#ifndef PAL4_R36S
                if(background.Inactive() && running){SDL_Delay(16);continue;}
#ifdef PAL4_IOS
                if(!running)break;
                if(!media || !media->PlayingMovie())movieTap.reset();
#endif
                if(feedback){
                    feedback->Tick();
                    if(feedback->IsOpen()){
#if defined(__ANDROID__) || defined(PAL4_IOS)
                        cancelTouchJump();
                        touchControls.Cancel();
#endif
#ifdef PAL4_DESKTOP_MACOS
                        (void)pollCombatTilt(false);
#elif defined(__ANDROID__) || defined(PAL4_IOS)
                        (void)host.PollCombatTilt(false);
#endif
                        if(!running)break;
                        if(presenter.ReadyToPresent()){
                            presenter.Bind();presenter.BeginFrame();presenter.Present();
                        }
                        previous=Ticks();
                        SDL_Delay(10);
                        continue;
                    }
                }
#endif
                if(std::exchange(shopFoundryRequested,false) && shopFoundry && shopFoundry->OpenFromShop())
                    rmlStore.Sync();
                const bool systemQuitRequested=rmlSystem && rmlSystem->Active() && rmlSystemViews->TakeQuitToTitleRequest();
                if(systemQuitRequested)vulkanLogoRequested=true;
#ifdef PAL4_GAME_PANEL
                // Consume the UI thread request even on the title screen; it must
                // never carry over to a newly loaded game.
                if(pal4::sdl_game::TakeReturnToTitleRequest() && started){
                    vulkanLogoRequested=true;
#ifndef __ANDROID__
                    h.trace<<"Panel requested return to title"<<std::endl;
#else
                    h.trace<<"Android panel requested return to title"<<std::endl;
#endif
                }
#endif
                const auto manualSave=[&](std::int32_t slot,bool atPoint){
                    const auto origin=!atPoint && rmlSystemViews->ItemSaveActive()?ChapterSaveOrigin::item:ChapterSaveOrigin::normal;
                    const auto saved=RunManualSave(
                        [&]{return EncodeSaveThumbnail(presenter.LatestSceneRgba());},
                        [&](const auto& thumbnail){SaveChapter(h,o.save_root,slot,thumbnail,origin);},
                        [&]{if(atPoint)rmlSavePoint->Refresh(slot);else rmlSystemViews->RefreshStorage();});
                    const auto source=atPoint?"SavePoint":"System";
                    if(saved.stage==ManualSaveResult::Stage::complete){
                        h.trace<<source<<" saved slot="<<slot<<std::endl;
                        return true;
                    }
                    h.trace<<source<<" save failed slot="<<slot<<" stage="<<saved.StageName()
                           <<" code="<<saved.error<<std::endl;
                    const char* message=saved.stage==ManualSaveResult::Stage::refresh
                        ?"存档已保存，但列表未刷新。请重新打开存档列表。"
                        :"未能保存。请检查可用空间后重试，或选择其他存档位置。";
                    try {
                        if(atPoint)rmlSavePoint->ShowSaveWarning(message);
                        else rmlSystemViews->ShowSaveWarning(message);
                    } catch(const std::exception&){
                        h.trace<<source<<" save warning unavailable slot="<<slot<<std::endl;
                        if(!o.hidden)SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING,"PAL4",message,window);
                    }
                    return false;
                };
                if(const auto slot=std::exchange(savePointRequest,{});slot && savePointOwner && savePointOwner->Active()){
                    if(manualSave(*slot,true) && o.test_save_point_slot>=0){
                        if(*slot!=o.test_save_point_slot)throw std::runtime_error("test SavePoint saved wrong slot");
                        testSavePointPhase=4;
                    }
                }
                if(rmlSystem && rmlSystem->Active())if(const auto slot=rmlSystemViews->TakeSaveRequest()){
                    if(manualSave(*slot,false) && o.test_system_save_slot>=0){
                        if(*slot!=o.test_system_save_slot)throw std::runtime_error("test System saved an unexpected slot");
                        testSystemSaveDone=true;
                    }
                }
                if(rmlSystem && rmlSystem->Active())if(const auto slot=rmlSystemViews->TakeLoadRequest()){
                    // Validate the entire saved snapshot before retiring the live session.
                    try {
                        const auto database=ReadGameplayDatabasePackage(h.game_data);
                        const auto playerData=ReadOriginalPlayerData(database);
                        (void)ReadGameSaveSnapshot(o.save_root,*slot,database.properties,playerData.equipment);
                    } catch(const SaveValidationError& error) {
                        h.trace<<"System load rejected slot="<<*slot<<" error="<<error.what()<<std::endl;
                        rmlSystemViews->ShowSaveWarning(SaveIssueWarning(error.issue));
                        continue;
                    } catch(const DatabaseRecordError& error) {
                        h.trace<<"System load database error: "<<error.what()<<std::endl;
                        rmlSystemViews->ShowSaveWarning(kDatabaseUnavailable);
                        continue;
                    } catch(const std::exception& error) {
                        // Validation failed before teardown: keep this game playable.
                        h.trace<<"System load rejected slot="<<*slot<<" error="<<error.what()<<std::endl;
                        rmlSystemViews->ShowLoadFailure();
                        continue;
                    }
                    ui.SuspendDialogGraphics();
                    ui.SetHudHelpAvailable(false);if(rmlHelpState)rmlHelpState->Close();rmlHelpState.reset();rmlHelp.reset();
                    jumpAudio.reset();closeStorageOwners();
                    if(systemBackground)systemBackground->CloseEquipmentPreview();
                    if(rmlPoetry)rmlPoetry->Close();rmlPoetry.reset();
                    closeShopFoundry();StopGame(h);rmlCombatBootstrap.reset();rmlCombatFactory.reset();vulkanGameOver.reset();media.reset();
                    retainedSceneFrame=false;
                    if(!loadSelectedSlot(*slot)){previous=report=Ticks();continue;}
                    h.trace<<"System loaded slot="<<*slot<<std::endl;
                    if(o.test_system_load){if(*slot!=o.load_slot)throw std::runtime_error("test System loaded an unexpected slot");testSystemLoadDone=true;}
                    previous=report=Ticks();
                    continue;
                }
                if(o.test_open_system && !o.test_system_back_input && testSystemOpened && !testSystemEntered){
                    if(!rmlSystem || !rmlSystem->Active())
                        throw std::runtime_error("test System HUD SDL click did not enter state 2");
                    testSystemEntered=true;
                }
                if(!presenter.ReadyToPresent()){SDL_Delay(10);continue;}
                const auto* keys=SDL_GetKeyboardState(nullptr);
                const auto now=Ticks();
                // Room and shop routes verify live events and control. Expiry may occur
                // while there is no frame available for a diagnostic screenshot.
#ifdef PAL4_IOS
                const bool shareScreenshot=customPad.TakeScreenshot();
                capture=capture || shareScreenshot;
#endif
                const bool captureOnTimeout=o.test_visit_room.empty() && !testStore &&
                    o.test_seconds>0 && now-begin>=o.test_seconds*1000;
                const bool fixedTestStep=(route && !o.test_realtime_route) || combat_test || o.test_q01_climb || (departure_test && !o.test_realtime_departure);
                const auto frameElapsed=float(now-previous)/1000;
                const auto dt=fixedTestStep?.017f:std::min(.15f,frameElapsed);
                if(logRoutePerformance)longestFrameInterval=std::max(longestFrameInterval,now-previous);
                previous=now;
                if(started && !jumpAudio && (!rmlCombatBootstrap || !rmlCombatBootstrap->Current()) && h.game_services
#ifdef __SWITCH__
                   && h.arena && media && h.game_media && !h.game_media->Waiting() && !media->PlayingMovie()
#endif
                ){
#ifdef __SWITCH__
                    media->EnsureAudioOutput();
#endif
                    jumpAudio=std::make_unique<ChapterJumpAudioOwner>(h.jump_audio,
                        [&h](std::string_view path){return h.ReadSound(path);},
                        h.context_generation,OpenAlDistanceModel::inverse_clamped);
#ifdef _WIN32
                    if(o.hidden && route){
                        auto& play=h.jump_audio.spatial_sample;
                        play=[&h,send=std::move(play)](std::string_view path,Point3 point,std::uint32_t count,float maximum,float minimum){
                            send(path,point,count,maximum,minimum);
                            h.trace<<"field sample "<<path<<" at "<<point[0]<<','<<point[1]<<','<<point[2]<<'\n';
                        };
                    }
#endif
                }
                if(jumpAudio){jumpAudio->Pause(rmlCombatAudioPaused);jumpAudio->Pump();}
#ifdef _WIN32
                if(testEquipmentPad && !testEquipmentPadDone){
                    if(controller.Instance()!=testEquipmentPad->Instance())throw std::logic_error("test virtual controller identity changed");
                    const bool active=rmlSystem && rmlSystem->Active();
                    const auto observed=active?rmlSystemViews->Observe():RmlSystemObservation{};
                    const auto& equipment=observed.equipment;
                    if(testEquipmentLastLoggedPhase!=testEquipmentPadPhase){
                        testEquipmentLastLoggedPhase=testEquipmentPadPhase;
                        h.trace<<"test equipment gamepad phase="<<testEquipmentPadPhase<<" active="<<active
                               <<" selected="<<observed.selected<<" role="<<equipment.role<<" category="<<equipment.category
                               <<" rows="<<equipment.rows<<" hover="<<equipment.hover<<" slot="<<equipment.slot_mode
                               <<" popup="<<equipment.popup<<std::endl;
                    }
                    const auto require=[&](bool ok,const char* message){if(!ok)throw std::runtime_error(message);};
                    switch(testEquipmentPadPhase){
                    case 0:
                        if(active){SDL_Event down{};down.type=SDL_KEYDOWN;down.key.windowID=SDL_GetWindowID(window);down.key.state=SDL_PRESSED;
                            down.key.keysym.sym=SDLK_F3;down.key.keysym.scancode=SDL_SCANCODE_F3;
                            SDL_Event up=down;up.type=SDL_KEYUP;up.key.state=SDL_RELEASED;
                            if(SDL_PushEvent(&down)!=1 || SDL_PushEvent(&up)!=1)throw std::runtime_error("test Equipment F3 rejected");
                            ++testEquipmentPadPhase;}
                        break;
                    case 1:
                        if(active && observed.selected==3 && equipment.open){
                            testEquipmentOriginalRole=equipment.role;
                            h.trace<<"test equipment gamepad opened role="<<equipment.role<<" category="<<equipment.category<<std::endl;
                            testEquipmentPad->Button(SDL_CONTROLLER_BUTTON_DPAD_RIGHT,true);++testEquipmentPadPhase;
                        }break;
                    case 2:testEquipmentPad->Button(SDL_CONTROLLER_BUTTON_DPAD_RIGHT,false);++testEquipmentPadPhase;break;
                    case 3:
                        require(active && equipment.open && equipment.role!=testEquipmentOriginalRole,"test gamepad right did not change role");
                        testEquipmentPad->Button(SDL_CONTROLLER_BUTTON_DPAD_LEFT,true);++testEquipmentPadPhase;break;
                    case 4:testEquipmentPad->Button(SDL_CONTROLLER_BUTTON_DPAD_LEFT,false);++testEquipmentPadPhase;break;
                    case 5:
                        require(equipment.role==testEquipmentOriginalRole && equipment.category==5,"test gamepad left did not restore role/category");
                        testEquipmentPad->Trigger(SDL_CONTROLLER_AXIS_TRIGGERRIGHT,true);++testEquipmentPadPhase;break;
                    case 6:testEquipmentPad->Trigger(SDL_CONTROLLER_AXIS_TRIGGERRIGHT,false);++testEquipmentPadPhase;break;
                    case 7:
                        require(equipment.category==0 && equipment.rows>1 && equipment.hover>=0,"test gamepad trigger did not select populated weapon category");
                        testEquipmentOriginalHover=equipment.hover;testEquipmentPad->Button(SDL_CONTROLLER_BUTTON_DPAD_DOWN,true);++testEquipmentPadPhase;break;
                    case 8:testEquipmentPad->Button(SDL_CONTROLLER_BUTTON_DPAD_DOWN,false);++testEquipmentPadPhase;break;
                    case 9:
                        require(equipment.hover!=testEquipmentOriginalHover,"test gamepad D-pad did not navigate list");
                        testEquipmentPad->Button(SDL_CONTROLLER_BUTTON_X,true);++testEquipmentPadPhase;break;
                    case 10:testEquipmentPad->Button(SDL_CONTROLLER_BUTTON_X,false);++testEquipmentPadPhase;break;
                    case 11:
                        require(equipment.slot_mode,"test gamepad X did not enter slot focus");
                        testEquipmentPad->Button(SDL_CONTROLLER_BUTTON_X,true);++testEquipmentPadPhase;break;
                    case 12:testEquipmentPad->Button(SDL_CONTROLLER_BUTTON_X,false);++testEquipmentPadPhase;break;
                    case 13:
                        require(!equipment.slot_mode,"test gamepad X did not leave slot focus");
                        testEquipmentPad->Button(SDL_CONTROLLER_BUTTON_A,true);++testEquipmentPadPhase;break;
                    case 14:testEquipmentPad->Button(SDL_CONTROLLER_BUTTON_A,false);++testEquipmentPadPhase;break;
                    case 15:
                        require(equipment.popup,"test gamepad A did not open item actions");
                        testEquipmentPad->Button(SDL_CONTROLLER_BUTTON_B,true);++testEquipmentPadPhase;break;
                    case 16:testEquipmentPad->Button(SDL_CONTROLLER_BUTTON_B,false);++testEquipmentPadPhase;break;
                    case 17:
                        require(!equipment.popup && observed.selected==3,"test gamepad B did not cancel item actions");
                        testEquipmentPad->Button(SDL_CONTROLLER_BUTTON_B,true);++testEquipmentPadPhase;break;
                    case 18:testEquipmentPad->Button(SDL_CONTROLLER_BUTTON_B,false);++testEquipmentPadPhase;break;
                    case 19:
                        require(observed.selected==0,"test gamepad B did not return to System toolbar");
                        testEquipmentPad->Button(SDL_CONTROLLER_BUTTON_B,true);++testEquipmentPadPhase;break;
                    case 20:testEquipmentPad->Button(SDL_CONTROLLER_BUTTON_B,false);++testEquipmentPadPhase;break;
                    case 21:
                        if(!active){testEquipmentPadDone=true;h.trace<<"test equipment virtual gamepad passed role/category/list/X/A/B/return"<<std::endl;running=false;}
                        break;
                    default:throw std::logic_error("invalid test equipment gamepad phase");
                    }
                    SDL_JoystickUpdate();
                }
#endif
                auto pad=controller.Sample();
#ifdef PAL4_SWITCH_LAUNCHER_OVERLAY
                if(switchOverlay)switchOverlay->Filter(controller,pad);
#endif
#ifdef _WIN32
                if(testEquipmentPad && (pad.confirm.pressed || pad.cancel.pressed || pad.secondary.pressed ||
                   pad.previous_category.pressed || pad.next_category.pressed || pad.up || pad.down || pad.left || pad.right))
                    h.trace<<"test equipment semantic A="<<pad.confirm.pressed<<" B="<<pad.cancel.pressed
                           <<" X="<<pad.secondary.pressed<<" LT="<<pad.previous_category.pressed
                           <<" RT="<<pad.next_category.pressed<<" dpad="<<pad.up<<pad.down<<pad.left<<pad.right<<std::endl;
#endif
#if defined(__ANDROID__) || defined(PAL4_IOS)
                configureTouch();
                const bool touchCombat=touchControls.Mode()==TouchControlMode::combat;
                const bool touchField=touchControls.Mode()==TouchControlMode::field;
                const auto touchMovement=touchControls.Movement();
                const auto touchCamera=touchControls.TakeCamera();
                const auto touchDistanceSteps=touchControls.TakeDistanceSteps();
                const bool touchA=touchControls.TakePress(TouchButton::a);
                const bool touchB=touchControls.TakePress(TouchButton::b);
                const bool touchX=touchControls.TakePress(TouchButton::x);
                const bool touchY=touchControls.TakePress(TouchButton::y);
                if(touchCombat){
                    pad.confirm.held=pad.confirm.held || touchA || touchControls.Held(TouchButton::a);
                    pad.confirm.pressed=pad.confirm.pressed || touchA;
                    pad.cancel.held=pad.cancel.held || touchB || touchControls.Held(TouchButton::b);
                    pad.cancel.pressed=pad.cancel.pressed || touchB;
                    // Translate the floating stick into the same direction
                    // edges as the Switch D-pad. Holding a direction selects once.
                    if(std::abs(touchMovement.x)>=std::abs(touchMovement.y)){
                        pad.left=pad.left || touchMovement.x<-.5f;
                        pad.right=pad.right || touchMovement.x>.5f;
                    }else{
                        pad.up=pad.up || touchMovement.y>.5f;
                        pad.down=pad.down || touchMovement.y<-.5f;
                    }
                }
#endif
                const auto sampledPad=pad;
                // Latch ownership across the event loop, including a keyboard,
                // touch or gamepad action that closes the window this frame.
                statusModalInput=statusModalInput || statusVisible();
                if(statusModalInput){
                    const auto button=gamepadFocused && controller.Active()?pad.confirm:GamepadButton{};
                    ui.StatusGamepad(button.held,button.pressed,button.released);
                    pad={};
                }
                const bool huarongInput=puzzleModal.Gamepad(pad,h.trace);
                const bool jigsawInput=jigsawModal.Gamepad(pad);
                const bool minigameInput=statusModalInput || huarongInput || jigsawInput;
                const bool a=pad.confirm.held,b=pad.cancel.held,x=pad.secondary.held;
                const bool x_pressed=pad.secondary.pressed;
                bool combat_attack_handled=false;
                const bool pad_up=pad.up,pad_down=pad.down,pad_left=pad.left,pad_right=pad.right;
                const bool combat_input=started && ui.CombatInputActive();
                const bool system_input=rmlSystem && rmlSystem->Active();
                auto systemDirections=std::array{pad_up,pad_down,pad_left,pad_right};
                if(!pad_up && !pad_down && !pad_left && !pad_right){
                    if(std::abs(pad.x)>std::abs(pad.y)){
                        systemDirections[2]=pad.x<-.5f;
                        systemDirections[3]=pad.x>.5f;
                    }else{
                        systemDirections[0]=pad.y>.5f;
                        systemDirections[1]=pad.y<-.5f;
                    }
                }
                const bool story_choice_input=started && h.story_choice.View().visible;
                const bool save_point_input=savePointOwner && savePointOwner->Active();
                if(save_point_input){if(a&&!previous_a)(void)rmlSavePoint->Key(28u);if(b&&!previous_b)(void)rmlSavePoint->Key(1u);if(pad_up&&!previous_up)(void)rmlSavePoint->Key(200u);if(pad_down&&!previous_down)(void)rmlSavePoint->Key(208u);if(pad_left&&!previous_left)(void)rmlSavePoint->Key(203u);if(pad_right&&!previous_right)(void)rmlSavePoint->Key(205u);}
                const bool world_map_input=started && h.world_map.View().visible;
                if(world_map_input){
                    if(a&&!previous_a)worldMap.Key(28u);if(b&&!previous_b)worldMap.Key(1u);
                    if(pad_up&&!previous_up)worldMap.Key(200u);if(pad_down&&!previous_down)worldMap.Key(208u);
                    if(pad_left&&!previous_left)worldMap.Key(203u);if(pad_right&&!previous_right)worldMap.Key(205u);
                }
                const bool choice_input=started && rmlCombatFactory && rmlCombatFactory->ChoiceVisible();
                const bool help_input=rmlHelpState && rmlHelpState->Active();
                const bool foundry_input=shopFoundry && shopFoundry->Active();
                const bool trade_input=rmlStore.Active() || foundry_input || rmlQuest.Active() || rmlInn.Active() || rmlCommon.Active();
#ifdef PAL4_OHOS
                // Pack all virtual-control visibility bits into one notification
                // so ArkTS updates them atomically (multiple independent listeners
                // could interleave and make the pads flicker during dialogue).
                const bool dialogVisible=h.dialog && h.dialog->Visible();
                const bool moviePlaying=media && media->PlayingMovie();
                // A long story sequence is split into many pages; the script
                // briefly hides the dialog between pages while still holding
                // control of the player. Keep the story session active until
                // the controller hands input back, so the virtual pads never
                // flash back in between consecutive dialogue pages.
                static bool ohosStorySession=false;
                if(dialogVisible || moviePlaying) ohosStorySession=true;
                else if(ohosStorySession && h.controller.State().enabled) ohosStorySession=false;
                const bool storyUi=ohosStorySession || dialogVisible || moviePlaying;
                const bool touchMenuOpen = !started || static_cast<bool>(menu) ||
                    system_input || combat_input || trade_input || save_point_input ||
                    world_map_input || story_choice_input || choice_input || help_input ||
                    jigsawModal.Visible() || statusModalInput || ui.TutorialVisible() ||
                    ChapterTextWindowView(h).visible || storyUi;
                // [PAL4_OHOS 路线] 对话加速与游戏加速采用独立原生原子状态：
                // tenfoldSpeed 在鸿蒙端仅代表「对话加速」，不改变正常游戏速度；
                // ohosGameSpeed 来自齿轮页 1（不加速）/2/4/8 档。
                tenfoldSpeed=pal4::sdl_game::HarmonyStoryFastForward();
                // [PAL4_OHOS 路线] 原生侧兜底互斥：对话加速开启时直接忽略游戏加速档位。
                unsigned ohosGameSpeed=tenfoldSpeed?1u:pal4::sdl_game::HarmonyGameSpeed();
                int uiStateMask=0;
                if(touchMenuOpen) uiStateMask|=1;     // hide field pads / feedback button
                if(moviePlaying) uiStateMask|=2;      // movie skip button only
                if(combat_input && !ui.TutorialVisible()) uiStateMask|=4; // combat pad
                if(storyUi && !moviePlaying) uiStateMask|=8; // dialogue: only story toggles
                if(tenfoldSpeed) uiStateMask|=16;     // 对话加速激活
                if(ohosGameSpeed>1) uiStateMask|=32;  // 游戏加速档位激活
                pal4::sdl_game::NotifyHarmonyUiState(uiStateMask);
#endif
#if defined(__ANDROID__) || defined(__APPLE__)
                // Keep the sensor off outside a live target picker. Manual input
                // wins this frame, including a touch that already changed pages.
                const bool tiltPicker=!o.hidden && combat_input && !ui.TutorialVisible() &&
                    !minigameInput && !choice_input && !trade_input && !story_choice_input &&
                    !help_input && !system_input && !save_point_input && !world_map_input &&
                    media && !media->PlayingMovie() &&
                    h.application_states && h.application_states->CurrentStateId()==3u &&
                    rmlCombatFactory && rmlCombatFactory->CanCycleTarget();
#ifdef PAL4_DESKTOP_MACOS
                const int tiltStep=pollCombatTilt(tiltPicker);
                if(tiltPicker && tiltStep && !manualCombatInput && !a && !b && !x &&
#else
                const int tiltStep=host.PollCombatTilt(tiltPicker);
                if(tiltPicker && tiltStep && !manualCombatInput && !touchControls.Visual().stickActive &&
                   !a && !b && !x && !touchX &&
#endif
                   !pad_left && !pad_right && !pad_up && !pad_down)
                    (void)ui.DispatchCombatKey(tiltStep<0?203u:205u);
#endif
                if(trade_input){
                    const auto key=[&](unsigned code){
                        if(rmlCommon.Active())rmlCommon.Key(code);
                        else if(rmlInn.Active())rmlInn.Key(code);
                        else if(rmlQuest.Active())rmlQuest.Key(code);
                        else if(foundry_input)shopForge->Key(code);
                        else rmlStore.Key(code);
                    };
                    if(pad.confirm.pressed)key(28u);
                    if(pad.cancel.pressed)key(1u);
                    if(pad_up&&!previous_up)key(200u);
                    if(pad_down&&!previous_down)key(208u);
                    if(pad_left&&!previous_left)key(203u);
                    if(pad_right&&!previous_right)key(205u);
                    if(rmlStore.Active() && !foundry_input && !rmlQuest.Active() && !rmlInn.Active() && !rmlCommon.Active()){
                        if(pad.previous_page.pressed || pad.previous_category.pressed)key(201u);
                        if(pad.next_page.pressed || pad.next_category.pressed)key(209u);
                    }
                }else if(help_input){
                    if(a&&!previous_a)rmlHelp->Key(28u);if(b&&!previous_b)rmlHelp->Key(1u);
                    if(pad_up&&!previous_up)rmlHelp->Key(200u);if(pad_down&&!previous_down)rmlHelp->Key(208u);
                    if(pad_left&&!previous_left)rmlHelp->Key(203u);if(pad_right&&!previous_right)rmlHelp->Key(205u);
                }else
                if(story_choice_input && !ui.TutorialVisible()){
                    if(a&&!previous_a)storyChoicePage->Key(28u);
                    if(b&&!previous_b)storyChoicePage->Key(1u);
                    if(pad_up&&!previous_up)storyChoicePage->Key(200u);
                    if(pad_down&&!previous_down)storyChoicePage->Key(208u);
                    if(pad_left&&!previous_left)storyChoicePage->Key(203u);
                    if(pad_right&&!previous_right)storyChoicePage->Key(205u);
                } else if(choice_input && !ui.TutorialVisible()){
                    if(a&&!previous_a)(void)rmlCombatFactory->ChoiceKey(28u);
                    if(b&&!previous_b)(void)rmlCombatFactory->ChoiceKey(1u);
                    if(pad_up&&!previous_up)(void)rmlCombatFactory->ChoiceKey(200u);
                    if(pad_down&&!previous_down)(void)rmlCombatFactory->ChoiceKey(208u);
                    if(pad_left&&!previous_left)(void)rmlCombatFactory->ChoiceKey(203u);
                    if(pad_right&&!previous_right)(void)rmlCombatFactory->ChoiceKey(205u);
                } else
                if(combat_input && !ui.TutorialVisible()){
                    if(a&&!previous_a)(void)ui.DispatchCombatKey(28u);
                    if(b&&!previous_b)(void)ui.DispatchCombatKey(1u);
#if defined(__SWITCH__) || defined(__ANDROID__) || defined(PAL4_IOS)
#if defined(__ANDROID__) || defined(PAL4_IOS)
                    const bool attackShortcut=x_pressed || (touchCombat && touchX);
#else
                    const bool attackShortcut=x_pressed;
#endif
                    if(attackShortcut && !system_input && !save_point_input && !world_map_input &&
                       rmlCombatFactory && media && !media->PlayingMovie() && h.application_states &&
                       h.application_states->CurrentStateId()==3u) {
                        combat_attack_handled=rmlCombatFactory->DispatchAttackShortcut();
#ifdef __SWITCH__
                        if(combat_attack_handled)h.trace<<"Combat attack shortcut source=Switch X"<<std::endl;
#else
                        if(combat_attack_handled)h.trace<<"Combat attack shortcut source="
#ifdef __APPLE__
                            <<(x_pressed?"gamepad X":"touch X")<<std::endl;
#else
                            <<(x_pressed?"Android gamepad X":"Android touch X")<<std::endl;
#endif
#endif
                    }
#endif
                    if(pad_up&&!previous_up)(void)ui.DispatchCombatKey(200u);
                    if(pad_down&&!previous_down)(void)ui.DispatchCombatKey(208u);
                    if(pad_left&&!previous_left)(void)ui.DispatchCombatKey(203u);
                    if(pad_right&&!previous_right)(void)ui.DispatchCombatKey(205u);
                }
                else if(system_input && !ui.TutorialVisible()){
                    using Action=SystemGamepadAction;
                    if(pad.confirm.pressed)(void)rmlSystemViews->Gamepad(Action::key,28u);
                    if(pad.cancel.pressed)(void)rmlSystemViews->Gamepad(Action::key,1u);
                    if(pad.secondary.pressed)(void)rmlSystemViews->Gamepad(Action::secondary);
                    constexpr std::array systemDirectionKeys{200u,208u,203u,205u};
                    for(std::size_t i=0;i<systemDirections.size();++i)
                        if(systemDirections[i] && !previousSystemDirections[i])
                            (void)rmlSystemViews->Gamepad(Action::key,systemDirectionKeys[i]);
                    if(pad.previous_page.pressed)(void)rmlSystemViews->Gamepad(Action::previous_main);
                    if(pad.next_page.pressed)(void)rmlSystemViews->Gamepad(Action::next_main);
                    if(pad.previous_category.pressed)(void)rmlSystemViews->Gamepad(Action::previous_child);
                    if(pad.next_category.pressed)(void)rmlSystemViews->Gamepad(Action::next_child);
                }
                const bool select=controller.Button(SDL_CONTROLLER_BUTTON_BACK,6),start=controller.Button(SDL_CONTROLLER_BUTTON_START,7);
                bool selectBack=select && !previous_select;
                // Only accelerate a live,
                // linear scene script; field controls and combat keep X.
                const auto storySpeedAvailable=[&] {
                    return started && !minigameInput && h.game && h.application_states &&
                        h.application_states->CurrentStateId()==1u &&
                        (h.game->State()==ScriptState::prepared || h.game->State()==ScriptState::suspended) &&
                        ((h.dialog && h.dialog->View().visible) ||
                         (h.controller.Initialized() && !h.controller.State().enabled)) &&
                        !(rmlSystem && rmlSystem->Active()) && !ui.CombatInputActive() &&
                        !(savePointOwner && savePointOwner->Active()) && !h.world_map.View().visible &&
                        !h.story_choice.View().visible && !(rmlCombatFactory && rmlCombatFactory->ChoiceVisible()) &&
                        !(rmlHelpState && rmlHelpState->Active()) && !ui.TutorialVisible() &&
                        !ChapterTextWindowView(h).visible &&
                        !(h.interaction_hints && h.interaction_hints->View().visible) &&
                        media && !media->PlayingMovie();
                };
#ifdef PAL4_SWITCH_BENCHMARK
                // QA uses the ordinary X dialogue path, not a held HID button:
                // X would skip a movie or trigger a different field action.
                const auto* surveyForSpeed=pal4::switch_game::bench::activeSurvey;
                const bool qaStorySpeed=!surveyForSpeed || !surveyForSpeed->Capturing();
                const bool gamepadStorySpeed=qaStorySpeed && storySpeedAvailable();
#else
                const bool gamepadStorySpeed=x && storySpeedAvailable();
#endif
#ifdef PAL4_GAME_PANEL
                const bool storySpeedVisible=storySpeedAvailable();
                panelControls.PresentStorySpeed(storySpeedVisible);
                const auto panelSpeedRequested=[&](bool available){
                    return pal4::sdl_game::StoryPanelFastForward(available,panelControls.StorySpeedHeld(),
                        pal4::sdl_game::StoryAutoAdvanceEnabled(),pal4::sdl_game::StoryAutoSpeedEnabled());
                };
                const bool storyPanelSpeed=panelSpeedRequested(storySpeedVisible);
                if(storyPanelSpeed!=previousStoryPanelSpeed){
#ifndef __ANDROID__
                    h.trace<<"Story panel speed="<<(storyPanelSpeed?10:1)<<std::endl;
#else
                    h.trace<<"Android story panel speed="<<(storyPanelSpeed?10:1)<<std::endl;
#endif
                    nextStorySpeedConfirm=0;
                    previousStoryPanelSpeed=storyPanelSpeed;
                }
#endif
#ifdef PAL4_OHOS
                // HarmonyOS has no touch story-speed panel: 10x speed is toggled
                // by single F10 (physical or virtual) and auto-advance by ArkTS.
                const bool storySpeedVisible=storySpeedAvailable();
                constexpr bool storyPanelSpeed=false;
#endif
                const bool freeSceneInput=started && !minigameInput && h.arena && h.controller.Initialized() &&
                    h.controller.State().enabled && !system_input && !help_input && !combat_input && !save_point_input &&
                    !world_map_input && !story_choice_input && !choice_input && !ui.TutorialVisible() &&
                    !(h.dialog && h.dialog->View().visible) && media && !media->PlayingMovie() &&
                    h.application_states && h.application_states->CurrentStateId()==1u;
                if((field_leader_key || pad.switch_leader.pressed) && freeSceneInput &&
                   h.arena->description.type==2u && h.scene_ui.hud_visible &&
                   !ChapterTextWindowView(h).visible && h.game_services && h.game_services->set_leader){
                    std::array<std::uint32_t,4> members{};
                    std::size_t count=0;
                    const auto& slots=h.players.Slots();
                    for(std::uint32_t index=0;index<slots.size();++index)
                        if(slots[index].inventory_enabled)members[count++]=index;
                    if(count>=2){
                        const auto priority=[&slots](std::uint32_t index){
                            return std::bit_cast<std::int32_t>(slots[index].script_index);
                        };
                        const auto sorted=std::span(members).first(count);
                        std::stable_sort(sorted.begin(),sorted.end(),[&](auto left,auto right){
                            return priority(left)<priority(right);
                        });
                        const auto before=h.players.Leader();
                        const auto selected=pal4::MinimapSceneUiInput::RotatePlayerPriorities(sorted,priority,
                            [&h](auto index,auto value){h.players.SetScriptPriority(index,value);});
                        h.game_services->set_leader(static_cast<std::int32_t>(selected));
                        h.trace<<"field leader switched from="<<before<<" to="<<h.players.Leader()<<std::endl;
                    }
                }
#ifdef PAL4_ANDROID_DUAL_SCREEN
                if(secondary.active && freeSceneInput && !trade_input && retainedSceneFrame && rmlSystem &&
                   rmlSystemViews && !jigsawModal.Visible() && !puzzleModal.Visible() && !(rmlPoetry && rmlPoetry->Visible()))
                    secondary.allowed=DispatchFieldAction(h,ui,*rmlSystemViews,secondary.action,openSceneHelp);
#endif
                const bool gamepadFreeSceneInput=GamepadPolicy::field_shortcuts && freeSceneInput && controller.Active();
                int shortcutPage=-1;
                bool shortcutMap=false;
#if defined(__ANDROID__) || defined(PAL4_IOS)
                shortcutPage=customPad.TakePage();
                shortcutMap=customPad.TakeMap();
                if(customPad.TakeHelp() && freeSceneInput)openSceneHelp();
#endif
                // Keep the development launcher's existing return chord. Outside
                // it, Back follows modal Esc and Start opens the original F7 page.
                if(GamepadPolicy::field_shortcuts){
                if(GamepadPolicy::return_to_dev_launcher && select && start) running=false;
#ifdef __SWITCH__
                else if(select && start) {
                    selectBack=false;
                    // A pair of Joy-Cons can report Plus before Minus. Coalesce
                    // the sampled chord with the event-driven capture request.
                    if(feedback && !(previous_select && previous_start))
                        feedback->RequestControllerCapture();
                }
#endif
                else {
                    if(!minigameInput && select && !previous_select) {
                        if(ui.TutorialVisible()) ui.Confirm();
                        else if(save_point_input) (void)rmlSavePoint->Key(1u);
                        else if(world_map_input) worldMap.Key(1u);
                        else if(story_choice_input) storyChoicePage->Key(1u);
                        else if(choice_input) (void)rmlCombatFactory->ChoiceKey(1u);
                        else if(help_input && rmlHelp) rmlHelp->Key(1u);
                        else if(system_input && rmlSystemViews) (void)rmlSystemViews->Gamepad(SystemGamepadAction::key,1u);
                        else if(combat_input) (void)ui.DispatchCombatKey(1u);

                    }
                    if((gamepadFreeSceneInput || (shortcutPage>=0 && freeSceneInput)) && retainedSceneFrame && rmlSystem && h.scene_ui.hud_visible &&
                       h.game_services && h.game_services->open_system_ui){
                        int page=shortcutPage;
                        if(start && !previous_start)page=6;
                        else if(pad_up && !previous_up)page=0;
                        else if(pad_down && !previous_down)page=3;
                        else if(pad_left && !previous_left)page=1;
                        else if(pad_right && !previous_right)page=2;
                        constexpr std::array<unsigned,7> permissions{8,9,10,11,0,13,14};
                        if(page>=0 && rmlSystemViews->CanOpenPage(unsigned(page)+1u) &&
                           h.game_entries.Get(permissions[unsigned(page)]).value_or(0)!=0)
                            h.game_services->open_system_ui(page);
                    }
                }
                if(((pad.previous_page.pressed && gamepadFreeSceneInput) || (shortcutMap && freeSceneInput)) && h.scene_ui.hud_visible &&
                   (!rmlSystem || !rmlSystem->Active()))
                    (void)ui.ToggleMinimap();
                }else{
                    if(select && start)running=false;
                    if(pad.previous_page.pressed
#if PAL4_SDL_DESKTOP_INPUT
                       && !settingsMenuOpen && !system_input
#endif
                    )capture=true;
                }
                previous_up=sampledPad.up;previous_down=sampledPad.down;previous_left=sampledPad.left;previous_right=sampledPad.right;
                previousSystemDirections=systemDirections;
                bool confirm=key_a || pad.confirm.pressed;bool back=key_b || pad.cancel.pressed || (!started && selectBack);
#if defined(__ANDROID__) || defined(PAL4_IOS)
                confirm=confirm || (touchField && touchA);
#endif
                const bool skip=key_x || (x_pressed && !combat_attack_handled);
                if(!ui.TutorialVisible() && (choice_input || story_choice_input || world_map_input || save_point_input || help_input || trade_input)){confirm=false;back=false;}
                const bool left=keys[SDL_SCANCODE_LEFT]||keys[SDL_SCANCODE_A]||pad.left;
                const bool right=keys[SDL_SCANCODE_RIGHT]||keys[SDL_SCANCODE_D]||pad.right;
                const bool up=keys[SDL_SCANCODE_UP]||keys[SDL_SCANCODE_W]||pad.up;
                const bool down=keys[SDL_SCANCODE_DOWN]||keys[SDL_SCANCODE_S]||pad.down;
                float ix=pad.x,iy=pad.y;
                if(left||right)ix=float(right)-float(left);
                if(up||down)iy=float(up)-float(down);
                bool interaction=a||keys[SDL_SCANCODE_RETURN]||keys[SDL_SCANCODE_SPACE];
#if defined(__ANDROID__) || defined(PAL4_IOS)
                if(touchField && touchControls.Visual().stickActive){
                    ix=touchMovement.x;iy=touchMovement.y;
                    customPad.LimitSpeed(ix,iy);
                }
                // Use the same field interaction/confirm route as Space, without
                // setting the separate jump input or gamepad jump latch.
                interaction=interaction || (touchField && (touchA || touchControls.Held(TouchButton::a)));
#endif
#if defined(_WIN32)
                if(testTrapContact && started){
                    const auto state=h.application_states?h.application_states->CurrentStateId():std::nullopt;
                    const bool ready=state==1u && h.game && h.controller.Initialized() &&
                        h.controller.State().enabled && h.scene_ui.hud_visible && retainedSceneFrame &&
                        ((h.game->State()==ScriptState::finished && h.game->Depth()==1) ||
                         (h.game->State()==ScriptState::idle && h.game->Depth()==0)) &&
                        h.interaction_hints && !h.interaction_hints->View().visible && !ui.TutorialVisible() &&
                        !(h.dialog && h.dialog->Visible()) && !(media && media->PlayingMovie()) &&
                        !system_input && !choice_input && !story_choice_input && !world_map_input && !save_point_input;
                    const bool combat_pending=state==3u || (h.application_states &&
                        h.application_states->CombatComposition().Requests().AssignedRequest());
                    const auto input=testTrapContact->Sample(h,ready,combat_pending);
                    ix=input.x;iy=input.y;interaction=false;
                    if(testTrapContact->Done()){
                        running=false;
                        if(!testTrapContact->Success())result=5;
                        break;
                    }
                }
#endif
                 if(liveWaypointInput && started && Ticks()>=nextWaypointPoll){
                     nextWaypointPoll=Ticks()+250;
                     const auto path=o.logs/"live-waypoints.txt";
                     std::error_code error;
                     const auto revision=std::filesystem::last_write_time(path,error);
                     if(!error && revision!=lastWaypointInput){
                         lastWaypointInput=revision;
                         try {
                             const auto length=std::filesystem::file_size(path);
                             if(!length || length>16384u)throw std::runtime_error("invalid waypoint input length");
                             std::ifstream plan(o.route_plan), waypoints(path);
                             if(!plan || !waypoints)throw std::runtime_error("cannot open waypoint input");
                             route=std::make_unique<pal4::graphics::test::SdlNormalRouteInput>(
                                 plan,waypoints,pal4::graphics::test::SdlRouteOrigin::original_save,30000u);
                             route_previous_confirm=false;
                             h.trace<<"live waypoint input accepted"<<std::endl;
                         } catch(const std::exception& failure){
                             h.trace<<"live waypoint input rejected: "<<failure.what()<<std::endl;
                         }
                     }
                 }
                if(route && started && (!testStore || !testStore->InteractionStarted())
                   && (!o.test_position_after_savepoint || testSavePointDone)
                   && (o.test_object_interact.empty() || !o.test_position || testObjectInteractionSent)
                  ){
                    pal4::graphics::test::SdlRouteObservation observed;
                    if(h.arena){observed.world=h.arena->description.world;observed.scene=h.arena->description.scene;
                        const auto& player=h.players.Slots()[h.players.Leader()];observed.x=player.position[0];observed.z=player.position[2];observed.yaw=player.rotation[1];}
                    observed.controller_enabled=h.controller.State().enabled;
                    if(o.test_route_camera_relative && h.game_camera && (o.test_route_camera_scene.empty() ||
                       observed.world+"/"+observed.scene==o.test_route_camera_scene)){const auto pose=h.game_camera->Pose();
                        observed.camera_relative=true;observed.camera_right=pose.right;observed.camera_forward=pose.forward;
#if PAL4_MODERN_GAMEPAD
                        observed.camera_subtracts_right=true;
#endif
                    }
                    observed.story=h.game?h.game_globals[0]:0;
                    if(observed.camera_relative && observed.world=="Q01" && observed.scene=="N01" &&
                       observed.story==10201 && observed.controller_enabled && h.scene_objects){
                        const auto& objects=h.scene_objects->States();
                        const auto bow=std::find_if(objects.begin(),objects.end(),[](const auto& object){
                            return object.name=="MO002" && object.visible && object.active;
                        });
                        if(bow!=objects.end()){
                            observed.bow_position=std::array{bow->position[0],bow->position[2]};
                            const auto& player=h.players.Slots()[h.players.Leader()];
                            if(player.actor && std::hypot(bow->position[0]-observed.x,bow->position[2]-observed.z)<160.f){
                                if(const auto sphere=ActorBindSphere(*player.actor)){
                                    const auto target=h.scene_objects->FindInteraction(player.position,(*sphere)[3]*2.f);
                                    observed.bow_selected=target && &objects[*target]==&*bow;
                                }
                            }
                        }
                    }
                    observed.script_idle=h.game && ((h.game->State()==ScriptState::finished && h.game->Depth()==1) ||
                        (h.game->State()==ScriptState::idle && h.game->Depth()==0));
                    observed.dialog_visible=h.dialog && h.dialog->View().visible;
                    observed.tutorial_visible=ui.TutorialVisible();
                    observed.combat_active=ui.CombatInputActive() || (h.application_states && h.application_states->CurrentStateId()==3u);
                    observed.live_free_field=liveWaypointInput && h.application_states &&
                        h.application_states->CurrentStateId()==1u && !statusModalInput &&
                        !system_input && !choice_input && !story_choice_input && !world_map_input &&
                        !save_point_input && !help_input && !trade_input && media && !media->PlayingMovie();
                    if(!testFieldDeclaration.empty() && h.game && observed.world+"/"+observed.scene==o.test_position_scene){
                        if(!testFieldEventSeen && h.game->ContainsCall(observed.world,testFieldDeclaration)){
                            testFieldEventSeen=true;
                            if(h.scene_events)testFieldEventName=h.scene_events->LastDispatchedEvent();
                        }
                        testFieldEventReturned=testFieldEventSeen && observed.script_idle && observed.controller_enabled &&
                            !observed.dialog_visible && !observed.tutorial_visible && !observed.combat_active &&
                            !h.story_choice.View().visible && observed.story==o.test_loaded_story;
                    }
                    const bool finishStoryAfterCombat=continuousCombatRoute || (o.test_combat_normal && o.test_stop_story>=0);
                    // A bounded battle test stops walking at victory. A live
                    // waypoint run keeps driving the same field session.
                    if(finishStoryAfterCombat && !continuousCombatRoute && combat_test && combat_test->Done() &&
                       (o.test_save_point_slot<0 || observed.story!=o.test_stop_story))observed.controller_enabled=false;
                    if(!o.test_visit_room.empty() && h.arena && h.scene_renderer &&
                       h.application_states && h.application_states->CurrentStateId()==1u &&
                       observed.controller_enabled && observed.script_idle && !observed.dialog_visible &&
                       !observed.tutorial_visible && !h.story_choice.View().visible &&
                       !observed.combat_active && observed.story==o.test_loaded_story){
                        const auto currentScene=observed.world+"/"+observed.scene;
                        if(!testRoomEntered && currentScene==o.test_visit_room){
                            testRoomEntered=true;
                            h.trace<<"test room entered scene="<<currentScene<<" story="<<observed.story<<std::endl;
                        }else if(testRoomEntered && currentScene==o.test_position_scene){
                            testRoomReturned=true;
                        }
                    }
                    const bool waitingAtStoryTarget=!o.test_target_scene.empty() &&
                        observed.world+"/"+observed.scene==o.test_target_scene &&
                        (o.test_stop_story<0 || observed.story==o.test_stop_story) &&
                        (o.test_save_point_slot<0 || testSavePointPhase>=1) &&
                        (!o.test_stage_position || testStagePositionDone) &&
                        observed.controller_enabled && observed.script_idle &&
                        !observed.dialog_visible && !observed.tutorial_visible && !observed.combat_active;
                    const auto sample=(testRoomReturned || testFieldEventReturned || waitingAtStoryTarget)?pal4::graphics::test::SdlRouteSample{}:
                        (TestM01ScriptedStory(o) || testObjectRouteCombat || finishStoryAfterCombat) && observed.combat_active?pal4::graphics::test::SdlRouteSample{}:
                        route->Sample(observed);
                    if(!o.test_position && !testClimbLowerRoute && !o.test_object_interact.empty() && sample.boundary=="waypoint_input_completed")
                        testObjectRouteArrived=true;
                    if(testSceneInteraction && sample.boundary=="waypoint_input_completed")testSceneInteractionRouteArrived=true;
                    if(testClimb && sample.boundary=="waypoint_input_completed")testClimbRouteArrived=true;
                    if(testRest && sample.boundary=="waypoint_input_completed")testRest->route_arrived=true;
                    if(!sample.finished){ix=sample.input.x;iy=sample.input.y;interaction=sample.input.confirm;
                        confirm=confirm || sample.confirm_edge || (interaction && !route_previous_confirm);}
                    else {ix=iy=0;interaction=false;}
                    route_previous_confirm=interaction;
                    route_trace<<"{\"world\":"<<std::quoted(observed.world)<<",\"scene\":"<<std::quoted(observed.scene)
                        <<",\"route\":"<<std::quoted(sample.route)<<",\"waypoint\":"<<sample.waypoint<<",\"story\":"<<observed.story
                        <<",\"position\":["<<observed.x<<','<<observed.z<<"],\"yaw\":"<<observed.yaw
                        <<",\"input\":["<<ix<<','<<iy<<','<<(interaction?1:0)<<"],\"confirm_edge\":"<<(sample.confirm_edge?"true":"false")
                        <<",\"controller_enabled\":"<<(observed.controller_enabled?"true":"false")
                        <<",\"script_idle\":"<<(observed.script_idle?"true":"false")
                        <<",\"script_depth\":"<<(h.game?h.game->Depth():0)
                        <<",\"dialog_visible\":"<<(observed.dialog_visible?"true":"false")
                        <<",\"tutorial_visible\":"<<(observed.tutorial_visible?"true":"false")
                        <<",\"combat_active\":"<<(observed.combat_active?"true":"false")<<",\"boundary\":"<<std::quoted(sample.boundary);
                    WriteApplicationState(route_trace,h);route_trace<<"}\n";
                    if(++route_trace_frames%60u==0u)route_trace.flush();
                    if(sample.finished){
                        route_trace.flush();
                        if(o.hidden && h.monster_scene_runtime && h.monster_scene_runtime->ActorsBound()){
                            auto& runtime=*h.monster_scene_runtime;auto& monsters=runtime.Monsters();
                            const auto& player=h.players.Slots()[h.players.Leader()];
                            std::ofstream output(o.logs/"route-monsters-final.json");
                            if(!output)throw std::runtime_error("route monster diagnostic unavailable");
                            output<<"{\"player\":["<<player.position[0]<<','<<player.position[1]<<','<<player.position[2]
                                  <<"],\"player_radius\":"<<h.controller.State().collision_radius<<",\"monsters\":[";
                            for(std::size_t i=0;i<runtime.ActorCount();++i){
                                if(i)output<<',';
                                auto& actor=runtime.Actor(i);const auto handle=actor.Handle();const auto& state=actor.State();
                                const auto value=[&](std::size_t offset){return std::bit_cast<float>(state.words[offset/4u]);};
                                const auto motion=monsters.MotionTransform(handle);
                                output<<"{\"name\":"<<std::quoted(monsters.Source(handle).name)
                                    <<",\"resource\":"<<std::quoted(monsters.Source(handle).resource)
                                    <<",\"action\":"<<std::quoted(std::string(monsters.Action(handle)))
                                    <<",\"animation_time\":"<<monsters.AnimationTime(handle)
                                    <<",\"field_skill_state\":"<<state.words[0x730u/4u]
                                    <<",\"manager_position\":["<<value(0xacu)<<','<<value(0xb0u)<<','<<value(0xb4u)
                                    <<"],\"motion_position\":["<<motion.position[0]<<','<<motion.position[1]<<','<<motion.position[2]
                                    <<"],\"interaction_radius\":"<<value(0xdcu)<<",\"target_token\":"<<state.words[0x6e4u/4u]
                                    <<",\"interaction_state\":"<<state.words[0x700u/4u]<<'}';
                            }
                            output<<"]}\n";if(!output)throw std::runtime_error("route monster diagnostic write failed");
                            if(h.monster_gameplay) {
                                std::ofstream sceneReport(o.logs/"monster-scene-route-final.json");
                                if(!sceneReport)throw std::runtime_error("route monster state diagnostic unavailable");
                                h.monster_gameplay->WriteReport(sceneReport);
                                if(!sceneReport)throw std::runtime_error("route monster state diagnostic write failed");
                            }
                        }
                         if(liveWaypointInput){
                             h.trace<<"live waypoint input finished boundary="<<sample.boundary<<std::endl;
                         } else if(sample.boundary!="combat_input_handoff"
                           && !(o.test_save_point_slot>=0 && sample.boundary=="waypoint_input_completed" &&
                                (testSavePointPhase>=1 || (!o.test_target_scene.empty() &&
                                 observed.world+"/"+observed.scene==o.test_target_scene && observed.story==o.test_stop_story)))
                           && !(o.test_jump_hint && testJumpSeen && testJumpLeft && (!o.test_jump_action || testJumpPhase==4) && sample.boundary=="waypoint_input_completed")
                           && !(!o.test_local_float.empty() && testLocalFloatRunning && sample.boundary=="waypoint_input_completed")
                           && !(!o.test_object_interact.empty() && (testObjectInteractionSent || testObjectRouteArrived) && sample.boundary=="waypoint_input_completed")
                           && !(testSceneInteraction && testSceneInteractionRouteArrived && sample.boundary=="waypoint_input_completed")
                           && !(testClimbRouteArrived && sample.boundary=="waypoint_input_completed")
                           && !(testRest && testRest->route_arrived && sample.boundary=="waypoint_input_completed")
                           && !(testStore && sample.boundary=="waypoint_input_completed")
                           ){running=false;result=5;}
                        else if(o.test_jump_hint && testJumpSeen && testJumpLeft && (!o.test_jump_action || testJumpPhase==4)){running=false;}
                        route.reset();
                    }
                }
                if(testClimb && started && testClimbRouteArrived && !testClimbPassed){
                    const auto& leader=h.players.Slots()[h.players.Leader()];
                    const bool correctScene=h.arena && h.arena->description.world=="Q01" && h.arena->description.scene=="Q01";
                    const bool scriptIdle=h.game && ((h.game->State()==ScriptState::finished && h.game->Depth()==1) ||
                        (h.game->State()==ScriptState::idle && h.game->Depth()==0));
                    const bool actionActive=h.game && h.game->ContainsActive("Q01",testClimb->Declaration());
                    const auto sample=testClimb->Sample({leader.position,true,h.controller.State().enabled &&
                        !ui.TutorialVisible() && !(h.dialog && h.dialog->View().visible),scriptIdle,actionActive,
                        correctScene,!h.error.empty() || (h.game && h.game->State()==ScriptState::failed)});
                    ix=iy=0.f;
                    if(sample.reverse_waypoint){
                        if(!testClimbReverse){
                            std::ostringstream coordinates;
                            coordinates<<(*sample.reverse_waypoint)[0]<<' '<<(*sample.reverse_waypoint)[1]<<'\n';
                            std::istringstream input(coordinates.str());
                            testClimbReverse=std::make_unique<pal4::graphics::test::MainlineWaypointInput>(input);
                        }
#if PAL4_MODERN_GAMEPAD
                        const auto pose=h.game_camera->Pose();
                        const auto input=testClimbReverse->SampleCamera(leader.position[0],leader.position[2],pose.right,pose.forward);
#else
                        const auto input=testClimbReverse->Sample(leader.position[0],leader.position[2],leader.rotation[1]);
#endif
                        ix=input.x;iy=input.y;
                    }
                    if(sample.send_space){
                        SDL_Event key{};key.type=SDL_KEYDOWN;key.key.windowID=SDL_GetWindowID(window);
                        key.key.state=SDL_PRESSED;key.key.keysym.sym=SDLK_SPACE;key.key.keysym.scancode=SDL_SCANCODE_SPACE;
                        if(SDL_PushEvent(&key)!=1)throw std::runtime_error("Q01 climb SDL press rejected");
                        key.type=SDL_KEYUP;key.key.state=SDL_RELEASED;
                        if(SDL_PushEvent(&key)!=1)throw std::runtime_error("Q01 climb SDL release rejected");
                    }
                    if(sample.finished){
                        testClimbPassed=sample.success;
                        if(!sample.success || !testClimbLowerRoute)running=false;
                        if(!sample.success)result=5;
                    }
                }
                if(testClimbLowerRoute && testClimbPassed && !testObjectRouteArrived){
                    ix=iy=0;
                    interaction=false;
                    if(!h.arena || h.arena->description.world!="Q01" || h.arena->description.scene!="Q01" ||
                       !testClimb->OnLowerLayer(h.players.Slots()[h.players.Leader()].position[1]) ||
                       ++testClimbLowerFrames>6000u){
                        testObjectBoundary="lower_pickup_route_incomplete";
                        running=false;result=5;
                    }else if(h.controller.State().enabled && h.game &&
                       ((h.game->State()==ScriptState::finished && h.game->Depth()==1) ||
                        (h.game->State()==ScriptState::idle && h.game->Depth()==0))){
                        const auto& leader=h.players.Slots()[h.players.Leader()];
#if PAL4_MODERN_GAMEPAD
                        const auto pose=h.game_camera->Pose();
                        auto right=pose.right;
                        for(auto& value:right)value=-value;
                        const auto input=testClimbLowerRoute->SampleCamera("Q01",leader.position[0],leader.position[2],right,pose.forward);
#else
                        const auto input=testClimbLowerRoute->Sample("Q01",leader.position[0],leader.position[2],leader.rotation[1]);
#endif
                        ix=input->x;iy=input->y;
                        testObjectRouteArrived=testClimbLowerRoute->Finished("Q01");
                        route_trace<<"{\"world\":\"Q01\",\"scene\":\"Q01\",\"route\":\"Q01_lower_pickup\",\"waypoint\":"
                            <<testClimbLowerRoute->Next("Q01")<<",\"position\":["<<leader.position[0]<<','<<leader.position[2]
                            <<"],\"height\":"<<leader.position[1]<<",\"input\":["<<ix<<','<<iy<<",0]}\n";
                    }
                }
                if(post_combat_route && started){
                    PostCombatRouteObservation observed;
                    if(h.arena)observed.world=h.arena->description.world;
                    if(h.application_states){const auto state=h.application_states->CurrentStateId();
                        observed.application_state=state?static_cast<int>(*state):-1;
                        observed.combat_request_assigned=h.application_states->CombatComposition().Requests().AssignedRequest()!=0;}
                    const auto& player=h.players.Slots()[h.players.Leader()];
                    observed.x=player.position[0];observed.z=player.position[2];observed.yaw=player.rotation[1];
                    observed.controller_enabled=h.controller.State().enabled;
                    observed.script_idle=h.game && h.game->State()==ScriptState::finished && h.game->Depth()==1;
                    observed.dialog_visible=h.dialog && h.dialog->View().visible;
                    observed.tutorial_visible=ChapterTextWindowView(h).visible;
                    observed.runtime_failed=!h.error.empty() || (h.game && h.game->State()==ScriptState::failed);
                    observed.m01_func2004_active=h.game && h.game->ContainsCall("M01","void func2004()");
                    auto* routeCombatFactory=rmlCombatFactory.get();
                    if(routeCombatFactory){const auto input=routeCombatFactory->ObserveInput();
                        observed.first_scripted_request=input.configured_monster==2579u && input.configured_turn==4u && input.configured_result==2u;
                        observed.random_combat_request=observed.combat_request_assigned && input.available && input.configured_monster==0u && input.configured_turn==0u && input.configured_result==1u;}
                    const auto sample=post_combat_route->Sample(observed);
                    ix=sample.input.x;iy=sample.input.y;interaction=sample.input.confirm;
                    confirm=confirm || sample.confirm_edge;
                    post_combat_log<<"{\"elapsed_ms\":"<<(now-begin)<<",\"world\":"<<std::quoted(observed.world)<<",\"state\":"<<observed.application_state
                        <<",\"story\":"<<h.game_globals[0]<<",\"waypoint\":"<<sample.waypoint
                        <<",\"position\":["<<observed.x<<','<<observed.z<<"],\"yaw\":"<<observed.yaw
                        <<",\"input\":["<<ix<<','<<iy<<"],\"confirm\":"<<(sample.confirm_edge?"true":"false")
                        <<",\"func2004\":"<<(observed.m01_func2004_active?"true":"false")
                        <<",\"random_combat\":"<<(observed.random_combat_request?"true":"false")
                        <<",\"request_assigned\":"<<(observed.combat_request_assigned?"true":"false")
                        <<",\"controller_enabled\":"<<(observed.controller_enabled?"true":"false")
                        <<",\"script_idle\":"<<(observed.script_idle?"true":"false")
                        <<",\"dialog_visible\":"<<(observed.dialog_visible?"true":"false")
                        <<",\"tutorial_visible\":"<<(observed.tutorial_visible?"true":"false")
                        <<",\"finished\":"<<(sample.finished?"true":"false")<<",\"success\":"<<(sample.success?"true":"false")
                        <<",\"boundary\":"<<std::quoted(sample.boundary)<<"}\n";
                    post_combat_log.flush();
                    if(sample.finished){if(!sample.success || !o.test_chapter_story){running=false;if(!sample.success)result=5;}
                        else{post_combat_route.reset();story_test=std::make_unique<TestChapterStoryInputs>();
                            story_log.open(o.logs/"chapter-story-inputs.jsonl",std::ios::trunc);
                            if(!story_log)throw std::runtime_error("story trace unavailable");}}
                }
                if((story_test || departure_test) && started
                   && !(testTaiping && story_finished)
                  ){
                    const auto& leader=h.players.Slots()[h.players.Leader()];
                    std::optional<std::pair<std::array<float,3>,std::array<float,3>>> departureCamera;
#if PAL4_MODERN_GAMEPAD
                    if(departure_route!=StoryRoute::none){
                        if(!h.game_camera)throw std::logic_error("departure camera is not available");
                        const auto pose=h.game_camera->Pose();departureCamera=std::pair{pose.right,pose.forward};
                    }
#endif
                    const auto navigation=departure_waypoints.Sample(departure_route,
                        h.arena?h.arena->description.world:std::string{},h.arena?h.arena->description.scene:std::string{},
                        leader.position[0],leader.position[2],leader.rotation[1],departureCamera);
                    ix=navigation.input.x;iy=navigation.input.y;interaction=navigation.input.confirm;
                    std::ostringstream row;row<<"\"segment\":"<<std::quoted(navigation.segment)<<",\"waypoint\":"<<navigation.waypoint
                        <<",\"position\":["<<leader.position[0]<<','<<leader.position[2]<<"],\"input\":["<<ix<<','<<iy<<']'
                        <<",\"boundary\":"<<std::quoted(navigation.boundary);
                    auto observation=std::move(row).str();
                    if(observation!=last_departure_observation){
                        last_departure_observation=std::move(observation);
                        story_log<<"{\"navigation\":{"<<last_departure_observation<<"}}\n";
                        if(!o.test_realtime_departure || !navigation.boundary.empty() || now-lastNavigationFlush>=1000){
                            story_log.flush();
                            lastNavigationFlush=now;
                        }
                    }
                    if(!navigation.boundary.empty()){running=false;result=5;}
                }
                if(testTaiping && started && (!(o.test_chapter_story || departure_test) || story_finished) && !testTaipingDone){
                    TaipingObservation observed;
                    observed.scene_ready=h.arena && h.application_states && h.application_states->CurrentStateId()==1u && h.players.Prepared();
                    observed.combat=combat_input || (h.application_states && h.application_states->CurrentStateId()==3u);
                    if(h.arena){observed.world=h.arena->description.world;observed.scene=h.arena->description.scene;}
                    observed.story=h.game_globals[0];observed.control=h.controller.State().enabled;
                    observed.script_idle=h.game && ((h.game->State()==ScriptState::finished && h.game->Depth()==1) ||
                        (h.game->State()==ScriptState::idle && h.game->Depth()==0));
                    observed.dialog=h.dialog && h.dialog->View().visible;
                    observed.modal=observed.dialog || ui.TutorialVisible() || system_input || choice_input ||
                        story_choice_input || world_map_input || save_point_input || help_input;
                    if(o.test_taiping_near_transitions && observed.scene_ready && observed.world=="M02" &&
                       observed.story==20200 && ((taipingNearStage==0 && observed.scene=="1") ||
                        (taipingNearStage==1 && observed.scene=="3"))){
                        if(observed.control && observed.script_idle && !observed.modal)++taipingNearReadyFrames;
                        else taipingNearReadyFrames=0;
                        if(taipingNearReadyFrames>=10){
                            const std::array<float,3> requested=taipingNearStage==0?
                                std::array<float,3>{-1638.1595f,-1191.9559f,-1793.9482f}:
                                std::array<float,3>{-480.f,-673.5802f,-1340.f};
                            auto grounded=requested;
                            if(!h.game_movement || !h.game_movement->CheckPrimaryAndAdjust(grounded,100.f,100.f) ||
                               std::abs(grounded[1]-requested[1])>25.f)
                                throw std::logic_error("Taiping private placement has no verified nearby ground");
                            const auto leader=h.players.Leader();const auto before=h.players.Slots()[leader].position;
                            h.players.SetPosition(leader,grounded);
                            taipingLog<<"{\"boundary\":\"private_grounded_placement\",\"scene\":"<<std::quoted(observed.scene)
                                <<",\"before\":["<<before[0]<<','<<before[1]<<','<<before[2]<<"],\"requested\":["
                                <<requested[0]<<','<<requested[1]<<','<<requested[2]<<"],\"grounded\":["
                                <<grounded[0]<<','<<grounded[1]<<','<<grounded[2]<<"]}\n";taipingLog.flush();
                            ++taipingNearStage;taipingNearReadyFrames=0;
                        }else observed.control=false;
                    }
                    if(h.players.Prepared()){
                        const auto& leader=h.players.Slots()[h.players.Leader()];
                        observed.x=leader.position[0];observed.z=leader.position[2];observed.yaw=leader.rotation[1];
                        if(h.scene_objects && leader.actor){
                            if(const auto sphere=ActorBindSphere(*leader.actor)){
                                const auto selected=h.scene_objects->FindInteraction(leader.position,(*sphere)[3]*2.f);
                                if(selected){const auto objects=h.scene_objects->States();
                                    if(*selected>=objects.size())throw std::logic_error("Taiping selected object index invalid");
                                    observed.selected=objects[*selected].name;}
                            }
                        }
                    }
#if PAL4_MODERN_GAMEPAD
                    if(h.game_camera){const auto pose=h.game_camera->Pose();observed.camera_relative=true;
                        observed.camera_right=pose.right;observed.camera_forward=pose.forward;}
#endif
                    const auto sample=testTaiping->Sample(observed);
                    ix=sample.movement.x;iy=sample.movement.y;interaction=sample.movement.confirm;
                    confirm=confirm || (interaction && !taipingPreviousConfirm);taipingPreviousConfirm=interaction;
                    if(sample.dialog_confirm){SDL_Event e{};e.type=SDL_KEYDOWN;e.key.windowID=SDL_GetWindowID(window);e.key.state=SDL_PRESSED;
                        e.key.keysym.sym=SDLK_RETURN;e.key.keysym.scancode=SDL_SCANCODE_RETURN;
                        if(SDL_PushEvent(&e)!=1)throw std::runtime_error("Taiping dialogue keydown failed");
                        e.type=SDL_KEYUP;e.key.state=SDL_RELEASED;if(SDL_PushEvent(&e)!=1)throw std::runtime_error("Taiping dialogue keyup failed");}
                    if(!sample.boundary.empty() && sample.boundary!=lastTaipingBoundary){
                        lastTaipingBoundary=sample.boundary;
                        taipingLog<<"{\"boundary\":"<<std::quoted(sample.boundary)<<",\"world\":"<<std::quoted(observed.world)
                            <<",\"scene\":"<<std::quoted(observed.scene)<<",\"story\":"<<observed.story
                            <<",\"position\":["<<observed.x<<','<<observed.z<<"],\"waypoint\":"<<sample.waypoint<<"}\n";taipingLog.flush();
                    }
                    if(sample.failed){running=false;result=5;}
                    if(sample.done){testTaipingDone=true;if(o.test_stop_story<0)running=false;}
                }
                if(choice_input || story_choice_input || world_map_input || save_point_input || help_input || trade_input){ix=iy=0.f;interaction=false;}
                if(o.test_jump_action && testJumpPhase>=1 && testJumpPhase<=3){ix=iy=0.f;interaction=false;}
                const bool jumpModal=minigameInput || system_input || choice_input || story_choice_input || world_map_input || save_point_input || trade_input;
                bool jumpHeld=jumpSpaceHeld;
#if defined(__ANDROID__) || defined(PAL4_IOS)
                jumpHeld=jumpHeld || (touchField && (touchY || touchControls.Held(TouchButton::y)));
                h.camera_distance_steps=touchField && !jumpModal && !statusModalInput && !statusVisible()?touchDistanceSteps:0;
                if(touchControls.Layout().height>0){
                    const float degreesPerPixel=150.f/touchControls.Layout().height;
                    h.camera_yaw_input-=touchCamera.x*degreesPerPixel;
                    h.camera_pitch_input+=touchCamera.y*degreesPerPixel;
                }
#endif
                // A press begun in the scene owns the jump through release.
                gamepadJumpHeld=GamepadPolicy::JumpHeld(a,gamepadFreeSceneInput &&
                    (!rmlSystem || !rmlSystem->Active()),previous_a,gamepadJumpHeld);
                jumpHeld=jumpHeld || gamepadJumpHeld;
                SetChapterJumpInput(h,jumpHeld && !jumpModal);
#if PAL4_SDL_DESKTOP_INPUT
                const bool keyboardScene=started && !minigameInput && h.application_states && h.application_states->CurrentStateId()==1u &&
                    !combat_input && !system_input && !choice_input && !story_choice_input && !world_map_input &&
                    !save_point_input && !route && !departure_test &&
                    ((SDL_GetWindowFlags(window)&SDL_WINDOW_INPUT_FOCUS) || o.test_scene_camera_sweep);
                const bool keyboardMove=keys[SDL_SCANCODE_W] || keys[SDL_SCANCODE_A] ||
                    keys[SDL_SCANCODE_S] || keys[SDL_SCANCODE_D];
                h.camera_relative_keyboard=keyboardScene && keyboardMove;
                if(h.camera_relative_keyboard){
                    ix=float(keys[SDL_SCANCODE_D])-float(keys[SDL_SCANCODE_A]);
                    iy=float(keys[SDL_SCANCODE_W])-float(keys[SDL_SCANCODE_S]);
                }
                const bool cameraInputAllowed=keyboardScene && !trade_input && h.controller.Initialized() &&
                    h.controller.State().enabled && !(h.dialog && h.dialog->View().visible) &&
                    !ui.TutorialVisible() && !(media && media->PlayingMovie());
                h.camera_distance_steps=cameraInputAllowed?cameraWheelSteps:0;
                if(cameraInputAllowed){
                    constexpr float degreesPerPixel=.25f;
                    h.camera_yaw_input-=cameraMouseX*degreesPerPixel;
                    h.camera_pitch_input+=cameraMouseY*degreesPerPixel;
#ifdef PAL4_OHOS
                    if(ohosCameraStickX!=0.f || ohosCameraStickY!=0.f){
                        constexpr float degreesPerSecond=100.f;
                        h.camera_yaw_input-=ohosCameraStickX*degreesPerSecond*dt;
                        h.camera_pitch_input+=ohosCameraStickY*degreesPerSecond*dt;
                    }
#endif
                }else{
                    cameraMouseHeld=false;
                }
                const int desiredCursor=!o.hidden && keyboardMouse && !cameraMouseHeld?SDL_ENABLE:SDL_DISABLE;
                if(desiredCursor!=cursorVisibility && SDL_ShowCursor(desiredCursor)>=0)
                    cursorVisibility=desiredCursor;
#endif
#ifdef PAL4_SWITCH_BENCHMARK
                if(auto* trial=pal4::switch_game::bench::activeSurvey)trial->Steer(h,ix,iy);
#endif
                if(minigameInput){ix=iy=0.f;interaction=false;confirm=back=false;}
                h.movement_input_gate.Apply(ix,iy,h.input_x,h.input_y);if(!statusModalInput && !statusVisible())SetChapterInteractionInput(h,interaction || (key_a && !minigameInput && !system_input
                    && !choice_input && !story_choice_input && !world_map_input && !save_point_input
                    ));
#if PAL4_MODERN_GAMEPAD
                auto rightX=minigameInput?0.f:controller.Axis(SDL_CONTROLLER_AXIS_RIGHTX,2);
                auto rightY=minigameInput?0.f:-controller.Axis(SDL_CONTROLLER_AXIS_RIGHTY,3);
#ifdef PAL4_SWITCH_BENCHMARK
                if(const auto* sweep=pal4::switch_game::bench::activeSweep){rightX=sweep->Axis();rightY=0;}
                if(const auto* survey=pal4::switch_game::bench::activeSurvey)survey->Camera(rightX,rightY);
#endif
                const auto camera=ModernGamepadCameraDelta(rightX,rightY,dt);
                h.camera_yaw_input+=camera[0];h.camera_pitch_input+=camera[1];
#endif
                const int direction=ix<-.5f||iy>.5f?-1:ix>.5f||iy<-.5f?1:0;
                const int menuVertical=pad.MenuVertical(iy);
                const int menuHorizontal=pad.MenuHorizontal(ix);
                const auto menuRepeat=[now](int held,int& previous,std::uint64_t& next){
                    if(!held){previous=0;next=0;return 0;}
                    if(held!=previous){previous=held;next=now+350;return held;}
                    if(now>=next){next=now+110;return held;}
                    return 0;
                };
                const int menuMove=key_direction?key_direction:menuRepeat(menuVertical,menuHeldVertical,menuVerticalRepeat);
                const int menuPage=key_menu_horizontal?key_menu_horizontal:menuRepeat(menuHorizontal,menuHeldHorizontal,menuHorizontalRepeat);
                const int move=key_direction?key_direction:direction && direction!=previous_direction?direction:0;
                const bool settingsWasVisible=settingsMenuOpen;
                if(settingsWasVisible){
                    using Key=PlayerSettingsKey;
                    if(menuMove)playerSettings->Key(menuMove<0?Key::previous:Key::next);
                    if(menuPage)playerSettings->Key(menuPage<0?Key::decrease:Key::increase);
                    if(pad.previous_page.pressed)playerSettings->Key(Key::tab_previous);
                    if(pad.next_page.pressed)playerSettings->Key(Key::tab_next);
                    if(confirm)playerSettings->Key(Key::activate);
                    if(back)playerSettings->Key(Key::close);
                    if(const auto requested=playerSettings->TakeApplyRequest();requested){
                        try{
                            const auto applied=settingsPlatform->Apply(*requested);
                            playerOptions.Apply(playerSettings->Options());
                            if(applied){
                                playerSettings->Configure(settingsPlatform->Monitors(),playerOptions.Read());
                                playerSettings->Show(*applied,settingsPlatform->Modes(applied->monitor));
                            }
                            playerSettings->SetApplyResult(true,{});
                        }catch(const std::exception& error){
                            h.trace<<"player settings apply: "<<error.what()<<std::endl;
                            playerSettings->SetApplyResult(false,error.what());
                        }
                    }
                    if(playerSettings->TakeClose()){
                        playerSettings->Hide();
                        settingsMenuOpen=false;
                        menu->ResumeUi();
                    }
                }
                previous_a=sampledPad.confirm.held;previous_b=sampledPad.cancel.held;previous_select=select;previous_start=start;previous_direction=direction;
                if(!started
                   && !settingsWasVisible
                ){
                    if(media && media->PlayingMovie()){if(confirm || back)media->SkipMovie("controller");}
                    else if(pictureGallery){
                        if(menuPage)pictureGallery->Key(menuPage<0?203u:205u);else if(menuMove)pictureGallery->Key(menuMove<0?200u:208u);
                        if(confirm)pictureGallery->Key(28u);
                        if(back)pictureGallery->Key(1u);
                    }else if(movieGallery){
                        if(movieGallery->Visible()){
                        if(menuPage)movieGallery->Key(menuPage<0?203u:205u);else if(menuMove)movieGallery->Key(menuMove<0?200u:208u);
                        if(confirm)movieGallery->Key(28u);
                        if(back)movieGallery->Key(1u);
                        }
                    }else if(quiz){
                        if(quizTutorial && quizTutorial->Visible()){
                            if(menuMove)quizTutorialView->Scroll(menuMove*10.f);
                            if(confirm || back){const auto v=quizTutorial->View();(void)quizTutorial->Close(v.generation,v.id);quizTutorialView->Close();}
                        }else if(quizResult && quizResult->Presented()){
                            if(confirm || back)quizResult->Key(back?1u:28u);
                        }else{
                            if(menuPage)quiz->Key(menuPage<0?203u:205u);
                            else if(menuMove)quiz->Key(menuMove<0?200u:208u);
                            if(confirm)quiz->Key(28u);
                            if(back)quiz->Key(1u);
                        }
                    }else if(cast){
                        if(menuPage)cast->Key(menuPage<0?203u:205u);
                        else if(menuMove)cast->Key(menuMove<0?200u:208u);
                        if(confirm)cast->Key(28u);
                        if(back)cast->Key(1u);
                    }else if(about){
                        if(menuPage)(void)about->HandleOriginalKey(menuPage<0?203u:205u);
                        else if(menuMove)(void)about->HandleOriginalKey(menuMove<0?200u:208u);
                        if(confirm)(void)about->HandleOriginalKey(28u);
                        if(back)(void)about->HandleOriginalKey(1u);
                    }else
                    {if(menu->LoadWindowVisible()){
                        if(menuMove)menu->MoveSelection(menuMove);if(menuPage)menu->MoveLoadPage(menuPage);
                    }else if(menuMove||menuPage)menu->MoveSelection(menuMove?menuMove:menuPage);
                    if(confirm)menu->ActivateSelection();
                    if(back){
                        if(menu->LoadWindowVisible())menu->CloseLoadWindow();
#ifdef PAL4_OHOS
                        // HarmonyOS: ESC/BACK must never terminate the game,
                        // even while held on the title menu. The native window
                        // filter keeps ESC from minimising the window instead.
#else
                        else {
#ifdef __APPLE__
                            if(running)host.OnTitleExit();
#endif
                            running=false;
                        }
#endif
                    }
                        if(const auto action=menu->TakeAction())try{
                            if(*action==MainMenuAction::new_game){menu_audio.reset();menu.reset();
                                logoPresentation.reset();
                                BeginNewGame(h);seedTestSession();media=createMedia();started=true;
                                if(o.test_title_new_game){
                                    testTitleNewGameEntered=true;
                                    h.trace<<"test title New Game activated via SDL"<<std::endl;
                                }
                            }
                            else if(*action==MainMenuAction::load_game){
                                const auto root=o.save_root;std::int32_t first=-1;
                                for(unsigned page=0;page<SaveCatalog::pages && first<0;++page)
                                    for(const auto& slot:SaveCatalog(root).ReadPage(page))if(slot.header && slot.error.empty()){first=slot.slot;break;}
                                openTitleLoadList(first);
                            }
                            else if(*action==MainMenuAction::exit){
#if defined(_WIN32)
                                observedTitleExit=true;
#elif defined(__APPLE__)
                                if(running)host.OnTitleExit();
#endif
                                running=false;
                            }
                            else if(*action==MainMenuAction::settings){
                                titleClick();
                                const auto current=settingsPlatform->Current();
                                playerSettings->Configure(settingsPlatform->Monitors(),playerOptions.Read());
                                menu->SuspendUi();
                                playerSettings->Show(current,settingsPlatform->Modes(current.monitor));
                                settingsMenuOpen=true;
                            }
                            else if(*action==MainMenuAction::picture){
                                if(!quizDatabase)quizDatabase=std::make_unique<OriginalDatabaseCatalogs>(ReadGameplayDatabasePackage(h.game_data));
                                auto next=std::make_unique<pal4::sdl_game::RmlPictureGallery>(vulkanPlatform->UiContext(),uiAssets,uiReader,*quizDatabase);
                                menu->SuspendUi();try{next->Open();}catch(...){menu->ResumeUi();throw;}pictureGallery=std::move(next);
                            }
                            else if(*action==MainMenuAction::movie){
                                if(!quizDatabase)quizDatabase=std::make_unique<OriginalDatabaseCatalogs>(ReadGameplayDatabasePackage(h.game_data));
                                if(!media)media=createMedia();
                                auto next=std::make_unique<pal4::sdl_game::RmlMovieGallery>(vulkanPlatform->UiContext(),uiAssets,uiReader,*quizDatabase,*media,h.settings.movie_flags);
                                menu->SuspendUi();try{next->Open();}catch(...){menu->ResumeUi();throw;}movieGallery=std::move(next);
                            }
                            else if(*action==MainMenuAction::quest){
                                if(!quizDatabase)quizDatabase=std::make_unique<OriginalDatabaseCatalogs>(ReadGameplayDatabasePackage(h.game_data));
                                if(!quizTutorial){
                                    quizTutorial=std::make_unique<TutorialServices>(quizTutorialNext,quizDatabase->tutorials,1,h.settings.tutorials_enabled,[&](unsigned){h.settings_store->Save(h.settings);});
                                    quizTutorialAssets=std::make_unique<DialogAssets>(uiReader);
                                    quizTutorialView=pal4::rmlui::CreateTextWindowView(vulkanPlatform->UiContext(),uiAssets,uiReader,[&](auto generation,auto id){return quizTutorial->Close(generation,id);});
                                }
                                auto view=pal4::rmlui::CreateControlPageView(vulkanPlatform->UiContext(),uiAssets,uiReader,"PalTestWindow",{},pal4::rmlui::RootSizing::source_maximum);
                                pal4::sdl_game::QuizServices services;
                                services.completion_flag=[&](unsigned offset,unsigned value){if(offset<0x1c || offset>0x24 || (offset-0x1c)%4)throw std::logic_error("quiz settings offset");h.settings.pal_test_results[(offset-0x1c)/4]=value;};
                                services.save_settings=[&]{h.settings_store->Save(h.settings);};
                                services.sound=[&](std::string_view name,bool){
                                    if(!menu_audio)return;
                                    try{menu_audio->PlayQuiz(h.ReadSound("gamedata\\PALSound\\"+std::string(name)));}
                                    catch(const std::exception& e){h.trace<<"quiz sound unavailable: "<<e.what()<<std::endl;}
                                };
                                services.result=[&](std::string_view text,float x,float y,unsigned mode,unsigned){
#ifdef _WIN32
                                    if(o.test_quiz_input)testQuizResultText=text;
#endif
                                    if(!quizResult){quizResult=pal4::rmlui::CreatePromptView(vulkanPlatform->UiContext(),uiAssets,uiReader,PromptKind::common,[&]{return ++quizPromptOrder;});
                                        quizResult->BindInput([&](bool key,std::uint32_t value){if((key && (value==1 || value==28)) || (!key && value==std::uint32_t(PromptControl::ok)))quizResult->SetPresented(false);});}
                                    // CommonDialog.rml contains all three controls. The original
                                    // quiz requests only OK (4) for both pass and fail.
                                    quizResult->SetText(text);
                                    LayoutGamePrompt(*quizResult,{x,y});
                                    quizResult->SetVisible(PromptControl::ok,(mode&4u)!=0);
                                    quizResult->SetVisible(PromptControl::yes,(mode&1u)!=0);
                                    quizResult->SetVisible(PromptControl::no,(mode&2u)!=0);
                                    quizResult->SetPresented(true);
                                    return 1u;
                                };
                                services.tutorial=[&](unsigned id){if(quizTutorial->ShowFromUi(id)){const auto v=quizTutorial->View();quizTutorialView->Prepare(v,PrepareTutorialPresentation(*quizTutorialAssets,v.source));}};
                                auto next=std::make_unique<pal4::sdl_game::RmlTitleQuiz>(std::move(view),quizDatabase->quiz_questions,quizDatabase->game_strings,std::move(services));
                                menu->SuspendUi();try{next->Open();}catch(...){menu->ResumeUi();throw;}quiz=std::move(next);
                            }
                            else if(*action==MainMenuAction::information){
                                const auto database=ReadOriginalDatabasePackage(h.game_data);
                                auto view=pal4::rmlui::CreateControlPageView(vulkanPlatform->UiContext(),uiAssets,uiReader,"CastWindow",{},pal4::rmlui::RootSizing::source_maximum);
                                auto next=std::make_unique<RmlTitleCast>(std::move(view),database.introductions);
                                menu->SuspendUi();try{next->Open();}catch(...){menu->ResumeUi();throw;}cast=std::move(next);
                            }
                            else if(*action==MainMenuAction::about){
                                const auto database=ReadOriginalDatabasePackage(h.game_data);
                                std::vector<IntroductionRecord> records;records.reserve(database.introductions.size());
                                for(const auto& entry:database.introductions)records.push_back({entry.id,entry.name,entry.text});
                                auto next=std::make_unique<IntroductionPage>(pal4::rmlui::CreateIntroductionView(vulkanPlatform->UiContext(),uiAssets,uiReader));
                                next->SetIntroductionRecords(records);menu->SuspendUi();
                                try{next->Open();}catch(...){menu->ResumeUi();throw;}
                                about=std::move(next);
                            }
                            else h.trace<<"unbound menu action="<<static_cast<int>(*action)<<std::endl;
                        }catch(const DatabaseRecordError& error){reportDatabaseError(error);}
                        if(menu)if(const auto request=menu->TakeLoadRequest()){
                            if(titleLoadInputDriver)observedTitleLoadSlot=request->slot;
                            menu_audio.reset();menu.reset();
                            logoPresentation.reset();
                            (void)loadSelectedSlot(request->slot);
                        }
                    }
                }else if(started){
#ifdef PAL4_OHOS
                    // HarmonyOS ESC rule: cancel first (feedback / movie / System /
                    // settings / modal branches consume ESC earlier), otherwise open
                    // the System menu through the same HUD entry point. key_b is set
                    // only on a non-repeat SDL_KEYDOWN edge, so holding ESC cannot
                    // toggle the menu repeatedly or close the game.
                    if(back && !system_input && !combat_input && !trade_input &&
                       !save_point_input && !world_map_input && !story_choice_input &&
                       !choice_input && !help_input && !jigsawModal.Visible() &&
                       !ui.TutorialVisible() && !ChapterTextWindowView(h).visible &&
                       !(h.dialog && h.dialog->Visible()) &&
                       !(media && media->PlayingMovie()) &&
                       ui.HudSystemButtonInteractive() && rmlSystem &&
                       rmlSystem->OpenFromHud()){
                        h.trace<<"ESC opened System menu"<<std::endl;
                    }
#endif
#if PAL4_SDL_DESKTOP_INPUT
                    // One normal dialogue confirmation per presented frame. Keep
                    // explicit modal choices and tutorials under player control.
                    const bool autoStoryConfirm=tenfoldSpeed && !o.test_story_speed_10x &&
#ifdef PAL4_OHOS
                        // [PAL4_OHOS 路线] 对话加速严格限定线性剧情脚本，正常探索/战斗/菜单不自动翻页。
                        storySpeedAvailable() &&
#endif
                        !confirm && !back && !combat_input && !system_input &&
                        !choice_input && !story_choice_input && !world_map_input && !save_point_input &&
                        !ui.TutorialVisible() && !ChapterTextWindowView(h).visible &&
                        !(h.interaction_hints && h.interaction_hints->View().visible) &&
                        h.dialog && h.dialog->View().visible && !media->PlayingMovie();
                    if(autoStoryConfirm)ui.Confirm();
#else
                    constexpr bool autoStoryConfirm=false;
#endif
                    // Use the same normal confirm path once per presented frame.
                    if(!autoStoryConfirm && gamepadStorySpeed && !confirm && !back && h.dialog && h.dialog->View().visible)
                        ui.Confirm();
#ifdef PAL4_GAME_PANEL
                    else if(storyPanelSpeed && !confirm && !back && now>=nextStorySpeedConfirm &&
                            storySpeedAvailable() && h.dialog && h.dialog->View().visible){
                        ui.Confirm();
                        nextStorySpeedConfirm=now+100;
                    }
                    if(pal4::sdl_game::StoryAutoAdvanceEnabled() && !storyPanelSpeed &&
#ifdef PAL4_OHOS
                       // [PAL4_OHOS 路线] 10 倍速期间不与自动对话同时推进，避免跳过整段剧情。
                       !tenfoldSpeed &&
#endif
                       !gamepadStorySpeed && !confirm && !back && !combat_input && !system_input &&
                       !choice_input && !story_choice_input && !world_map_input && !save_point_input &&
                       storySpeedVisible && h.dialog && h.dialog->Visible() && storySpeedAvailable()){
                        const auto page=h.dialog->PageStatus();
                        const bool speaking=page.voice && h.sound_services && h.sound_services->SamplePlaying(page.voice);
                        if(storyAutoAdvance.Update(page,speaking,dt))ui.Confirm();
                    }else storyAutoAdvance.Reset();
#endif
                    if(confirm && (!combat_input || ui.TutorialVisible()) && (!system_input || ui.TutorialVisible()) && !media->PlayingMovie()){
                        const bool tutorial_was_visible=ui.TutorialVisible();ui.Confirm();
                        if(combat_test && tutorial_was_visible){combat_test_log<<"{\"event\":\"tutorial_confirm\",\"closed\":"
                            <<(!ui.TutorialVisible()?"true":"false")<<"}\n";combat_test_log.flush();}
                    }
                    if(ChapterTextWindowView(h).visible){if(up)ui.ScrollTutorial(-120*dt);if(down)ui.ScrollTutorial(120*dt);if(back && (!combat_input || ui.TutorialVisible()))ui.Confirm();}
#ifdef PAL4_OHOS
                    // [PAL4_OHOS 路线] 补执行冷启动时排队的 ESC 跳过请求。
                    if(movieSkipQueued && media && media->PlayingMovie()){
                        if(media->SkipMovie("queued_escape"))movieSkipQueued=false;
                    }else movieSkipQueued=false;
#endif
                    if((skip || back || confirm || o.skip) && media->PlayingMovie()){
                        media->SkipMovie(o.skip?"explicit_test_option":"user_input");
#ifdef PAL4_OHOS
                        movieSkipQueued=false;
#endif
                    }
                }
                {profile::Scope timing("frame.bind");presenter.Bind();}
#ifdef PAL4_OHOS
                // Spread the first System-menu open cost over four field frames
                // instead of charging ~139 ms of PNG decode/RML layout to a tap.
                if(rmlSystemViews && started && h.application_states &&
                   h.application_states->CurrentStateId()==1u && h.scene_ui.hud_visible &&
                   !(rmlSystem && rmlSystem->Active()) && !(h.dialog && h.dialog->Visible()) &&
                   !(media && media->PlayingMovie()) && !ui.TutorialVisible()){
                    profile::Scope timing("frame.system_warmup");
                    rmlSystemViews->WarmupStep();
                }
#endif
#if defined(__ANDROID__) || defined(PAL4_IOS)
                if(touchView){
                    configureTouch();
                    touchView->Sync(touchControls.Layout(),touchControls.Visual());
                }
#endif
                if(started){
                    if(h.scene_cg)h.scene_cg->SetFrameElapsed(dt);
#if PAL4_SDL_DESKTOP_INPUT
#ifdef PAL4_OHOS
                    // [PAL4_OHOS 路线] 对话加速与齿轮页游戏加速严格互斥，只取单一倍率、不叠加：
                    // 对话加速开启时仅在剧情脚本内以 10× 推进并自动翻页，忽略齿轮档位；
                    // 否则按齿轮 1（不加速）/2/4/8 档推进正常游戏与播片。
                    const bool storyFastActive=tenfoldSpeed && storySpeedAvailable();
                    const unsigned stepSpeed=storyFastActive?10u:ohosGameSpeed;
                    const bool fastForward=stepSpeed>1u;
                    media->SetMovieSpeed(storyFastActive?1.0:static_cast<double>(ohosGameSpeed));
#else
                    const bool diagnosticBattle=o.test_story_speed_10x && !o.test_combat_speed_10x && h.application_states &&
                        h.application_states->CurrentStateId()==3u;
                    // Keep live field timers at normal speed between waypoint requests as well.
                    const bool sceneActive=h.application_states && h.application_states->CurrentStateId()==1u;
                    const bool diagnosticNavigation=o.test_story_speed_10x && sceneActive &&
                        (route || liveWaypointInput || departure_route!=StoryRoute::none || o.test_q01_climb) && h.controller.State().enabled;
                    const bool keyboardSpeed=tenfoldSpeed && !diagnosticBattle && !diagnosticNavigation;
#ifdef PAL4_DESKTOP_PANEL
                    const bool fastForward=keyboardSpeed || gamepadStorySpeed ||
                        (storyPanelSpeed && panelSpeedRequested(storySpeedAvailable()));
#else
                    const bool fastForward=keyboardSpeed || gamepadStorySpeed;
#endif
                    media->SetMovieSpeed(keyboardSpeed?10.0:1.0);
#endif
#elif defined(__ANDROID__) || defined(PAL4_IOS)
                    // Confirm can release control before the first simulation step.
                    const auto stillFastForwarding=[&]{
                        const bool available=storySpeedAvailable();
                        return (gamepadStorySpeed && available) || (storyPanelSpeed && panelSpeedRequested(available));
                    };
                    const bool fastForward=(gamepadStorySpeed || storyPanelSpeed) && stillFastForwarding();
#elif defined(PAL4_SWITCH_BENCHMARK)
                    const bool fastForward=gamepadStorySpeed && storySpeedAvailable();
                    const bool fastMovie=qaStorySpeed && media->PlayingMovie();
                    media->SetMovieSpeed(fastMovie?10.0:1.0);
                    if(fastForward!=previousFastStory || fastMovie!=previousFastMovie) {
                        h.trace<<"QA story speed="<<(fastForward || fastMovie ? 10 : 1)
                               <<" movie="<<fastMovie<<" tick="<<armGetSystemTick()<<'\n';
                        previousFastStory=fastForward;
                        previousFastMovie=fastMovie;
                    }
#else
                    const bool fastForward=gamepadStorySpeed;
#endif
#ifdef PAL4_OHOS
                    auto stepPlan=pal4::sdl_game::PlanFrameSteps(frameElapsed,fixedTestStep,stepSpeed);
#else
                    auto stepPlan=pal4::sdl_game::PlanFrameSteps(frameElapsed,fixedTestStep,fastForward);
#endif
                    const auto initialState=h.application_states?h.application_states->CurrentStateId():0u;
                    // Modal/UI owners process a physical frame only once; their
                    // existing timing and input behavior must not be replayed.
                    if(!fastForward && initialState!=1u && initialState!=3u)
                        stepPlan={1u,std::min(dt,.05f)};
                    const auto simulationSteps=stepPlan.count;
                    media->Poll();ui.PrepareDialog();
                    if(rmlCombatBootstrap){rmlCombatBootstrap->SetElapsed(stepPlan.seconds);rmlCombatFactory->PumpAudio();}
                    ChapterFrame chapter_frame;
                    float gameElapsed{};
                    bool scriptedLogoRequested{};
                    unsigned completedSteps{};
                    // Keep the normal collision step and stop at render/state boundaries.
                    for(unsigned step=0;step<simulationSteps;++step){
#ifdef PAL4_OHOS
                        // [PAL4_OHOS 路线] 对话加速一旦离开线性剧情脚本立即降回单步，
                        // 即使齿轮页设置了游戏加速，也不改变此处对剧情脚本的退出判定。
                        if(step && storyFastActive && !storySpeedAvailable()) break;
#elif PAL4_SDL_DESKTOP_INPUT || defined(PAL4_DESKTOP_MACOS)
                        if(step && fastForward && !keyboardSpeed && !storySpeedAvailable()) break;
#elif defined(PAL4_SWITCH_BENCHMARK)
                        if(step && fastForward && !storySpeedAvailable()) break;
#endif
#if defined(__ANDROID__) || defined(PAL4_IOS)
                        if(step && fastForward && !stillFastForwarding())break;
#endif
                        if(vulkanLogoRequested)break;
#ifdef PAL4_SWITCH_LAUNCHER_OVERLAY
                        if(!step && switchOverlay && switchOverlay->DebugEnabled())
                            pal4::portable::ApplyPartyDebug(h,switchOverlay->Take(),rmlCombatFactory.get());
#elif defined(__ANDROID__)
                        if(!step)pal4::portable::ApplyPartyDebug(h,pal4::sdl_game::TakePartyDebugActions(),
                                                               rmlCombatFactory.get());
#elif defined(PAL4_GAME_PANEL)
                        // Apply queued taps once per frame, even during story fast-forward.
                        if(!step){
                            const auto actions=pal4::sdl_game::TakePartyDebugActions();
                            // Keep the last change in the local interruption report, not every frame.
                            if(actions.stats || actions.money || actions.lock_health!=previousDebug.lock_health ||
                               actions.no_chase!=previousDebug.no_chase || actions.one_hit_kill!=previousDebug.one_hit_kill){
                                h.trace<<"party debug combat="<<(initialState==3u)<<" stats="<<actions.stats
                                       <<" money="<<actions.money<<" lock="<<actions.lock_health
                                       <<" no_chase="<<actions.no_chase<<" lethal="<<actions.one_hit_kill<<std::endl;
                                previousDebug=actions;
                            }
                            pal4::portable::ApplyPartyDebug(h,actions,rmlCombatFactory.get());
                        }
#endif
                        const auto stateBefore=h.application_states?h.application_states->CurrentStateId():0u;
                        chapter_frame=AdvanceChapterHost(h,stepPlan.seconds);
                        gameElapsed+=stepPlan.seconds;++completedSteps;
                        scriptedLogoRequested=TakeChapterScriptLogoRequest(h);
                        if(scriptedLogoRequested)vulkanLogoRequested=true;
                        if(vulkanLogoRequested)break;
                        if(rmlPoetry && h.application_states && h.application_states->CurrentStateId()==1u)
                            rmlPoetry->Advance(stepPlan.seconds);
                        if(!chapter_frame.present_frame || (h.game && h.game->State()==ScriptState::failed))
                            break;
                        if(!fastForward && h.application_states && h.application_states->CurrentStateId()!=stateBefore)break;
                    }
                    if(profile::active){profile::current.simulation_frames=completedSteps;profile::current.simulation_seconds=gameElapsed;profile::current.debug_timing=fixedTestStep || fastForward;}
                    if(rmlCombatBootstrap)rmlCombatBootstrap->SetElapsed(fastForward?stepPlan.seconds:gameElapsed);
                    if(h.scene_cg)h.scene_cg->SetFrameElapsed(fastForward?stepPlan.seconds:gameElapsed);
                    if(vulkanLogoRequested){
                        vulkanLogoRequested=false;
#ifdef PAL4_SWITCH_LAUNCHER_OVERLAY
                        if(switchOverlay)switchOverlay->Reset();
#endif
#ifdef PAL4_GAME_PANEL
                        panelControls.PresentStorySpeed(false);
                        panelControls.PresentMovieSkip(0);
                        storyAutoAdvance.Reset();
                        previousStoryPanelSpeed=false;
                        nextStorySpeedConfirm=0;
#if defined(__ANDROID__) || defined(PAL4_IOS)
                        touchControls.Cancel();
#endif
                        (void)pal4::sdl_game::TakePartyDebugActions();
#endif
                        const auto completedStory=h.game_globals[0];
                        leaveVulkanGameOver();
                        ui.SuspendDialogGraphics();
                    ui.SetHudHelpAvailable(false);if(rmlHelpState)rmlHelpState->Close();rmlHelpState.reset();rmlHelp.reset();
                        jumpAudio.reset();
                        closeStorageOwners();
                        if(systemBackground)systemBackground->CloseEquipmentPreview();
                        if(rmlPoetry)rmlPoetry->Close();
                        rmlPoetry.reset();
                        if(observed_services && h.game_services.get()==observed_services){
                            observed_services->check_magic_mastered=std::move(original_magic_query);
                            observed_services=nullptr;
                        }
                        closeShopFoundry();StopGame(h);
                        rmlCombatBootstrap.reset();rmlCombatFactory.reset();vulkanGameOver.reset();media.reset();
                        retainedSceneFrame=false;started=false;
                        menu=createMenu();menu->MoveSelection(0);playMenuMusic();
                        if(scriptedLogoRequested){
                            rmlViews.SetPictureUnlocked(std::bit_cast<std::int32_t>(h.global_settings->Word(0x28u))>0);
                            h.trace<<"Vulkan story returned to Logo story="<<completedStory<<std::endl;
                        }else
                            h.trace<<(systemQuitRequested?"Vulkan System returned to Logo":"Vulkan GameOver returned to Logo")<<std::endl;
                        previous=report=Ticks();
                        continue;
                    }
                    // A failed arena upload can retire its borrowed render
                    // owners. Preserve the script's first error before drawing.
                    if(h.game && h.game->State()==ScriptState::failed)
                        throw std::runtime_error(h.game->Error());
                    if(!chapter_frame.present_frame){
                        if(o.test_seconds>0 && now-begin>=o.test_seconds*1000)running=false;
                        SDL_Delay(1);continue;
                    }
                    {profile::Scope timing("frame.rml_sync");rmlStore.Sync();rmlQuest.Sync();}
                    testStoryTargetReady=o.test_stop_story>=0 && (!(story_test || departure_test) || story_finished) &&
                        (o.test_activate_object.empty() || (testSceneInteractionSent && (!testMachine || testSceneInteractionDone))) &&
                        (o.test_save_point_slot<0 || testSavePointDone) &&
                        (!o.test_stage_position || testStagePositionDone) &&
                        (!testTaiping || testTaipingDone) &&
                        h.arena && h.application_states &&
                        h.application_states->CurrentStateId()==1u && h.game_globals[0]==o.test_stop_story &&
                        (o.test_target_scene.empty() ||
                         h.arena->description.world+"/"+h.arena->description.scene==o.test_target_scene) &&
                        h.game && h.game->State()==ScriptState::finished && h.game->Depth()==1 &&
                        h.controller.State().enabled && !(h.dialog && h.dialog->Visible()) && !ui.TutorialVisible() &&
                        !h.story_choice.View().visible && !h.world_map.View().visible;
                    if(testStoryTargetReady)capture=true;
                    if(!o.test_local_float.empty() && h.scene_objects){
                        const auto status=h.scene_objects->LocalFloatStatus(o.test_local_float);
                        if(!status)throw std::logic_error("test LocalFloat object unavailable");
                        if(status->second)testLocalFloatRunning=true;
                        testLocalFloatReady=testLocalFloatRunning && !status->second && h.controller.State().enabled;
                        if(testLocalFloatReady)capture=true;
                    }
#if defined(_WIN32)
                    if(o.test_scene_trap_input && !testSceneTrap)testSceneTrap=std::make_unique<SceneTrapInputDriver>(window,h.trace,h.directory);
                    if(testSceneTrap && !testSceneTrap->Done() && h.application_states){
                        const auto current=h.application_states->CurrentStateId();
                        const bool ready=current&&*current==1u&&h.scene_ui.hud_visible&&h.controller.Initialized()&&h.controller.State().enabled&&
                            h.arena&&h.arena->description.world=="M01"&&h.arena->description.scene=="1"&&h.game_globals[0]==10600&&
                            h.scene_renderer&&h.effect_playback&&h.arena_skill_state&&h.sound_services&&h.interaction_hints&&
                            !h.interaction_hints->View().visible&&!ui.TutorialVisible()&&!(h.dialog&&h.dialog->Visible())&&!(media&&media->PlayingMovie())&&retainedSceneFrame;
                        testSceneTrap->Tick(ready,h);
                        trapCaptureFrame=testSceneTrap->TakeCapture();
                    }
#endif
                    {profile::Scope timing("frame.bind_draw");presenter.Bind();}
                    {profile::Scope timing("frame.modal_sync");jigsawModal.Sync();puzzleModal.SyncClosed();}
                    if(systemBackground && (!rmlSystem || !rmlSystem->Active()) &&
                       (rmlStore.Page()!=StorePage::trade || (shopFoundry && shopFoundry->Active())))
                        systemBackground->CloseEquipmentPreview();
                    const auto beginMenu = [&](const std::function<void()>& prepare = {}) {
#ifdef PAL4_ANDROID_DUAL_SCREEN
                        if(BeginSecondaryMenu(*vulkanPlatform,prepare)) return;
#endif
                        if(prepare) prepare();
                        presenter.BeginFrame();
                    };
                    if(started && jigsawModal.Visible()){
                        beginMenu();
                        uiFrames.Draw([&]{vulkanPlatform->DrawSceneBackground(presenter.LatestSceneRgba());jigsawModal.Draw(dt);});
                        if(capture || test_capture || captureOnTimeout)presenter.RequestCapture();
                    }else if(started && puzzleModal.Visible()){
                        beginMenu();
                        uiFrames.Draw([&]{vulkanPlatform->DrawSceneBackground(presenter.LatestSceneRgba());puzzleModal.Draw(dt);});
                        if(capture || test_capture || captureOnTimeout)presenter.RequestCapture();
                    }else if(savePointOwner && savePointOwner->Active()){
                        beginMenu();savePointFrameElapsed=dt;uiFrames.Draw([&]{vulkanPlatform->DrawSceneBackground(presenter.LatestSceneRgba());h.application_states->CombatComposition().States().Render(1u);});
                        if(capture || test_capture || captureOnTimeout)presenter.RequestCapture();
                    }else if(h.world_map.View().visible){
                        beginMenu();uiFrames.Draw([&]{worldMap.Synchronize(h.world_map.View());worldMap.Draw(dt);});
                        const bool mapCapture=o.test_world_map_destination>=0 && (!testWorldMapFrame || (h.world_map.View().flying && !testWorldMapFlightFrame));
                        if(mapCapture || capture || test_capture || captureOnTimeout)presenter.RequestCapture();
                        if(mapCapture){const bool flight=h.world_map.View().flying;Capture(presenter,o.logs/(flight?"world-map-flight.bmp":"world-map.bmp"));if(flight)testWorldMapFlightFrame=true;else testWorldMapFrame=true;}
                    }else if(vulkanGameOver && vulkanGameOver->Active()){
                        vulkanGameOver->Draw(presenter);
                        if(capture || test_capture || captureOnTimeout)presenter.RequestCapture();
                    } else if(rmlHelpState && rmlHelpState->Active()){
                        beginMenu();uiFrames.Draw([&]{h.application_states->CombatComposition().States().Render(1u);});
                        if(capture || test_capture || captureOnTimeout)presenter.RequestCapture();
                        presenter.Present();
                    } else if(rmlQuest.Active()){
                        beginMenu();
                        uiFrames.Draw([&]{h.application_states->CombatComposition().States().Render(1u);});
                        if(capture || test_capture || captureOnTimeout)presenter.RequestCapture();
                    } else if(rmlStore.Page()==StorePage::trade || (shopFoundry && shopFoundry->Active())){
                        if(!systemBackground)
                            systemBackground=std::make_unique<pal4::vulkan::VulkanSystemBackground>(h,*backend);
                        beginMenu([&]{
                            systemBackground->PrepareFrame();
                            if(!(shopFoundry && shopFoundry->Active())){
                                const auto& item=rmlStore.PreviewState();
                                RmlEquipmentPreviewState preview;
                                if(item){
                                    preview.visible=true;
                                    preview.item=EquipmentPreviewSelection{0u,item->type,item->model,item->texture,!item->equipment};
                                }
                                systemBackground->PrepareEquipmentPreview(preview,gameElapsed);
                            }
                        });
                        uiFrames.Draw([&]{
                            systemBackground->Draw(gameElapsed);
                            if(shopFoundry && shopFoundry->Active())h.application_states->CombatComposition().States().Render(1u);
                            else rmlStore.Draw(gameElapsed);
                        });
                        if(capture || test_capture || captureOnTimeout)presenter.RequestCapture();
                    } else if(rmlSystem && rmlSystem->Active()){
                        ui.SyncSceneHud();
                        if(!systemBackground)systemBackground=std::make_unique<pal4::vulkan::VulkanSystemBackground>(h,*backend);
                        beginMenu([&]{
                            systemBackground->PrepareFrame();
                            systemBackground->PrepareEquipmentPreview(rmlSystemViews->EquipmentPreview(),gameElapsed);
                        });
                        uiFrames.Draw([&]{h.application_states->CombatComposition().States().Render(1u);});
                        if(capture || test_capture || captureOnTimeout)presenter.RequestCapture();
                        presenter.Present();
                    } else
                    if(media->PlayingMovie()){presenter.BeginFrame();media->DrawMovie(presenter.RenderWidth(),presenter.RenderHeight());}
                    else{if(!h.arena)presenter.BeginFrame();
                        if(h.arena && uiFrames.DrawInsideScene()){
                            DrawChapter(h,gameElapsed,presenter.RenderWidth(),presenter.RenderHeight(),[&](RenderDevice&){
                            profile::Scope composition("scene.compose");
#ifdef PAL4_SWITCH_BENCHMARK
                            {
                                const auto area=pal4::vulkan::ActiveViewport(backend->device());
                                const auto target=pal4::vulkan::ActiveExtent(backend->device());
                                const auto native=pal4::switch_game::bench::sceneViews.Observe(
                                    area.offset.x,area.offset.y,area.extent.width,area.extent.height,target.width,target.height);
                                if(auto* survey=pal4::switch_game::bench::activeSurvey)survey->ObserveViewport(native);
                            }
                            if(auto* sweep=pal4::switch_game::bench::activeSweep; sweep && h.game_camera)
                                sweep->Observe(h.game_camera->Pose().forward,h.controller.State().enabled);
#endif
#ifdef __SWITCH__
                            if(!o.test_no_scene_retain)
#endif
                            {
                                profile::Scope retain("scene.retain");
                                if(presenter.RetainSceneFrame())retainedSceneFrame=true;
                            }
                            // Combat reuses this readback callback, but a held
                            // script fade belongs to the field scene. Keep its
                            // state intact for the script that resumes after battle.
                            if(h.game_effect && h.application_states &&
                               h.application_states->CurrentStateId()==1u)
                                vulkanPlatform->DrawScreenFade(h.game_effect->State());
                            {profile::Scope hud("scene.compose_ui");uiFrames.Draw([&]{
#if defined(__ANDROID__) || defined(PAL4_IOS)
                            if(touchView){configureTouch();touchView->Sync(touchControls.Layout(),touchControls.Visual());}
#endif
                            if(rmlPoetry && rmlPoetry->Visible()){ui.SyncSceneHud();ui.PrepareDialog();rmlPoetry->Draw(gameElapsed);}else
                            ui.DrawDialog(gameElapsed);rmlStore.Draw(gameElapsed);rmlInn.Draw(gameElapsed);rmlCommon.Draw(gameElapsed);if(rmlCombatFactory && rmlCombatFactory->ChoiceVisible())rmlCombatFactory->DrawChoice(gameElapsed);if(h.story_choice.View().visible && h.story_choice.View().mode==pal4::portable::StoryChoiceMode::dialogue)storyChoicePage->Draw(gameElapsed);});}
                            bool captureScene=capture || test_capture || captureOnTimeout;
                            captureScene=captureScene || (titleLoadInputDriver && !titleLoadInputDriver->Complete() && ChapterWorldReady(h));
#if defined(_WIN32)
                            captureScene=captureScene || trapCaptureFrame!=0u;
#endif
                            if(captureScene)presenter.RequestCapture();
                            });
                        }
                        else{DrawChapter(h,gameElapsed,presenter.RenderWidth(),presenter.RenderHeight());uiFrames.Draw([&]{ui.DrawDialog(gameElapsed);rmlStore.Draw(gameElapsed);});}}
                }
                else if(pictureGallery){
                    if(!logoPresentation || !menu)throw std::logic_error("Logo presentation is unavailable");
                    if(!pictureGallery->Visible()){pictureGallery.reset();menu->ResumeUi();}
                    logoPresentation->PrepareFrame();presenter.BeginFrame();menu->DrawBackground(dt);if(pictureGallery)uiFrames.Draw([&]{pictureGallery->Draw(dt);});
                }
                else if(movieGallery){
                    if(media && media->PlayingMovie()){
                        if(!titleMovieAudioPaused){if(menu_audio)menu_audio->mixer.PauseMusic(true);titleMovieAudioPaused=true;}
                        media->Poll();
                        if(media->PlayingMovie()){presenter.BeginFrame();media->DrawMovie(presenter.RenderWidth(),presenter.RenderHeight());}
                    }
                    if(!media || !media->PlayingMovie()){
                        if(titleMovieAudioPaused){if(menu_audio)menu_audio->mixer.PauseMusic(false);titleMovieAudioPaused=false;}
                        if(movieGallery->AwaitingPlayback())movieGallery->ResumeAfterPlayback();
                        if(!movieGallery->Visible()){movieGallery.reset();media.reset();menu->ResumeUi();}
                        logoPresentation->PrepareFrame();presenter.BeginFrame();menu->DrawBackground(dt);if(movieGallery)uiFrames.Draw([&]{movieGallery->Draw(dt);});
                    }
                }
                else if(quiz){
                    if(!logoPresentation || !menu)throw std::logic_error("Logo presentation is unavailable");
                    logoPresentation->PrepareFrame();presenter.BeginFrame();menu->DrawBackground(dt);uiFrames.Draw([&]{quiz->Draw(dt);if(quizResult && quizResult->Presented())quizResult->Draw(dt);if(quizTutorial && quizTutorial->Visible())quizTutorialView->Draw(dt);});
                    if(quiz->TakeClose()){quiz.reset();if(quizResult)quizResult->SetPresented(false);menu->ResumeUi();}
                }
                else if(cast){
                    if(!logoPresentation || !menu)throw std::logic_error("Logo presentation is unavailable");
                    logoPresentation->PrepareFrame();presenter.BeginFrame();menu->DrawBackground(dt);uiFrames.Draw([&]{cast->Draw(dt);});
                    if(cast->TakeClose()){cast.reset();menu->ResumeUi();}
                }
                else if(about){
                    if(!logoPresentation || !menu)throw std::logic_error("Logo presentation is unavailable");
                    logoPresentation->PrepareFrame();
                    presenter.BeginFrame();menu->DrawBackground(dt);uiFrames.Draw([&]{about->Draw(dt);});
                    if(const auto action=about->TakeAction();action && *action==IntroductionPageAction::close){about.reset();menu->ResumeUi();}
                }
                else{
                    if(!logoPresentation || !menu)throw std::logic_error("Logo presentation is unavailable");
                    logoPresentation->PrepareFrame();
                    presenter.BeginFrame();uiFrames.Draw([&]{
                        if(playerSettings->Visible()){
                            menu->DrawBackground(dt);
                            playerSettings->Draw(dt);
                            return;
                        }
                        menu->Draw(dt);
                    });}
                const auto queueTitleTestKey=[&](SDL_Keycode input,bool pressed=true,bool releaseAfterPress=true){
                    SDL_Event key{};key.type=pressed?SDL_KEYDOWN:SDL_KEYUP;key.key.windowID=SDL_GetWindowID(window);
                    key.key.state=pressed?SDL_PRESSED:SDL_RELEASED;key.key.keysym.sym=input;key.key.keysym.scancode=SDL_GetScancodeFromKey(input);
                    if(SDL_PushEvent(&key)!=1)throw std::runtime_error("title test SDL key event rejected");
                    if(pressed && releaseAfterPress){
                        key.type=SDL_KEYUP;key.key.state=SDL_RELEASED;
                        if(SDL_PushEvent(&key)!=1)throw std::runtime_error("title test SDL release rejected");
                    }
                };
                if(testStore && started){
                    const auto storePosition=[&](std::optional<std::array<float,2>> point){
                        if(!point)throw std::runtime_error("test store control is not visible");
                        int width{},height{};
                        SDL_GetWindowSize(window,&width,&height);
                        // PhysicalRectangle uses the UI viewport, not the 800x600 capture.
                        const auto pixels=vulkanPlatform->UiContext().GetDimensions();
                        if(pixels.x<=0 || pixels.y<=0)throw std::runtime_error("empty store viewport");
                        return std::array<int,2>{static_cast<int>((*point)[0]*width/pixels.x),
                                                 static_cast<int>((*point)[1]*height/pixels.y)};
                    };
                    const auto clickStore=[&](std::optional<std::array<float,2>> point,bool press=true,bool release=true){
                        const auto [x,y]=storePosition(point);
                        SDL_Event click{};
                        click.type=SDL_MOUSEBUTTONDOWN;
                        click.button.windowID=SDL_GetWindowID(window);
                        click.button.button=SDL_BUTTON_LEFT;
                        click.button.state=SDL_PRESSED;
                        click.button.clicks=1;
                        click.button.x=x;
                        click.button.y=y;
                        if(press && SDL_PushEvent(&click)!=1)throw std::runtime_error("test store SDL click rejected");
                        click.type=SDL_MOUSEBUTTONUP;
                        click.button.state=SDL_RELEASED;
                        if(release && SDL_PushEvent(&click)!=1)throw std::runtime_error("test store SDL release rejected");
                    };
                    const auto scrollStore=[&](std::optional<std::array<float,2>> point){
                        const auto [x,y]=storePosition(point);
                        SDL_Event motion{};
                        motion.type=SDL_MOUSEMOTION;
                        motion.motion.windowID=SDL_GetWindowID(window);
                        motion.motion.x=x;
                        motion.motion.y=y;
                        if(SDL_PushEvent(&motion)!=1)throw std::runtime_error("test store SDL pointer rejected");
                        SDL_Event wheel{};
                        wheel.type=SDL_MOUSEWHEEL;
                        wheel.wheel.windowID=SDL_GetWindowID(window);
                        wheel.wheel.y=-1;
                        if(SDL_PushEvent(&wheel)!=1)throw std::runtime_error("test store SDL scroll rejected");
                    };
                    testStore->Tick(h,rmlStore,rmlQuest,[&](SDL_Keycode key){queueTitleTestKey(key);},clickStore,scrollStore);
                    if(testStore->Complete())running=false;
                }
#ifdef _WIN32
                if(o.test_movie_title_input && !movieTitleInputDriver.Complete()){
                    if(now-begin>30000u)throw std::runtime_error("Movie title test timed out");
                    MovieInputObservation live;
                    live.title_visible=!started && menu && !movieGallery;
                    live.gallery_visible=movieGallery && movieGallery->Visible();
                    live.slot0_enabled=movieGallery && movieGallery->SlotEnabled(0);
                    live.slot1_enabled=movieGallery && movieGallery->SlotEnabled(1);
                    live.movie_flags=h.settings.movie_flags;
                    if(media){
                        live.movie_active=media->PlayingMovie();
                        live.movie_loaded=media->MovieLoaded();
                        live.movie_frames=media->MovieFrames();
                        live.movie_member=media->TitleMovieMember();
                    }
                    const auto clickMovieSlot=[&](unsigned index){
                        const auto center=movieGallery->SlotCenter(index);
                        const auto pixels=vulkanPlatform->UiContext().GetDimensions();
                        int width{},height{};SDL_GetWindowSize(window,&width,&height);
                        if(pixels.x<=0 || pixels.y<=0)throw std::runtime_error("empty movie gallery viewport");
                        SDL_Event click{};click.type=SDL_MOUSEBUTTONDOWN;
                        click.button.windowID=SDL_GetWindowID(window);
                        click.button.button=SDL_BUTTON_LEFT;click.button.clicks=1;click.button.state=SDL_PRESSED;
                        click.button.x=static_cast<int>(center[0]*width/pixels.x);
                        click.button.y=static_cast<int>(center[1]*height/pixels.y);
                        if(SDL_PushEvent(&click)!=1)throw std::runtime_error("movie gallery SDL press rejected");
                        click.type=SDL_MOUSEBUTTONUP;click.button.state=SDL_RELEASED;
                        if(SDL_PushEvent(&click)!=1)throw std::runtime_error("movie gallery SDL release rejected");
                    };
                    if(const auto input=movieTitleInputDriver.Step(live,clickMovieSlot))queueTitleTestKey(*input);
                    if(movieTitleInputDriver.Complete()){
                        h.trace<<"test Movie SDL unlock, decoded playback, gallery return and title close passed"<<std::endl;
                        running=false;
                    }
                }
                if(o.test_title_settings && !settingsTitleInputDriver.Complete()){
                    if(now-begin>30000u)throw std::runtime_error("Settings title test timed out");
                    SettingsTitleObservation live;
                    live.title_visible=!started && menu && !settingsMenuOpen;
                    live.settings_visible=settingsMenuOpen && playerSettings->Visible();
                    live.host_voice=h.settings.dialogue_voice_enabled;
                    const auto voice=[](const auto& options)->bool{
                        const auto found=std::find_if(options.begin(),options.end(),[](const auto& item){return item.id=="VoiceEnabled";});
                        if(found==options.end() || !found->enabled || (found->value!=0 && found->value!=1))throw std::logic_error("Settings voice option unavailable");
                        return found->value!=0;
                    };
                    live.actual_voice=voice(playerOptions.Read());
                    if(live.settings_visible)live.draft_voice=voice(playerSettings->Options());
                    const auto saved=o.save_root/"pal4-port.set";
                    if(fs::is_regular_file(saved))live.stored_voice=FileSettingsStore(saved).Load().dialogue_voice_enabled;
                    live.display=settingsPlatform->Current();
                    if(const auto input=settingsTitleInputDriver.Step(live))queueTitleTestKey(*input);
                    if(settingsTitleInputDriver.Complete()){
                        std::ofstream receipt(o.logs/"settings-title-test.json");
                        receipt<<"{\"source\":\"SDL title Settings\",\"initial_voice\":"<<int(settingsTitleInputDriver.InitialVoice())
                               <<",\"applied_voice\":"<<int(settingsTitleInputDriver.ExpectedVoice())
                               <<",\"display_unchanged\":true,\"returned_to_title\":true}\n";
                        if(!receipt)throw std::runtime_error("Settings title test receipt failed");
                        h.trace<<"test SDL title Settings voice applied and returned voice="<<int(settingsTitleInputDriver.ExpectedVoice())<<" display_unchanged=1"<<std::endl;
                        running=false;
                    }
                }
                if(o.test_title_settings_cold && !settingsColdDone && !started && menu){
                    const auto saved=o.save_root/"pal4-port.set";
                    if(!fs::is_regular_file(saved))throw std::runtime_error("Settings cold test private settings missing");
                    const auto expected=*o.test_title_settings_cold!=0;
                    const auto persisted=FileSettingsStore(saved).Load().dialogue_voice_enabled;
                    if(persisted!=expected || h.settings.dialogue_voice_enabled!=expected)
                        throw std::runtime_error("Settings cold test voice owner mismatch");
                    const auto options=playerOptions.Read();
                    const auto found=std::find_if(options.begin(),options.end(),[](const auto& item){return item.id=="VoiceEnabled";});
                    if(found==options.end() || !found->enabled || (found->value!=0)!=expected)
                        throw std::runtime_error("Settings cold test option mismatch");
                    std::ofstream receipt(o.logs/"settings-title-cold-test.json");
                    receipt<<"{\"source\":\"independent cold start\",\"persisted_voice\":"<<int(expected)<<",\"host_voice\":"<<int(h.settings.dialogue_voice_enabled)<<"}\n";
                    if(!receipt)throw std::runtime_error("Settings cold test receipt failed");
                    settingsColdDone=true;h.trace<<"test SDL title Settings cold voice="<<int(expected)<<" passed"<<std::endl;running=false;
                }
                if(o.test_picture_title_input && !pictureTitleInputDriver.Complete()){
                    if(now-begin>30000u)throw std::runtime_error("Picture title test timed out");
                    PictureTitleObservation live;
                    live.title_visible=!started && menu && !pictureGallery;
                    live.picture_unlocked=std::bit_cast<std::int32_t>(h.global_settings->Word(0x28u))>0;
                    if(pictureGallery){
                        const auto view=pictureGallery->Inspect();
                        live.gallery_visible=view.visible;live.first_enabled=view.first_enabled;
                        live.viewing=view.viewing;live.full_document_open=view.full_document_open;
                        live.selected=static_cast<int>(view.selected);live.full_index=static_cast<int>(view.full_index);live.image=view.image;
                    }
                    if(const auto input=pictureTitleInputDriver.Step(live))
                        queueTitleTestKey(input->key,input->pressed,input->release_after_press);
                    if(pictureTitleInputDriver.Complete()){
                        h.trace<<"test Picture SDL original unlock, image and return passed"<<std::endl;running=false;
                    }
                }
#endif
                if(titleLoadInputDriver && !titleLoadInputDriver->Complete()){
                    if(now-begin>45000u)throw std::runtime_error("title load test timed out");
                    TitleLoadTestObservation live;
                    live.title_ready=bool(menu) && !settingsMenuOpen;live.menu_present=bool(menu);
                    live.started=started;live.scene_ready=started && ChapterWorldReady(h);
                    live.runtime_failed=!h.error.empty();live.dispatched_slot=observedTitleLoadSlot;
                    if(menu)live.load=menu->ObserveLoadWindow();
                    if(h.arena){live.world=h.arena->description.world;live.scene=h.arena->description.scene;}
                    if(live.load.confirmation_visible && !testTitleLoadConfirmationCaptured){
                        Capture(presenter,o.logs/"title-load-confirmation.bmp");
                        testTitleLoadConfirmationCaptured=true;
                    }else if(live.load.visible && !live.load.confirmation_visible && !testTitleLoadListCaptured){
                        Capture(presenter,o.logs/"title-load-list.bmp");
                        testTitleLoadListCaptured=true;
                    }
                    if(const auto input=titleLoadInputDriver->Step(live))queueTitleTestKey(*input);
                    if(titleLoadInputDriver->Complete()){
                        Capture(presenter,o.logs/"title-load-scene.bmp");
                        h.trace<<"test SDL title Load reached "<<live.world<<'/'<<live.scene<<" from slot="<<*observedTitleLoadSlot<<std::endl;
                        running=false;
                    }
                }
#if defined(_WIN32)
                if(o.test_title_exit && !titleExitInputDriver.Complete()){
                    if(now-begin>30000u)throw std::runtime_error("title exit test timed out");
                    if(const auto input=titleExitInputDriver.Step({bool(menu),bool(menu),started,running,!h.error.empty(),observedTitleExit}))
                        queueTitleTestKey(*input);
                    if(titleExitInputDriver.Complete())h.trace<<"test SDL title Exit dispatched and stopped"<<std::endl;
                }
                if(o.test_quiz_input && (!quizInputDriver || !quizInputDriver->Complete())){
                    if(now-begin>30000u)throw std::runtime_error("quiz test timed out");
                    if(!quizDatabase)quizDatabase=std::make_unique<OriginalDatabaseCatalogs>(ReadGameplayDatabasePackage(h.game_data));
                    if(!quizInputDriver)quizInputDriver.emplace(quizDatabase->quiz_questions,quizDatabase->game_strings,
                        o.save_root/"pal4-port.set",h.settings.tutorials_enabled);
                    QuizInputObservation live;
                    live.title_visible=!started && menu && !quiz;
                    live.quiz_visible=bool(quiz);
                    live.tutorial_visible=quizTutorial && quizTutorial->Visible();
                    live.result_visible=quizResult && quizResult->Presented();
                    if(live.result_visible)
                        live.result_ok_only=quizResult->Visible(PromptControl::ok) &&
                            !quizResult->Visible(PromptControl::yes) && !quizResult->Visible(PromptControl::no);
                    live.result_text=testQuizResultText;live.settings=h.settings;
                    if(quiz){
                        const auto snapshot=quiz->Snapshot();
                        live.panel_visible=snapshot.panel_visible;live.category=snapshot.category;
                        live.question_index=snapshot.question_index;live.question_count=snapshot.question_count;
                        live.selected_answer=snapshot.selected_answer;
                    }
                    if(const auto input=quizInputDriver->Step(live)){
                        SDL_Event key{};key.type=SDL_KEYDOWN;key.key.windowID=SDL_GetWindowID(window);
                        key.key.state=SDL_PRESSED;key.key.keysym.sym=*input;key.key.keysym.scancode=SDL_GetScancodeFromKey(*input);
                        if(SDL_PushEvent(&key)!=1)throw std::runtime_error("quiz test SDL press rejected");
                        key.type=SDL_KEYUP;key.key.state=SDL_RELEASED;
                        if(SDL_PushEvent(&key)!=1)throw std::runtime_error("quiz test SDL release rejected");
                    }
                    if(quizInputDriver->Complete()){
                        h.trace<<"test Quiz SDL success and settings persisted answers="<<quizInputDriver->Answered()<<std::endl;
                        if(!o.test_title_new_game)running=false;
                    }
                }
                if(o.test_help_flow && testHelp && !testHelp->Done() && h.application_states){
                    const auto current=h.application_states->CurrentStateId();const auto state=current?*current:0u;
                    const bool active=rmlHelpState && rmlHelpState->Active();
                    const bool ready=state==1u && h.scene_ui.hud_visible && h.controller.Initialized() && h.controller.State().enabled &&
                        !ui.TutorialVisible() && !(h.dialog && h.dialog->Visible()) && !(media && media->PlayingMovie()) && retainedSceneFrame;
                    SceneHelpSnapshot snapshot{};if(rmlHelp && rmlHelp->Visible())snapshot=rmlHelp->Snapshot();
                    const auto center=ready?ui.HudHelpButtonCenter():std::array<float,2>{};
                    testHelp->Tick(ready,state,active,snapshot,h.settings,center);
                    if(testHelp->Done())running=false;
                }
                if(o.test_marker_input && !testMarker)testMarker=std::make_unique<SceneMarkerInputDriver>(window,h.trace);
                if(o.test_marker_input && testMarker && !testMarker->Done() && h.application_states){
                    const auto current=h.application_states->CurrentStateId();
                    const bool ready=current&&*current==1u&&h.scene_ui.hud_visible&&h.controller.Initialized()&&h.controller.State().enabled&&
                        h.arena&&h.scene_renderer&&h.effect_playback&&h.arena_skill_state&&
                        !ui.TutorialVisible()&&!(h.dialog&&h.dialog->Visible())&&!(media&&media->PlayingMovie())&&retainedSceneFrame;
                    testMarker->Tick(ready,h,ui);if(testMarker->Done())running=false;
                }
                if(trapCaptureFrame){
                    Capture(presenter,o.logs/(trapCaptureFrame==1u?"trap-insufficient.bmp":"trap-retired.bmp"));
                    if(testSceneTrap->Done())running=false;
                }
                if(o.test_cast_input && !testCastDone){
                    if(started || !menu || settingsMenuOpen)throw std::logic_error("Cast test lost title owner");
                    if(now-begin>30000u)throw std::runtime_error("Cast test timed out");
                    const auto sendCastKey=[&](SDL_Keycode key){
                        SDL_Event input{};input.type=SDL_KEYDOWN;input.key.windowID=SDL_GetWindowID(window);
                        input.key.keysym.sym=key;input.key.keysym.scancode=SDL_GetScancodeFromKey(key);input.key.state=SDL_PRESSED;
                        if(SDL_PushEvent(&input)!=1)throw std::runtime_error("Cast test SDL keydown rejected");
                        input.type=SDL_KEYUP;input.key.state=SDL_RELEASED;
                        if(SDL_PushEvent(&input)!=1)throw std::runtime_error("Cast test SDL keyup rejected");
                    };
                    if(testCastPhase<4){if(cast)throw std::logic_error("Cast opened early");sendCastKey(SDLK_DOWN);++testCastPhase;}
                    else if(testCastPhase==4){sendCastKey(SDLK_RETURN);++testCastPhase;}
                    else if(testCastPhase==5){if(!cast || !cast->PanelVisible() || cast->SelectedRecordId()!=17)throw std::logic_error("Cast credits did not open");testCastScroll=cast->TextSnapshot().scroll;sendCastKey(SDLK_DOWN);++testCastPhase;}
                    else if(testCastPhase==6){if(!cast || cast->TextSnapshot().scroll<=testCastScroll)throw std::logic_error("Cast credits did not scroll");sendCastKey(SDLK_ESCAPE);++testCastPhase;}
                    else if(testCastPhase==7){if(!cast || cast->PanelVisible())throw std::logic_error("Cast panel did not close");sendCastKey(SDLK_RIGHT);++testCastPhase;}
                    else if(testCastPhase==8){sendCastKey(SDLK_RETURN);++testCastPhase;}
                    else if(testCastPhase==9){if(!cast || !cast->PanelVisible() || cast->SelectedRecordId()!=18)throw std::logic_error("Cast website did not open");sendCastKey(SDLK_ESCAPE);++testCastPhase;}
                    else if(testCastPhase==10){if(!cast || cast->PanelVisible())throw std::logic_error("Cast website panel did not close");sendCastKey(SDLK_ESCAPE);++testCastPhase;}
                    else if(testCastPhase==11){if(cast || menu->LoadWindowVisible())throw std::logic_error("Cast did not restore title");sendCastKey(SDLK_RETURN);++testCastPhase;}
                    else if(testCastPhase==12){if(!cast || !cast->PanelVisible() || cast->SelectedRecordId()!=17)throw std::logic_error("Cast could not reopen");sendCastKey(SDLK_ESCAPE);++testCastPhase;}
                    else if(testCastPhase==13){if(!cast || cast->PanelVisible())throw std::logic_error("Cast reopen panel did not close");sendCastKey(SDLK_ESCAPE);++testCastPhase;}
                    else {if(cast || menu->LoadWindowVisible() || menu->TakeAction())throw std::logic_error("Cast reopen did not restore title");testCastDone=true;h.trace<<"test Cast SDL title/input/reopen passed"<<std::endl;running=false;}
                }
                if(o.test_about_input && !testAboutDone){
                    if(started || !menu || settingsMenuOpen)throw std::logic_error("About test lost the title owner");
                    if(now-begin>30000u)throw std::runtime_error("About test timed out");
                    const auto sendAboutKey=[&](SDL_Keycode key){
                        SDL_Event input{};input.type=SDL_KEYDOWN;input.key.windowID=SDL_GetWindowID(window);
                        input.key.state=SDL_PRESSED;input.key.keysym.sym=key;input.key.keysym.scancode=SDL_GetScancodeFromKey(key);
                        if(SDL_PushEvent(&input)!=1)throw std::runtime_error("About test SDL keydown rejected");
                        input.type=SDL_KEYUP;input.key.state=SDL_RELEASED;
                        if(SDL_PushEvent(&input)!=1)throw std::runtime_error("About test SDL keyup rejected");
                    };
                    if(testAboutPhase<5u){if(about)throw std::logic_error("About opened before title navigation");sendAboutKey(SDLK_DOWN);++testAboutPhase;}
                    else if(testAboutPhase==5u){sendAboutKey(SDLK_RETURN);++testAboutPhase;}
                    else if(testAboutPhase==6u){
                        if(!about && !aboutInputDriver.WaitingForTitle())throw std::logic_error("About title action did not open the page");
                        if(const auto key=aboutInputDriver.Step(about.get()))sendAboutKey(*key);
                        if(aboutInputDriver.Complete())++testAboutPhase;
                    }else if(testAboutPhase==7u){
                        if(about || menu->LoadWindowVisible())throw std::logic_error("About did not return to the title");
                        sendAboutKey(SDLK_RETURN);++testAboutPhase;
                    }else if(testAboutPhase==8u){
                        if(!about || !about->PanelVisible() || about->SelectedRecordId()!=1u)throw std::logic_error("About could not reopen from title");
                        sendAboutKey(SDLK_ESCAPE);++testAboutPhase;
                    }else if(testAboutPhase==9u){
                        if(!about || about->PanelVisible())throw std::logic_error("About reopen panel did not close");
                        sendAboutKey(SDLK_ESCAPE);++testAboutPhase;
                    }else if(testAboutPhase==10u){
                        if(about || menu->LoadWindowVisible() || menu->TakeAction())throw std::logic_error("About reopen did not restore title menu");
                        testAboutDone=true;h.trace<<"test About SDL title/input/reopen passed"<<std::endl;running=false;
                    }
                }
#endif
#ifdef PAL4_GAME_PANEL
                panelControls.PresentMovieSkip(media ? media->MoviePlaybackId() : 0);
#endif
                const unsigned error=0;
#ifdef PAL4_IOS
                if(shareScreenshot){
                    try{ShareIosScreenshot(window,presenter.RenderWidth(),presenter.RenderHeight(),presenter.CaptureRgba());}
                    catch(const std::exception& error){h.trace<<"screenshot unavailable: "<<error.what()<<std::endl;}
                }else
#endif
                if(capture || captureOnTimeout)Capture(presenter,o.logs/"frame.bmp");
                if(o.hidden && capture && rmlCombatFactory && h.application_states &&
                   h.application_states->CurrentStateId()==3u){
                    std::ofstream report(o.logs/"combat-frame.json",std::ios::trunc);
                    if(!report)throw std::runtime_error("Combat frame diagnostic unavailable");
                    rmlCombatFactory->WriteDebugReport(report);
                }
                if(test_capture){
                    const auto path=o.logs/("combat-stage-"+std::to_string(++combat_capture_index)+".bmp");
                    Capture(presenter,path);
                    if(testCombatBaselineCapture)fs::copy_file(path,o.logs/"combat-scene-before.bmp",fs::copy_options::overwrite_existing);
                    if(o.test_combat_post_frames && h.scene_renderer){
                        const auto& stats=h.scene_renderer->WorldStats();
                        combat_test_log<<"{\"event\":\"scene_submission\",\"capture\":"<<combat_capture_index
                            <<",\"world_source_draws\":"<<stats.source_draws<<",\"world_atomics\":"<<stats.atomics
                            <<",\"world_queued\":"<<testSceneSubmissions[0]<<",\"world_drawn\":"<<testSceneSubmissions[1]
                            <<",\"environment_queued\":"<<testSceneSubmissions[2]<<",\"environment_drawn\":"<<testSceneSubmissions[3]<<"}\n";
                        combat_test_log.flush();
                    }
                }
                if(started && h.recovery)h.recovery->Observe(h);
#ifdef PAL4_OHOS
                // [PAL4_OHOS 路线] 首次导入资源后的全量着色器/管线预编译：
                // 与其他预热相同放在帧末尾（本帧绘制完成后、Present 之前），
                // 提前编译主/离屏/阴影全部通道变体并落盘持久化缓存。
                // 放在帧刚开始时华为 GPU 驱动会以 VK_ERROR_OUT_OF_HOST_MEMORY
                // 拒绝创建管线，因此必须复用此处已验证的帧内时机。
                if(fullWarmupActive &&
                   pal4::vulkan::IsFrameActive(vulkanPlatform->Backend().device())){
                    if(!fullWarmupTotal)
                        fullWarmupTotal=std::max(1u,pal4::vulkan::VulkanBackendFullWarmupStep(
                            vulkanPlatform->Backend(),0u));
                    const unsigned pending=pal4::vulkan::VulkanBackendFullWarmupStep(
                        vulkanPlatform->Backend(),2u);
                    const unsigned done=pending?std::min(fullWarmupTotal-1,fullWarmupTotal-pending):fullWarmupTotal;
                    {
                        std::ofstream progress(o.logs/"shader_warmup.json",std::ios::trunc);
                        if(progress)progress<<"{\"done\":"<<(pending?"false":"true")
                                            <<",\"step\":"<<done<<",\"total\":"<<fullWarmupTotal
                                            <<",\"phase\":\"full\"}\n";
                    }
                    if(!pending){
                        vulkanPlatform->NativeHost().FlushPipelineCache();
                        std::ofstream doneFlag(o.logs/"full_warmup.done",std::ios::trunc);
                        if(doneFlag)doneFlag<<kFullWarmupTag;
                        std::error_code removeError;
                        fs::remove(o.logs/"full_warmup.request",removeError);
                        shaderWarmupDone=true;
                        fullWarmupActive=false;
                    }else if((shaderWarmupSteps%4u)==0u){
                        vulkanPlatform->NativeHost().FlushPipelineCache();
                    }
                    ++shaderWarmupSteps;
                }else if(!shaderWarmupDone &&
                   pal4::vulkan::IsFrameActive(vulkanPlatform->Backend().device())){
                    // 分帧预热场景 GPU 管线变体：标题界面优先预热主 pass；
                    // 进入实景后继续以低预算预热新出现的阴影/离屏 pass，直到全部完成，
                    // 把首次加载下个场景时的同步编译开销摊到后续帧，并定期落盘缓存。
                    const bool pending=pal4::vulkan::VulkanBackendWarmupStep(
                        vulkanPlatform->Backend(),started?1u:2u);
                    constexpr unsigned total=9u; // 1 次普通变体集 + 15 个皮肤变体分帧
                    if(pending)++shaderWarmupSteps;
                    const unsigned done=pending?std::min(total,shaderWarmupSteps):total;
                    {
                        std::ofstream progress(o.logs/"shader_warmup.json",std::ios::trunc);
                        if(progress)progress<<"{\"done\":"<<(pending?"false":"true")
                                            <<",\"step\":"<<done<<",\"total\":"<<total<<"}\n";
                    }
                    if(!pending){
                        shaderWarmupDone=true;
                        vulkanPlatform->NativeHost().FlushPipelineCache();
                    }else if((shaderWarmupSteps%4u)==0u){
                        vulkanPlatform->NativeHost().FlushPipelineCache();
                    }
                }
#endif
                {profile::Scope present("frame.present");presenter.Present();}
                if(stopStoryAfterGameOver && !started){
                    story_log<<"{\"event\":\"game_over_logo_presented\"}\n";story_log.flush();
                    running=false;
                }
#ifdef PAL4_ANDROID_DUAL_SCREEN
                pal4::sdl_game::PublishSecondaryScreen(started ? &h : nullptr, secondary.allowed, rmlCombatFactory.get());
#endif
                ++frames;
                if(!started && menu)host.PresentedTitle(h.trace);
#ifdef PAL4_SWITCH_BENCHMARK
                if(auto* trial=pal4::switch_game::bench::activeSurvey)
                    trial->Presented(h,host,rmlCombatFactory.get());
                else
#endif
                if(started && h.arena && h.application_states && h.application_states->CurrentStateId()==1u)
                    host.PresentedScene(h.arena->description.world,h.arena->description.scene,h.game_globals[0],
                                        h.controller.State().enabled,h.trace);
                if(testRoomReturned){
                    h.trace<<"test room returned room="<<o.test_visit_room<<" scene="<<o.test_position_scene
                           <<" story="<<h.game_globals[0]<<std::endl;
                    running=false;
                }
                if(testFieldEventReturned){
                    const auto& position=h.players.Slots()[h.players.Leader()].position;
                    h.trace<<"test field event returned function="<<o.test_field_event<<" scene="<<o.test_position_scene
                           <<" story="<<h.game_globals[0]<<" event="<<testFieldEventName
                           <<" position="<<position[0]<<','<<position[1]<<','<<position[2]<<std::endl;
                    running=false;
                }
                if(testLocalFloatReady){testLocalFloatDone=true;running=false;h.trace<<"test LocalFloat completed name="<<o.test_local_float<<std::endl;}
                if(testStoryTargetReady){testStoryTargetSeen=true;running=false;
                    h.trace<<"test story target reached story="<<o.test_stop_story<<" scene="
                        <<h.arena->description.world<<"/"<<h.arena->description.scene<<std::endl;}

                if(!o.test_system_save_scene.empty()){
                    if(h.arena && h.scene_renderer && h.application_states && h.application_states->CurrentStateId()==1u &&
                       h.arena->description.world+"/"+h.arena->description.scene==o.test_system_save_scene)
                        ++testSystemSceneFrames;
                    else testSystemSceneFrames=0;
                }

                // EndSequence can enter GameOver and allocate textures; do it
                // after the just-rendered Vulkan frame has really presented.
                if(started && rmlCombatFactory){
                    if(combat_test)rmlCombatFactory->Tick(dt,[&](std::uint32_t value){
                        combat_test->ObserveEndSequence(value);
                        if(testFleeReentry)testFleeReentry->ObserveEndSequence(value);
                        if(story_combat==StoryCombat::random && value==0u)story_random_end_zero=true;
                    });
                    else rmlCombatFactory->Tick(dt);
                }
                if(obstacleTrace.is_open() && now-lastObstacleSample>=40 && h.arena && h.scene_objects &&
                   h.players.Prepared() && h.application_states && h.application_states->CurrentStateId()==1u){
                    const auto leader=h.players.Leader();
                    const auto& player=h.players.Slots()[leader];
                    const auto& position=player.position;
                    lastObstacleSample=now;
                    obstacleTrace<<"{\"time_ms\":"<<now<<",\"world\":"<<std::quoted(h.arena->description.world)
                        <<",\"scene\":"<<std::quoted(h.arena->description.scene)<<",\"story\":"<<h.game_globals[0]
                        <<",\"field_leader\":{\"slot\":"<<leader<<",\"hp\":"<<player.progress.hp<<",\"max_hp\":"
                        <<player.progress.effective.core[0]<<"},\"position\":["<<position[0]<<','<<position[1]<<','<<position[2]
                        <<']';
                    if(o.test_obstacle_trace.size()==1){
                        obstacleTrace<<",\"obstacle\":";
                        h.scene_objects->WriteObstacleSample(obstacleTrace,o.test_obstacle_trace.front());
                    }else{
                        obstacleTrace<<",\"obstacles\":{";
                        bool first=true;
                        for(const auto& name:o.test_obstacle_trace){
                            if(!first)obstacleTrace<<',';
                            first=false;
                            obstacleTrace<<std::quoted(name)<<':';
                            h.scene_objects->WriteObstacleSample(obstacleTrace,name);
                        }
                        obstacleTrace<<'}';
                    }
                    obstacleTrace<<"}\n"<<std::flush;
                }
                if(now-report>=1000){
                    if(logRoutePerformance){
                        h.trace<<"route performance elapsed_ms="<<now-begin<<" interval_ms="<<now-report
                            <<" present_count="<<frames<<" longest_frame_ms="<<longestFrameInterval
                            <<" scene="<<(h.arena?h.arena->description.world+"/"+h.arena->description.scene:"menu")
                            <<" story="<<h.game_globals[0]
                            <<" state="<<(h.application_states?h.application_states->CurrentStateId().value_or(0u):0u)
                            <<" script="<<(h.game?StateName(h.game->State()):"unloaded")
                            <<" dialog="<<bool(h.dialog && h.dialog->View().visible)
                            <<" movie="<<bool(media && media->PlayingMovie())<<'\n';
                        longestFrameInterval=0;
                    }
                    fps=frames*1000.f/float(now-report);frames=0;report=now;
                    std::string statusProfile,statusResources;
                    if(o.uncapped)
                        h.trace<<"presentation sample fps="<<fps<<" mode="
                            <<vulkanPlatform->NativeHost().presentationMode()<<" scene="
                            <<(h.arena?h.arena->description.world+"/"+h.arena->description.scene:"menu")<<std::endl;
                    if(profile::recorder.enabled.load(std::memory_order_relaxed)){
                        const auto& frame=profile::current;
                        const double cpuFrameMs=profile::Now()-frame.start_ms;
                        const char* stage=pal4::portable::profile::recorder.in_progress_stage.load(std::memory_order_relaxed);
                        h.trace<<"frame profile ms="<<cpuFrameMs
                               <<" stage="<<(stage?stage:"none")
                               <<" elapsed_ms="<<frameElapsed*1000<<" sim_ms="<<frame.simulation_seconds*1000
                               <<" steps="<<frame.simulation_frames<<" diagnostic_step="<<frame.debug_timing
                               <<" reduced_detail="<<playerOptions.ReducedDetail();
                        for(unsigned i=0;i<frame.count;++i){
                            const auto& event=frame.events[i];
                            if(event.duration_ms>=.25)
                                h.trace<<' '<<event.name.data()<<'='<<event.duration_ms;
                        }
#if defined(__ANDROID__) || defined(PAL4_OHOS)
                        const auto raster=pal4::vulkan::VulkanAtomicMetrics(vulkanPlatform->Backend());
                        h.trace<<" raster.draws="<<raster.drawCalls<<" raster.alloc="<<raster.bufferAllocations
                               <<" raster.bytes="<<raster.bufferPoolBytes<<" raster.tex="<<raster.textureUploads
                               <<" raster.upload="<<raster.bufferMs<<" raster.record="<<raster.recordMs;
#ifdef __ANDROID__
                        const auto dff=pal4::vulkan::LastVulkanDffCullStats();
                        const auto bsp=pal4::vulkan::LastVulkanBspCullStats();
                        h.trace<<" dff="<<dff.culled<<'/'<<dff.tested<<" bsp="<<bsp.visibleDraws<<'/'<<bsp.totalDraws;
#endif
#endif
#ifdef __SWITCH__
                        const auto bsp=pal4::vulkan::LastVulkanBspCullStats();
                        if(bsp.active)
                            h.trace<<" bsp.sectors="<<bsp.visibleSectors<<'/'<<bsp.totalSectors
                                   <<" bsp.draws="<<bsp.visibleDraws<<'/'<<bsp.totalDraws
                                   <<" bsp.draws_eliminated="<<bsp.drawsEliminated
                                   <<" bsp.direct="<<bsp.immediateSubmissions<<" bsp.queued="<<bsp.queuedSubmissions;
                        const auto dff=pal4::vulkan::LastVulkanDffCullStats();
                        const auto foliage=pal4::vulkan::LastFoliageStats();
                        h.trace<<" lod.foliage_pairs="<<dff.foliagePairs<<" lod.bound_pairs="<<dff.foliageBoundPairs
                               <<" lod.paired_cards="<<foliage.pairedCards<<" lod.skipped_cards="<<foliage.skippedCards;
                        h.trace<<" dff.atomics="<<dff.tested<<" dff.culled="<<dff.culled
                               <<" dff.fallback="<<dff.fallback<<" dff.batch_used="<<dff.batchUsed
                               <<" dff.batch_verified="<<dff.batchVerified<<" dff.batch_mismatch="<<dff.batchMismatch
                               <<" dff.direct="<<dff.immediateSubmissions<<" dff.queued="<<dff.queuedSubmissions
                               <<" dff.cache_hits="<<dff.cacheHits<<" dff.cache_misses="<<dff.cacheMisses
                               <<" dff.queue_hits="<<dff.queueCacheHits<<" dff.queue_misses="<<dff.queueCacheMisses;
                        const auto merge=pal4::vulkan::LastVulkanDffMergeStats();
                        h.trace<<" dff.merge_candidates="<<merge.candidates<<" dff.merge_matches="<<merge.adjacentMatches
                               <<" dff.merge_runs="<<merge.runs<<" dff.merge_max_run="<<merge.maxRun
                               <<" particles.updates="<<frame.particle_updates<<" particles.simulate_ms="<<frame.particle_simulate_ms
                               <<" particles.tank_packs="<<frame.particle_tank_packs<<" particles.tank_pack_ms="<<frame.particle_tank_pack_ms;
                        const auto gpu=vulkanPlatform->NativeHost().LastGpuTiming();
                        const auto nativeExtent=vulkanPlatform->NativeHost().extent();
                        h.trace<<" gpu.scene_width="<<nativeExtent.width<<" gpu.scene_height="<<nativeExtent.height;
                        if(gpu.supported){if(gpu.sceneValid)h.trace<<" gpu.scene_ms="<<gpu.sceneMs;
                            if(gpu.blitValid)h.trace<<" gpu.blit_ms="<<gpu.blitMs;}
                        else h.trace<<" gpu.timestamps=unsupported";
                        const auto raster=pal4::vulkan::VulkanAtomicMetrics(vulkanPlatform->Backend());
                        h.trace<<" raster.draws="<<raster.drawCalls<<" raster.indexed="<<raster.indexedDraws
                               <<" raster.page_reuses="<<raster.staticPageReuses<<" lod.masks="<<raster.singleCoverageDraws
                               <<" lod.paired_faces="<<raster.pairedFaceDraws<<" raster.solid="<<raster.solidDraws
                               <<" raster.record_ms="<<raster.recordMs
                               <<" raster.upload_ms="<<raster.bufferMs<<" raster.textures="<<raster.textureUploads
                               <<" raster.descriptors="<<raster.descriptorAllocations
                               <<" raster.buffer_allocations="<<raster.bufferAllocations
                               <<" raster.buffer_reuses="<<raster.bufferReuses
                               <<" raster.state_bindings="<<raster.stateBindings
                               <<" raster.state_bindings_avoided="<<raster.stateBindingsAvoided
                               <<" raster.static_entries="<<raster.staticBufferEntries<<'/'<<raster.staticBufferEntryLimit
                               <<" raster.static_bytes="<<raster.staticBufferBytes
                               <<" raster.static_pages="<<raster.staticBufferPages
                               <<" raster.static_fallbacks="<<raster.staticBufferFallbacks
                               <<" raster.static_evictions="<<raster.staticBufferEvictions
                               <<" present_mode="<<vulkanPlatform->NativeHost().presentationMode();
                        std::ostringstream snapshot;
                        const auto skinWork=pal4::vulkan::SkinWorkForFrame(frame.id);
                        h.trace<<" skin.meshes="<<skinWork.meshes<<" skin.vertices="<<skinWork.vertices
                               <<" skin.largest="<<skinWork.largestMesh<<" skin.worker_meshes="<<skinWork.workerMeshes
                               <<" skin.worker_vertices="<<skinWork.workerVertices<<" skin.wait_ms="<<skinWork.waitMs;
                        profile::WriteActorSubmission(h.trace,frame);
                        snapshot<<"{\"frame_id\":"<<frame.id<<",\"draws\":"<<raster.drawCalls
                                <<",\"skin_worker_meshes\":"<<skinWork.workerMeshes<<",\"skin_worker_wait_ms\":"<<skinWork.waitMs
                                <<",\"cpu_ms\":"<<cpuFrameMs
                                <<",\"frame_interval_ms\":"<<frame.interval_ms
                                <<",\"dff_merge_candidates\":"<<merge.candidates
                                <<",\"dff_merge_matches\":"<<merge.adjacentMatches
                                <<",\"dff_merge_runs\":"<<merge.runs
                                <<",\"dff_merge_max_run\":"<<merge.maxRun
                                <<",\"particle_updates\":"<<frame.particle_updates
                                <<",\"particle_simulate_ms\":"<<frame.particle_simulate_ms
                                <<",\"particle_tank_packs\":"<<frame.particle_tank_packs
                                <<",\"particle_tank_pack_ms\":"<<frame.particle_tank_pack_ms
                                <<",\"buffer_allocations\":"<<raster.bufferAllocations
                                <<",\"buffer_reuses\":"<<raster.bufferReuses
                                <<",\"state_bindings\":"<<raster.stateBindings
                                <<",\"state_bindings_avoided\":"<<raster.stateBindingsAvoided
                                <<",\"static_entries\":"<<raster.staticBufferEntries
                                <<",\"static_bytes\":"<<raster.staticBufferBytes
                                <<",\"static_pages\":"<<raster.staticBufferPages
                                <<",\"static_fallbacks\":"<<raster.staticBufferFallbacks
                                <<",\"static_evictions\":"<<raster.staticBufferEvictions;
                        if(gpu.sceneValid)snapshot<<",\"gpu_scene_ms\":"<<gpu.sceneMs;
                        if(gpu.blitValid)snapshot<<",\"gpu_blit_ms\":"<<gpu.blitMs;
                        snapshot<<",\"events\":[";
                        bool firstEvent=true;
                        for(unsigned i=0;i<frame.count;++i){
                            const auto& event=frame.events[i];
                            if(event.duration_ms<.25)continue;
                            if(!firstEvent)snapshot<<',';
                            firstEvent=false;
                            snapshot<<"{\"name\":"<<std::quoted(event.name.data())<<",\"ms\":"<<event.duration_ms<<'}';
                        }
                        snapshot<<"]}";
                        statusProfile=std::move(snapshot).str();
                        if(resourceLimits){
                            std::ostringstream resources;
                            resourceLimits(resources);
                            statusResources=std::move(resources).str();
                        }
#endif
                        h.trace<<std::endl;
                    }
                    if(host.LiveStatus() || !statusProfile.empty())
                        Report(playerLog,h,started,fps,error,presenter.RenderWidth(),presenter.RenderHeight(),
                               sceneSamples,media && media->PlayingMovie(),statusProfile,statusResources);
                    if(o.hidden && route && h.scene_objects && h.players.Prepared() &&
                       (h.local_float_helpers || o.test_live_teleport)){
                        const auto& player=h.players.Slots()[h.players.Leader()];
                        std::ofstream trace(o.logs/"local-float-live.jsonl",std::ios::app);
                        if(!trace)throw std::runtime_error("LocalFloat diagnostic unavailable");
                        trace<<"{\"story\":"<<h.game_globals[0]<<",\"controller_enabled\":"<<(h.controller.State().enabled?"true":"false")
                            <<",\"player\":["<<player.position[0]<<','<<player.position[1]<<','<<player.position[2]
                            <<"],\"active_clump\":"<<(h.local_float_helpers?h.local_float_helpers->ActiveClump():0u);
                        if(o.test_live_teleport)
                            trace<<",\"field_leader\":{\"slot\":"<<h.players.Leader()
                                <<",\"hp\":"<<player.progress.hp
                                <<",\"rage\":"<<player.progress.rage
                                <<",\"max_hp\":"<<player.progress.effective.core[0]<<'}';
                        trace<<",\"objects\":";
                        h.scene_objects->WriteReport(trace);trace<<"}\n";
                    }
                    if(o.hidden && route && !o.test_combat_inputs && h.player_actions){
                        std::ofstream trace(o.logs/"player-action-live.jsonl",std::ios::app);
                        if(!trace)throw std::runtime_error("player action diagnostic unavailable");
                        h.player_actions->WriteReport(trace,false);trace<<'\n';
                    }
                }
                if(departureDwellUntil && now>=departureDwellUntil){
                    departureDwellDone=h.arena && h.arena->description.world=="M02" &&
                        h.arena->description.scene=="1" && h.game_globals[0]==20200 &&
                        h.application_states && h.application_states->CurrentStateId()==1u &&
                        h.controller.State().enabled && h.error.empty() &&
                        h.game && h.game->State()!=ScriptState::failed;
                    story_log<<"{\"boundary\":\"departure_arrival_dwell\",\"success\":"
                             <<(departureDwellDone?"true":"false")<<"}\n";story_log.flush();
                    if(!departureDwellDone)result=5;
                    running=false;
                }
                if(o.test_seconds>0 && now-begin>=o.test_seconds*1000){
                    if(((!o.test_system_flow || (testSystemPhase>=7 && (!rmlSystem || !rmlSystem->Active()))) &&
                       (!o.test_system_load || testSystemLoadDone) && (o.test_system_save_slot<0 || testSystemSaveDone)) ||
                       now-begin>=(o.test_seconds+60)*1000)running=false;
                }
                if(settingsPlatform->YieldAfterPresent())SDL_Delay(1);
                }catch(const FrameDeferred&){
                    // Return to SDL for pause/restore and window resize events.
                    // Do not turn a missed acquire into a failed game session.
                    SDL_Delay(10);
                    previous=Ticks();
                    continue;
                }catch(const DatabaseRecordError& error){
                    // A required resource vanished outside a retryable menu
                    // action. Retire normally rather than faulting every frame.
                    h.trace<<"required game database unavailable: "<<error.what()<<std::endl;
                    warnPlayer("无法继续读取 database.cpk。请检查游戏数据或模组后重新启动游戏。");
                    if(o.hidden)result=5;
                    running=false;
                }catch(const std::exception& error){
                    reportFailure(error.what());
                    h.trace<<"first_runtime_failure="<<error.what()<<std::endl;
                    std::ofstream first_error(o.logs/"first-runtime-error.txt",std::ios::trunc);
                    first_error<<error.what()<<std::endl;
                    std::cerr<<"first_runtime_failure="<<error.what()<<std::endl;
                    close_combat_after_failure();
                    throw;
                }catch(...){
                    reportFailure("non-standard exception");
                    h.trace<<"first_runtime_failure=non-standard exception"<<std::endl;
                    std::ofstream first_error(o.logs/"first-runtime-error.txt",std::ios::trunc);
                    first_error<<"non-standard exception"<<std::endl;
                    close_combat_after_failure();
                    throw;
                }
            }
            // A story stop captures its last frame between periodic status updates.
            // Publish the matching state before saving or tearing down the scene.
            if((!host.LiveStatus() || testStoryTargetSeen) && !profile::recorder.enabled.load(std::memory_order_relaxed))
                Report(playerLog,h,started,fps,0,presenter.RenderWidth(),presenter.RenderHeight(),
                       sceneSamples,media && media->PlayingMovie(),{},{});
            if(combat_test && !combat_test->Done() && (!testObjectRouteCombat || combat_test->SawCombat())){
                combat_test->Incomplete();result=5;
            }
            if(testTaiping && !testTaipingDone){h.trace<<"Taiping input test incomplete"<<std::endl;result=5;}
            if(testRest){
                std::ofstream report(o.logs/(o.test_scene_rest>=0?"test-scene-rest.json":"test-q01-rest.json"));
                testRest->Write(report);
                if(!report)throw std::runtime_error("Q01 rest test receipt write failed");
                if(!testRest->passed)result=5;
            }
            if(testClimb){
                std::ofstream report(o.logs/"test-q01-climb.json");
                testClimb->WriteReport(report);
                if(!report)throw std::runtime_error("Q01 climb test receipt write failed");
                if(!testClimbPassed)result=5;
            }
            if(titleLoadInputDriver && !titleLoadInputDriver->Complete())result=5;
#ifdef _WIN32
            if(o.test_about_input && !testAboutDone){h.trace<<"test About input incomplete phase="<<testAboutPhase<<std::endl;result=5;}
            if(o.test_cast_input && !testCastDone){h.trace<<"test Cast input incomplete phase="<<testCastPhase<<std::endl;result=5;}
            if(o.test_movie_title_input && !movieTitleInputDriver.Complete()){h.trace<<"test Movie title input incomplete"<<std::endl;result=5;}
            if(o.test_picture_title_input && !pictureTitleInputDriver.Complete())result=5;
            if(o.test_title_exit && !titleExitInputDriver.Complete())result=5;
            if(o.test_title_settings && !settingsTitleInputDriver.Complete())result=5;
            if(o.test_title_settings_cold && !settingsColdDone)result=5;
            if(o.test_quiz_input && (!quizInputDriver || !quizInputDriver->Complete())){
                h.trace<<"test Quiz input incomplete"<<std::endl;result=5;
            }
#endif
            if(!o.test_object_interact.empty()){
                testObjectPickup.Write(o.logs/"test-object-interact.json",o.test_object_interact,o.test_position_scene,testObjectInteractionSent,testObjectBoundary);
                if(h.scene_interaction){
                    h.trace<<"test object interaction after=";
                    h.scene_interaction->WriteReport(h.trace);h.trace<<std::endl;
                }
                h.trace<<"test object verification name="<<o.test_object_interact<<" boundary="<<testObjectBoundary<<std::endl;
                if(!testObjectInteractionSent || !testObjectPickup.Applied())result=5;
            }
            if(!o.test_npc_dialogue.empty() || !o.test_activate_object.empty()){
                h.trace<<"test scene interaction sent="<<testSceneInteractionSent<<" dialogue="<<testSceneInteractionDialogue<<" restored="<<testSceneInteractionDone<<std::endl;
                std::ofstream receipt(o.logs/"test-scene-interaction.json",std::ios::trunc);
                receipt<<"{\"kind\":"<<std::quoted(o.test_npc_dialogue.empty()?"object":"npc")<<",\"target\":"<<std::quoted(o.test_npc_dialogue.empty()?o.test_activate_object:o.test_npc_dialogue)
                       <<",\"scene\":"<<std::quoted(o.test_position_scene)<<",\"sent\":"<<(testSceneInteractionSent?"true":"false")
                       <<",\"dialogue\":"<<(testSceneInteractionDialogue?"true":"false")<<",\"control_restored\":"<<(testSceneInteractionDone?"true":"false")<<"}\n";
                if(!receipt)throw std::runtime_error("test scene interaction receipt write failed");
                if(testMachine)testMachine->Write(o.logs/"test-machine.json",o.test_activate_object,o.test_position_scene,testSceneInteractionSent,testSceneInteractionDone?"restored":"incomplete");
                if(!testSceneInteractionSent || (o.test_stop_story<0 && !testSceneInteractionDone))result=5;
            }
            if(testInn && !testInn->Complete()){h.trace<<"test inn incomplete"<<std::endl;result=5;}
            if(o.profile_frames && h.arena && h.effect_playback){
                std::ofstream effects(o.logs/"profile-effects.json",std::ios::trunc);
                if(effects){
                    effects<<"{\"world\":"<<std::quoted(h.arena->description.world)
                        <<",\"scene\":"<<std::quoted(h.arena->description.scene)<<",\"effects\":";
                    h.effect_playback->WriteReport(effects,false);
                    effects<<"}\n";
                }
            }
            if(!o.test_local_float.empty() && !testLocalFloatDone){h.trace<<"test LocalFloat incomplete running="<<testLocalFloatRunning<<std::endl;result=5;}
#ifdef _WIN32
            if(o.test_help_flow && (!testHelp || !testHelp->Done())){h.trace<<"test Help input incomplete"<<std::endl;result=5;}
            if(o.test_marker_input && (!testMarker || !testMarker->Done())){h.trace<<"test Marker input incomplete"<<std::endl;result=5;}
            if(o.test_scene_trap_input && (!testSceneTrap || !testSceneTrap->Done())){h.trace<<"test Scene Trap input incomplete"<<std::endl;result=5;}
            if(testTrapContact && !testTrapContact->Success()){h.trace<<"test Scene Trap contact incomplete"<<std::endl;result=5;}
#endif
#if defined(_WIN32)
            if(o.test_fast_dialogue && testFastDialoguePhase!=4){h.trace<<"fast dialogue test incomplete phase="<<testFastDialoguePhase<<std::endl;result=5;}
#endif
            if(o.test_title_new_game && !testTitleNewGameEntered){h.trace<<"test title New Game not entered"<<std::endl;result=5;}
            if(testStore && !testStore->Complete()){
                h.trace<<"test store incomplete shop="<<o.test_store<<" npc="<<o.test_store_npc<<std::endl;
                result=5;
            }
            if(!o.test_visit_room.empty() && !testRoomReturned){
                h.trace<<"test room visit incomplete room="<<o.test_visit_room
                       <<" entered="<<testRoomEntered<<std::endl;
                result=5;
            }
            if(!o.test_field_event.empty() && !testFieldEventReturned){
                h.trace<<"test field event incomplete function="<<o.test_field_event<<" entered="<<testFieldEventSeen<<std::endl;
                result=5;
            }
            if(o.test_stop_story>=0 && !testStoryTargetSeen){h.trace<<"test story target incomplete target="<<o.test_stop_story<<" actual="<<h.game_globals[0]<<std::endl;result=5;}
            if(o.test_story_choice_first && !testStoryChoiceAccepted){h.trace<<"test story choice incomplete"<<std::endl;result=5;}
            if(o.test_world_map_destination>=0 && (!testWorldMapClicked || !testWorldMapConfirmed)){h.trace<<"test WorldMap input incomplete"<<std::endl;result=5;}
            if(o.test_save_point_slot>=0 && !testSavePointDone){h.trace<<"test SavePoint incomplete phase="<<testSavePointPhase<<std::endl;result=5;}
            if(o.test_jump_hint && (!testJumpSeen || !testJumpLeft)){h.trace<<"test JumpHint enter/leave incomplete"<<std::endl;result=5;}
            if(o.test_jump_action && testJumpPhase!=4){h.trace<<"test Jump action incomplete phase="<<testJumpPhase<<std::endl;result=5;}
            if(o.test_open_system && !testSystemOpened){
                h.trace<<"test System HUD never ready: retained="<<retainedSceneFrame<<" owner="<<bool(rmlSystem)
                    <<" hud="<<h.scene_ui.hud_visible<<" tutorial="<<ui.TutorialVisible()<<std::endl;
                result=5;
            }
            if(o.test_system_flow && (testSystemPhase<7 || (rmlSystem && rmlSystem->Active()))){
                h.trace<<"test System flow incomplete phase="<<testSystemPhase<<std::endl;result=5;
            }
#ifdef _WIN32
            if(o.test_equipment_gamepad && !testEquipmentPadDone){
                h.trace<<"test equipment virtual gamepad incomplete phase="<<testEquipmentPadPhase<<std::endl;result=5;
            }
            if(o.test_system_back_input && testSystemBackPhase!=16){
                h.trace<<"test System back input incomplete phase="<<testSystemBackPhase<<std::endl;result=5;
            }
            if(o.test_scene_camera_sweep && !cameraSweepDone){
                h.trace<<"test scene camera sweep incomplete step="<<cameraSweepStep<<std::endl;result=5;
            }
#endif
            if(o.test_system_load && !testSystemLoadDone){h.trace<<"test System load incomplete phase="<<testSystemPhase<<std::endl;result=5;}
            if(testFleeReentry && !testFleeReentry->Done()){h.trace<<"test Combat flee reentry incomplete"<<std::endl;result=5;}
            if(o.test_system_save_slot>=0 && !testSystemSaveDone){h.trace<<"test System save incomplete phase="<<testSystemPhase<<std::endl;result=5;}
            if((o.test_chapter_story || o.test_departure_from_save) && !story_finished)result=5;
            if(o.test_departure_dwell_seconds && !departureDwellDone)result=5;
            if(o.test_export_slot>=0){
                const auto slot=std::to_string(o.test_export_slot);
                // Hidden machine regressions can finish in a dungeon without
                // a save point. Exercise the existing item-save serializer.
                const bool machineSave=testMachine && testSceneInteractionDone && !CanSaveChapter(h);
                const bool safe=result==0 && testStoryTargetSeen && h.arena && h.game &&
                    h.application_states && h.application_states->CurrentStateId()==1u &&
                    h.game->State()==ScriptState::finished && h.game->Depth()==1 &&
                    h.controller.State().enabled && !(h.dialog && h.dialog->Visible()) && !ui.TutorialVisible() && !h.story_choice.View().visible &&
                    !h.world_map.View().visible && (machineSave?CanSaveChapterWithItem(h):CanSaveChapter(h)) &&
                    !fs::exists(o.save_root/"save"/(slot+".dat")) &&
                    !fs::exists(o.save_root/"save"/(slot+".png"));
                if(!safe){h.trace<<"test export refused: driver or safe save boundary incomplete"<<std::endl;result=5;}
                else{
                    SaveChapter(h,o.save_root,o.test_export_slot,EncodeSaveThumbnail(presenter.LatestSceneRgba()),
                                machineSave?ChapterSaveOrigin::item:ChapterSaveOrigin::normal);
                    h.trace<<"test export saved slot="<<o.test_export_slot<<" story="<<h.game_globals[0]<<std::endl;
                }
            }
            h.present_loading={};loading.reset();
            about.reset();
            quiz.reset();
            cast.reset();
            menu.reset();menu_audio.reset();
            logoPresentation.reset();
            leaveVulkanGameOver();
                    ui.SetHudHelpAvailable(false);if(rmlHelpState)rmlHelpState->Close();rmlHelpState.reset();rmlHelp.reset();
            if(rmlPoetry)rmlPoetry->Close();rmlPoetry.reset();
            jumpAudio.reset();closeStorageOwners();
            if(systemBackground)systemBackground->CloseEquipmentPreview();
            if(rmlCombatBootstrap)rmlCombatBootstrap->Close();
            if(observed_services && h.game_services.get()==observed_services){observed_services->check_magic_mastered=std::move(original_magic_query);observed_services=nullptr;}
            closeShopFoundry();StopGame(h);
            rmlCombatBootstrap.reset();rmlCombatFactory.reset();vulkanGameOver.reset();
            media.reset();
        }catch(const SettingsUnavailable&){
            warnPlayer("无法读取或备份游戏设置。请检查存储权限和可用空间后重试，原文件未覆盖。");
            if(o.hidden)result=5;
        }catch(const std::exception& e){
            reportFailure(e.what());
            h.trace<<"fatal="<<e.what()<<std::endl;std::cerr<<e.what()<<'\n';result=4;
            if(o.test_combat_inputs){std::ofstream out(o.logs/"combat-inputs.jsonl",std::ios::app);
                out<<"{\"observation\":\"runtime_exception\",\"error\":"<<std::quoted(e.what())<<"}\n";}
        }
        }
    }
    graphicsContext.reset();SDL_Quit();return result;
}
}
int main(int argc,char** argv){
    return RunPlayerHost(argc,argv,[](int count,char** arguments,PlayerHost& host){
#ifdef __APPLE__
        auto options=ParseLaunchOptions(count,arguments,host);
        if(appleSettings.active){
            options.samples=appleSettings.samples;
            options.feedback_version=appleSettings.version;
            // Only interactive launches use the app's private recovery archive.
            // Explicit Mac CLI routes retain the parser's isolated-test checks.
            options.background_save=true;
            options.continue_background=appleSettings.continueBackground;
        }
        return Run(options,host);
#else
        return Run(ParseLaunchOptions(count,arguments,host),host);
#endif
    });
}
