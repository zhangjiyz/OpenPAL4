#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// Desktop SDL controls and replay options are independent of Win32-only tools.
#if defined(_WIN32) || defined(PAL4_DESKTOP_LINUX) || defined(PAL4_DESKTOP_MACOS)
#define PAL4_SDL_DESKTOP_INPUT 1
#else
#define PAL4_SDL_DESKTOP_INPUT 0
#endif

namespace pal4::sdl_game {
class PlayerHost;
enum class TestCombatPolicy { random_victory, m01_first_scripted, m01_second_scripted };
struct TestStagePosition {
    int story{};
    std::string scene;
    std::array<float,3> position{};
};
struct LaunchOptions {
#ifdef PAL4_VULKAN_MATERIAL_STUDY
    std::filesystem::path material_study;
    bool material_export{},material_capture{};
#endif
    std::filesystem::path landscape;
    int landscape_frames{};
    std::filesystem::path data,logs,save_root,rmlui_data,route_plan,route_waypoints,post_combat_waypoints,departure_waypoints;
    std::filesystem::path test_taiping_waypoints;
    bool test_taiping_near_transitions{};
    int width{},height{},samples=0;
    int load_slot=-1;
    bool background_save{},continue_background{};
    int test_system_save_slot=-1;
    int test_story_choice_index=0;
    int test_inn_charge=-1;
    int test_q01_rest=-1;
    int test_scene_rest=-1;
    std::string test_q01_rest_scene;
    bool test_q01_rest_from_new_game{};
    int test_world_map_destination=-1;
    int test_save_point_slot=-1;
    std::string test_save_point_scene;
    std::string test_save_point_object{"save1"};
    int test_stop_story=-1;
    int test_loaded_story=-1;
    int test_object_story=-1;
    int test_export_slot=-1;
    std::optional<std::uint32_t> test_game_seed;
    bool uncapped{};
    bool explicit_width{},explicit_height{};
    std::string test_title_load;
#if defined(_WIN32)
    bool test_about_input{},test_cast_input{},test_quiz_input{},test_movie_title_input{},test_picture_title_input{},test_title_exit{},test_title_settings{};
    std::optional<int> test_title_settings_cold;
#endif
    bool test_title_new_game{},test_fast_dialogue{},test_help_flow{},test_marker_input{},test_scene_trap_input{};
    std::filesystem::path test_scene_trap_contact_approach,test_scene_trap_contact_retreat;
    bool profile_frames{};
#if defined(__SWITCH__)
    bool test_no_scene_retain{};
    bool test_skin_worker{},test_dff_worker{},test_dff_worker_verify{};
    bool test_skin_worker_all{};
#endif
    bool no_shadows{};
    bool fullscreen{},hidden{},self_test{},start{},skip{},test_combat_inputs{},modern_render{},modern_lighting{},test_open_system{},test_system_flow{},test_system_load{};
    bool test_system_back_input{};
#ifdef _WIN32
    bool test_equipment_gamepad{};
#endif
    bool test_scene_camera_sweep{};
    bool test_combat_policy_explicit{},test_chapter_story{},test_departure_from_save{},test_departure_tail{};
    bool test_realtime_departure{};
    bool test_realtime_route{};
    unsigned test_departure_dwell_seconds{};
    bool test_stop_on_combat{};
    bool test_combat_normal{},test_route_camera_relative{},test_story_choice_first{};
    bool test_jump_hint{};
    bool test_jump_action{};
    bool test_position_after_savepoint{};
    bool test_combat_pointer{}, test_combat_external_actions{};
    bool test_combat_trace_only{};
    bool test_combat_low_monster_hp{};
    bool test_combat_restore_health{},test_combat_party_hp100{};
    bool test_m01_dragon_grass{};
    bool test_world_no_cull{};
    bool test_world_reverse_cull{};
    unsigned test_combat_input_interval=15;
    unsigned test_combat_ending_hold_frames{};
    unsigned test_combat_first_command{};
    std::uint32_t test_combat_stunt_actor{},test_combat_stunt_record{},test_combat_stunt_min_turn{};
    bool test_flee_reentry{};
    bool test_story_speed_10x{},test_combat_speed_10x{};
    unsigned test_combat_post_frames{};
    std::optional<std::uint32_t> test_combat_seed;
    std::optional<std::array<float,3>> test_position;
    std::optional<TestStagePosition> test_stage_position;
    std::optional<std::array<float,3>> test_collision_route_goal;
    std::string test_visit_room, test_target_scene;
    std::string test_store, test_store_npc;
    bool test_store_trade_only{};
    std::string test_npc_dialogue, test_activate_object;
    bool test_npc_without_dialogue{};
    std::string test_field_event;
    int test_object_leader{-1};
    std::uint32_t test_combat_heal_item{};
    bool test_live_teleport{};
    std::vector<std::string> test_obstacle_trace;
    std::string test_position_scene, test_collision_route_scene, test_route_camera_scene, test_system_save_scene, test_local_float, test_object_interact;
    unsigned test_q01_climb{};
    std::filesystem::path test_q01_lower_pickup_waypoints;
    TestCombatPolicy test_combat_policy{TestCombatPolicy::random_victory};
    double test_seconds{};
    std::string audio_backend;
    std::string feedback_version;
};
LaunchOptions ParseLaunchOptions(int argc, char** argv, const PlayerHost& host);
bool TestM01ScriptedStory(const LaunchOptions& options);
}
