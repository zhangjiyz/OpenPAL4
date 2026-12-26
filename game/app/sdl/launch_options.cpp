#include "launch_options.h"
#include "player_host.h"
#include "taiping_test_options.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace pal4::sdl_game {
namespace fs = std::filesystem;
bool TestM01ScriptedStory(const LaunchOptions& o){
    return o.test_chapter_story && o.hidden && (o.load_slot>=0 || o.start || o.test_title_new_game) && !o.route_plan.empty() &&
        o.test_combat_policy==TestCombatPolicy::m01_first_scripted && o.post_combat_waypoints.empty();
}
LaunchOptions ParseLaunchOptions(int argc,char** argv,const PlayerHost& host){
    LaunchOptions o;
    bool explicit_save_root=false,explicit_logs=false,play_requested=false;
    const auto defaults=host.Defaults();
    o.data=defaults.data;o.logs=defaults.logs;o.save_root=defaults.saves;o.rmlui_data=defaults.ui;
    o.width=defaults.width;o.height=defaults.height;
    o.no_shadows=defaults.noShadows;o.audio_backend=defaults.audioBackend;
    for(int i=1;i<argc;++i){
        const std::string arg=argv[i];
        if(arg=="--play")play_requested=true;
        if(arg=="--test-realtime-route"){o.test_realtime_route=true;continue;}
        if(arg=="--test-realtime-departure"){o.test_realtime_departure=true;continue;}
        if(arg=="--test-combat-trace-only"){
            o.test_combat_trace_only=true;
            continue;
        }
        if(arg=="--test-store-trade-only"){
            o.test_store_trade_only=true;
            continue;
        }
        const auto value=[&](){if(++i>=argc)throw std::invalid_argument("missing value for "+arg);return std::string(argv[i]);};
#ifdef _WIN32
#ifdef PAL4_VULKAN_MATERIAL_STUDY
        if(arg=="--material-study" || arg=="--material-export"){
            if(!o.material_study.empty())throw std::invalid_argument("select only one material operation");
            o.material_study=value();
            o.material_export=arg=="--material-export";
            if(o.material_study.empty())throw std::invalid_argument("missing material directory");
            continue;
        }
        if(arg=="--material-capture"){o.material_capture=true;continue;}
#endif
        if(arg=="--landscape"){
            o.landscape=value();
            if(o.landscape.empty())throw std::invalid_argument("--landscape requires a package");
            continue;
        }
        if(arg=="--landscape-frames"){
            const auto input=value();
            const auto parsed=std::from_chars(input.data(),input.data()+input.size(),o.landscape_frames);
            if(parsed.ec!=std::errc{}||parsed.ptr!=input.data()+input.size()||o.landscape_frames<3)
                throw std::invalid_argument("--landscape-frames requires at least 3 frames");
            continue;
        }
        if(arg=="--test-obstacle-trace"){
            auto name=value();
            if(name.empty())throw std::invalid_argument("--test-obstacle-trace requires an object name");
            if(std::find(o.test_obstacle_trace.begin(),o.test_obstacle_trace.end(),name)==o.test_obstacle_trace.end())
                o.test_obstacle_trace.push_back(std::move(name));
            continue;
        }
#endif
        if(arg=="--data")o.data=value();else if(arg=="--logs"){o.logs=value();explicit_logs=true;}else if(arg=="--rmlui-data")o.rmlui_data=value();
        else if(arg=="--save-root"){o.save_root=value();explicit_save_root=true;}else if(arg=="--load-slot")o.load_slot=std::stoi(value());
        else if(arg=="--background-save")o.background_save=true;
        else if(arg=="--continue-background")o.continue_background=true;
        else if(arg=="--width"){
            o.width=std::stoi(value());
            o.explicit_width=true;
        }else if(arg=="--height"){
            o.height=std::stoi(value());
            o.explicit_height=true;
        }
        else if(arg=="--scene-samples")o.samples=std::stoi(value());
        else if(arg=="--uncapped")o.uncapped=true;
        else if(arg=="--profile-frames")o.profile_frames=true;
        else if(arg=="--test-title-load")o.test_title_load=value();
#if PAL4_SDL_DESKTOP_INPUT
        else if(arg=="--test-title-new-game")o.test_title_new_game=true;
#endif
#ifdef _WIN32
        else if(arg=="--test-about-input")o.test_about_input=true;
        else if(arg=="--test-cast-input")o.test_cast_input=true;
        else if(arg=="--test-fast-dialogue")o.test_fast_dialogue=true;
        else if(arg=="--test-help-flow")o.test_help_flow=true;
        else if(arg=="--test-marker-input")o.test_marker_input=true;
        else if(arg=="--test-scene-trap-input")o.test_scene_trap_input=true;
        else if(arg=="--test-equipment-gamepad"){o.test_equipment_gamepad=true;o.test_open_system=true;}
        else if(arg=="--test-scene-trap-contact"){
            o.test_scene_trap_contact_approach=value();o.test_scene_trap_contact_retreat=value();
        }
        else if(arg=="--test-quiz-input")o.test_quiz_input=true;
        else if(arg=="--test-movie-title-input")o.test_movie_title_input=true;
        else if(arg=="--test-picture-title-input")o.test_picture_title_input=true;
        else if(arg=="--test-title-exit")o.test_title_exit=true;
        else if(arg=="--test-title-settings")o.test_title_settings=true;
        else if(arg=="--test-title-settings-cold")o.test_title_settings_cold=std::stoi(value());
#endif
#ifdef __SWITCH__
        else if(arg=="--test-no-scene-retain")o.test_no_scene_retain=true;
        else if(arg=="--test-skin-worker")o.test_skin_worker=true;
        else if(arg=="--test-skin-worker-all")o.test_skin_worker_all=true;
        else if(arg=="--test-dff-worker")o.test_dff_worker=true;
        else if(arg=="--test-dff-worker-verify"){o.test_dff_worker=true;o.test_dff_worker_verify=true;}
#endif
        else if(arg=="--original-shadows")o.no_shadows=false;
        else if(arg=="--modern-render")o.modern_render=true;
        else if(arg=="--modern-lighting"){o.modern_render=true;o.modern_lighting=true;}
        else if(arg=="--fullscreen")o.fullscreen=true;else if(arg=="--hidden")o.hidden=true;else if(arg=="--no-shadows")o.no_shadows=true;
        else if(arg=="--self-test")o.self_test=true;else if(arg=="--start-new-game")o.start=true;
        else if(arg=="--skip-movies")o.skip=true;else if(arg=="--test-seconds")o.test_seconds=std::stod(value());
        else if(arg=="--audio-backend")o.audio_backend=value();
#if !defined(PAL4_DESKTOP_LINUX) && !defined(PAL4_DESKTOP_MACOS) && !defined(PAL4_IOS)
        else if(arg=="--feedback-version")o.feedback_version=value();
#endif
        else if(arg=="--test-combat-inputs")o.test_combat_inputs=true;
        else if(arg=="--test-combat-normal")o.test_combat_normal=true;
        else if(arg=="--test-combat-low-monster-hp")o.test_combat_low_monster_hp=true;
        else if(arg=="--test-combat-restore-health")o.test_combat_restore_health=true;
        else if(arg=="--test-combat-party-hp100")o.test_combat_party_hp100=true;
        else if(arg=="--test-m01-dragon-grass")o.test_m01_dragon_grass=true;
        else if(arg=="--test-story-choice-first")o.test_story_choice_first=true;
        else if(arg=="--test-inn-charge")o.test_inn_charge=std::stoi(value());
        else if(arg=="--test-story-choice-index"){o.test_story_choice_first=true;o.test_story_choice_index=std::stoi(value());}
        else if(arg=="--test-world-map-destination")o.test_world_map_destination=std::stoi(value());
        else if(arg=="--test-save-point-slot")o.test_save_point_slot=std::stoi(value());
        else if(arg=="--test-save-point-scene")o.test_save_point_scene=value();
        else if(arg=="--test-save-point-object")o.test_save_point_object=value();
        else if(arg=="--test-target-scene")o.test_target_scene=value();
        else if(arg=="--test-stop-story")o.test_stop_story=std::stoi(value());
        else if(arg=="--test-loaded-story")o.test_loaded_story=std::stoi(value());
        else if(arg=="--test-stage-position"){
            if(o.test_stage_position)throw std::invalid_argument("duplicate stage placement");
            TestStagePosition stage;
            stage.story=std::stoi(value());
            stage.scene=value();
            for(auto& coordinate:stage.position){
                coordinate=std::stof(value());
                if(!std::isfinite(coordinate))throw std::invalid_argument("nonfinite stage placement");
            }
            o.test_stage_position=std::move(stage);
        }
        else if(arg=="--test-export-slot")o.test_export_slot=std::stoi(value());
        else if(arg=="--test-game-seed"){
            const auto text=value();std::uint32_t seed{};
            const auto parsed=std::from_chars(text.data(),text.data()+text.size(),seed);
            if(parsed.ec!=std::errc{} || parsed.ptr!=text.data()+text.size())throw std::invalid_argument("invalid game test seed");
            o.test_game_seed=seed;
        }
        else if(arg=="--test-jump-hint")o.test_jump_hint=true;
        else if(arg=="--test-jump-action"){o.test_jump_hint=true;o.test_jump_action=true;}
        else if(arg=="--test-combat-pointer")o.test_combat_pointer=true;
        else if(arg=="--test-combat-external-actions")o.test_combat_external_actions=true;
        else if(arg=="--test-world-no-cull")o.test_world_no_cull=true;
        else if(arg=="--test-world-reverse-cull")o.test_world_reverse_cull=true;
        else if(arg=="--test-open-system")o.test_open_system=true;
        else if(arg=="--test-system-flow"){o.test_open_system=true;o.test_system_flow=true;}
#if !defined(PAL4_DESKTOP_LINUX) && !defined(PAL4_DESKTOP_MACOS) && !defined(PAL4_IOS)
        else if(arg=="--test-system-back-input"){o.test_open_system=true;o.test_system_back_input=true;}
        else if(arg=="--test-scene-camera-sweep")o.test_scene_camera_sweep=true;
#endif
        else if(arg=="--test-system-load"){o.test_open_system=true;o.test_system_load=true;}
        else if(arg=="--test-system-save-slot"){o.test_open_system=true;o.test_system_save_slot=std::stoi(value());}
        else if(arg=="--test-system-save-scene")o.test_system_save_scene=value();
        else if(arg=="--test-combat-input-interval")o.test_combat_input_interval=static_cast<unsigned>(std::stoi(value()));
        else if(arg=="--test-combat-ending-hold-frames")o.test_combat_ending_hold_frames=static_cast<unsigned>(std::stoul(value()));
        else if(arg=="--test-combat-first-command")o.test_combat_first_command=static_cast<unsigned>(std::stoi(value()));
        else if(arg=="--test-combat-stunt-actor")o.test_combat_stunt_actor=static_cast<std::uint32_t>(std::stoul(value()));
        else if(arg=="--test-combat-stunt-record")o.test_combat_stunt_record=static_cast<std::uint32_t>(std::stoul(value()));
        else if(arg=="--test-combat-stunt-min-turn")o.test_combat_stunt_min_turn=static_cast<std::uint32_t>(std::stoul(value()));
        else if(arg=="--test-flee-reentry")o.test_flee_reentry=true;
#if PAL4_SDL_DESKTOP_INPUT
        else if(arg=="--test-story-speed-10x")o.test_story_speed_10x=true;
        else if(arg=="--test-combat-speed-10x")o.test_combat_speed_10x=true;
#endif
        else if(arg=="--test-combat-post-frames")o.test_combat_post_frames=static_cast<unsigned>(std::stoi(value()));
        else if(arg=="--test-post-combat-waypoints")o.post_combat_waypoints=value();
        else if(arg=="--test-chapter-story")o.test_chapter_story=true;
        else if(arg=="--test-departure-from-save")o.test_departure_from_save=true;
        else if(arg=="--test-departure-tail")o.test_departure_tail=true;
        else if(arg=="--test-departure-dwell")o.test_departure_dwell_seconds=static_cast<unsigned>(std::stoi(value()));
        else if(arg=="--test-stop-on-combat")o.test_stop_on_combat=true;
        else if(arg=="--test-departure-waypoints")o.departure_waypoints=value();
        else if(arg=="--test-taiping-waypoints")o.test_taiping_waypoints=value();
        else if(arg=="--test-taiping-near-transitions")o.test_taiping_near_transitions=true;
        else if(arg=="--test-combat-seed"){
            const auto text=value();std::uint32_t seed{};
            const auto parsed=std::from_chars(text.data(),text.data()+text.size(),seed);
            if(parsed.ec!=std::errc{} || parsed.ptr!=text.data()+text.size())
                throw std::invalid_argument("invalid Combat test seed");
            o.test_combat_seed=seed;
        }
#if defined(_WIN32) || defined(__ANDROID__)
        else if(arg=="--test-live-teleport")o.test_live_teleport=true;
#endif
        else if(arg=="--test-position"){
            std::array<float,3> position{};
            for(auto& coordinate:position){const auto text=value();std::size_t used{};coordinate=std::stof(text,&used);
                if(used!=text.size() || !std::isfinite(coordinate))throw std::invalid_argument("invalid test position");}
            o.test_position=position;
        }
        else if(arg=="--test-collision-route"){
            std::array<float,3> goal{};
            for(auto& coordinate:goal){const auto text=value();std::size_t used{};coordinate=std::stof(text,&used);
                if(used!=text.size() || !std::isfinite(coordinate))throw std::invalid_argument("invalid collision route goal");}
            o.test_collision_route_goal=goal;
        }
        else if(arg=="--test-route-camera-relative")o.test_route_camera_relative=true;
        else if(arg=="--test-route-camera-scene")o.test_route_camera_scene=value();
        else if(arg=="--test-visit-room")o.test_visit_room=value();
        else if(arg=="--test-store")o.test_store=value();
        else if(arg=="--test-store-npc")o.test_store_npc=value();
        else if(arg=="--test-position-scene")o.test_position_scene=value();
        else if(arg=="--test-local-float")o.test_local_float=value();
        else if(arg=="--test-object-interact")o.test_object_interact=value();
        else if(arg=="--test-npc-dialogue")o.test_npc_dialogue=value();
        else if(arg=="--test-npc-action"){o.test_npc_dialogue=value();o.test_npc_without_dialogue=true;}
        else if(arg=="--test-field-event")o.test_field_event=value();
        else if(arg=="--test-object-leader")o.test_object_leader=std::stoi(value());
        else if(arg=="--test-combat-heal-item")o.test_combat_heal_item=static_cast<std::uint32_t>(std::stoul(value()));
        else if(arg=="--test-activate-object")o.test_activate_object=value();
        else if(arg=="--test-object-story")o.test_object_story=std::stoi(value());
        else if(arg=="--test-q01-climb")o.test_q01_climb=static_cast<unsigned>(std::stoi(value()));
        else if(arg=="--test-q01-lower-pickup-waypoints")o.test_q01_lower_pickup_waypoints=value();
        else if(arg=="--test-q01-rest"){
            const auto answer=value();
            if(answer!="yes" && answer!="no")throw std::invalid_argument("--test-q01-rest requires yes or no");
            o.test_q01_rest=answer=="yes"?0:1;
        }
        else if(arg=="--test-q01-rest-scene")o.test_q01_rest_scene=value();
        else if(arg=="--test-scene-rest"){
            const auto answer=value();if(answer!="yes" && answer!="no")throw std::invalid_argument("--test-scene-rest requires yes or no");
            o.test_scene_rest=answer=="yes"?0:1;
        }
        else if(arg=="--test-q01-rest-from-new-game")o.test_q01_rest_from_new_game=true;
        else if(arg=="--test-position-after-savepoint")o.test_position_after_savepoint=true;
        else if(arg=="--test-collision-route-scene")o.test_collision_route_scene=value();
        else if(arg=="--test-combat-policy"){
            const auto policy=value();o.test_combat_policy_explicit=true;
            if(policy=="random")o.test_combat_policy=TestCombatPolicy::random_victory;
            else if(policy=="m01-first")o.test_combat_policy=TestCombatPolicy::m01_first_scripted;
            else if(policy=="m01-second")o.test_combat_policy=TestCombatPolicy::m01_second_scripted;
            else throw std::invalid_argument("invalid Combat test policy");
        }
        else if(arg=="--route")o.route_plan=value();else if(arg=="--route-waypoints")o.route_waypoints=value();
        else if(arg=="--version"){std::cout<<"PAL4 " PAL4_TEST_VERSION "\n";std::exit(0);}
        else if(!host.AcceptArgument(arg))throw std::invalid_argument("unknown option "+arg);
    }
#if defined(_WIN32)
    if(o.test_equipment_gamepad && (!o.hidden || o.load_slot<0 || !explicit_save_root || o.save_root.empty() ||
       !explicit_logs || o.logs.empty() || o.test_seconds<=0 || o.start || play_requested || o.test_system_flow || o.test_system_back_input ||
       o.test_system_load || o.test_system_save_slot>=0 || o.test_chapter_story || o.test_combat_inputs))
        throw std::invalid_argument("--test-equipment-gamepad requires hidden isolated load, explicit save/log roots, timeout and no --play/other drivers");
    if(o.test_cast_input && (!o.hidden || o.start || o.load_slot>=0 || o.test_about_input))
        throw std::invalid_argument("--test-cast-input requires --hidden and the title menu");
    if(o.test_about_input && (!o.hidden || o.start || o.load_slot>=0))
        throw std::invalid_argument("--test-about-input requires --hidden and the title menu");
    if(o.test_help_flow && (!o.hidden || o.load_slot<0 || o.save_root.empty()))
        throw std::invalid_argument("--test-help-flow requires a hidden private saved game");
    if(o.test_marker_input && (!o.hidden || o.load_slot<0 || o.save_root.empty()))
        throw std::invalid_argument("--test-marker-input requires a hidden private saved game");
    if(o.test_scene_trap_input && (!o.hidden || o.load_slot!=0 || o.save_root.empty() || o.test_marker_input))
        throw std::invalid_argument("--test-scene-trap-input requires hidden private slot 0 and no marker test");
    if(o.test_scene_trap_contact_approach.empty()!=o.test_scene_trap_contact_retreat.empty() ||
       (!o.test_scene_trap_contact_approach.empty() && (!o.hidden || o.load_slot!=0 || o.save_root.empty() ||
        o.test_scene_trap_input || o.test_marker_input || o.test_help_flow || !o.route_plan.empty() ||
        o.test_combat_inputs || o.test_position)))
        throw std::invalid_argument("--test-scene-trap-contact requires two routes and hidden private slot 0");
    const bool conflictingTitleInput=o.test_about_input || o.test_cast_input;
#elif defined(PAL4_DESKTOP_LINUX) || defined(PAL4_DESKTOP_MACOS)
    const bool conflictingTitleInput=!o.test_title_load.empty();
#endif
#if PAL4_SDL_DESKTOP_INPUT
    if(o.test_title_new_game && (!o.hidden || o.start || o.load_slot>=0 || o.route_plan.empty() || conflictingTitleInput))
        throw std::invalid_argument("--test-title-new-game requires a hidden title replay with route inputs");
    if(o.test_combat_speed_10x && (!o.hidden || !o.test_story_speed_10x || !o.test_combat_inputs))
        throw std::invalid_argument("--test-combat-speed-10x requires a hidden accelerated combat replay");
#endif
#if defined(_WIN32)
    if(o.test_scene_camera_sweep && (!o.hidden || o.load_slot<0 || o.save_root.empty() ||
        o.test_seconds<45 || o.test_open_system || o.test_chapter_story || o.test_combat_inputs))
        throw std::invalid_argument("--test-scene-camera-sweep requires --hidden --load-slot --save-root and --test-seconds >= 45");
    if(o.test_fast_dialogue && (!o.hidden || !o.start || o.test_title_new_game || o.load_slot>=0 ||
       !o.route_plan.empty() || !o.route_waypoints.empty() || o.test_story_speed_10x || o.test_chapter_story ||
       o.test_combat_inputs || o.test_quiz_input || o.test_seconds<=0))
        throw std::invalid_argument("--test-fast-dialogue requires isolated hidden New Game, a time limit and no story/combat driver");
    if(o.test_quiz_input && (!o.hidden || o.start || o.load_slot>=0 || o.test_about_input ||
       o.test_cast_input || o.save_root.empty()))
        throw std::invalid_argument("--test-quiz-input requires a hidden title replay and private settings root");
    const unsigned titleTestCount=unsigned(o.test_movie_title_input)+unsigned(o.test_picture_title_input)+
        unsigned(o.test_title_exit)+unsigned(!o.test_title_load.empty())+unsigned(o.test_title_settings)+unsigned(o.test_title_settings_cold.has_value());
    if(titleTestCount && (titleTestCount!=1 || !o.hidden || o.start || o.load_slot>=0 || o.test_about_input ||
       o.test_cast_input || o.test_quiz_input || o.test_title_new_game || o.save_root.empty()))
        throw std::invalid_argument("title test requires one isolated hidden replay");
    if(o.test_title_settings_cold && (*o.test_title_settings_cold<0 || *o.test_title_settings_cold>1))
        throw std::invalid_argument("settings cold test requires voice 0 or 1");
#endif
    if(!o.test_title_load.empty() && (!o.hidden || o.start || o.load_slot>=0 || o.save_root.empty() ||
       o.test_title_load.find('/')==std::string::npos || o.test_title_load.front()=='/' || o.test_title_load.back()=='/'))
        throw std::invalid_argument("--test-title-load requires a hidden title replay with a private save root and world/scene");
#if defined(__SWITCH__)
    if(o.test_no_scene_retain && (o.load_slot!=90 || !o.profile_frames || o.test_seconds<=0 ||
       o.test_open_system || o.test_system_flow || o.test_system_load || o.test_system_save_slot>=0 || o.test_save_point_slot>=0))
        throw std::invalid_argument("--test-no-scene-retain requires --load-slot 90 --profile-frames --test-seconds and no System/SavePoint tests");
#endif
    if(!o.test_target_scene.empty()){
        const auto slash=o.test_target_scene.find('/');
        if(o.test_stop_story<0 || slash==std::string::npos || slash==0 ||
           slash+1==o.test_target_scene.size() || o.test_target_scene.find('/',slash+1)!=std::string::npos)
            throw std::invalid_argument("--test-target-scene requires --test-stop-story and a WORLD/SCENE name");
    }
    if(!o.test_visit_room.empty() && (!o.hidden || o.load_slot<0 || o.test_loaded_story<0 ||
        !o.test_position || o.test_position_scene.empty() || o.test_visit_room==o.test_position_scene ||
        o.test_visit_room.find('/')==std::string::npos || o.route_plan.empty() ||
        o.test_seconds<=0 || o.test_stop_story>=0 || !o.test_object_interact.empty()))
        throw std::invalid_argument("--test-visit-room requires a hidden checkpoint run with a story, approach position and waypoints");
    if(o.test_store.empty()!=o.test_store_npc.empty() ||
       (o.test_store_trade_only && o.test_store.empty()) ||
       (!o.test_store.empty() && (!o.hidden || o.load_slot<0 || o.test_loaded_story<0 ||
        o.route_plan.empty() || o.test_seconds<=0 || !o.test_visit_room.empty() ||
        o.test_stop_story>=0 || !o.test_object_interact.empty())))
        throw std::invalid_argument("--test-store requires a hidden checkpoint run with a story, NPC and waypoints");
    if(o.test_inn_charge < -1 || (o.test_inn_charge>=0 && (o.test_npc_dialogue.empty() || !o.hidden || o.load_slot<0 || o.test_stop_story>=0)))
        throw std::invalid_argument("--test-inn-charge requires a hidden NPC interaction checkpoint");
    if(!o.test_field_event.empty() && (!o.hidden || o.load_slot<0 || o.test_loaded_story<0 || !o.test_position ||
        o.test_position_scene.empty() || o.route_plan.empty() || o.test_seconds<=0 || o.test_stop_story>=0 ||
        o.test_field_event.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_")!=std::string::npos))
        throw std::invalid_argument("--test-field-event requires a hidden checkpoint route and a script function name");
    if(o.test_stage_position && (!o.hidden || o.load_slot<0 || o.save_root.empty() ||
        o.test_loaded_story<0 || o.route_plan.empty() || o.test_stop_story<0 ||
        o.test_stage_position->story<o.test_loaded_story ||
        o.test_stage_position->story>o.test_stop_story ||
        o.test_stage_position->scene.find('/')==std::string::npos))
        throw std::invalid_argument("stage placement requires a hidden checkpoint route and matching story/scene");
    if((o.test_game_seed && (!o.hidden || o.save_root.empty() || (o.load_slot<0 && !o.start && !o.test_title_new_game))) ||
       o.test_export_slot < -1 || o.test_export_slot>=100 ||
       (o.test_export_slot>=0 && (!o.hidden || o.save_root.empty() || o.test_stop_story<0 || o.test_export_slot==o.load_slot)) ||
       o.width<320 || o.height<240 || o.width>1920 || o.height>1200 ||
#if defined(__ANDROID__) || defined(__APPLE__)
       (o.samples!=0 && o.samples!=2 && o.samples!=4) ||
#else
       o.samples!=0 ||
#endif
       o.test_seconds<0 || o.test_seconds>3600 || o.load_slot < -1 || o.load_slot>99 || (o.start && o.load_slot>=0) ||
       (o.background_save && o.save_root.empty()) ||
       (o.continue_background && (!o.background_save || o.start || o.load_slot>=0)) ||
#ifndef __ANDROID__
       (o.background_save && (!o.hidden || !explicit_save_root)) ||
#endif
       (o.test_open_system && !o.hidden) || (o.test_system_load && (o.load_slot<0 || o.test_system_flow)) ||
       (o.test_system_back_input && (!o.hidden || o.load_slot<0 || o.save_root.empty() ||
         o.test_system_flow || o.test_system_load || o.test_system_save_slot>=0)) ||
       o.test_system_save_slot < -1 || o.test_system_save_slot>99 ||
       (o.test_system_save_slot>=0 && ((o.load_slot<0 && !o.start) || o.test_system_flow || o.test_system_load)) ||
       (o.test_stop_story < -1 || (o.test_stop_story>=0 && (!o.hidden ||
        (o.load_slot<0 && !o.start && !o.test_title_new_game) ||
        (o.route_plan.empty() && o.test_taiping_waypoints.empty() && o.test_npc_dialogue.empty() && o.test_activate_object.empty())))) ||
       (o.test_loaded_story < -1 || (o.test_loaded_story>=0 && (!o.hidden || o.load_slot<0))) ||
       (o.route_plan.empty()!=o.route_waypoints.empty()) || (o.test_combat_policy_explicit && !o.test_combat_inputs) ||
       (!o.post_combat_waypoints.empty() && !o.test_combat_inputs) ||
       (o.test_combat_seed && !o.test_combat_inputs) ||
       (o.test_combat_ending_hold_frames && (!o.hidden || !o.test_combat_inputs || o.test_chapter_story || o.test_combat_ending_hold_frames>3600u)) || o.test_combat_input_interval<1 || o.test_combat_input_interval>60 ||
       (o.test_chapter_story && (!o.test_combat_inputs || (o.post_combat_waypoints.empty() && !TestM01ScriptedStory(o)))) ||
       (o.test_combat_normal && (!o.hidden || !o.test_combat_inputs)) ||
       (o.test_combat_heal_item && (!o.hidden || !o.test_combat_normal || o.test_loaded_story<0)) ||
       (o.test_combat_pointer && (!o.hidden || !o.test_combat_inputs || !o.test_combat_normal)) ||
       (o.test_combat_external_actions && (!o.test_combat_normal || o.test_combat_pointer ||
            o.test_combat_first_command || o.test_combat_policy_explicit || o.test_chapter_story ||
            o.test_departure_from_save)) ||
       (o.test_combat_trace_only && (!o.test_combat_external_actions || o.test_combat_post_frames)) ||
       (o.test_combat_first_command && (!o.hidden || !o.test_combat_inputs || !o.test_combat_normal ||
            o.test_combat_pointer || o.test_combat_policy_explicit || o.test_combat_first_command<2u || o.test_combat_first_command>6u)) ||
       ((o.test_combat_stunt_actor || o.test_combat_stunt_record) && (!o.test_combat_stunt_actor || !o.test_combat_stunt_record || o.test_combat_first_command!=4u || o.test_flee_reentry)) ||
       (o.test_combat_stunt_min_turn && !o.test_combat_stunt_actor) ||
       (o.test_story_speed_10x && (!o.hidden || (!o.test_chapter_story &&
        !o.test_departure_from_save && o.test_visit_room.empty() && o.test_store.empty() && o.test_object_interact.empty() && !o.test_q01_climb && !o.test_q01_rest_from_new_game && o.test_scene_rest<0 &&
        o.test_npc_dialogue.empty() && o.test_activate_object.empty() && o.test_field_event.empty() &&
        !(o.test_combat_normal && o.test_loaded_story>=0 && !o.route_plan.empty()) &&
        !TaipingSpeedTestAllowed(o.hidden,!o.test_taiping_waypoints.empty()) &&
        !(o.test_stop_story>=0 && !o.route_plan.empty()) &&
        !(o.test_combat_normal && o.test_loaded_story>=0 && o.test_stop_story>=0)))) ||
       (o.test_flee_reentry && (!o.hidden || o.load_slot<0 || o.test_combat_first_command!=6u ||
        !o.post_combat_waypoints.empty() || o.test_chapter_story)) ||
       (o.test_combat_party_hp100 && (!o.hidden || o.load_slot<0 || !explicit_save_root || o.save_root.empty() ||
        fs::weakly_canonical(o.save_root)==fs::weakly_canonical(defaults.saves) || !o.test_combat_inputs || o.test_combat_low_monster_hp || o.test_combat_restore_health)) ||
       (o.test_combat_low_monster_hp && (!o.hidden || o.load_slot<0 || o.save_root.empty() || !o.test_combat_inputs || !o.test_combat_normal)) ||
       (o.test_combat_restore_health && !o.test_combat_low_monster_hp && (o.load_slot<0 || !TestM01ScriptedStory(o))) ||
       (o.test_m01_dragon_grass && (o.load_slot<0 || !TestM01ScriptedStory(o) || o.test_combat_restore_health)) ||
       (o.test_combat_post_frames && (!o.hidden || !o.test_combat_inputs || !o.post_combat_waypoints.empty() || o.test_combat_post_frames>120u)) ||
       (o.test_world_no_cull && (!o.hidden || !o.test_combat_inputs || !o.test_combat_post_frames)) ||
       (o.test_world_reverse_cull && (!o.hidden || !o.test_combat_inputs || !o.test_combat_post_frames || o.test_world_no_cull)) ||
       (o.test_position && (!o.hidden || o.load_slot<0 || (!o.test_combat_inputs && !o.test_story_choice_first && !o.test_jump_hint && o.test_stop_story<0 && o.test_scene_rest<0 && o.test_local_float.empty() && o.test_object_interact.empty() && o.test_npc_dialogue.empty() && o.test_activate_object.empty() && o.test_taiping_waypoints.empty() && o.test_visit_room.empty() && o.test_store.empty() && o.test_field_event.empty()) || o.save_root.empty() || o.test_position_scene.empty())) ||
       ((!o.test_npc_dialogue.empty() || !o.test_activate_object.empty()) && (!o.hidden || o.load_slot<0 || o.save_root.empty() || o.test_position_scene.empty() || (!o.test_position && o.route_plan.empty()) || (!o.test_npc_dialogue.empty() && !o.test_activate_object.empty()))) ||
       (o.test_position_after_savepoint && (!o.hidden || o.load_slot<0 || !o.test_position || o.test_save_point_slot<0 || o.test_local_float.empty())) ||
       (!o.test_local_float.empty() && (!o.hidden || o.load_slot<0 || o.route_plan.empty() || !o.test_position)) ||
       (!o.test_object_interact.empty() && (!o.hidden || (o.load_slot<0 && !o.start && !o.test_title_new_game) ||
        o.save_root.empty() || (!o.test_position && o.route_plan.empty()) || o.test_position_scene.empty())) ||
       (o.test_object_story < -1 || (o.test_object_story>=0 && o.test_object_interact.empty())) ||
       (o.test_object_leader < -1 || o.test_object_leader>=4 ||
        (o.test_object_leader>=0 && (o.test_object_interact.empty() || !o.test_position))) ||
       (o.test_q01_climb && (o.test_q01_climb>2u || !o.hidden || (o.load_slot<0 && !o.start && !o.test_title_new_game) ||
        o.save_root.empty() || o.route_plan.empty() || o.test_position ||
        (o.test_q01_lower_pickup_waypoints.empty() && !o.test_object_interact.empty()) ||
        o.test_combat_inputs || o.test_departure_from_save || o.test_stop_story>=0)) ||
       (!o.test_q01_lower_pickup_waypoints.empty() && (!o.hidden || o.test_position_scene!="Q01/Q01" ||
        !((o.test_q01_climb==1u && o.test_object_interact=="item006") ||
          (o.test_q01_climb==2u && o.test_object_interact=="item001")))) ||
       (o.test_jump_hint && (!o.hidden || o.load_slot<0 || o.route_plan.empty())) ||
       (o.test_collision_route_goal && (!o.hidden || o.load_slot<0 || o.save_root.empty() || o.test_position || o.test_combat_inputs)) ||
       (!o.test_position && !o.test_position_scene.empty() && o.test_object_interact.empty() && o.test_npc_dialogue.empty() && o.test_activate_object.empty()) ||
       (!o.test_collision_route_goal && !o.test_collision_route_scene.empty()) ||
       (!o.test_system_save_scene.empty() && (!o.hidden || o.test_system_save_slot<0)) ||
       (o.test_route_camera_relative && (!o.hidden || o.route_plan.empty())) ||
       (o.test_story_choice_first && (!o.hidden || o.load_slot<0 || o.test_story_choice_index<0 || o.test_story_choice_index>31)) ||
       (o.test_q01_rest>=0 && (!o.hidden || (o.load_slot<0 && !o.test_q01_rest_from_new_game) ||
        o.save_root.empty() || o.route_plan.empty() || o.test_position ||
        o.test_story_choice_first || o.test_q01_climb || !o.test_object_interact.empty() ||
        o.test_combat_inputs || o.test_departure_from_save || o.test_stop_story>=0)) ||
       (o.test_scene_rest>=0 && (!o.hidden || o.load_slot<0 || o.save_root.empty() || o.route_plan.empty() ||
        (o.test_position && o.test_position_scene!="Q03/XN03") ||
        o.test_loaded_story!=30101 || o.test_q01_rest>=0 || o.test_story_choice_first || o.test_combat_inputs || o.test_stop_story>=0)) ||
       (o.test_q01_rest_from_new_game && (o.test_q01_rest<0 || !o.test_title_new_game || o.load_slot>=0 ||
        o.test_q01_rest_scene=="N02")) ||
       (!o.test_q01_rest_scene.empty() && (o.test_q01_rest<0 ||
        (o.test_q01_rest_scene!="N01" && o.test_q01_rest_scene!="N02"))) ||
       (o.test_world_map_destination < -1 || o.test_world_map_destination>=21 || (o.test_world_map_destination>=0 && (!o.hidden || !o.test_story_choice_first))) ||
       (o.test_save_point_slot < -1 || o.test_save_point_slot>=100 || (o.test_save_point_slot>=0 && (!o.hidden || o.load_slot<0))) ||
       (!o.test_save_point_scene.empty() && (o.test_save_point_slot<0 || o.test_position_after_savepoint)) ||
       (o.test_save_point_object!="save1" && (o.test_save_point_slot<0 || o.test_save_point_object.empty())) ||
       (!o.test_route_camera_scene.empty() && !o.test_route_camera_relative) ||
       (o.test_departure_from_save && (o.load_slot<0 || o.test_chapter_story || o.departure_waypoints.empty())) ||
       (o.test_departure_tail && !o.test_departure_from_save) ||
       (o.test_realtime_route && (!o.hidden || o.route_plan.empty() || !o.profile_frames)) ||
       (o.test_realtime_departure && !o.test_departure_from_save) ||
       (o.test_departure_dwell_seconds && (!o.hidden || o.departure_waypoints.empty() ||
        o.test_departure_dwell_seconds>300u)) ||
       (!o.departure_waypoints.empty() && !o.test_chapter_story && !o.test_departure_from_save) ||
       (!o.test_taiping_waypoints.empty() && (!o.hidden || o.save_root.empty() ||
        (o.load_slot<0 && !(o.test_chapter_story && o.test_title_new_game)) ||
        (o.test_chapter_story && o.departure_waypoints.empty()) ||
        (!o.test_chapter_story && !o.route_plan.empty()))) ||
       (o.test_taiping_near_transitions && (o.test_taiping_waypoints.empty() || o.test_position || o.test_seconds<=0)))
        throw std::invalid_argument("invalid display/test options");
    if(o.test_live_teleport && (!explicit_save_root || o.save_root.empty() ||
       std::filesystem::weakly_canonical(host.ResolvePath(o.save_root)) ==
       std::filesystem::weakly_canonical(host.ResolvePath(defaults.saves))))
        throw std::invalid_argument("--test-live-teleport requires an explicit isolated --save-root");
    if(!o.test_obstacle_trace.empty() && (!o.test_live_teleport || !o.hidden))
        throw std::invalid_argument("--test-obstacle-trace requires --hidden and --test-live-teleport");
#ifdef PAL4_VULKAN_MATERIAL_STUDY
    if(o.material_capture && (o.material_study.empty()||o.material_export))
        throw std::invalid_argument("--material-capture requires --material-study");
    if(!o.material_study.empty()){
        if(!o.landscape.empty() || (o.hidden && !o.material_capture && !o.material_export))
            throw std::invalid_argument("invalid material study options");
        o.material_study=host.ResolvePath(o.material_study);
    }
#endif
    if(o.landscape_frames && o.landscape.empty())throw std::invalid_argument("--landscape-frames requires --landscape");
    if(!o.landscape.empty()){
        if(o.hidden && !o.landscape_frames)throw std::invalid_argument("hidden landscape review requires --landscape-frames");
        o.landscape=host.ResolvePath(o.landscape);
    }
    o.data=host.ResolvePath(o.data);o.logs=host.ResolvePath(o.logs);
    o.save_root=o.save_root.empty()?o.data.parent_path():host.ResolvePath(o.save_root);
#if defined(_WIN32)
    if(o.test_title_settings || o.test_title_settings_cold){
        if(fs::weakly_canonical(o.save_root)==fs::weakly_canonical(o.data.parent_path()))
            throw std::invalid_argument("settings title test requires an isolated save root");
        if(fs::exists(o.save_root/"player-display-settings.ini"))
            throw std::invalid_argument("settings title test requires no saved display override");
    }
#endif
    if((o.test_position || o.test_collision_route_goal) && fs::weakly_canonical(o.save_root)==fs::weakly_canonical(o.data.parent_path()))
        throw std::invalid_argument("test positioning requires an isolated save root");
    if((o.test_game_seed || o.test_export_slot>=0 || o.test_taiping_near_transitions) && fs::weakly_canonical(o.save_root)==fs::weakly_canonical(o.data.parent_path()))
        throw std::invalid_argument("test seed and export require an isolated save root");
    if(o.test_export_slot>=0 && (fs::exists(o.save_root/"save"/(std::to_string(o.test_export_slot)+".dat")) ||
        fs::exists(o.save_root/"save"/(std::to_string(o.test_export_slot)+".png"))))
        throw std::invalid_argument("test export refuses an occupied slot");
    if(o.rmlui_data.empty()){
        const auto root=o.data.parent_path();
        o.rmlui_data=root/"ui"/"rmlui";
        const auto nativeUi=root/"mods"/"openpal4"/"gamedatas"/"ui";
        if(fs::is_regular_file(nativeUi/"layouts"/"MainWindow.rml"))o.rmlui_data=nativeUi;
    }
    o.rmlui_data=host.ResolvePath(o.rmlui_data);
    return o;
}
}
